// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/settingspages/LookPage.hpp"

#include "Application.hpp"
#include "messages/layouts/AlternateBackground.hpp"
#include "messages/layouts/ChatEvent.hpp"
#include "messages/layouts/MessageRole.hpp"
#include "common/Channel.hpp"
#include "messages/BadgeOrder.hpp"
#include "messages/Message.hpp"
#include "messages/MessageBuilder.hpp"
#include "messages/MessageElement.hpp"
#include "providers/twitch/TwitchBadge.hpp"
#include "widgets/helper/ChannelView.hpp"
#include "controllers/splits/PinnedSplits.hpp"
#include "singletons/Settings.hpp"
#include "singletons/ChatBackground.hpp"
#include "util/AppIcon.hpp"
#include "singletons/Theme.hpp"
#include "util/FuzzyConvert.hpp"
#include "widgets/dialogs/ColorPickerDialog.hpp"
#include "widgets/helper/color/ColorButton.hpp"
#include "widgets/helper/FontSettingWidget.hpp"
#include "widgets/NotebookEnums.hpp"
#include "widgets/settingspages/SettingWidget.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGraphicsOpacityEffect>
#include <QButtonGroup>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QListWidget>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QToolButton>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <functional>
#include <type_traits>
#include <utility>

namespace chatterino {

namespace {

/// ChattiFlexii: the chats held at the bottom of every window - see
/// controllers/splits/PinnedSplits.hpp. The list holds for all windows and
/// all tabs, which is the whole point of it.
class PinnedList : public QWidget
{
public:
    PinnedList()
    {
        auto *box = new QVBoxLayout(this);
        box->setContentsMargins(0, 0, 0, 0);
        box->setSpacing(4);

        this->list_ = new QListWidget;
        this->list_->setMaximumHeight(130);
        box->addWidget(this->list_);

        auto *row = new QHBoxLayout;
        this->name_ = new QLineEdit;
        this->name_->setPlaceholderText("Kanal hinzufügen …");
        row->addWidget(this->name_, 1);

        auto *add = new QPushButton("Hinzufügen");
        auto *remove = new QPushButton("Entfernen");
        row->addWidget(add);
        row->addWidget(remove);
        box->addLayout(row);

        const auto addTyped = [this] {
            const auto name = this->name_->text().trimmed().toLower();
            if (name.isEmpty())
            {
                return;
            }
            pinnedsplits::add(name.startsWith('/') ? name.mid(1)
                                                   : "twitch:" + name);
            this->name_->clear();
        };
        QObject::connect(add, &QPushButton::clicked, this, addTyped);
        QObject::connect(this->name_, &QLineEdit::returnPressed, this,
                         addTyped);
        QObject::connect(remove, &QPushButton::clicked, this, [this] {
            auto *item = this->list_->currentItem();
            if (item != nullptr)
            {
                pinnedsplits::remove(item->data(Qt::UserRole).toString());
            }
        });

        getSettings()->pinnedSplits.connect(
            [this](const auto &, auto) {
                this->fill();
            },
            this->connections_);
    }

private:
    void fill()
    {
        this->list_->clear();
        for (const auto &entry : pinnedsplits::held())
        {
            auto *item = new QListWidgetItem(pinnedsplits::label(entry));
            item->setData(Qt::UserRole, entry);
            this->list_->addItem(item);
        }
    }

    QListWidget *list_{};
    QLineEdit *name_{};
    pajlada::Signals::SignalHolder connections_;
};


/// The zoom levels Chatterino offers, in its own order
const QStringList ZOOM_LEVELS = {
    "0.5x", "0.6x", "0.7x", "0.8x",  "0.9x",  "Default", "1.2x", "1.4x",
    "1.6x", "1.8x", "2x",   "2.33x", "2.66x", "3x",      "3.5x", "4x",
};

/// Which of the strengths on offer @a strength is, or is closest to
int strengthIndex(int strength)
{
    const auto &all = alternatebg::STRENGTHS;
    return int(std::min_element(all.begin(), all.end(),
                                [strength](int a, int b) {
                                    return std::abs(a - strength) <
                                           std::abs(b - strength);
                                }) -
               all.begin());
}

/// The room between messages on offer, in pixels
constexpr std::array<std::pair<const char *, int>, 4> SPACINGS{{
    {"Standard", 0},
    {"Etwas (2 px)", 2},
    {"Mehr (4 px)", 4},
    {"Viel (8 px)", 8},
}};

/// A button that puts a part of the page back to how it starts out
void addStandardButton(GeneralPageView &layout, const QString &tooltip,
                       std::function<void()> reset)
{
    auto *button = new QPushButton("Standard");
    button->setToolTip(tooltip);
    QObject::connect(button, &QPushButton::clicked, std::move(reset));
    layout.addWidget(button);
}

/// One made-up chat line for the preview: @a badges are the Twitch badges
/// its writer carries, which is what the role stripes go by
MessagePtr previewLine(const QString &name, const QString &text,
                       const QColor &color,
                       std::initializer_list<const char *> badges = {},
                       MessageFlag flag = MessageFlag::None)
{
    MessageBuilder builder;
    builder.emplace<TimestampElement>(QTime::currentTime());
    builder.emplace<TextElement>(name + ":", MessageElementFlag::Username,
                                 MessageColor(color), FontStyle::ChatMediumBold);
    builder.appendOrEmplaceText(text, MessageColor::Text);
    for (const auto *badge : badges)
    {
        builder->twitchBadges.emplace_back(badge, "1");
    }
    if (flag != MessageFlag::None)
    {
        builder->flags.set(flag);
    }
    builder->loginName = name.toLower();
    builder->displayName = name;
    builder->messageText = text;
    builder->searchText = name + ": " + text;
    builder->flags.set(MessageFlag::DoNotLog);
    return builder.release();
}

}  // namespace

LookPage::LookPage()
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);

    // A made-up chat above the switches: everything set here shows in it at
    // once, rather than after closing the window. Folded away for whoever
    // would rather have the room.
    auto *preview = new ChannelView(this, ChannelView::Context::UserCard, 12);
    preview->setFixedHeight(152);
    preview->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto shown = std::make_shared<Channel>("vorschau", Channel::Type::None);
    preview->setChannel(shown);

    auto *fold = new QPushButton;
    fold->setFlat(true);
    fold->setCursor(Qt::PointingHandCursor);
    fold->setStyleSheet(
        QStringLiteral("QPushButton { border: none; background: transparent; "
                       "color: #9a9a9a; padding: 3px 6px; text-align: left; }"
                       "QPushButton:hover { color: #d0d0d0; }"));
    const auto refreshFold = [fold, preview] {
        const bool open = getSettings()->lookPreviewOpen;
        preview->setVisible(open);
        fold->setText(open ? QStringLiteral("▾  Beispiel-Chat")
                           : QStringLiteral("▸  Beispiel-Chat"));
        fold->setToolTip(open ? QStringLiteral("Den Beispiel-Chat einklappen")
                              : QStringLiteral("Zeigt an einem erfundenen "
                                               "Chat, was die Schalter hier "
                                               "bewirken"));
    };
    QObject::connect(fold, &QPushButton::clicked, this, [] {
        getSettings()->lookPreviewOpen.setValue(
            !getSettings()->lookPreviewOpen);
    });
    // Whoever changes it - the button here, a view being switched to -
    // the preview follows
    getSettings()->lookPreviewOpen.connect(
        [refreshFold](const bool, auto) {
            refreshFold();
        },
        this->managedConnections_, false);

    outer->addWidget(fold);
    outer->addWidget(preview);
    refreshFold();

    shown->addMessage(previewLine("Zarbex", "moin zusammen",
                                  QColor(0x5b, 0xc8, 0xff), {"broadcaster"}),
                      MessageContext::Original);
    shown->addMessage(previewLine("Mira", "erste Nachricht des Tages",
                                  QColor(0xff, 0x7f, 0x50)),
                      MessageContext::Original);
    shown->addMessage(previewLine("Mira", "und gleich noch eine",
                                  QColor(0xff, 0x7f, 0x50)),
                      MessageContext::Original);
    shown->addMessage(previewLine("Tom", "@fx_flexii schau mal her",
                                  QColor(0x8a, 0xe2, 0x34), {"moderator"}),
                      MessageContext::Original);
    shown->addMessage(previewLine("Kai", "hat 3 Monate abonniert!",
                                  QColor(0xd8, 0x7c, 0xff), {"subscriber"},
                                  MessageFlag::Subscription),
                      MessageContext::Original);

    auto *tabs = new QTabWidget;
    outer->addWidget(tabs);

    const auto addTab = [this,
                         tabs](const QString &title) -> GeneralPageView & {
        auto *view = GeneralPageView::withoutNavigation(this);
        tabs->addTab(view, title);
        this->views_.push_back(view);
        return *view;
    };
    this->buildStyleTab(addTab("Stil"));
    this->buildTabsTab(addTab("Tabs"));
    // ChattiFlexii: everything about a single chat in one place, instead of
    // half of it standing among the tabs
    this->buildSplitsTab(addTab("Splits"));
    this->buildChatTab(addTab("Chat"));
    this->buildColorsTab(addTab("Farben"));

    // Colour buttons grow into whatever room a short tab leaves them
    for (auto *view : this->views_)
    {
        for (auto *button : view->findChildren<ColorButton *>())
        {
            button->setFixedSize(50, 24);
            button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        }
    }
}

