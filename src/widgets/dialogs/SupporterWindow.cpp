// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/SupporterWindow.hpp"

#include "Application.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "providers/chattibadges/ChattiBadges.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "providers/twitch/TwitchWebBadges.hpp"
#include "util/Clipboard.hpp"

#include <QDesktopServices>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

namespace chatterino {

SupporterWindow::SupporterWindow(QWidget *parent)
    : ModToolWindow(QStringLiteral("supporter"), {},
                    QStringLiteral("Supporter werden"), QSize(440, 380),
                    parent)
{
    auto *box = this->body();
    const auto login =
        getApp()->getAccounts()->twitch.getCurrent()->getUserName();

    auto *top = new QHBoxLayout;
    top->setSpacing(14);
    this->badge_ = new QLabel;
    this->badge_->setFixedSize(56, 56);
    top->addWidget(this->badge_, 0, Qt::AlignTop);
    auto *pitch = new QLabel(QStringLiteral(
        "<b style=\"font-size:15px\">Das goldene F</b><br>"
        "Unterstütze ChattiFlexii einmalig mit 5 € und trag das goldene, "
        "funkelnde F neben deinem Namen - und auf Wunsch deinen Namen "
        "selbst in animiertem, leuchtendem Gold. In jedem ChattiFlexii, für "
        "alle zu sehen."));
    pitch->setTextFormat(Qt::RichText);
    pitch->setWordWrap(true);
    top->addWidget(pitch, 1);
    box->addLayout(top);

    box->addSpacing(6);
    this->steps_ = new QLabel(
        QStringLiteral(
            "<b>So geht's</b><br>"
            "1. Auf Ko-fi 5 € oder mehr geben.<br>"
            "2. Als Nachricht deinen Twitch-Namen schreiben: <b>%1</b><br>"
            "3. Fertig - das F kommt von selbst, meist innerhalb einer "
            "Minute.")
            .arg(login.toHtmlEscaped()));
    this->steps_->setTextFormat(Qt::RichText);
    this->steps_->setWordWrap(true);
    box->addWidget(this->steps_);

    auto *row = new QHBoxLayout;
    auto *copy = this->quietButton(QStringLiteral("Namen kopieren"));
    row->addWidget(copy);
    row->addStretch(1);
    this->go_ = this->accentButton(QStringLiteral("Zu Ko-fi"));
    this->go_->setEnabled(false);
    row->addWidget(this->go_);
    box->addLayout(row);
    box->addStretch(1);

    QObject::connect(copy, &QPushButton::clicked, this, [this, login] {
        crossPlatformCopy(login);
        this->say(QStringLiteral("„%1“ kopiert - bei Ko-fi als Nachricht "
                                 "einfügen.")
                      .arg(login));
    });
    QObject::connect(this->go_, &QPushButton::clicked, this, [this] {
        if (!this->url_.isEmpty())
        {
            QDesktopServices::openUrl(QUrl(this->url_));
        }
    });

    // The golden F itself, as the badge server has it
    QPointer<QLabel> badge(this->badge_);
    webbadges::picture(
        chattibadges::server() + QStringLiteral("/image/flexii/supporter.webp"),
        this, [badge](const QPixmap &picture) {
            if (badge)
            {
                badge->setPixmap(picture.scaled(56, 56, Qt::KeepAspectRatio,
                                                Qt::SmoothTransformation));
            }
        });

    // Where to go, as the server says - so the page can change without a
    // new ChattiFlexii
    QPointer<SupporterWindow> self(this);
    chattibadges::supportOffer(
        this,
        [self](const chattibadges::SupportOffer &offer) {
            if (!self)
            {
                return;
            }
            self->url_ = offer.url;
            self->go_->setEnabled(!offer.url.isEmpty());
            self->go_->setText(
                QStringLiteral("Zu Ko-fi - %1 € unterstützen").arg(offer.amount));
            if (offer.url.isEmpty())
            {
                self->say(QStringLiteral("Die Ko-fi-Seite ist noch nicht "
                                         "eingerichtet."));
            }
        },
        [self](const QString &error) {
            if (self)
            {
                self->say(error, true);
            }
        });
    chattibadges::me(
        this,
        [self](const chattibadges::Me &me) {
            if (self && me.supporter)
            {
                self->say(QStringLiteral("Du bist schon Supporter - als Admin "
                                         "siehst du das Fenster trotzdem."));
            }
        },
        [](const QString &) {});
}

}  // namespace chatterino
