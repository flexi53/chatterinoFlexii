// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/SuspicionWindow.hpp"

#include "Application.hpp"
#include "common/Channel.hpp"
#include "providers/twitch/api/Helix.hpp"
#include "providers/twitch/api/ModGql.hpp"
#include "providers/twitch/api/ModHelix.hpp"
#include "providers/twitch/NameHistory.hpp"
#include "providers/twitch/TwitchIrcServer.hpp"
#include "widgets/helper/ChannelView.hpp"
#include "widgets/helper/HistoryLine.hpp"

#include <QHash>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QPointer>
#include <QSplitter>
#include <QVBoxLayout>

#include <functional>
#include <memory>

namespace chatterino {

namespace {

/// How far back the mod log is searched for who marked them by hand
constexpr int MANUAL_PAGES = 4;

QString day(const QDateTime &time)
{
    return QLocale(QLocale::German)
        .toString(time.toLocalTime(), QStringLiteral("dd.MM.yyyy"));
}

QString when(const QDateTime &time)
{
    return QLocale(QLocale::German)
        .toString(time.toLocalTime(), QStringLiteral("dd.MM.yyyy, HH:mm"));
}

/// "gebannt am 03.10.2026 von x: „Grund“", or the timeout
QString describe(const modgql::BanStatus &ban)
{
    QString line;
    if (!ban.permanent && ban.expiresAt.isValid())
    {
        line = QStringLiteral("Timeout bis %1").arg(when(ban.expiresAt));
    }
    else
    {
        line = QStringLiteral("gebannt");
    }
    if (ban.createdAt.isValid())
    {
        line += QStringLiteral(" seit %1").arg(day(ban.createdAt));
    }
    if (!ban.moderator.isEmpty())
    {
        line += QStringLiteral(" von %1").arg(ban.moderator);
    }
    line += ban.reason.isEmpty()
                ? QStringLiteral(", ohne Grund")
                : QStringLiteral(": „%1“").arg(ban.reason.simplified());
    return line;
}

QLabel *heading(const QString &text)
{
    auto *label = new QLabel(text);
    auto font = label->font();
    font.setBold(true);
    label->setFont(font);
    return label;
}

}  // namespace

SuspicionWindow::SuspicionWindow(const QString &channelLogin,
                                 const QString &channelId, const QString &login,
                                 const QString &userId, const QStringList &why,
                                 const QStringList &sharedIds, QWidget *parent)
    : ModToolWindow(QStringLiteral("suspicion"), channelLogin,
                    QStringLiteral("Warum verdächtig?"), QSize(640, 680),
                    parent)
    , channelId_(channelId)
    , login_(login.toLower())
    , userId_(userId)
    , why_(why)
    , sharedIds_(sharedIds)
{
    auto *box = this->body();

    this->who_ = heading(this->login_);
    this->who_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    box->addWidget(this->who_);

    this->reasons_ = new QLabel;
    this->reasons_->setWordWrap(true);
    this->reasons_->setTextFormat(Qt::RichText);
    box->addWidget(this->reasons_);

    this->account_ = this->mutedLabel(QStringLiteral("Account: lädt …"));
    this->account_->setWordWrap(true);
    box->addWidget(this->account_);

    this->manual_ = this->mutedLabel();
    this->manual_->setWordWrap(true);
    this->manual_->hide();
    box->addWidget(this->manual_);

    // The channels above, the messages of the one picked below
    auto *split = new QSplitter(Qt::Vertical);
    split->setChildrenCollapsible(false);

    auto *top = new QWidget;
    auto *topLayout = new QVBoxLayout(top);
    topLayout->setContentsMargins(0, 6, 0, 0);
    topLayout->addWidget(heading(QStringLiteral("In anderen Kanälen")));
    this->channelsNote_ = this->mutedLabel(QStringLiteral("Lädt …"));
    this->channelsNote_->setWordWrap(true);
    topLayout->addWidget(this->channelsNote_);
    this->channels_ = new QListWidget;
    this->channels_->setWordWrap(true);
    this->channels_->setMinimumHeight(90);
    this->channels_->hide();
    topLayout->addWidget(this->channels_, 1);
    split->addWidget(top);

    auto *bottom = new QWidget;
    auto *bottomLayout = new QVBoxLayout(bottom);
    bottomLayout->setContentsMargins(0, 6, 0, 0);
    this->messagesHeading_ = heading(QString());
    bottomLayout->addWidget(this->messagesHeading_);
    this->messagesNote_ = this->mutedLabel();
    this->messagesNote_->setWordWrap(true);
    bottomLayout->addWidget(this->messagesNote_);
    this->messages_ = new ChannelView(this, ChannelView::Context::UserCard);
    this->messages_->setMinimumSize(320, 160);
    this->messages_->setSizePolicy(QSizePolicy::Expanding,
                                   QSizePolicy::Expanding);
    bottomLayout->addWidget(this->messages_, 1);
    split->addWidget(bottom);
    split->setStretchFactor(0, 2);
    split->setStretchFactor(1, 3);
    box->addWidget(split, 1);

    QObject::connect(this->channels_, &QListWidget::currentRowChanged, this,
                     [this](int row) {
                         if (row < 0 || row >= int(this->rows_.size()))
                         {
                             return;
                         }
                         const auto &picked = this->rows_[row];
                         if (picked.moderated)
                         {
                             this->loadMessages(picked.channelId,
                                                picked.channelLogin);
                         }
                     });

    this->showReasons();

    if (!this->userId_.isEmpty())
    {
        this->start();
        return;
    }
    // Typed by hand: the id first
    QPointer<SuspicionWindow> self(this);
    getHelix()->getUserByName(
        this->login_,
        [self](const HelixUser &user) {
            if (self)
            {
                self->userId_ = user.id;
                self->start();
            }
        },
        [self] {
            if (self)
            {
                self->say(QStringLiteral("Twitch kennt diesen Namen nicht."),
                          true);
            }
        });
}

void SuspicionWindow::start()
{
    this->loadAccount();
    this->loadChannels();
    this->loadManual();
    this->loadMessages(this->channelId_, this->channelLogin_);
}

void SuspicionWindow::showReasons()
{
    const auto here = QStringLiteral("#") + this->channelLogin_;
    QStringList lines;
    if (this->why_.contains(QStringLiteral("restricted")))
    {
        lines.append(QStringLiteral(
            "Steht auf <b>eingeschränkt</b>: Nur Mods sehen, was die Person "
            "schreibt."));
    }
    else if (this->why_.contains(QStringLiteral("monitored")))
    {
        lines.append(QStringLiteral(
            "Steht auf <b>beobachtet</b>: Alle sehen die Nachrichten, Mods "
            "bekommen den Hinweis."));
    }
    if (this->why_.contains(QStringLiteral("likely")) ||
        this->why_.contains(QStringLiteral("possible")))
    {
        const bool likely = this->why_.contains(QStringLiteral("likely"));
        lines.append(
            QStringLiteral(
                "<b>%1 Bann-Umgehung:</b> Twitchs Erkennung hält den Account "
                "für einen Zweitaccount von jemandem, der in %2 gebannt ist. "
                "Welcher Account das ist, sagt Twitch nicht - ein junger "
                "Account und frühere Namen unten können helfen.")
                .arg(likely ? QStringLiteral("Vermutlich")
                            : QStringLiteral("Möglicherweise"),
                     here.toHtmlEscaped()));
    }
    if (this->why_.contains(QStringLiteral("shared")))
    {
        lines.append(
            QStringLiteral(
                "<b>Geteilter Bann:</b> In %1 Kanälen gebannt, die ihre "
                "Banns mit %2 teilen. Welche das sind und was dort war, "
                "steht unten.")
                .arg(this->sharedIds_.size())
                .arg(here.toHtmlEscaped()));
    }
    if (this->why_.contains(QStringLiteral("manual")))
    {
        lines.append(QStringLiteral(
            "<b>Von Hand:</b> Ein Mod hat die Person auf die Liste gesetzt."));
    }
    if (lines.isEmpty())
    {
        lines.append(QStringLiteral(
            "Den Grund nennt Twitch nur in der Zeile „Verdächtig:“ - über "
            "„Warum?“ dort geöffnet steht er hier. Unten steht, was sich "
            "nachsehen lässt."));
    }
    QString html;
    for (const auto &line : lines)
    {
        html += QStringLiteral("<p style='margin:2px 0'>%1</p>").arg(line);
    }
    this->reasons_->setText(html);
}

void SuspicionWindow::loadAccount()
{
    QPointer<SuspicionWindow> self(this);
    getHelix()->getUserById(
        this->userId_,
        [self](const HelixUser &user) {
            if (!self)
            {
                return;
            }
            self->who_->setText(
                user.displayName.compare(user.login, Qt::CaseInsensitive) == 0
                    ? user.displayName
                    : QStringLiteral("%1 (%2)").arg(user.displayName,
                                                    user.login));
            const auto created =
                QDateTime::fromString(user.createdAt, Qt::ISODateWithMs);
            if (!created.isValid())
            {
                self->account_->setText(QStringLiteral("Account: ?"));
                return;
            }
            const auto days = created.daysTo(QDateTime::currentDateTimeUtc());
            QString age;
            if (days < 1)
            {
                age = QStringLiteral("heute");
            }
            else if (days < 60)
            {
                age = QStringLiteral("vor %1 Tagen").arg(days);
            }
            else if (days < 730)
            {
                age = QStringLiteral("vor %1 Monaten").arg(days / 30);
            }
            else
            {
                age = QStringLiteral("vor %1 Jahren").arg(days / 365);
            }
            self->account_->setText(
                QStringLiteral("Account erstellt am %1 (%2)%3")
                    .arg(day(created), age,
                         days < 30 ? QStringLiteral(" - ganz neu")
                                   : QString()));
            const auto login = user.login;
            namehistory::fetch(
                user.id, self,
                [self, login](const std::vector<namehistory::Name> &names) {
                    if (!self)
                    {
                        return;
                    }
                    const auto former =
                        namehistory::formerNames(names, login);
                    if (!former.isEmpty())
                    {
                        self->account_->setText(
                            self->account_->text() +
                            QStringLiteral(" · Früher: %1").arg(former));
                    }
                },
                [](const QString &) {});
        },
        [] {});
}

void SuspicionWindow::loadChannels()
{
    if (!modgql::currentLogin())
    {
        this->channelsNote_->setText(QStringLiteral(
            "Für Banns in anderen Kanälen unter Twitch-Extras mit Twitch "
            "anmelden."));
    }

    QPointer<SuspicionWindow> self(this);
    modhelix::moderatedChannels(
        this,
        [self](const std::vector<modhelix::ModeratedChannel> &moderated) {
            if (!self)
            {
                return;
            }
            QHash<QString, QString> modded;
            for (const auto &channel : moderated)
            {
                if (channel.id != self->channelId_)
                {
                    modded.insert(channel.id, channel.login);
                }
            }
            // The names of the sharing channels, which need not be ours
            const std::function<void(const std::vector<HelixUser> &)>
                withNames = [self, modded](const std::vector<HelixUser> &users) {
                    if (!self)
                    {
                        return;
                    }
                    QHash<QString, QString> names = modded;
                    for (const auto &user : users)
                    {
                        names.insert(user.id, user.login);
                    }
                    QStringList ask = self->sharedIds_;
                    for (auto it = modded.begin(); it != modded.end(); ++it)
                    {
                        ask.append(it.key());
                    }
                    const auto show =
                        [self, modded,
                         names](const std::vector<modgql::BanStatus> &bans,
                                const QString &problem) {
                            if (!self)
                            {
                                return;
                            }
                            QHash<QString, modgql::BanStatus> byChannel;
                            for (const auto &ban : bans)
                            {
                                byChannel.insert(ban.channelId, ban);
                            }
                            self->rows_.clear();
                            self->channels_->clear();
                            const auto add = [&](const QString &id,
                                                 const QString &text) {
                                self->rows_.push_back({
                                    .channelId = id,
                                    .channelLogin = names.value(id, id),
                                    .moderated = modded.contains(id),
                                });
                                self->channels_->addItem(text);
                            };
                            // The sharing channels first - they are why
                            for (const auto &id : self->sharedIds_)
                            {
                                const auto name = names.value(id, id);
                                QString text =
                                    QStringLiteral("#%1 · teilt seine Banns")
                                        .arg(name);
                                if (byChannel.contains(id))
                                {
                                    text += QStringLiteral("\n") +
                                            describe(byChannel.value(id));
                                }
                                else if (modded.contains(id))
                                {
                                    text += QStringLiteral(
                                        "\nDort nicht mehr gebannt - "
                                        "anklicken für die Nachrichten");
                                }
                                else
                                {
                                    text += QStringLiteral(
                                        "\nDu bist dort kein Mod - mehr "
                                        "als den Bann zeigt Twitch nicht");
                                }
                                add(id, text);
                            }
                            for (const auto &ban : bans)
                            {
                                if (self->sharedIds_.contains(ban.channelId))
                                {
                                    continue;
                                }
                                add(ban.channelId,
                                    QStringLiteral("#%1\n%2").arg(
                                        names.value(ban.channelId,
                                                    ban.channelId),
                                        describe(ban)));
                            }
                            self->channels_->setVisible(!self->rows_.empty());
                            if (!problem.isEmpty())
                            {
                                self->channelsNote_->setText(problem);
                            }
                            else if (self->rows_.empty())
                            {
                                self->channelsNote_->setText(QStringLiteral(
                                    "In den anderen %1 Kanälen, in denen du "
                                    "Mod bist, ist die Person weder gebannt "
                                    "noch im Timeout.")
                                                                 .arg(modded.size()));
                            }
                            else
                            {
                                self->channelsNote_->setText(QStringLiteral(
                                    "Geprüft: die teilenden Kanäle und die "
                                    "%1, in denen du Mod bist. Abgelaufene "
                                    "Timeouts kennt Twitch dort nicht mehr. "
                                    "Ein Klick zeigt die Nachrichten dort.")
                                                                 .arg(modded.size()));
                            }
                        };
                    if (!modgql::currentLogin())
                    {
                        show({}, self->channelsNote_->text());
                        return;
                    }
                    modgql::banStatuses(
                        ask, self->userId_,
                        [show](const std::vector<modgql::BanStatus> &bans) {
                            show(bans, {});
                        },
                        [show](const QString &error) {
                            show({}, QStringLiteral("Twitch: %1").arg(error));
                        });
                };
            if (self->sharedIds_.isEmpty())
            {
                withNames({});
                return;
            }
            // Without their names the ids stand in for them
            getHelix()->fetchUsers(self->sharedIds_, {}, withNames,
                                   [withNames] {
                                       withNames({});
                                   });
        },
        [self](const QString &error) {
            if (self)
            {
                self->channelsNote_->setText(error);
            }
        });
}

void SuspicionWindow::loadManual()
{
    if (!this->why_.contains(QStringLiteral("manual")) ||
        !modgql::currentLogin())
    {
        return;
    }
    this->manual_->setText(QStringLiteral("Wer sie markiert hat: sucht …"));
    this->manual_->show();

    // Newest first, a few pages back
    QPointer<SuspicionWindow> self(this);
    auto page = std::make_shared<std::function<void(QString, int)>>();
    *page = [self, page](const QString &cursor, int count) {
        if (!self)
        {
            return;
        }
        modgql::modActions(
            self->channelId_, cursor,
            [self, page, count](const std::vector<modgql::ModAction> &actions,
                                const QString &next) {
                if (!self)
                {
                    return;
                }
                for (const auto &action : actions)
                {
                    const auto text = action.text.toLower();
                    if (action.target.compare(self->login_,
                                              Qt::CaseInsensitive) == 0 &&
                        (text.contains("monitor") ||
                         text.contains("restrict") ||
                         text.contains("suspicious") ||
                         text.contains("low trust")))
                    {
                        self->manual_->setText(
                            QStringLiteral("Wer sie markiert hat: %1 am %2 "
                                           "(„%3“)")
                                .arg(action.moderator.isEmpty()
                                         ? QStringLiteral("?")
                                         : action.moderator,
                                     when(action.time), action.text));
                        return;
                    }
                }
                if (!next.isEmpty() && count + 1 < MANUAL_PAGES)
                {
                    (*page)(next, count + 1);
                    return;
                }
                self->manual_->setText(QStringLiteral(
                    "Wer sie markiert hat, steht nicht im neueren Mod-Log."));
            },
            [self](const QString &error) {
                if (self)
                {
                    self->manual_->setText(
                        QStringLiteral("Mod-Log: %1").arg(error));
                }
            });
    };
    (*page)({}, 0);
}

void SuspicionWindow::loadMessages(const QString &channelId,
                                   const QString &channelLogin)
{
    this->shownChannelId_ = channelId;
    this->messagesHeading_->setText(
        QStringLiteral("Letzte Nachrichten in #%1").arg(channelLogin));
    const auto here = channelId == this->channelId_;

    // What this chat still holds, where nothing else can be asked
    const auto seenHere = [this, here, channelLogin](const QString &why) {
        if (!here)
        {
            this->showMessages({}, why);
            return;
        }
        auto source = getApp()->getTwitch()->getChannelOrEmpty(channelLogin);
        std::vector<MessagePtr> picked;
        for (const auto &message : source->getMessageSnapshot())
        {
            if (!message->flags.has(MessageFlag::Whisper) &&
                (message->loginName.compare(this->login_,
                                            Qt::CaseInsensitive) == 0 ||
                 message->timeoutUser.compare(this->login_,
                                              Qt::CaseInsensitive) == 0))
            {
                picked.push_back(message);
            }
        }
        this->showMessages(picked, why);
        if (!picked.empty())
        {
            this->messagesNote_->setText(
                why + QStringLiteral(" Gezeigt wird, was dieser Chat noch hat."));
            this->messagesNote_->show();
        }
    };

    if (!modgql::currentLogin())
    {
        seenHere(QStringLiteral("Für alles, was Twitch aufhebt, unter "
                                "Twitch-Extras mit Twitch anmelden."));
        return;
    }
    this->showMessages({}, QStringLiteral("Lädt …"));
    QPointer<SuspicionWindow> self(this);
    modgql::modLogMessages(
        channelId, this->userId_,
        [self, channelId](const std::vector<modgql::ModLogMessage> &found) {
            if (!self || self->shownChannelId_ != channelId)
            {
                return;
            }
            std::vector<MessagePtr> messages;
            for (const auto &message : found)
            {
                messages.push_back(historyLine(
                    message.sentAt,
                    message.senderDisplayName.isEmpty()
                        ? self->login_
                        : message.senderDisplayName,
                    message.senderColor, message.text, message.deleted,
                    message.deletedBy));
            }
            self->showMessages(
                messages,
                QStringLiteral("Twitch hebt dort nichts von der Person auf."));
        },
        [self, seenHere, channelId](const QString &error) {
            if (self && self->shownChannelId_ == channelId)
            {
                seenHere(QStringLiteral("Twitch: %1.").arg(error));
            }
        });
}

void SuspicionWindow::showMessages(const std::vector<MessagePtr> &messages,
                                   const QString &none)
{
    auto channel =
        std::make_shared<Channel>(this->channelLogin_, Channel::Type::None);
    for (const auto &message : messages)
    {
        channel->addMessage(message, MessageContext::Original);
    }
    this->messages_->setChannel(channel);
    this->messages_->setSourceChannel(
        getApp()->getTwitch()->getChannelOrEmpty(this->channelLogin_));
    this->messages_->setVisible(!messages.empty());
    this->messagesNote_->setText(messages.empty() ? none : QString());
    this->messagesNote_->setVisible(messages.empty());
}

}  // namespace chatterino