bool LookPage::filterElements(const QString &query)
{
    bool any = query.isEmpty();
    for (auto *view : this->views_)
    {
        any = view->filterElements(query) || any;
    }
    return any;
}

void LookPage::buildStyleTab(GeneralPageView &layout)
{
    auto &s = *getSettings();

    layout.addTitle("Grundeinstellungen");
    layout.addDescription(
        "Farbschema, Schrift und Vergrößerung - Chatterinos eigene Schalter, "
        "hier gleich zur Hand. Sie stehen auch unter Allgemein -> Oberfläche "
        "und meinen dort dasselbe.");
    {
        auto *themes = getApp()->getThemes();
        auto available = themes->availableThemes();
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        available.emplace_back("System", "System");
#endif
        SettingWidget::dropdown("Theme", themes->themeName, available)
            ->addTo(layout);

#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        SettingWidget::dropdown("Dark system theme",
                                themes->darkSystemThemeName,
                                themes->availableThemes())
            ->conditionallyEnabledBy(themes->themeName, "System")
            ->addTo(layout);
        SettingWidget::dropdown("Light system theme",
                                themes->lightSystemThemeName,
                                themes->availableThemes())
            ->conditionallyEnabledBy(themes->themeName, "System")
            ->addTo(layout);
#endif
    }

    layout.addWidget(new FontSettingWidget(s.chatFontFamily, s.chatFontSize,
                                           s.chatFontWeight),
                     {"font", "weight", "size", "Schrift", "Schriftgröße"});

    layout.addDropdown<float>(
        "Zoom", ZOOM_LEVELS, s.uiScale,
        [](auto val) {
            if (val == 1)
            {
                return QString("Default");
            }
            return QString::number(val) + "x";
        },
        [](auto args) {
            return fuzzyToFloat(args.value, 1.F);
        });

    layout.addTitle("Aussehen");
    layout.addDescription(
        "Classic ist Chatterino, wie es immer aussah. Modern rundet ab und "
        "beruhigt: die Tabs mit etwas Tiefe, das Eingabefeld, den Griff der "
        "Bildlaufleiste, dazu ein durchgehend gezeichneter Symbolsatz in "
        "dieser Leiste hier und Alarm-Fenster, die sanft aufgehen statt "
        "aufzuspringen.");
    layout.addDescription(
        "Kompakt bleibt bei Classics Formen, spart aber Platz - für viele "
        "Chats nebeneinander: niedrigere und schmalere Tabs, eine niedrigere "
        "Titelleiste ohne Beschriftung unter der Kurve, kleinere Knöpfe am "
        "Eingabefeld, eine schmalere Bildlaufleiste und weniger Rand in den "
        "Alarm-Fenstern. Die Schrift bleibt so groß, wie sie ist.");
    layout.addDescription(
        "Flach kommt ohne Kästen aus: Tabs liegen auf der Leiste, der offene "
        "hat nur einen Strich zum Chat hin. Die Titelleiste hat keinen "
        "Rahmen, das Eingabefeld nur eine Linie darunter, und der Griff der "
        "Bildlaufleiste zeigt sich erst, wenn die Maus über dem Chat ist. "
        "Symbole und Alarm-Fenster wie bei Modern.");
    layout.addDescription("Wirkt sofort, und zurück geht es jederzeit.");
    SettingWidget::dropdown("Stil", s.uiStyle)->addTo(layout);

    layout.addTitle("Fokus-Ansicht");
    layout.addDescription(
        "Blendet in einem Fenster die Tabs und die Knöpfe daneben aus - "
        "übrig bleiben die Chats mit ihrer Titelleiste und die Tab-Gruppen "
        "mit „Always Show Group“, etwa deine wichtigsten Kanäle. Ein- und "
        "ausschalten geht mit dem Knopf mit den vier Ecken unten in der "
        "Eingabezeile, neben dem Emote-Knopf - oder per Rechtsklick auf die "
        "Tab-Leiste. Das gilt nur für das Fenster, in dem du ihn drückst; "
        "jedes Fenster merkt sich das für sich, und jeder Computer auch.");

    layout.addTitle("Logo");
    layout.addDescription(
        "In welcher Farbe ChattiFlexii im Dock und im Fenster-Umschalter "
        "steht - sofort, ohne Neustart. Das Symbol der Programmdatei "
        "(Finder, Launchpad, Dock bei geschlossenem Programm) tauscht das "
        "Skript scripts/set-app-icon.sh; dort zählt immer die Fassung mit "
        "Fläche, weil macOS ein durchsichtiges Symbol sonst auf eine eigene "
        "blasse Platte legt.");
    {
        auto *grid = new QGridLayout;
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setSpacing(10);
        auto *group = new QButtonGroup(this);
        group->setExclusive(true);

        int place = 0;
        for (const auto &key : appicon::keys())
        {
            auto *button = new QToolButton;
            button->setCheckable(true);
            button->setAutoRaise(true);
            button->setIcon(QIcon(appicon::shownPathOf(key)));
            button->setIconSize(QSize(52, 52));
            button->setText(appicon::nameOf(key));
            button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
            button->setToolTip(
                QStringLiteral("Das Logo in %1").arg(appicon::nameOf(key)));
            button->setChecked(key == appicon::picked());
            group->addButton(button);
            // Fünf in einer Reihe, damit zehn nicht aus dem Fenster laufen
            grid->addWidget(button, place / 5, place % 5);
            place++;

            QObject::connect(button, &QToolButton::clicked, this, [key] {
                getSettings()->appIcon.setValue(key);
                appicon::apply();
            });
        }
        grid->setColumnStretch(5, 1);

        auto *rowWidget = new QWidget;
        rowWidget->setLayout(grid);
        layout.addWidget(rowWidget, {"logo", "icon", "symbol", "farbe",
                                     "dock"});

        // Mit und ohne Fläche - die Vorschau zeigt, was dabei herauskommt
        s.appIconBare.connect(
            [group](const bool, auto) {
                for (auto *button : group->buttons())
                {
                    for (const auto &key : appicon::keys())
                    {
                        if (button->text() == appicon::nameOf(key))
                        {
                            static_cast<QToolButton *>(button)->setIcon(
                                QIcon(appicon::shownPathOf(key)));
                        }
                    }
                }
                appicon::apply();
            },
            this->managedConnections_, false);

        // Picked elsewhere - another window, the Standard button
        s.appIcon.connect(
            [group](const QString &picked, auto) {
                for (auto *button : group->buttons())
                {
                    button->setChecked(
                        button->text() == appicon::nameOf(picked));
                }
            },
            this->managedConnections_, false);
    }
    SettingWidget::checkbox("Ohne Fläche, nur das Zeichen", s.appIconBare)
        ->setTooltip("Im laufenden Programm steht dann das nackte „C“ im "
                     "Dock, ohne das farbige Quadrat. Die Programmdatei "
                     "behält die Fläche - macOS legt ein durchsichtiges "
                     "Symbol sonst auf eine eigene blasse Platte, und dann "
                     "sähe es geschlossen schlechter aus als jetzt.")
        ->addKeywords({"logo", "freigestellt", "fläche", "hintergrund"})
        ->addTo(layout);
    addStandardButton(layout, "Wieder das Logo vom Anfang", [&s] {
        s.appIcon.setValue(s.appIcon.getDefaultValue());
        s.appIconBare.setValue(s.appIconBare.getDefaultValue());
        appicon::apply();
    });

    layout.addStretch();
}

