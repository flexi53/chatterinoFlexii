// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/settingspages/ChattiBadgePage.hpp"

#include "controllers/accounts/AccountController.hpp"
#include "providers/chattibadges/ChattiBadges.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "providers/twitch/TwitchWebBadges.hpp"
#include "singletons/Settings.hpp"
#include "widgets/settingspages/SettingWidget.hpp"

#include <QCheckBox>
#include <QColorDialog>
#include <QDateTime>
#include <QFileDialog>
#include <QMovie>
#include <QImageReader>
#include <QFile>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>

#include <functional>
#include <memory>
#include <vector>

namespace chatterino {

ChattiBadgePage::ChattiBadgePage()
    : view_(GeneralPageView::withoutNavigation(this))
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(this->view_);

    this->initOwnBadge(*this->view_);
    this->view_->addStretch();
}

void ChattiBadgePage::initOwnBadge(GeneralPageView &layout)
{
    auto &s = *getSettings();

    layout.addTitle("Dein ChattiFlexii-Badge");
    layout.addDescription(
        "Ein Bild deiner Wahl neben deinem Namen - für alle, die ChattiFlexii "
        "benutzen. Ein Bild wird auf 72 × 72 gebracht; ein animiertes GIF "
        "geht so hoch, wie es ist, und darf höchstens 240 × 240 und 1 MB "
        "haben. Sehen "
        "können es die anderen, sobald es freigegeben ist. Anzeigen lassen "
        "es sich unter General → Visible badges → ChattiFlexii.");
    layout.addDescription(
        "Damit niemand eins für einen fremden Namen hochlädt, fragt der "
        "Badge-Server einmal bei Twitch nach, wem dein Login gehört. "
        "Behalten wird der Login dort nicht.");

    SettingWidget::lineEdit("Badge-Server", s.chattiBadgesServer,
                            "https://chatti-badges.chattiflexii.workers.dev")
        ->setTooltip("Wo die Badges liegen. Steht schon richtig da, wenn "
                     "ChattiFlexii so ausgeliefert wurde.")
        ->addKeywords({"badge", "server", "chatti"})
        ->addTo(layout);

    // What is shown now, what was picked, and what can be done with it
    auto *preview = new QLabel;
    preview->setFixedSize(40, 40);
    preview->setAlignment(Qt::AlignCenter);
    preview->setStyleSheet(
        "border: 1px solid rgba(128, 128, 128, 90); border-radius: 6px;");
    auto *status = new QLabel;
    status->setWordWrap(true);
    auto *pick = new QPushButton("Bild wählen …");
    auto *send = new QPushButton("Hochladen");
    send->setEnabled(false);
    auto *remove = new QPushButton("Entfernen");

    auto *row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(preview);
    row->addWidget(status, 1);
    row->addWidget(pick);
    row->addWidget(send);
    row->addWidget(remove);
    auto *rowWidget = new QWidget;
    rowWidget->setLayout(row);
    layout.addWidget(rowWidget, {"badge", "chatti", "hochladen", "eigenes"});

    // The two badges everyone can get, and who of them this account wears
    layout.addTitle("Nutzer und Supporter");
    layout.addDescription(
        "Wer ChattiFlexii benutzt, bekommt automatisch das ChattiFlexii-Badge "
        "neben den Namen - das F mit dem lila Balken. Supporter tragen "
        "stattdessen das goldene, funkelnde; das vergibt ein Admin. Beide "
        "zugleich trägt niemand. Wo sie im Chat stehen, stellst du unter "
        "Aussehen → Chat → Reihenfolge der Badges ein.");
    SettingWidget::checkbox("Zeigen, dass ich ChattiFlexii nutze",
                            s.chattiBadgeShowUse)
        ->setTooltip("Dafür sagt ChattiFlexii dem Badge-Server einmal am Tag, "
                     "dass dein Account es benutzt. Ohne den Haken "
                     "verschwindet das Badge wieder. Wer 30 Tage nicht "
                     "online war, verliert es von selbst.")
        ->addKeywords({"badge", "nutzer", "chatti", "zeigen"})
        ->addTo(layout);
    auto *standing = new QLabel;
    standing->setWordWrap(true);
    standing->hide();
    layout.addWidget(standing, {"badge", "supporter", "chatti"});

    // ChattiFlexii: one's name in the chat, in a colour or a gradient of
    // one's own - and for supporters the animated gold - shown in every
    // ChattiFlexii
    auto *paintBox = new QWidget;
    // Puts the colours kept on the server into the fields, once known
    auto fillPaint =
        std::make_shared<
            std::function<void(QStringList, bool, bool, bool, bool)>>();
    {
        auto *box = new QVBoxLayout(paintBox);
        box->setContentsMargins(0, 8, 0, 0);
        auto *title = new QLabel("<b>Dein Name im Chat</b>");
        title->setTextFormat(Qt::RichText);
        box->addWidget(title);
        auto *about = new QLabel(
            "Eine Farbe oder ein Farbverlauf für deinen Namen, in jedem "
            "ChattiFlexii zu sehen.");
        about->setWordWrap(true);
        box->addWidget(about);
        // On or off at once, without saving - the colours stay kept
        auto *visible = new QCheckBox("Namensfarbe zeigen");
        visible->setChecked(true);
        box->addWidget(visible);
        auto *row = new QHBoxLayout;
        auto *first = new QPushButton;
        auto *gradient = new QCheckBox("Verlauf zu");
        auto *second = new QPushButton;
        auto *preview = new QLabel;
        auto *save = new QPushButton("Speichern");
        auto *drop = new QPushButton("Entfernen");
        row->addWidget(first);
        row->addWidget(gradient);
        row->addWidget(second);
        row->addWidget(preview, 1);
        row->addWidget(save);
        row->addWidget(drop);
        box->addLayout(row);
        // The supporters' gold, in place of the colours
        auto *gold = new QCheckBox(
            "Gold - animiert und leuchtend (nur für Supporter)");
        gold->hide();
        box->addWidget(gold);
        // Which one the others see, where there is a 7TV paint too
        auto *before = new QCheckBox(
            "Vor meinem 7TV-Paint zeigen (sonst sehen die anderen den "
            "7TV-Paint, wenn ich einen habe)");
        box->addWidget(before);

        auto colors = std::make_shared<std::pair<QColor, QColor>>(
            QColor("#e177ff"), QColor("#f5c542"));
        const auto show = [=] {
            for (auto [button, color] :
                 {std::pair{first, colors->first},
                  std::pair{second, colors->second}})
            {
                button->setText(color.name());
                button->setStyleSheet(
                    QStringLiteral("background:%1; color:%2;")
                        .arg(color.name(),
                             color.lightnessF() > 0.6 ? "#000" : "#fff"));
            }
            const bool on = visible->isChecked();
            first->setEnabled(on && !gold->isChecked());
            gradient->setEnabled(on && !gold->isChecked());
            second->setEnabled(on && gradient->isChecked() &&
                               !gold->isChecked());
            gold->setEnabled(on);
            before->setEnabled(on);
            preview->setEnabled(on);
            // The name as it will look
            const auto name =
                getApp()->getAccounts()->twitch.getCurrent()->getUserName();
            QFont font = preview->font();
            font.setBold(true);
            const QFontMetrics metrics(font);
            const auto width = std::max(1, metrics.horizontalAdvance(name));
            QPixmap picture(width + 4, metrics.height() + 2);
            picture.fill(Qt::transparent);
            QPainter painter(&picture);
            painter.setFont(font);
            QLinearGradient brush(0, 0, width, 0);
            if (gold->isChecked())
            {
                brush.setColorAt(0, QColor("#d99a16"));
                brush.setColorAt(0.5, QColor("#fff4b8"));
                brush.setColorAt(1, QColor("#d99a16"));
            }
            else
            {
                brush.setColorAt(0, colors->first);
                brush.setColorAt(1, gradient->isChecked() ? colors->second
                                                          : colors->first);
            }
            painter.setPen(QPen(QBrush(brush), 1));
            painter.drawText(QRect(2, 0, width + 2, metrics.height() + 2),
                             Qt::AlignVCenter, name);
            painter.end();
            preview->setPixmap(picture);
        };
        for (auto [button, which] :
             {std::pair{first, true}, std::pair{second, false}})
        {
            QObject::connect(button, &QPushButton::clicked, paintBox,
                             [=] {
                                 auto &color =
                                     which ? colors->first : colors->second;
                                 const auto picked = QColorDialog::getColor(
                                     color, paintBox, "Farbe für deinen Namen");
                                 if (picked.isValid())
                                 {
                                     color = picked;
                                     show();
                                 }
                             });
        }
        QObject::connect(gradient, &QCheckBox::toggled, paintBox, show);
        // While the page fills the fields from the server, nothing is sent
        auto filling = std::make_shared<bool>(false);
        const auto store = [=](const QString &done) {
            QStringList list{colors->first.name()};
            if (gradient->isChecked())
            {
                list.append(colors->second.name());
            }
            save->setEnabled(false);
            chattibadges::setPaint(
                list, 90, before->isChecked(), gold->isChecked(),
                !visible->isChecked(), paintBox,
                [=] {
                    save->setEnabled(true);
                    status->setText(done);
                    getApp()->getChattiBadges()->reload();
                },
                [=](const QString &error) {
                    save->setEnabled(true);
                    status->setText(error);
                });
        };
        QObject::connect(save, &QPushButton::clicked, paintBox, [=] {
            store("Gespeichert - gleich in jedem ChattiFlexii zu sehen.");
        });
        // The switches count at once
        QObject::connect(visible, &QCheckBox::toggled, paintBox, [=](bool on) {
            show();
            if (!*filling)
            {
                store(on ? "Deine Namensfarbe ist an."
                         : "Deine Namensfarbe ist aus - die anderen sehen "
                           "deinen 7TV-Paint oder deine Twitch-Farbe.");
            }
        });
        QObject::connect(gold, &QCheckBox::toggled, paintBox, [=] {
            show();
            if (!*filling)
            {
                store("Gespeichert.");
            }
        });
        QObject::connect(before, &QCheckBox::toggled, paintBox, [=] {
            if (!*filling)
            {
                store("Gespeichert.");
            }
        });
        QObject::connect(drop, &QPushButton::clicked, paintBox, [=] {
            chattibadges::removePaint(
                paintBox,
                [=] {
                    status->setText("Deine Namensfarbe ist entfernt.");
                    getApp()->getChattiBadges()->reload();
                },
                [=](const QString &error) {
                    status->setText(error);
                });
        });
        *fillPaint = [=](const QStringList &kept, bool first,
                         bool isGold, bool supporter, bool hidden) {
            *filling = true;
            // Nothing kept yet counts as on: the first save shows it
            visible->setChecked(!hidden);
            before->setChecked(first);
            gold->setVisible(supporter);
            gold->setChecked(isGold && supporter);
            if (!kept.value(0).isEmpty())
            {
                colors->first = QColor(kept.value(0));
            }
            gradient->setChecked(kept.size() > 1);
            if (kept.size() > 1)
            {
                colors->second = QColor(kept.value(1));
            }
            show();
            *filling = false;
        };
        show();
    }
    paintBox->hide();
    layout.addWidget(paintBox, {"badge", "supporter", "farbe", "name"});

    // The queue, for whoever may approve
    auto *queueTitle = new QLabel("<b>Warten auf Freigabe</b>");
    queueTitle->setTextFormat(Qt::RichText);
    auto *queueReload = new QPushButton("Aktualisieren");
    auto *queueHead = new QHBoxLayout;
    queueHead->setContentsMargins(0, 8, 0, 0);
    queueHead->addWidget(queueTitle, 1);
    queueHead->addWidget(queueReload);
    auto *queueHeadWidget = new QWidget;
    queueHeadWidget->setLayout(queueHead);
    queueHeadWidget->hide();
    layout.addWidget(queueHeadWidget, {"badge", "freigabe", "chatti"});
    auto *queue = new QWidget;
    auto *queueList = new QVBoxLayout(queue);
    queueList->setContentsMargins(0, 0, 0, 0);
    queue->hide();
    layout.addWidget(queue, {"badge", "freigabe", "chatti"});

    // The supporters, for whoever may give it
    auto *supportTitle = new QLabel("<b>Supporter</b>");
    supportTitle->setTextFormat(Qt::RichText);
    auto *supportName = new QLineEdit;
    supportName->setPlaceholderText("Twitch-Name");
    supportName->setClearButtonEnabled(true);
    auto *supportAdd = new QPushButton("Zum Supporter machen");
    auto *supportHead = new QHBoxLayout;
    supportHead->setContentsMargins(0, 8, 0, 0);
    supportHead->addWidget(supportTitle, 1);
    supportHead->addWidget(supportName);
    supportHead->addWidget(supportAdd);
    auto *supportHeadWidget = new QWidget;
    supportHeadWidget->setLayout(supportHead);
    supportHeadWidget->hide();
    layout.addWidget(supportHeadWidget, {"badge", "supporter", "chatti"});
    auto *support = new QWidget;
    auto *supportList = new QVBoxLayout(support);
    supportList->setContentsMargins(0, 0, 0, 0);
    support->hide();
    layout.addWidget(support, {"badge", "supporter", "chatti"});

    // ChattiFlexii: who supported through Ko-fi - made supporters by
    // themselves where their message named their Twitch name, the rest
    // waiting here to be given it by hand
    auto *paidTitle = new QLabel("<b>Unterstützungen über Ko-fi</b>");
    paidTitle->setTextFormat(Qt::RichText);
    paidTitle->setContentsMargins(0, 8, 0, 0);
    paidTitle->hide();
    layout.addWidget(paidTitle, {"badge", "supporter", "kofi", "spende"});
    auto *paid = new QWidget;
    auto *paidList = new QVBoxLayout(paid);
    paidList->setContentsMargins(0, 0, 0, 0);
    paid->hide();
    layout.addWidget(paid, {"badge", "supporter", "kofi", "spende"});
    auto refreshPaid = std::make_shared<std::function<void()>>();

    // The picture picked and made ready, until it is sent, and whether it is
    // an animated GIF
    auto picked = std::make_shared<QByteArray>();
    auto animated = std::make_shared<bool>(false);

    const auto showPicture = [](QLabel *label, const QString &url) {
        if (url.isEmpty())
        {
            label->clear();
            return;
        }
        QPointer<QLabel> guarded(label);
        webbadges::picture(url, label, [guarded](const QPixmap &picture) {
            if (guarded)
            {
                guarded->setPixmap(picture.scaled(36, 36, Qt::KeepAspectRatio,
                                                  Qt::SmoothTransformation));
            }
        });
    };

    // Set further down - the two ask each other, and both live on in the
    // buttons long after this function is done
    auto refreshQueue = std::make_shared<std::function<void()>>();
    auto refreshSupporters = std::make_shared<std::function<void()>>();
    const auto refresh = [=]() {
        status->setText("Frage den Badge-Server …");
        chattibadges::me(
            status,
            [=](const chattibadges::Me &me) {
                if (!me.pending.isEmpty())
                {
                    status->setText(
                        "Hochgeladen - wartet auf Freigabe. Bis dahin sehen "
                        "die anderen dein bisheriges Badge, falls du eins "
                        "hast.");
                    showPicture(preview, me.pending);
                }
                else if (!me.approved.isEmpty())
                {
                    status->setText("Dein Badge ist freigegeben und für "
                                    "alle zu sehen.");
                    showPicture(preview, me.approved);
                }
                else
                {
                    status->setText("Noch kein eigenes Badge.");
                    preview->clear();
                }
                remove->setEnabled(!me.pending.isEmpty() ||
                                   !me.approved.isEmpty());
                standing->setVisible(me.supporter);
                // Everyone who is signed in; the gold only for supporters
                paintBox->setVisible(true);
                (*fillPaint)(me.paintColors, me.paintFirst, me.paintGold,
                             me.supporter, me.paintHidden);
                standing->setText("Du bist Supporter - du trägst das goldene "
                                  "Badge. Danke!");
                queueHeadWidget->setVisible(me.isAdmin);
                queue->setVisible(me.isAdmin);
                supportHeadWidget->setVisible(me.isAdmin);
                support->setVisible(me.isAdmin);
                paidTitle->setVisible(me.isAdmin);
                paid->setVisible(me.isAdmin);
                if (me.isAdmin && *refreshPaid)
                {
                    (*refreshPaid)();
                }
                if (me.isAdmin && *refreshQueue)
                {
                    (*refreshQueue)();
                }
                if (me.isAdmin && *refreshSupporters)
                {
                    (*refreshSupporters)();
                }
            },
            [status](const QString &error) {
                status->setText(error);
            });
    };

    *refreshQueue = [=]() {
        while (auto *item = queueList->takeAt(0))
        {
            if (auto *widget = item->widget())
            {
                widget->deleteLater();
            }
            delete item;
        }
        chattibadges::waiting(
            queue,
            [=](const std::vector<chattibadges::Waiting> &found) {
                if (found.empty())
                {
                    queueList->addWidget(new QLabel("Nichts wartet."));
                    return;
                }
                for (const auto &entry : found)
                {
                    auto *line = new QWidget;
                    auto *lineLayout = new QHBoxLayout(line);
                    lineLayout->setContentsMargins(0, 0, 0, 0);
                    auto *picture = new QLabel;
                    picture->setFixedSize(40, 40);
                    picture->setAlignment(Qt::AlignCenter);
                    showPicture(picture, entry.image);
                    lineLayout->addWidget(picture);
                    lineLayout->addWidget(
                        new QLabel(QStringLiteral("%1  ·  aus %2")
                                       .arg(entry.login, entry.client)),
                        1);
                    auto *yes = new QPushButton("Freigeben");
                    auto *no = new QPushButton("Ablehnen");
                    lineLayout->addWidget(yes);
                    lineLayout->addWidget(no);
                    const auto id = entry.userId;
                    const auto settled = [line](const QString &text) {
                        for (auto *button : line->findChildren<QPushButton *>())
                        {
                            button->setEnabled(false);
                        }
                        line->setToolTip(text);
                        line->setEnabled(false);
                    };
                    QObject::connect(yes, &QPushButton::clicked, line,
                                     [id, line, settled, status] {
                                         chattibadges::approve(
                                             id, line,
                                             [settled] {
                                                 settled("Freigegeben");
                                             },
                                             [status](const QString &error) {
                                                 status->setText(error);
                                             });
                                     });
                    QObject::connect(no, &QPushButton::clicked, line,
                                     [id, line, settled, status] {
                                         chattibadges::reject(
                                             id, line,
                                             [settled] {
                                                 settled("Abgelehnt");
                                             },
                                             [status](const QString &error) {
                                                 status->setText(error);
                                             });
                                     });
                    queueList->addWidget(line);
                }
            },
            [queueList](const QString &error) {
                queueList->addWidget(new QLabel(error));
            });
    };

    *refreshSupporters = [=]() {
        while (auto *item = supportList->takeAt(0))
        {
            if (auto *widget = item->widget())
            {
                widget->deleteLater();
            }
            delete item;
        }
        chattibadges::supporters(
            support,
            [=](const std::vector<chattibadges::Supporter> &found) {
                if (found.empty())
                {
                    supportList->addWidget(new QLabel("Noch niemand."));
                    return;
                }
                for (const auto &entry : found)
                {
                    auto *line = new QWidget;
                    auto *lineLayout = new QHBoxLayout(line);
                    lineLayout->setContentsMargins(0, 0, 0, 0);
                    lineLayout->addWidget(new QLabel(entry.login), 1);
                    auto *drop = new QPushButton("Entfernen");
                    lineLayout->addWidget(drop);
                    const auto id = entry.userId;
                    QObject::connect(
                        drop, &QPushButton::clicked, line, [=] {
                            drop->setEnabled(false);
                            chattibadges::removeSupporter(
                                id, line,
                                [=] {
                                    (*refreshSupporters)();
                                },
                                [status, drop](const QString &error) {
                                    status->setText(error);
                                    drop->setEnabled(true);
                                });
                        });
                    supportList->addWidget(line);
                }
            },
            [supportList](const QString &error) {
                supportList->addWidget(new QLabel(error));
            });
    };

    *refreshPaid = [=]() {
        while (auto *item = paidList->takeAt(0))
        {
            if (auto *widget = item->widget())
            {
                widget->deleteLater();
            }
            delete item;
        }
        chattibadges::donations(
            paid,
            [=](const std::vector<chattibadges::Donation> &found) {
                if (found.empty())
                {
                    paidList->addWidget(new QLabel("Noch keine."));
                    return;
                }
                for (const auto &entry : found)
                {
                    auto *line = new QWidget;
                    auto *lineLayout = new QHBoxLayout(line);
                    lineLayout->setContentsMargins(0, 0, 0, 0);
                    const auto when =
                        QDateTime::fromString(entry.at, Qt::ISODate)
                            .toLocalTime()
                            .toString("dd.MM. HH:mm");
                    auto *text = new QLabel(
                        QStringLiteral("%1 · <b>%2</b> · %3 %4%5")
                            .arg(when, entry.from.toHtmlEscaped(),
                                 entry.amount, entry.currency,
                                 entry.message.isEmpty()
                                     ? QString()
                                     : QStringLiteral(" · „%1“").arg(
                                           entry.message.toHtmlEscaped())));
                    text->setTextFormat(Qt::RichText);
                    text->setWordWrap(true);
                    lineLayout->addWidget(text, 1);
                    if (entry.status == "granted")
                    {
                        lineLayout->addWidget(new QLabel(
                            QStringLiteral("→ %1 ✓").arg(entry.login)));
                    }
                    else if (entry.status == "small")
                    {
                        lineLayout->addWidget(new QLabel("unter 5 €"));
                    }
                    else
                    {
                        // No Twitch name found - given by hand
                        auto *name = new QLineEdit;
                        name->setPlaceholderText("Twitch-Name");
                        name->setMaximumWidth(140);
                        auto *grant = new QPushButton("Supporter machen");
                        lineLayout->addWidget(name);
                        lineLayout->addWidget(grant);
                        const auto id = entry.id;
                        QObject::connect(
                            grant, &QPushButton::clicked, line, [=] {
                                const auto login =
                                    name->text().trimmed().remove(u'@');
                                if (login.isEmpty())
                                {
                                    return;
                                }
                                grant->setEnabled(false);
                                chattibadges::grantDonation(
                                    id, login, line,
                                    [=] {
                                        (*refreshPaid)();
                                        (*refreshSupporters)();
                                    },
                                    [status, grant](const QString &error) {
                                        status->setText(error);
                                        grant->setEnabled(true);
                                    });
                            });
                    }
                    paidList->addWidget(line);
                }
            },
            [paidList](const QString &error) {
                paidList->addWidget(new QLabel(error));
            });
    };

    const auto addSupporter = [=] {
        const auto name = supportName->text().trimmed().remove(u'@');
        if (name.isEmpty())
        {
            return;
        }
        supportAdd->setEnabled(false);
        chattibadges::addSupporter(
            name, support,
            [=] {
                supportName->clear();
                supportAdd->setEnabled(true);
                (*refreshSupporters)();
            },
            [status, supportAdd](const QString &error) {
                status->setText(error);
                supportAdd->setEnabled(true);
            });
    };
    QObject::connect(supportAdd, &QPushButton::clicked, support, addSupporter);
    QObject::connect(supportName, &QLineEdit::returnPressed, support,
                     addSupporter);

    QObject::connect(pick, &QPushButton::clicked, rowWidget, [=] {
        const auto file = QFileDialog::getOpenFileName(
            rowWidget, "Bild für dein Badge", QString(),
            "Bilder (*.png *.jpg *.jpeg *.gif *.webp *.bmp)");
        if (file.isEmpty())
        {
            return;
        }

        // An animated GIF goes as it is - made smaller here it would stop
        // moving - so it has to be small enough already
        QImageReader reader(file);
        if (reader.format() == "gif" && reader.supportsAnimation() &&
            reader.imageCount() > 1)
        {
            const auto size = reader.size();
            QFile gif(file);
            if (!gif.open(QIODevice::ReadOnly))
            {
                status->setText("Das GIF ließ sich nicht öffnen.");
                return;
            }
            const auto bytes = gif.readAll();
            if (size.width() > chattibadges::MAX_GIF_SIDE ||
                size.height() > chattibadges::MAX_GIF_SIDE)
            {
                status->setText(
                    QStringLiteral("Das GIF ist %1 × %2 groß - für ein "
                                   "animiertes Badge höchstens 240 × 240. "
                                   "Am besten schon quadratisch.")
                        .arg(size.width())
                        .arg(size.height()));
                return;
            }
            if (bytes.size() > chattibadges::MAX_GIF_BYTES)
            {
                status->setText(QStringLiteral("Das GIF hat %1 KB - "
                                               "höchstens 1 MB.")
                                    .arg(bytes.size() / 1024));
                return;
            }
            *picked = bytes;
            *animated = true;

            // Moving in the preview too, as it will in the chat
            auto *movie = new QMovie(file, QByteArray(), preview);
            movie->setScaledSize(size.scaled(36, 36, Qt::KeepAspectRatio));
            preview->setMovie(movie);
            movie->start();
            status->setText("Animiert - so wird es aussehen. Jetzt "
                            "hochladen.");
            send->setEnabled(true);
            return;
        }

        QImage image(file);
        if (image.isNull())
        {
            status->setText("Das Bild ließ sich nicht öffnen.");
            return;
        }
        *picked = chattibadges::badgePng(image);
        *animated = false;
        QPixmap shown;
        shown.loadFromData(*picked, "PNG");
        preview->setPixmap(shown.scaled(36, 36, Qt::KeepAspectRatio,
                                        Qt::SmoothTransformation));
        status->setText("So wird es aussehen. Jetzt hochladen.");
        send->setEnabled(true);
    });
    QObject::connect(send, &QPushButton::clicked, rowWidget,
                     [=]() {
                         if (picked->isEmpty())
                         {
                             return;
                         }
                         send->setEnabled(false);
                         status->setText("Lade hoch …");
                         chattibadges::upload(
                             *picked, *animated, rowWidget,
                             [=]() {
                                 picked->clear();
                                 refresh();
                             },
                             [status, send](const QString &error) {
                                 status->setText(error);
                                 send->setEnabled(true);
                             });
                     });
    QObject::connect(remove, &QPushButton::clicked, rowWidget,
                     [=]() {
                         chattibadges::removeMine(
                             rowWidget,
                             [=]() {
                                 refresh();
                             },
                             [status](const QString &error) {
                                 status->setText(error);
                             });
                     });
    QObject::connect(queueReload, &QPushButton::clicked, queue, [=] {
        (*refreshQueue)();
    });

    if (chattibadges::server().isEmpty())
    {
        status->setText("Erst den Badge-Server oben eintragen.");
    }
    else
    {
        refresh();
    }
    s.chattiBadgesServer.connect(
        [=](const QString &, auto) {
            refresh();
        },
        this->managedConnections_, false);
}

bool ChattiBadgePage::filterElements(const QString &query)
{
    return this->view_->filterElements(query) || query.isEmpty();
}

}  // namespace chatterino
