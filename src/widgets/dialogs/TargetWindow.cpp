// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/TargetWindow.hpp"

#include "Application.hpp"
#include "controllers/commands/CommandController.hpp"
#include "messages/layouts/ChatEvent.hpp"
#include "messages/Message.hpp"
#include "providers/twitch/api/Helix.hpp"
#include "providers/twitch/api/ModGql.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "providers/twitch/TwitchIrcServer.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>

namespace chatterino {

namespace {

constexpr int MOST_SUGGESTED = 6;

}  // namespace

TargetWindow::TargetWindow(Kind kind,
                           const std::shared_ptr<TwitchChannel> &channel,
                           QWidget *parent)
    : ModToolWindow(kind == Kind::Shoutout ? QStringLiteral("shoutout")
                                           : QStringLiteral("raid"),
                    channel->getName(),
                    kind == Kind::Shoutout ? QStringLiteral("Shoutout")
                                           : QStringLiteral("Raid"),
                    QSize(380, 230), parent)
    , kind_(kind)
    , channel_(channel)
{
    auto *box = this->body();

    box->addWidget(new QLabel(kind == Kind::Shoutout
                                  ? QStringLiteral("<b>Wem gilt der Shoutout?</b>")
                                  : QStringLiteral("<b>Wohin geht der Raid?</b>")));

    auto *row = new QHBoxLayout;
    this->name_ = new QLineEdit;
    this->name_->setPlaceholderText(QStringLiteral("Kanalname"));
    row->addWidget(this->name_, 1);
    this->send_ = this->accentButton(kind == Kind::Shoutout
                                         ? QStringLiteral("Shoutout geben")
                                         : QStringLiteral("Raid starten"));
    this->send_->setEnabled(false);
    row->addWidget(this->send_);
    box->addLayout(row);

    // A click on one puts it in the field
    const auto names = this->suggestions();
    if (!names.isEmpty())
    {
        box->addWidget(this->mutedLabel(
            kind == Kind::Shoutout
                ? QStringLiteral("Zuletzt geraidet:")
                : QStringLiteral("Live in deinen offenen Chats:")));
        auto *chips = new QHBoxLayout;
        chips->setSpacing(6);
        for (const auto &name : names)
        {
            auto *chip = this->quietButton(name);
            QObject::connect(chip, &QPushButton::clicked, this, [this, name] {
                this->name_->setText(name);
                this->name_->setFocus();
            });
            chips->addWidget(chip);
        }
        chips->addStretch(1);
        box->addLayout(chips);
        if (kind == Kind::Shoutout)
        {
            this->name_->setText(names.front());
            this->name_->selectAll();
        }
    }

    if (kind == Kind::Raid)
    {
        box->addWidget(this->mutedLabel(QStringLiteral(
            "Raiden kann nur der Streamer selbst oder ein Editor. Danach "
            "zählt Twitch 90 Sekunden herunter - der Raid-Banner zeigt es, "
            "mit „Jetzt“ und „Abbrechen“.")));
    }
    box->addStretch(1);

    QObject::connect(this->name_, &QLineEdit::textChanged, this,
                     [this](const QString &text) {
                         this->send_->setEnabled(!text.trimmed().isEmpty());
                     });
    this->send_->setEnabled(!this->name_->text().trimmed().isEmpty());
    QObject::connect(this->name_, &QLineEdit::returnPressed, this, [this] {
        this->send();
    });
    QObject::connect(this->send_, &QPushButton::clicked, this, [this] {
        this->send();
    });
    this->name_->setFocus();
}

QStringList TargetWindow::suggestions() const
{
    QStringList names;
    const auto channel = this->channel_.lock();
    if (channel == nullptr)
    {
        return names;
    }

    if (this->kind_ == Kind::Shoutout)
    {
        // Who raided, the latest first
        const auto messages = channel->getMessageSnapshot();
        for (auto it = messages.rbegin();
             it != messages.rend() && names.size() < MOST_SUGGESTED; ++it)
        {
            const auto &message = **it;
            if (eventOf(message) == ChatEvent::Raid &&
                !message.loginName.isEmpty() &&
                !names.contains(message.loginName, Qt::CaseInsensitive))
            {
                names.append(message.loginName);
            }
        }
        return names;
    }

    // The chats open here that are live, other than this one
    getApp()->getTwitch()->forEachChannel([&](const ChannelPtr &other) {
        auto *twitch = dynamic_cast<TwitchChannel *>(other.get());
        if (twitch == nullptr || names.size() >= MOST_SUGGESTED ||
            twitch->getName().compare(channel->getName(),
                                      Qt::CaseInsensitive) == 0 ||
            !twitch->isLive() ||
            names.contains(twitch->getName(), Qt::CaseInsensitive))
        {
            return;
        }
        names.append(twitch->getName());
    });
    return names;
}

void TargetWindow::send()
{
    auto target = this->name_->text().trimmed();
    target.remove(u'@');
    if (target.startsWith(u'#'))
    {
        target.remove(0, 1);
    }
    const auto channel = this->channel_.lock();
    if (target.isEmpty() || channel == nullptr)
    {
        return;
    }

    if (this->kind_ == Kind::Shoutout)
    {
        getApp()->getCommands()->execCommand(
            QStringLiteral("/shoutout ") + target, channel, false);
        this->close();
        return;
    }
    this->startRaid(target);
}

void TargetWindow::startRaid(const QString &target)
{
    const auto channel = this->channel_.lock();
    if (channel == nullptr)
    {
        return;
    }

    // The streamer raids as Chatterino always did
    if (channel->isBroadcaster())
    {
        getApp()->getCommands()->execCommand(QStringLiteral("/raid ") + target,
                                             channel, false);
        this->close();
        return;
    }

    // An editor raids the way twitch.tv lets them, with the login under
    // Twitch-Extras
    if (!modgql::currentLogin())
    {
        this->say(QStringLiteral("Als Editor braucht der Raid die Anmeldung "
                                 "unter Einstellungen → Twitch-Extras."),
                  true);
        return;
    }

    this->send_->setEnabled(false);
    this->say(QStringLiteral("Raid wird gestartet …"));
    QPointer<TargetWindow> self(this);
    const auto sourceId = channel->roomId();
    const auto failed = [self](const QString &error) {
        if (!self)
        {
            return;
        }
        self->send_->setEnabled(true);
        self->say(QStringLiteral("Der Raid ging nicht: ") + error, true);
    };
    getHelix()->getUserByName(
        target,
        [self, sourceId, failed](const HelixUser &user) {
            if (!self)
            {
                return;
            }
            modgql::createRaid(
                sourceId, user.id,
                [self] {
                    if (self)
                    {
                        self->close();
                    }
                },
                failed);
        },
        [failed, target] {
            failed(QStringLiteral("Einen Kanal „%1“ gibt es nicht.")
                       .arg(target));
        });
}

}  // namespace chatterino