void LookPage::buildTabsTab(GeneralPageView &layout)
{
    auto &s = *getSettings();

    layout.addTitle("Anordnung");
    layout.addDescription(
        "Wo die Tab-Leiste sitzt und welche Tabs sie zeigt - Chatterinos "
        "eigene Schalter, dieselben wie unter Allgemein -> Oberfläche.");
    layout.addDropdown<std::underlying_type_t<NotebookTabLocation>>(
        "Anordnung der Tabs", {"Oben", "Links", "Rechts", "Unten"},
        s.tabDirection,
        [](auto val) {
            switch (val)
            {
                case NotebookTabLocation::Left:
                    return "Links";
                case NotebookTabLocation::Right:
                    return "Rechts";
                case NotebookTabLocation::Bottom:
                    return "Unten";
                case NotebookTabLocation::Top:
                default:
                    return "Oben";
            }
        },
        [](auto args) {
            if (args.value == "Links")
            {
                return NotebookTabLocation::Left;
            }
            if (args.value == "Rechts")
            {
                return NotebookTabLocation::Right;
            }
            if (args.value == "Unten")
            {
                return NotebookTabLocation::Bottom;
            }
            return NotebookTabLocation::Top;
        },
        false);

    layout.addDropdown<std::underlying_type_t<NotebookTabVisibility>>(
        "Sichtbarkeit der Tabs", {"Alle Tabs", "Nur Live-Kanäle"},
        s.tabVisibility,
        [](auto val) {
            switch (val)
            {
                case NotebookTabVisibility::LiveOnly:
                    return "Nur Live-Kanäle";
                case NotebookTabVisibility::AllTabs:
                default:
                    return "Alle Tabs";
            }
        },
        [](auto args) {
            if (args.value == "Nur Live-Kanäle")
            {
                return NotebookTabVisibility::LiveOnly;
            }
            return NotebookTabVisibility::AllTabs;
        },
        false, "Welche Tabs in der Leiste zu sehen sind");

    SettingWidget::dropdown("Tab style", s.tabStyle)->addTo(layout);

    layout.addTitle("Tab-Leiste");
    layout.addDescription(
        "Der Bereich um die Tabs, hinter ihnen. Wirkt mit beiden Stilen.");
    SettingWidget::colorButton("Hintergrund", s.tabBarBackgroundColor)
        ->addTo(layout);
    SettingWidget::checkbox("Verlauf", s.tabBarGradient)
        ->setTooltip("Die Tab-Leiste mit einem Verlauf von oben nach unten "
                     "füllen statt mit einer Farbe.")
        ->addTo(layout);
    SettingWidget::colorButton("Verlauf oben", s.tabBarGradientTopColor)
        ->conditionallyEnabledBy(s.tabBarGradient)
        ->addTo(layout);
    SettingWidget::colorButton("Verlauf unten", s.tabBarGradientBottomColor)
        ->conditionallyEnabledBy(s.tabBarGradient)
        ->addTo(layout);

    layout.addTitle("Tabs");
    layout.addDescription(
        "Die Tabs selbst. Der ausgewählte Tab und Tabs mit neuen Nachrichten "
        "oder Highlights behalten ihre eigenen Farben, damit sie auffallen.");
    SettingWidget::colorButton("Hintergrund", s.tabBackgroundColor)
        ->addTo(layout);
    SettingWidget::colorButton("Ausgewählter Tab", s.tabSelectedBackgroundColor)
        ->addTo(layout);
    SettingWidget::checkbox("Verlauf", s.tabGradient)
        ->setTooltip("Die Tabs mit einem Verlauf von oben nach unten füllen. "
                     "Der ausgewählte Tab und Gruppenköpfe bleiben flach.")
        ->addTo(layout);
    SettingWidget::colorButton("Verlauf oben", s.tabGradientTopColor)
        ->conditionallyEnabledBy(s.tabGradient)
        ->addTo(layout);
    SettingWidget::colorButton("Verlauf unten", s.tabGradientBottomColor)
        ->conditionallyEnabledBy(s.tabGradient)
        ->addTo(layout);

    // Back to the theme for the tab bar and the tabs. The gradient colors are
    // kept, so switching a gradient on again brings back what was set up.
    addStandardButton(layout,
                      "Tab-Leiste und Tabs wieder in den Farben des "
                      "Themes",
                      [&s] {
                          s.tabBarBackgroundColor.setValue("");
                          s.tabBarGradient.setValue(false);
                          s.tabBackgroundColor.setValue("");
                          s.tabSelectedBackgroundColor.setValue("");
                          s.tabGradient.setValue(false);
                      });

    layout.addTitle("Profilbilder");
    layout.addDescription(
        "Das Profilbild des Kanals vor dem Namen jedes Tabs - bei mehreren "
        "Splits das des ersten. Tabs ohne Twitch-Kanal bleiben, wie sie sind.");
    SettingWidget::checkbox("Profilbilder in den Tabs", s.tabProfilePictures)
        ->addKeywords({"avatar", "bild"})
        ->addTo(layout);
    SettingWidget::checkbox("Live-Ring ums Profilbild statt Punkt",
                            s.tabLiveRing)
        ->setTooltip("Ist ein Kanal live, bekommt sein Bild im Tab einen "
                     "roten Ring - statt des kleinen Punkts in der Ecke.")
        ->conditionallyEnabledBy(s.tabProfilePictures)
        ->addKeywords({"live", "ring"})
        ->addTo(layout);
    addStandardButton(layout, "Tabs ohne Profilbild, Live mit Punkt", [&s] {
        s.tabProfilePictures.setValue(false);
        s.tabLiveRing.setValue(false);
    });

    layout.addTitle("Aktiver Tab");
    layout.addDescription(
        "Der Tab, in dem du gerade bist, bekommt einen farbigen Rahmen - "
        "in derselben Farbe wie der aktive Split, damit beides zusammen "
        "gehört.");
    SettingWidget::checkbox("Rahmen um den Tab, in dem du bist",
                            s.activeTabBorder)
        ->addKeywords({"tab", "rahmen", "rand", "aktiv"})
        ->addTo(layout);
    SettingWidget::colorButton("Farbe des Rahmens", s.activeTabBorderColor)
        ->setTooltip("Leer heißt: dieselbe Farbe wie der Rand um den "
                     "aktiven Split.")
        ->conditionallyEnabledBy(s.activeTabBorder)
        ->addTo(layout);
    addStandardButton(layout, "Kein Rahmen um den aktiven Tab", [&s] {
        s.activeTabBorder.setValue(false);
        s.activeTabBorderColor.setValue("");
    });

    layout.addTitle("Zustände am Tab");
    SettingWidget::checkbox("Stumme Kanäle am Tab zeigen", s.tabMarkMuted)
        ->setTooltip("Ist in einem Kanal die Glocke aus, steht am Tab eine "
                     "kleine rote durchgestrichene Glocke - auf dem Profilbild "
                     "oder, ohne Bild, in der Ecke. So vergisst du keinen "
                     "Kanal, den du stumm geschaltet hast.")
        ->addKeywords({"glocke", "stumm", "alarm"})
        ->addTo(layout);
    SettingWidget::checkbox(
        "Offline-Kanäle in immer gezeigten Gruppen ausgrauen",
        s.tabDimOfflinePinned)
        ->setTooltip("In einer Tab-Gruppe mit „Always Show Group“ tritt ein "
                     "Kanal, der gerade nicht live ist, etwas zurück. Der Tab "
                     "bleibt, wo er ist; der, auf dem du gerade bist, bleibt "
                     "hell.")
        ->addKeywords({"offline", "grau", "gruppe"})
        ->addTo(layout);
    addStandardButton(layout, "Keine Zeichen am Tab, nichts ausgegraut",
                      [&s] {
                          s.tabMarkMuted.setValue(false);
                          s.tabDimOfflinePinned.setValue(false);
                      });

    layout.addTitle("Oben in der Tab-Leiste");
    layout.addDescription(
        "Die Knöpfe links neben den Tabs und das Kreuz am Tab selbst. Das "
        "sind Chatterinos eigene Schalter, hier gleich zur Hand.");
    SettingWidget::inverseCheckbox("Einstellungen (Zahnrad)",
                                   s.hidePreferencesButton)
        ->setTooltip("Ohne ihn kommst du mit ⌘P in die Einstellungen.")
        ->addTo(layout);
    SettingWidget::inverseCheckbox("Eigenes Konto", s.hideUserButton)
        ->setTooltip("Ohne ihn wechselst du das Konto über die "
                     "Einstellungen -> Konten.")
        ->addTo(layout);
    SettingWidget::checkbox("Kreuz zum Schließen am Tab", s.showTabCloseButton)
        ->setTooltip("Ohne es schließt du einen Tab über sein Rechtsklick-"
                     "Menü.")
        ->addTo(layout);

    addStandardButton(layout, "Wieder so, wie Chatterino es zeigt", [&s] {
        s.hidePreferencesButton.setValue(
            s.hidePreferencesButton.getDefaultValue());
        s.hideUserButton.setValue(s.hideUserButton.getDefaultValue());
        s.showTabCloseButton.setValue(
            s.showTabCloseButton.getDefaultValue());
    });

    layout.addTitle("Dem Browser folgen");
    layout.addDescription(
        "Wechselst du auf twitch.tv den Streamer, wechselt ChattiFlexii den "
        "Tab gleich mit. Dafür muss die Chatterino-Erweiterung im Browser "
        "installiert sein - sie sagt, welchen Kanal du gerade anschaust. Das "
        "Fenster kommt dabei nicht nach vorne, der Browser behält die "
        "Tastatur.");
    SettingWidget::checkbox("Tab dem Browser folgen lassen",
                            s.tabFollowsBrowser)
        ->setTooltip("Sucht den Tab des Kanals, den du im Browser anschaust, "
                     "und stellt ihn nach vorne. Ist der Kanal nirgends "
                     "offen, passiert nichts - außer du setzt den Haken "
                     "darunter.")
        ->addKeywords({"browser", "erweiterung", "extension", "folgen",
                       "wechseln"})
        ->addTo(layout);
    SettingWidget::checkbox("Kanal öffnen, wenn er nicht offen ist",
                            s.tabFollowsBrowserOpens)
        ->setTooltip("Legt einen neuen Tab an, sobald du einen Kanal "
                     "anschaust, den du hier nicht offen hast. Ohne den "
                     "Haken bleibt es beim Tab, der gerade vorne ist.")
        ->conditionallyEnabledBy(s.tabFollowsBrowser)
        ->addTo(layout);
    SettingWidget::checkbox("So geöffnete Tabs sind nur vorübergehend",
                            s.tabFollowsBrowserCloses)
        ->setTooltip("Ein Tab, den ChattiFlexii selbst aufmacht, ist nur da, "
                     "solange du dem Kanal zuschaust: Beim nächsten Wechsel "
                     "im Browser verschwindet er wieder, und gespeichert "
                     "wird er nie - nach einem Neustart ist er also nicht "
                     "zurück. Tabs, die du selbst geöffnet hast, bleiben; "
                     "und legst du in einen aufgemachten Tab einen zweiten "
                     "Chat, gehört er dir und bleibt auch.")
        ->conditionallyEnabledBy(s.tabFollowsBrowserOpens)
        ->addTo(layout);
    addStandardButton(layout, "Dem Browser nicht folgen", [&s] {
        s.tabFollowsBrowser.setValue(s.tabFollowsBrowser.getDefaultValue());
        s.tabFollowsBrowserOpens.setValue(
            s.tabFollowsBrowserOpens.getDefaultValue());
        s.tabFollowsBrowserCloses.setValue(
            s.tabFollowsBrowserCloses.getDefaultValue());
    });

    layout.addStretch();
}

