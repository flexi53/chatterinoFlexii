// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/StreamManageWindow.hpp"

#include "providers/twitch/api/ModGql.hpp"
#include "providers/twitch/TitleHistory.hpp"

#include <QCheckBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

namespace chatterino {

namespace {

constexpr int MAX_TITLE = 140;
constexpr int SEARCH_DELAY_MS = 350;
constexpr int AD_LENGTHS[] = {30, 60, 90, 120, 180};

}  // namespace

StreamManageWindow::StreamManageWindow(const QString &channelLogin,
                                       const QString &channelId,
                                       bool isBroadcaster, QWidget *parent)
    : ModToolWindow(QStringLiteral("streamManage"), channelLogin,
                    QStringLiteral("Titel, Kategorie und Werbung"),
                    QSize(480, 760), parent)
    , channelId_(channelId)
    , broadcaster_(isBroadcaster)
{
    auto *box = this->body();

    this->role_ = this->mutedLabel();
    box->addWidget(this->role_);

    box->addWidget(new QLabel(QStringLiteral("<b>Titel</b>")));
    auto *titleRow = new QHBoxLayout;
    this->title_ = new QLineEdit;
    this->title_->setMaxLength(MAX_TITLE);
    titleRow->addWidget(this->title_, 1);
    this->titleCount_ = this->mutedLabel();
    this->titleCount_->setWordWrap(false);
    titleRow->addWidget(this->titleCount_);
    box->addLayout(titleRow);

    // ChattiFlexii: what the channel streamed under before - a click takes
    // the title and its category again
    auto *historyLabel = this->mutedLabel(QStringLiteral(
        "Frühere Titel - ein Klick übernimmt Titel und Kategorie:"));
    box->addWidget(historyLabel);
    this->history_ = new QListWidget;
    this->history_->setMaximumHeight(130);
    this->history_->setWordWrap(true);
    box->addWidget(this->history_);

    box->addWidget(new QLabel(QStringLiteral("<b>Kategorie</b>")));
    this->categoryChosen_ = this->mutedLabel();
    box->addWidget(this->categoryChosen_);
    this->categorySearch_ = new QLineEdit;
    this->categorySearch_->setPlaceholderText(
        QStringLiteral("Andere Kategorie suchen …"));
    this->categorySearch_->setClearButtonEnabled(true);
    box->addWidget(this->categorySearch_);
    this->categories_ = new QListWidget;
    box->addWidget(this->categories_, 1);

    this->save_ = this->accentButton(QStringLiteral("Übernehmen"));
    box->addWidget(this->save_, 0, Qt::AlignRight);

    box->addSpacing(6);
    box->addWidget(new QLabel(QStringLiteral("<b>Werbung jetzt starten</b>")));
    auto *ads = new QHBoxLayout;
    ads->setSpacing(4);
    for (const auto seconds : AD_LENGTHS)
    {
        auto *button = this->quietButton(
            seconds < 60 ? QStringLiteral("%1 s").arg(seconds)
                         : QStringLiteral("%1 min").arg(seconds / 60.0, 0, 'g',
                                                        2));
        QObject::connect(button, &QPushButton::clicked, this,
                         [this, seconds] {
                             this->startAd(seconds);
                         });
        this->adButtons_.push_back(button);
        ads->addWidget(button);
    }
    ads->addStretch(1);
    box->addLayout(ads);

    // ChattiFlexii: the ad plan - how long a break, how far apart, and so
    // how many minutes an hour - and the next break, to push back
    box->addSpacing(6);
    box->addWidget(new QLabel(QStringLiteral("<b>Werbeplan</b>")));
    this->planOn_ = new QCheckBox(QStringLiteral("Werbung nach Plan laufen lassen"));
    box->addWidget(this->planOn_);
    auto *plan = new QFormLayout;
    this->planLength_ = new QSpinBox;
    this->planLength_->setSuffix(QStringLiteral(" s"));
    this->planLength_->setSingleStep(30);
    plan->addRow(QStringLiteral("Länge einer Werbepause"), this->planLength_);
    this->planEvery_ = new QSpinBox;
    this->planEvery_->setSuffix(QStringLiteral(" min"));
    this->planEvery_->setSingleStep(5);
    plan->addRow(QStringLiteral("Alle"), this->planEvery_);
    box->addLayout(plan);
    auto *planRow = new QHBoxLayout;
    this->planPerHour_ = this->mutedLabel();
    planRow->addWidget(this->planPerHour_, 1);
    this->planSave_ = this->quietButton(QStringLiteral("Plan speichern"));
    planRow->addWidget(this->planSave_);
    box->addLayout(planRow);
    auto *nextRow = new QHBoxLayout;
    this->nextAd_ = this->mutedLabel();
    nextRow->addWidget(this->nextAd_, 1);
    this->snooze_ = this->quietButton(QStringLiteral("Verschieben"));
    nextRow->addWidget(this->snooze_);
    box->addLayout(nextRow);

    this->tick_ = new QTimer(this);
    this->tick_->setInterval(1000);
    QObject::connect(this->tick_, &QTimer::timeout, this, [this] {
        this->showAdPlan();
    });
    for (auto *spin : {this->planLength_, this->planEvery_})
    {
        QObject::connect(spin, &QSpinBox::valueChanged, this, [this] {
            this->showAdPlan();
        });
    }
    QObject::connect(this->planOn_, &QCheckBox::toggled, this, [this] {
        this->showAdPlan();
    });
    QObject::connect(this->planSave_, &QPushButton::clicked, this, [this] {
        this->saveAdPlan();
    });
    QObject::connect(this->snooze_, &QPushButton::clicked, this, [this] {
        QPointer<StreamManageWindow> self(this);
        this->snooze_->setEnabled(false);
        modgql::snoozeAd(
            this->channelId_,
            [self] {
                if (self)
                {
                    self->say(QStringLiteral("Werbung verschoben."));
                    self->loadAdPlan();
                }
            },
            [self](const QString &error) {
                if (self)
                {
                    self->say(error, true);
                    self->showAdPlan();
                }
            });
    });

    this->searchDelay_ = new QTimer(this);
    this->searchDelay_->setSingleShot(true);
    this->searchDelay_->setInterval(SEARCH_DELAY_MS);
    QObject::connect(this->searchDelay_, &QTimer::timeout, this, [this] {
        this->search();
    });
    QObject::connect(this->categorySearch_, &QLineEdit::textChanged, this,
                     [this] {
                         this->searchDelay_->start();
                     });
    QObject::connect(this->title_, &QLineEdit::textChanged, this,
                     [this](const QString &text) {
                         this->titleCount_->setText(QStringLiteral("%1/%2")
                                                        .arg(text.size())
                                                        .arg(MAX_TITLE));
                     });
    QObject::connect(this->categories_, &QListWidget::currentRowChanged, this,
                     [this](int row) {
                         if (row < 0 || row >= int(this->found_.size()))
                         {
                             return;
                         }
                         this->chosen_ = this->found_[row];
                         this->categoryChosen_->setText(
                             QStringLiteral("Neu: <b>%1</b>")
                                 .arg(this->chosen_.name.toHtmlEscaped()));
                     });
    QObject::connect(this->save_, &QPushButton::clicked, this, [this] {
        this->save();
    });
    QObject::connect(this->history_, &QListWidget::itemClicked, this,
                     [this](QListWidgetItem *item) {
                         if (this->title_->isReadOnly())
                         {
                             return;
                         }
                         const auto row = this->history_->row(item);
                         const auto list =
                             titlehistory::entries(this->channelLogin_);
                         if (row < 0 || row >= int(list.size()))
                         {
                             return;
                         }
                         const auto &entry = list[row];
                         this->title_->setText(entry.title);
                         if (!entry.gameId.isEmpty())
                         {
                             this->chosen_ = {entry.gameId, entry.game, {}};
                             this->categoryChosen_->setText(
                                 QStringLiteral("Neu: <b>%1</b>")
                                     .arg(entry.game.toHtmlEscaped()));
                         }
                         this->say(QStringLiteral(
                             "Übernommen - mit „Übernehmen“ speichern."));
                     });

    this->showRole();
    this->showHistory();
    this->load();
    if (this->broadcaster_)
    {
        this->loadAdPlan();
    }

    // An editor is only known by asking Twitch
    if (!this->broadcaster_ && modgql::currentLogin())
    {
        QPointer<StreamManageWindow> self(this);
        modgql::isEditor(
            channelLogin,
            [self](bool editor) {
                if (self)
                {
                    self->editor_ = editor;
                    self->showRole();
                    if (editor)
                    {
                        self->loadAdPlan();
                    }
                }
            },
            [](const QString &) {});
    }
}

void StreamManageWindow::showRole()
{
    const bool may = this->broadcaster_ || this->editor_;
    if (this->broadcaster_)
    {
        this->role_->setText(QStringLiteral("Dein Kanal - du kannst alles "
                                            "ändern."));
    }
    else if (this->editor_)
    {
        this->role_->setText(QStringLiteral(
            "Du bist hier Editor - geht über die Anmeldung unter "
            "Twitch-Extras."));
    }
    else if (!modgql::currentLogin())
    {
        this->role_->setText(QStringLiteral(
            "Titel, Kategorie und Werbung ändern dürfen bei Twitch nur der "
            "Streamer und Editoren. Als Editor brauchst du dafür die "
            "Anmeldung unter Einstellungen → Twitch-Extras."));
    }
    else
    {
        this->role_->setText(QStringLiteral(
            "Titel, Kategorie und Werbung ändern dürfen bei Twitch nur der "
            "Streamer und Editoren - hier bist du keins von beidem. Anschauen "
            "geht trotzdem."));
    }
    this->title_->setReadOnly(!may);
    this->categorySearch_->setEnabled(may);
    this->save_->setEnabled(may);
    for (auto *button : this->adButtons_)
    {
        button->setEnabled(may);
    }
}

void StreamManageWindow::loadAdPlan()
{
    if (!modgql::currentLogin())
    {
        this->nextAd_->setText(QStringLiteral(
            "Den Werbeplan zeigt Twitch über die Anmeldung unter "
            "Einstellungen → Twitch-Extras."));
        return;
    }
    QPointer<StreamManageWindow> self(this);
    modgql::adSchedule(
        this->channelLogin_,
        [self](const modgql::AdSchedule &plan) {
            if (!self)
            {
                return;
            }
            self->plan_ = plan;
            self->planLoaded_ = true;
            // What Twitch allows for this channel
            self->planLength_->setRange(std::max(30, plan.durationMin),
                                        std::max(30, plan.durationMax));
            self->planEvery_->setRange(std::max(1, plan.intervalMin / 60),
                                       std::max(1, plan.intervalMax / 60));
            self->planLength_->setValue(plan.durationSeconds);
            self->planEvery_->setValue(plan.intervalSeconds / 60);
            self->planOn_->setChecked(plan.enabled);
            self->tick_->start();
            self->showAdPlan();
        },
        [self](const QString &error) {
            if (self)
            {
                self->nextAd_->setText(error);
            }
        });
}

void StreamManageWindow::showAdPlan()
{
    const bool may = this->broadcaster_ || this->editor_;
    for (QWidget *widget : std::initializer_list<QWidget *>{
             this->planOn_, this->planLength_, this->planEvery_,
             this->planSave_})
    {
        widget->setEnabled(may && this->planLoaded_);
    }
    if (!this->planLoaded_)
    {
        this->planPerHour_->clear();
        this->snooze_->setEnabled(false);
        return;
    }

    const auto every = std::max(1, this->planEvery_->value());
    const auto perHour = this->planLength_->value() * 60.0 / every / 60.0;
    this->planPerHour_->setText(
        this->planOn_->isChecked()
            ? QStringLiteral("≈ %1 Minuten Werbung pro Stunde")
                  .arg(QLocale(QLocale::German).toString(perHour, 'f', 1))
            : QStringLiteral("Aus - Werbung nur, wenn jemand sie startet."));

    QString next;
    if (this->plan_.nextAd.isValid())
    {
        const auto left = QDateTime::currentDateTimeUtc().secsTo(
            this->plan_.nextAd);
        next = left > 0 ? QStringLiteral("Nächste Werbung in %1:%2 (%3 s)")
                              .arg(left / 60)
                              .arg(left % 60, 2, 10, QLatin1Char('0'))
                              .arg(this->plan_.nextAdSeconds)
                        : QStringLiteral("Werbung läuft gerade oder gleich.");
    }
    else
    {
        next = QStringLiteral("Gerade keine Werbung geplant.");
    }
    next += QStringLiteral(" · %1 von %2 Snoozes übrig")
                .arg(this->plan_.snoozesLeft)
                .arg(this->plan_.snoozesMax);
    this->nextAd_->setText(next);
    this->snooze_->setText(
        this->plan_.snoozeSeconds > 0
            ? QStringLiteral("Um %1 min verschieben")
                  .arg(this->plan_.snoozeSeconds / 60)
            : QStringLiteral("Verschieben"));
    this->snooze_->setEnabled(may && this->plan_.snoozesLeft > 0 &&
                              this->plan_.nextAd.isValid());
}

void StreamManageWindow::saveAdPlan()
{
    QPointer<StreamManageWindow> self(this);
    this->planSave_->setEnabled(false);
    modgql::setAdSchedule(
        this->channelId_, this->planOn_->isChecked(),
        this->planLength_->value(), this->planEvery_->value() * 60,
        [self] {
            if (self)
            {
                self->say(QStringLiteral("Werbeplan gespeichert."));
                self->loadAdPlan();
            }
        },
        [self](const QString &error) {
            if (self)
            {
                self->say(error, true);
                self->showAdPlan();
            }
        });
}

void StreamManageWindow::showHistory()
{
    this->history_->clear();
    const auto list = titlehistory::entries(this->channelLogin_);
    for (const auto &entry : list)
    {
        this->history_->addItem(
            QStringLiteral("%1  %2%3")
                .arg(entry.seen.toLocalTime().toString(
                         QStringLiteral("dd.MM.")),
                     entry.title,
                     entry.game.isEmpty()
                         ? QString()
                         : QStringLiteral("  ·  ") + entry.game));
    }
    if (list.empty())
    {
        this->history_->addItem(QStringLiteral(
            "Noch keine - ChattiFlexii merkt sich ab jetzt jeden Titel, den "
            "es sieht."));
    }
}

void StreamManageWindow::load()
{
    this->say(QStringLiteral("Lädt …"));
    QPointer<StreamManageWindow> self(this);
    modhelix::channelInfo(
        this->channelId_, this,
        [self](const modhelix::ChannelInfo &info) {
            if (!self)
            {
                return;
            }
            self->info_ = info;
            self->chosen_ = {info.gameId, info.gameName, {}};
            self->title_->setText(info.title);
            self->categoryChosen_->setText(
                info.gameName.isEmpty()
                    ? QStringLiteral("Noch keine Kategorie.")
                    : QStringLiteral("Jetzt: <b>%1</b>")
                          .arg(info.gameName.toHtmlEscaped()));
            self->say({});
        },
        [self](const QString &error) {
            if (self)
            {
                self->say(error, true);
            }
        });
}

void StreamManageWindow::search()
{
    const auto text = this->categorySearch_->text().trimmed();
    this->categories_->clear();
    this->found_.clear();
    if (text.isEmpty())
    {
        return;
    }
    QPointer<StreamManageWindow> self(this);
    modhelix::searchCategories(
        text, this,
        [self, text](std::vector<modhelix::Category> found) {
            if (!self || text != self->categorySearch_->text().trimmed())
            {
                return;
            }
            self->found_ = std::move(found);
            for (const auto &category : self->found_)
            {
                self->categories_->addItem(category.name);
            }
            if (self->found_.empty())
            {
                self->say(QStringLiteral("Keine Kategorie gefunden."));
            }
        },
        [self](const QString &error) {
            if (self)
            {
                self->say(error, true);
            }
        });
}

void StreamManageWindow::save()
{
    const auto title = this->title_->text().trimmed();
    if (title.isEmpty())
    {
        this->say(QStringLiteral("Ohne Titel geht es nicht."), true);
        return;
    }
    this->save_->setEnabled(false);
    this->say(QStringLiteral("Speichert …"));

    QPointer<StreamManageWindow> self(this);
    const auto done = [self] {
        if (!self)
        {
            return;
        }
        self->save_->setEnabled(true);
        self->say(QStringLiteral("Übernommen."));
        titlehistory::note(self->channelLogin_, self->title_->text().trimmed(),
                           self->chosen_.name, self->chosen_.id);
        self->load();
        QTimer::singleShot(200, self, [self] {
            if (self)
            {
                self->showHistory();
            }
        });
    };
    const auto failed = [self](const QString &error) {
        if (!self)
        {
            return;
        }
        self->save_->setEnabled(true);
        self->say(error, true);
    };
    if (this->broadcaster_)
    {
        modhelix::updateOwnChannel(this->channelId_, title, this->chosen_.id,
                                   this, done, failed);
    }
    else
    {
        modgql::updateBroadcast(this->channelId_, title, this->chosen_.id,
                                this->chosen_.name, this->info_.language, done,
                                failed);
    }
}

void StreamManageWindow::startAd(int seconds)
{
    // It cuts into the stream for everyone watching - asked once more
    if (QMessageBox::question(
            this, QStringLiteral("Werbung starten"),
            QStringLiteral("Jetzt %1 Sekunden Werbung in #%2 starten?")
                .arg(seconds)
                .arg(this->channelLogin_)) != QMessageBox::Yes)
    {
        return;
    }
    QPointer<StreamManageWindow> self(this);
    this->say(QStringLiteral("Startet …"));
    if (this->broadcaster_)
    {
        modhelix::startOwnCommercial(
            this->channelId_, seconds, this,
            [self, seconds](int retryAfter) {
                if (self)
                {
                    self->say(
                        retryAfter > 0
                            ? QStringLiteral("%1 s Werbung läuft. Die nächste "
                                             "geht in %2 Minuten.")
                                  .arg(seconds)
                                  .arg((retryAfter + 59) / 60)
                            : QStringLiteral("%1 s Werbung läuft.").arg(seconds));
                }
            },
            [self](const QString &error) {
                if (self)
                {
                    self->say(error, true);
                }
            });
        return;
    }
    modgql::startAd(
        this->channelId_, seconds,
        [self, seconds] {
            if (self)
            {
                self->say(QStringLiteral("%1 s Werbung läuft.").arg(seconds));
            }
        },
        [self](const QString &error) {
            if (self)
            {
                self->say(error, true);
            }
        });
}

}  // namespace chatterino