void LookPage::buildSplitsTab(GeneralPageView &layout)
{
    auto &s = *getSettings();

    layout.addTitle("Banner");
    layout.addDescription(
        "Die Leiste zwischen Titelleiste und Chat. Twitch schickt jedem "
        "Zuschauer, was im Kanal gerade abgestimmt wird - das Banner "
        "erscheint also überall, nicht nur wo du Mod bist. Die Knöpfe dazu "
        "holst du dir unter Titelleiste → Aufbau. Abstimmen und wetten per "
        "Klick im Banner richtest du unter Twitch-Extras ein.");
    layout.addDescription(
        "Jede Art für sich - was aus ist, erscheint gar nicht.");
    SettingWidget::checkbox("Angepinnte Nachricht zeigen", s.showPinnedBanner)
        ->setTooltip("Zeigt die angepinnte Nachricht des Kanals. Ob sie "
                     "nach einer halben Minute wegklappt, stellst du unter "
                     "General mit „Always show pinned channel message“ ein.")
        ->addKeywords({"pin", "angepinnt", "banner"})
        ->addTo(layout);
    SettingWidget::checkbox("Umfragen zeigen", s.showVoteBanner)
        ->setTooltip("Zeigt die laufende Umfrage mit Balken, Stimmen und "
                     "Restzeit. Nach dem Ende bleibt das Ergebnis noch kurz "
                     "stehen.")
        ->addKeywords({"umfrage", "poll", "banner"})
        ->addTo(layout);
    SettingWidget::checkbox("Vorhersagen zeigen", s.showPredictionBanner)
        ->setTooltip("Zeigt die laufende Vorhersage mit Ausgängen, Punkten "
                     "und Quoten. Nach dem Ende bleibt das Ergebnis noch kurz "
                     "stehen.")
        ->addKeywords({"vorhersage", "prediction", "punkte", "banner"})
        ->addTo(layout);
    SettingWidget::checkbox("Hype Train zeigen", s.showHypeTrainBanner)
        ->setTooltip("Zeigt den laufenden Hype Train mit Level, Fortschritt "
                     "und Restzeit.")
        ->addKeywords({"hype", "train", "banner"})
        ->addTo(layout);
    SettingWidget::checkbox("Raids zeigen", s.showRaidBanner)
        ->setTooltip("Zeigt, wohin der Kanal gerade raidet, wie viele "
                     "mitgehen und wie lange es noch dauert. Mit der "
                     "Anmeldung unter Twitch-Extras bekommen Mods dort "
                     "„Jetzt“ und „Abbrechen“.")
        ->addKeywords({"raid", "banner"})
        ->addTo(layout);
    SettingWidget::checkbox("Kanalziele zeigen", s.showGoalBanner)
        ->setTooltip("Die Fahne in der Titelleiste zeigt die Ziele, die der "
                     "Kanal gesetzt hat - Subs oder Follower - mit einem "
                     "Balken, wie weit sie sind, wie auf twitch.tv über dem "
                     "Chat. Sie gehen nur auf, wenn du die Fahne drückst.")
        ->addKeywords({"ziel", "goal", "sub", "follower", "banner"})
        ->addTo(layout);
    SettingWidget::checkbox("Werbung zeigen", s.showAdBanner)
        ->setTooltip("Zeigt Mods, wenn im Kanal gerade Werbung startet - "
                     "die Zuschauer sehen dann gerade Werbung. Nach 30 "
                     "Sekunden verschwindet der Banner von selbst.")
        ->addKeywords({"werbung", "ads", "werbepause", "banner"})
        ->addTo(layout);
    SettingWidget::checkbox("AutoMod zeigen", s.showAutoModBanner)
        ->setTooltip("Zeigt Mods, was AutoMod zurückhält - eine Nachricht nach "
                     "der anderen, mit dem Grund und den letzten Nachrichten "
                     "der Person -, zum Erlauben, Ablehnen, oder Ablehnen mit "
                     "Timeout oder Bann. Nach 30 Sekunden verschwindet der "
                     "Banner von selbst und kommt mit der nächsten wieder. Welche, stellst du im Banner unter "
                     "„Filter“ ein; die Tasten stehen an den Knöpfen.")
        ->addKeywords({"automod", "zurückgehalten", "banner"})
        ->addTo(layout);
    SettingWidget::checkbox("Rahmen um die Banner", s.bannerBorder)
        ->setTooltip("Eine dünne Linie um jede Karte. Trägt die Karte die "
                     "Farbe der Titelleiste - und ist die bei dir "
                     "durchsichtig -, sieht man sonst nur am Abstand, wo "
                     "sie anfängt.")
        ->addKeywords({"rahmen", "rand", "banner", "linie", "umrandung"})
        ->addTo(layout);
    SettingWidget::colorButton("Farbe des Rahmens", s.bannerBorderColor)
        ->setTooltip("Ohne eigene Farbe nimmt er die Akzentfarbe des Themes "
                     "- dieselbe, die auch die Zeitleiste der Umfrage "
                     "benutzt.")
        ->addKeywords({"farbe", "rahmen", "banner"})
        ->addTo(layout);
    addStandardButton(layout, "Banner wie am Anfang, mit Rahmen in der "
                              "Akzentfarbe",
                      [&s] {
                          s.showPinnedBanner.setValue(
                              s.showPinnedBanner.getDefaultValue());
                          s.showVoteBanner.setValue(
                              s.showVoteBanner.getDefaultValue());
                          s.showPredictionBanner.setValue(
                              s.showPredictionBanner.getDefaultValue());
                          s.showHypeTrainBanner.setValue(
                              s.showHypeTrainBanner.getDefaultValue());
                          s.showRaidBanner.setValue(
                              s.showRaidBanner.getDefaultValue());
                          s.showAutoModBanner.setValue(
                              s.showAutoModBanner.getDefaultValue());
                          s.showAdBanner.setValue(
                              s.showAdBanner.getDefaultValue());
                          s.showGoalBanner.setValue(
                              s.showGoalBanner.getDefaultValue());
                          s.bannerBorder.setValue(
                              s.bannerBorder.getDefaultValue());
                          s.bannerBorderColor.setValue(
                              s.bannerBorderColor.getDefaultValue());
                      });

    layout.addTitle("Fester Bereich unten");
    layout.addDescription(
        "Diese Chats stehen unter den Tabs und bleiben dort stehen, egal "
        "welchen Tab du oben wählst - und in jedem Fenster gleich. Einen "
        "Chat legst du auch über sein Menü hinein: die drei Punkte → „Keep "
        "at the bottom“. Die Höhe ziehst du an der Trennlinie, sie bleibt "
        "pro Fenster gespeichert. Für die eigenen Kanäle tippst du "
        "/mentions, /live, /automod oder /whispers.");
    layout.addWidget(new PinnedList, {"fest", "unten", "mentions", "bereich",
                                      "angeheftet", "pinned"});

    layout.addTitle("Grenzen zwischen Splits");
    layout.addDescription(
        "Liegen mehrere Chats in einem Tab, kannst du die Grenze dazwischen "
        "greifen und verschieben - egal ob sie neben- oder übereinander "
        "liegen. Der Griff zeigt sich erst, wenn die Maus darauf ist; ein "
        "Rechtsklick darauf setzt die Aufteilung wieder gleichmäßig. Hältst "
        "du dabei ⌥ gedrückt, wird nur die Seite davor kleiner und dahinter "
        "bleibt leerer Raum stehen - der Rest rückt nicht nach.");
    SettingWidget::checkbox("Grenze jederzeit ziehen",
                            s.splitBordersDraggable)
        ->setTooltip("Ohne den Haken geht es weiterhin, aber nur solange du "
                     "⌘ gedrückt hältst - so macht es Chatterino von Haus "
                     "aus.")
        ->addKeywords({"split", "grenze", "ziehen", "größe", "teilen"})
        ->addTo(layout);
    layout.addDescription(
        "Dieser leere Raum ist genauso gefüllt wie der Streifen unter den "
        "Tabs - mit derselben Farbe, und wenn du dort einen Verlauf "
        "eingestellt hast, mit demselben Verlauf. So liest er sich als "
        "Stück Fenster und nicht als fremder Streifen. Das gilt auch für "
        "die Linie über dem festen Bereich unten, die du ebenso mit ⌥ "
        "auseinanderziehen kannst. Den Streifen selbst stellst du unter "
        "Aussehen → Tabs → Tab-Leiste ein.");
    SettingWidget::checkbox("Eigene Farbe für den Zwischenraum", s.gapOwnColor)
        ->addKeywords({"zwischenraum", "lücke", "gap", "abstand", "farbe"})
        ->addTo(layout);
    SettingWidget::colorButton("Farbe des Zwischenraums", s.gapColor)
        ->conditionallyEnabledBy(s.gapOwnColor)
        ->addTo(layout);
    addStandardButton(layout,
                      "Ziehen an, Zwischenraum wie der Streifen unter den Tabs",
                      [&s] {
                          s.splitBordersDraggable.setValue(true);
                          s.gapOwnColor.setValue(false);
                          s.gapColor.setValue(s.gapColor.getDefaultValue());
                      });

    layout.addTitle("Aktiver Split");
    layout.addDescription(
        "Hat ein Tab mehrere Chats nebeneinander, bekommt der, in den du "
        "gerade tippst, einen farbigen Rand - so schreibst du nie in den "
        "falschen.");
    SettingWidget::checkbox("Rand um den Split, in den du tippst",
                            s.activeSplitBorder)
        ->addKeywords({"rand", "border", "fokus", "aktiv"})
        ->addTo(layout);
    SettingWidget::colorButton("Farbe des Rands", s.activeSplitBorderColor)
        ->conditionallyEnabledBy(s.activeSplitBorder)
        ->addTo(layout);
    addStandardButton(layout, "Kein Rand, Farbe wie zu Beginn", [&s] {
        s.activeSplitBorder.setValue(false);
        s.activeSplitBorderColor.setValue(
            s.activeSplitBorderColor.getDefaultValue());
    });

    layout.addStretch();
}

void LookPage::buildChatTab(GeneralPageView &layout)
{
    auto &s = *getSettings();

    layout.addTitle("Lesbarkeit");
    layout.addDescription(
        "Jede zweite Nachricht bekommt einen etwas anderen Hintergrund, damit "
        "man die Nachrichten auch im schnellen Chat auseinanderhält. Wie "
        "deutlich und in welcher Farbe, stellst du hier ein; es wirkt sofort.");

    SettingWidget::checkbox("Jede zweite Nachricht absetzen",
                            s.alternateMessages)
        ->setTooltip("Derselbe Schalter wie General -> Messages -> Alternate "
                     "background color.")
        ->addKeywords({"alternate", "background", "Hintergrund"})
        ->addTo(layout);

    auto *strength = layout.addDropdown<int>(
        "Stärke", {"Wie im Theme", "Dezent", "Mittel", "Deutlich", "Stark"},
        s.alternateMessageStrength,
        [](int value) {
            return strengthIndex(value);
        },
        [](const DropdownArgs &args) {
            return alternatebg::STRENGTHS.at(std::clamp(
                args.index, 0, int(alternatebg::STRENGTHS.size()) - 1));
        },
        false,
        "Wie weit sich jede zweite Nachricht abhebt. „Wie im Theme“ ist der "
        "leichte Grauton, den das Theme mitbringt.");

    SettingWidget::colorButton("Farbton", s.alternateMessageTint)
        ->setTooltip("Leer ist neutral: heller im dunklen Theme, dunkler im "
                     "hellen. Mit einer Farbe - etwa einem leichten Violett - "
                     "wird jede zweite Nachricht darin eingefärbt, so stark "
                     "wie oben gewählt.")
        ->conditionallyEnabledBy(s.alternateMessages)
        ->addTo(layout);

    SettingWidget::checkbox("Nur wechseln, wenn jemand anderes schreibt",
                            s.alternateMessagesBySender)
        ->setTooltip(
            "Schreibt jemand mehrere Nachrichten hintereinander, behalten sie "
            "denselben Hintergrund und lesen sich wie ein Block. Der "
            "Hintergrund wechselt erst, wenn jemand anderes schreibt.")
        ->conditionallyEnabledBy(s.alternateMessages)
        ->addTo(layout);

    s.alternateMessages.connect(
        [strength](const bool &on, auto) {
            strength->setEnabled(on);
        },
        this->managedConnections_);

    addStandardButton(layout,
                      "Der Grauton des Themes, ohne Farbe, bei jeder "
                      "Nachricht wechselnd",
                      [&s] {
                          s.alternateMessageStrength.setValue(0);
                          s.alternateMessageTint.setValue("");
                          s.alternateMessagesBySender.setValue(false);
                      });

    layout.addTitle("Hintergrundbild");
    layout.addDescription(
        "Unter dem Chat kann ein eigenes Bild liegen. Damit die Schrift "
        "lesbar bleibt, wird die Chatfarbe darüber gelegt - wie stark, "
        "stellst du mit dem Schleier ein; und die Nachrichtenzeilen lassen "
        "das Bild so weit durch, wie du es hier sagst. Das Bild wandert "
        "beim Scrollen nicht mit und gilt für alle Chats. Ein animiertes "
        "GIF oder WebP bewegt sich, ein Video (mp4, mov, webm) läuft ohne "
        "Ton in Schleife - beides ruht, wenn ein anderes Programm vorne "
        "ist, wie die animierten Emotes.");

    {
        auto *name = new QLabel;
        name->setStyleSheet("color: #8a8a8a;");
        auto *pick = new QPushButton("Bild wählen …");
        auto *drop = new QPushButton("Entfernen");

        const auto show = [name, drop](const QString &file) {
            name->setText(file.isEmpty() ? "Kein Bild gewählt"
                                         : QFileInfo(file).fileName());
            drop->setEnabled(!file.isEmpty());
        };
        show(s.chatBackground.getValue());
        s.chatBackground.connect(
            [show](const QString &file, auto) {
                show(file);
            },
            this->managedConnections_, false);

        QObject::connect(pick, &QPushButton::clicked, this, [this] {
            const auto file = QFileDialog::getOpenFileName(
                this, "Bild für den Chat", QDir::homePath(),
                chatbackground::fileFilter());
            if (file.isEmpty())
            {
                return;
            }
            // Into the profile, so it stays when the original is moved
            const auto ours = chatbackground::adopt(file);
            if (ours.isEmpty())
            {
                QMessageBox::warning(this, "Bild für den Chat",
                                     "Diese Datei lässt sich nicht als Bild "
                                     "lesen.");
                return;
            }
            getSettings()->chatBackground.setValue(ours);
        });
        QObject::connect(drop, &QPushButton::clicked, this, [] {
            getSettings()->chatBackground.setValue("");
        });

        auto *row = new QHBoxLayout;
        row->addWidget(name);
        row->addStretch(1);
        row->addWidget(pick);
        row->addWidget(drop);
        layout.addLayout(row);
    }

    layout.addDropdown<int>(
        "Wie es den Chat füllt",
        {"Füllend, Ränder abgeschnitten", "Ganz zu sehen", "Nebeneinander "
         "gekachelt", "In der Mitte, Originalgröße"},
        s.chatBackgroundFit,
        [](int value) {
            return std::clamp(value, 0, 3);
        },
        [](const DropdownArgs &args) {
            return std::clamp(args.index, 0, 3);
        },
        false);

    SettingWidget::intInput("Schleier in der Chatfarbe (%)",
                            s.chatBackgroundVeil,
                            {.min = 0, .max = 100, .singleStep = 5})
        ->setTooltip("0 zeigt das Bild in voller Stärke, 100 deckt es ganz "
                     "zu. Um die 60 bleibt das Bild zu ahnen und die Schrift "
                     "gut zu lesen.")
        ->addKeywords({"hintergrund", "bild", "schleier", "deckkraft"})
        ->addTo(layout);

    SettingWidget::intInput("Nachrichtenzeilen lassen durch (%)",
                            s.chatBackgroundThrough,
                            {.min = 0, .max = 100, .singleStep = 5})
        ->setTooltip("0 lässt die Zeilen so undurchsichtig wie sonst - das "
                     "Bild zeigt sich dann nur dort, wo keine Nachricht "
                     "steht. 100 macht sie ganz durchsichtig.")
        ->addKeywords({"hintergrund", "bild", "durchsichtig"})
        ->addTo(layout);

    SettingWidget::checkbox("Ein Bild über das ganze Fenster",
                            s.chatBackgroundSpan)
        ->setTooltip("Ohne den Haken trägt jeder Chat das ganze Bild für "
                     "sich. Mit ihm liegt ein Bild über dem Fenster und "
                     "jeder Chat zeigt den Ausschnitt, auf dem er steht.")
        ->addKeywords({"hintergrund", "bild", "fenster", "spannen"})
        ->addTo(layout);

    SettingWidget::checkbox("Auch im Raum zwischen den Chats",
                            s.chatBackgroundInGaps)
        ->setTooltip("Der leere Raum, den du mit ⌥ aufziehst, trägt dann "
                     "auch das Bild statt der Farbe.")
        ->addKeywords({"hintergrund", "bild", "zwischenraum", "lücke"})
        ->addTo(layout);

    SettingWidget::checkbox("Auch hinter der Tab-Leiste",
                            s.chatBackgroundBehindTabs)
        ->addKeywords({"hintergrund", "bild", "tabs", "leiste"})
        ->addTo(layout);

    layout.addDescription(
        "Die beiden letzten sehen zusammen mit „ein Bild über das ganze "
        "Fenster“ richtig aus - sonst zeigen Chat, Zwischenraum und Leiste "
        "jeweils ein eigenes, unterschiedlich großes Bild. Für einen "
        "einzelnen Chat schaltest du das Bild im Menü des Splits aus, und "
        "dort gibst du ihm auch ein eigenes.");

    addStandardButton(layout, "Kein Bild", [&s] {
        s.chatBackground.setValue("");
        s.chatBackgroundSpan.setValue(false);
        s.chatBackgroundInGaps.setValue(false);
        s.chatBackgroundBehindTabs.setValue(false);
        s.chatBackgroundOffChannels.setValue("");
        s.chatBackgroundPerChannel.setValue("");
        s.chatBackgroundFit.setValue(s.chatBackgroundFit.getDefaultValue());
        s.chatBackgroundVeil.setValue(s.chatBackgroundVeil.getDefaultValue());
        s.chatBackgroundThrough.setValue(
            s.chatBackgroundThrough.getDefaultValue());
    });

    layout.addTitle("Nachrichten");
    layout.addDropdown<int>(
        "Abstand zwischen Nachrichten",
        [] {
            QStringList names;
            for (const auto &[name, pixels] : SPACINGS)
            {
                names.append(name);
            }
            return names;
        }(),
        s.messageSpacing,
        [](int value) {
            for (size_t i = 0; i < SPACINGS.size(); i++)
            {
                if (SPACINGS.at(i).second == value)
                {
                    return int(i);
                }
            }
            return 0;
        },
        [](const DropdownArgs &args) {
            return SPACINGS
                .at(std::clamp(args.index, 0, int(SPACINGS.size()) - 1))
                .second;
        },
        false, "Etwas mehr Luft über und unter jeder Nachricht.");
    SettingWidget::checkbox("Nachricht unter der Maus hervorheben",
                            s.hoverHighlight)
        ->setTooltip("Hellt die Nachricht unter dem Mauszeiger leicht auf - "
                     "so verrutschst du in langen Zeilen nicht und siehst, "
                     "welche Nachricht du gleich anklickst.")
        ->addTo(layout);
    SettingWidget::colorButton("Farbe der Hervorhebung", s.hoverHighlightColor)
        ->setTooltip("Leer ist ein leichter Schimmer, der zum Theme passt.")
        ->conditionallyEnabledBy(s.hoverHighlight)
        ->addTo(layout);
    SettingWidget::checkbox("Neue Nachrichten sanft einblenden",
                            s.fadeInMessages)
        ->setTooltip("Neue Nachrichten erscheinen nicht schlagartig, sondern "
                     "blenden weich ein und gleiten an ihren Platz.")
        ->addTo(layout);
    SettingWidget::checkbox("Chat weich nachrutschen lassen",
                            s.enableSmoothScrollingNewMessages)
        ->setTooltip("Kommt eine Nachricht dazu, rutscht der Chat weich nach "
                     "oben, statt um eine Zeile zu springen - zusammen mit "
                     "dem Einblenden am ruhigsten. Derselbe Schalter wie "
                     "General -> Smooth scrolling on new messages.")
        ->addKeywords({"smooth", "scroll"})
        ->addTo(layout);
    addStandardButton(layout,
                      "Kein zusätzlicher Abstand, keine Hervorhebung, "
                      "kein Einblenden oder Nachrutschen",
                      [&s] {
                          s.messageSpacing.setValue(0);
                          s.hoverHighlight.setValue(false);
                          s.hoverHighlightColor.setValue("");
                          s.fadeInMessages.setValue(false);
                          s.enableSmoothScrollingNewMessages.setValue(false);
                      });

    layout.addTitle("Profilbilder im Chat");
    SettingWidget::checkbox("Profilbild vor jedem Namen", s.chatAvatars)
        ->setTooltip("Ein kleines rundes Bild des Chatters vor seinem Namen. "
                     "Neue Nachrichten bekommen es ab dem Einschalten; "
                     "ausschalten blendet es überall sofort aus. Ein Klick "
                     "aufs Bild öffnet die User-Card.")
        ->addKeywords({"avatar", "profilbild", "bild"})
        ->addTo(layout);
    addStandardButton(layout, "Keine Profilbilder im Chat", [&s] {
        s.chatAvatars.setValue(false);
    });

    layout.addTitle("Ereignisse und Erwähnungen");
    SettingWidget::checkbox("Ereignisse mit Symbol und Farbe markieren",
                            s.eventSymbols)
        ->setTooltip("Subs ⭐, Gifts 🎁, Raids 🚀, Ankündigungen 📣, "
                     "Timeouts ⏱️, Banns 🔨, Bits 💎, eingelöste Punkte 🎟️ "
                     "und Watch-Streaks 🔥 bekommen vorne ein Symbol und links "
                     "einen Streifen in ihrer Farbe. Welche Arten, wählst du "
                     "darunter einzeln.")
        ->addKeywords({"sub", "raid", "bann", "ban", "timeout", "symbol"})
        ->addTo(layout);
    {
        // Which kinds, each for itself - three to a row, under the switch
        // they belong to
        auto *kinds = new QWidget;
        auto *grid = new QGridLayout(kinds);
        grid->setContentsMargins(20, 0, 0, 4);
        grid->setHorizontalSpacing(16);
        grid->setVerticalSpacing(2);
        const auto events = allEvents();
        for (size_t i = 0; i < events.size(); i++)
        {
            const auto event = events[i];
            auto *box = new QCheckBox(eventSymbol(event) + u' ' +
                                      eventName(event));
            const auto key = eventKey(event);
            box->setChecked(!s.eventSymbolsOff.getValue()
                                 .split(u',', Qt::SkipEmptyParts)
                                 .contains(key));
            QObject::connect(box, &QCheckBox::toggled, kinds,
                             [key](bool on) {
                                 auto off = getSettings()
                                                ->eventSymbolsOff.getValue()
                                                .split(u',', Qt::SkipEmptyParts);
                                 off.removeAll(key);
                                 if (!on)
                                 {
                                     off.append(key);
                                 }
                                 getSettings()->eventSymbolsOff.setValue(
                                     off.join(u','));
                             });
            grid->addWidget(box, static_cast<int>(i / 3),
                            static_cast<int>(i % 3));
        }
        grid->setColumnStretch(3, 1);
        s.eventSymbols.connect(
            [kinds](const bool &on, auto) {
                kinds->setEnabled(on);
            },
            this->managedConnections_);
        layout.addWidget(kinds, {"sub", "gift", "raid", "bits", "cheer",
                                 "timeout", "bann", "punkte", "streak",
                                 "ankündigung", "symbol"});
    }
    SettingWidget::checkbox("Erwähnungen kurz aufblinken lassen",
                            s.pulseMentions)
        ->setTooltip("Fällt dein Name - oder kommt ein Whisper - blinkt die "
                     "Nachricht dreimal kurz auf, wenn sie reinkommt. Nur "
                     "dann: Highlights auf ein Wort oder auf Leute im Blick "
                     "lassen den Chat in Ruhe.")
        ->addKeywords({"mention", "erwähnung", "leuchten", "blinken", "ping"})
        ->addTo(layout);
    addStandardButton(layout, "Keine Symbole, kein Blinken", [&s] {
        s.eventSymbols.setValue(false);
        s.eventSymbolsOff.setValue(QString());
        s.pulseMentions.setValue(false);
    });

    layout.addTitle("Rollen-Streifen");
    layout.addDescription(
        "Ein schmaler farbiger Streifen links an jeder Nachricht zeigt, wer "
        "schreibt - ohne auf die Badges zu schauen. Hast du unter Highlights "
        "-> Badges eine Farbe für die Rolle, nimmt der Streifen die von selbst "
        "und das Feld hier ist ausgegraut. Eine Rolle ohne Farbe (oder ganz "
        "durchsichtig) bekommt keinen Streifen.");
    SettingWidget::checkbox("Rollen-Streifen anzeigen", s.roleStripes)
        ->addKeywords({"mod", "vip", "sub", "streamer", "rolle", "badge"})
        ->addTo(layout);
    this->addRoleColor(layout, "Streamer", ChatRole::Broadcaster,
                       s.roleStripeBroadcaster);
    this->addRoleColor(layout, "Mods", ChatRole::Moderator,
                       s.roleStripeModerator);
    this->addRoleColor(layout, "VIPs", ChatRole::Vip, s.roleStripeVip);
    this->addRoleColor(layout, "Subs", ChatRole::Subscriber,
                       s.roleStripeSubscriber);
    addStandardButton(layout, "Streifen aus, Farben wie zu Beginn", [&s] {
        s.roleStripes.setValue(false);
        for (auto *setting : {&s.roleStripeBroadcaster, &s.roleStripeModerator,
                              &s.roleStripeVip, &s.roleStripeSubscriber})
        {
            setting->setValue(setting->getDefaultValue());
        }
    });

    layout.addTitle("Reihenfolge der Badges");
    layout.addDescription(
        "In welcher Reihenfolge die Badges vor einem Namen stehen, nach ihrer "
        "Herkunft. Wähle eine aus und schieb sie mit den Knöpfen nach vorne "
        "oder hinten - etwa das Supporter-Badge ganz nach vorn. Gilt für "
        "Nachrichten, die ab jetzt kommen. Welche überhaupt zu sehen sind, "
        "stellst du unter General → Visible badges ein.");
    {
        auto *list = new QListWidget;
        list->setSelectionMode(QAbstractItemView::SingleSelection);
        // Room for all of them, so nothing has to be scrolled to
        list->setFixedHeight(list->fontMetrics().lineSpacing() *
                                 static_cast<int>(badgeorder::defaults().size()) +
                             24);

        const auto fill = [list](const QString &keep) {
            const QSignalBlocker blocker(list);
            list->clear();
            for (const auto &key : badgeorder::order())
            {
                auto *item = new QListWidgetItem(badgeorder::nameOf(key));
                item->setData(Qt::UserRole, key);
                list->addItem(item);
                if (key == keep)
                {
                    list->setCurrentItem(item);
                }
            }
        };
        fill({});

        const auto picked = [list] {
            auto *item = list->currentItem();
            return item == nullptr ? QString()
                                   : item->data(Qt::UserRole).toString();
        };
        // Moved from somewhere else - the Standard button - the list says
        // what holds
        s.badgeOrder.connect(
            [fill, picked](const QString &, auto) {
                fill(picked());
            },
            this->managedConnections_, false);
        layout.addWidget(list, {"badge", "badges", "reihenfolge"});

        auto *front = new QPushButton("Ganz nach vorn");
        auto *up = new QPushButton("Nach vorn");
        auto *down = new QPushButton("Nach hinten");
        auto *back = new QPushButton("Ganz nach hinten");
        const auto moveBy = [picked](bool forward, bool all) {
            const auto key = picked();
            if (key.isEmpty())
            {
                return;
            }
            while (badgeorder::move(key, forward) && all)
            {
            }
        };
        QObject::connect(front, &QPushButton::clicked, list, [moveBy] {
            moveBy(true, true);
        });
        QObject::connect(up, &QPushButton::clicked, list, [moveBy] {
            moveBy(true, false);
        });
        QObject::connect(down, &QPushButton::clicked, list, [moveBy] {
            moveBy(false, false);
        });
        QObject::connect(back, &QPushButton::clicked, list, [moveBy] {
            moveBy(false, true);
        });

        auto *row = new QHBoxLayout;
        row->setContentsMargins(0, 0, 0, 0);
        row->addWidget(front);
        row->addWidget(up);
        row->addWidget(down);
        row->addWidget(back);
        row->addStretch(1);
        auto *rowWidget = new QWidget;
        rowWidget->setLayout(row);
        layout.addWidget(rowWidget, {"badge", "reihenfolge", "vorne", "hinten"});
    }
    addStandardButton(layout, "Badges wieder in der Reihenfolge vom Anfang",
                      [&s] {
                          s.badgeOrder.setValue(s.badgeOrder.getDefaultValue());
                      });

    layout.addTitle("In der Usercard");
    layout.addDescription(
        "Die Knöpfe unter dem Namen, wenn du jemanden anklickst - dort, wo "
        "du Mod bist.");
    SettingWidget::checkbox("Verwarnen", s.showWarnButton)
        ->setTooltip("Verwarnt wie auf twitch.tv: mit einem Grund, den der "
                     "User sieht und bestätigen muss, bevor er "
                     "weiterschreiben kann. Andere Mods sehen die Warnung "
                     "auch. Dasselbe wie /warn name grund.")
        ->addKeywords({"warn", "warnung", "verwarnen", "usercard"})
        ->addTo(layout);
    layout.addDescription(
        "Gründe, die beim Verwarnen zur Auswahl stehen - einer pro Zeile. "
        "Der zuletzt benutzte steht jeweils oben, eigene tippst du einfach.");
    {
        auto *reasons = new QPlainTextEdit;
        reasons->setPlainText(s.warnReasons.getValue());
        reasons->setFixedHeight(90);
        QObject::connect(reasons, &QPlainTextEdit::textChanged, reasons,
                         [reasons, &s] {
                             s.warnReasons.setValue(reasons->toPlainText());
                         });
        // Standard below puts the list back - the box follows
        s.warnReasons.connect(
            [reasons](const QString &value, auto) {
                if (reasons->toPlainText() != value)
                {
                    reasons->setPlainText(value);
                }
            },
            this->managedConnections_, false);
        layout.addWidget(reasons, {"warn", "grund", "gründe"});
    }
    addStandardButton(layout, "Verwarnen wieder da, mit den Gründen vom Anfang",
                      [&s] {
                          s.showWarnButton.setValue(
                              s.showWarnButton.getDefaultValue());
                          s.warnReasons.setValue(
                              s.warnReasons.getDefaultValue());
                      });

    layout.addStretch();
}

void LookPage::addRoleColor(GeneralPageView &layout, const QString &name,
                            ChatRole role, QStringSetting &setting)
{
    auto *label = new QLabel(name + ":");
    auto *note = new QLabel;
    note->setStyleSheet("color: #8a8a8a;");
    auto *button = new ColorButton(QColor(setting.getValue()));
    button->setFixedSize(50, 24);
    button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    auto *row = new QHBoxLayout;
    row->addWidget(label);
    row->addSpacing(6);
    row->addWidget(note);
    row->addStretch(1);
    row->addWidget(button);
    layout.addLayout(row);

    // A badge highlight for the role wins - its colour shows, greyed out
    const auto refresh = [label, note, button, role, &setting] {
        const auto on = getSettings()->roleStripes.getValue();
        const auto fromBadge = badgeStripeColor(
            role, *getSettings()->highlightedBadges.readOnly());
        label->setEnabled(on);
        note->setEnabled(on);
        // Greyed out rather than just disabled, which it does not show
        if (fromBadge || !on)
        {
            auto *faded = new QGraphicsOpacityEffect;
            faded->setOpacity(0.4);
            button->setGraphicsEffect(faded);
        }
        else
        {
            button->setGraphicsEffect(nullptr);
        }
        if (fromBadge)
        {
            button->setColor(*fromBadge);
            button->setEnabled(false);
            button->setToolTip("Die Farbe kommt aus Highlights -> Badges. "
                               "Ändern oder löschen kannst du sie dort.");
            note->setText("aus Highlights -> Badges");
        }
        else
        {
            button->setColor(QColor(setting.getValue()));
            button->setEnabled(on);
            button->setToolTip({});
            note->clear();
        }
    };

    QObject::connect(button, &ColorButton::clicked, [button, &setting] {
        auto *dialog = new ColorPickerDialog(QColor(setting), button);
        QObject::connect(
            dialog, &ColorPickerDialog::colorConfirmed, button,
            [&setting](const QColor &selected) {
                if (selected.isValid())
                {
                    setting.setValue(selected.name(QColor::HexArgb));
                }
            });
        dialog->show();
    });
    setting.connect(
        [refresh](const auto &, const auto &) {
            refresh();
        },
        this->managedConnections_, false);
    getSettings()->roleStripes.connect(
        [refresh](const auto &, const auto &) {
            refresh();
        },
        this->managedConnections_, false);
    this->managedConnections_.managedConnect(
        getSettings()->highlightedBadges.delayedItemsChanged, refresh);
    refresh();
}

void LookPage::buildColorsTab(GeneralPageView &layout)
{
    auto &s = *getSettings();

    layout.addTitle("Eigenes Farbschema");
    layout.addDescription(
        "Deine eigenen Farben über dem Theme (Dark, Light ...). Eine Farbe, "
        "die du nicht setzt, bleibt wie im Theme. Ausschalten bringt das Theme "
        "zurück - deine Farben bleiben für später gespeichert.");
    SettingWidget::checkbox("Eigene Farben verwenden", s.customColors)
        ->addKeywords({"theme", "farbe", "color"})
        ->addTo(layout);

    const std::array<std::pair<const char *, QStringSetting *>, 7> colors{{
        {"Chat-Hintergrund", &s.customColorBackground},
        {"Text", &s.customColorText},
        {"Systemtext", &s.customColorSystemText},
        {"Links", &s.customColorLink},
        {"Akzentfarbe", &s.customColorAccent},
        {"Titelleiste", &s.customColorHeader},
        {"Eingabefeld", &s.customColorInput},
    }};
    for (const auto &[name, setting] : colors)
    {
        SettingWidget::colorButton(name, *setting)
            ->conditionallyEnabledBy(s.customColors)
            ->addTo(layout);
    }

    addStandardButton(layout,
                      "Das Theme, wie es kommt - eigene Farben aus und "
                      "gelöscht",
                      [&s, colors] {
                          s.customColors.setValue(false);
                          for (const auto &[name, setting] : colors)
                          {
                              setting->setValue("");
                          }
                      });

    layout.addStretch();
}

}  // namespace chatterino
