// SPDX-FileCopyrightText: 2025 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/twitch/eventsub/Connection.hpp"
#include "controllers/moderation/ModerationAssistant.hpp"

#include "Application.hpp"
#include "common/QLogging.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "controllers/highlights/HighlightController.hpp"
#include "controllers/highlights/HighlightResult.hpp"
#include "messages/Message.hpp"
#include "messages/MessageBuilder.hpp"
#include "providers/twitch/eventsub/Controller.hpp"
#include "providers/twitch/eventsub/MessageBuilder.hpp"
#include "providers/twitch/eventsub/MessageHandlers.hpp"
#include "providers/twitch/PubSubManager.hpp"
#include "providers/twitch/TwitchBadge.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "providers/twitch/TwitchIrcServer.hpp"
#include "singletons/Settings.hpp"
#include "singletons/StreamerMode.hpp"
#include "singletons/WindowManager.hpp"
#include "util/Advanced.hpp"
#include "util/Helpers.hpp"
#include "util/PostToThread.hpp"

#include <boost/json.hpp>
#include <QDateTime>
#include <twitch-eventsub-ws/listener.hpp>
#include <twitch-eventsub-ws/session.hpp>

#include <chrono>

namespace {

using namespace chatterino;
using namespace chatterino::eventsub;

namespace channel_moderate = lib::payload::channel_moderate::v2;

// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
const auto &LOG = chatterinoTwitchEventSub;

template <typename Action>
concept CanMakeModMessage = requires(
    EventSubMessageBuilder &builder, const channel_moderate::Event &event,
    const std::remove_cvref_t<Action> &action) {
    makeModerateMessage(builder, event, action);
};

template <typename Action>
concept CanHandleModMessage =
    requires(TwitchChannel *channel, const QDateTime &time,
             const channel_moderate::Event &event,
             const std::remove_cvref_t<Action> &action) {
        handleModerateMessage(channel, time, event, action);
    };

}  // namespace

namespace chatterino::eventsub {

void Connection::onSessionWelcome(
    const lib::messages::Metadata &metadata,
    const lib::payload::session_welcome::Payload &payload)
{
    (void)metadata;
    qCDebug(LOG) << "On session welcome:" << payload.id.c_str();

    this->sessionID = QString::fromStdString(payload.id);
}

void Connection::onNotification(const lib::messages::Metadata &metadata,
                                const boost::json::value &jv)
{
    (void)metadata;
    auto jsonString = boost::json::serialize(jv);
    qCDebug(LOG) << "on notification: " << jsonString.c_str();
}

void Connection::onClose(std::unique_ptr<lib::Listener> self,
                         const std::optional<std::string> &reconnectURL)
{
    if (isAppAboutToQuit())
    {
        return;
    }

    auto *app = tryGetApp();
    if (!app)
    {
        return;
    }

    app->getEventSub()->reconnectConnection(std::move(self), reconnectURL,
                                            this->subscriptions);
}

void Connection::onChannelBan(
    const lib::messages::Metadata &metadata,
    const lib::payload::channel_ban::v1::Payload &payload)
{
    (void)metadata;
    qCDebug(LOG) << "On channel ban event for channel"
                 << payload.event.broadcasterUserLogin.c_str();
}

void Connection::onStreamOnline(
    const lib::messages::Metadata &metadata,
    const lib::payload::stream_online::v1::Payload &payload)
{
    (void)metadata;
    qCDebug(LOG) << "On stream online event for channel"
                 << payload.event.broadcasterUserLogin.c_str();
}

void Connection::onStreamOffline(
    const lib::messages::Metadata &metadata,
    const lib::payload::stream_offline::v1::Payload &payload)
{
    (void)metadata;
    qCDebug(LOG) << "On stream offline event for channel"
                 << payload.event.broadcasterUserLogin.c_str();
}

void Connection::onChannelChatNotification(
    const lib::messages::Metadata &metadata,
    const lib::payload::channel_chat_notification::v1::Payload &payload)
{
    (void)metadata;
    qCDebug(LOG) << "On channel chat notification for"
                 << payload.event.broadcasterUserLogin.c_str();
}

void Connection::onChannelUpdate(
    const lib::messages::Metadata &metadata,
    const lib::payload::channel_update::v1::Payload &payload)
{
    (void)metadata;
    qCDebug(LOG) << "On channel update for"
                 << payload.event.broadcasterUserLogin.c_str();
}

void Connection::onChannelChatMessage(
    const lib::messages::Metadata &metadata,
    const lib::payload::channel_chat_message::v1::Payload &payload)
{
    (void)metadata;

    qCDebug(LOG) << "Channel chat message event for"
                 << payload.event.broadcasterUserLogin.c_str();
}

/// Hands a timeout or ban to the moderation assistant, together with what the
/// user wrote before it. Does nothing in channels it is not collecting in,
/// nor for anyone but the account the assistant belongs to.
static void recordModerationCase(const ChannelPtr &channel,
                                 const QDateTime &time,
                                 const QString &moderator, const QString &user,
                                 const QString &reason, int seconds)
{
    if (!advanced::unlocked() ||
        ModerationAssistant::instance().mode(channel->getName()) ==
            ModAssistMode::Off)
    {
        return;
    }

    runInGuiThread([channel, time, moderator, user, reason, seconds] {
        ModCase modCase;
        modCase.time = time;
        modCase.moderator = moderator;
        modCase.user = user.toLower();
        modCase.seconds = seconds;
        modCase.reason = reason;
        // What the channel was streaming then - the same words mean
        // different things in a game and in Just Chatting
        if (auto *twitch = dynamic_cast<TwitchChannel *>(channel.get()))
        {
            auto status = twitch->accessStreamStatus();
            if (status->live)
            {
                modCase.category = status->game;
            }
        }

        const auto snapshot = channel->getMessageSnapshot();
        for (auto it = snapshot.rbegin();
             it != snapshot.rend() && modCase.messages.size() < 3; ++it)
        {
            const auto &message = *it;
            if (message->loginName.compare(user, Qt::CaseInsensitive) != 0 ||
                message->flags.has(MessageFlag::System))
            {
                continue;
            }
            // Anything older says nothing about why this happened
            if (message->serverReceivedTime.isValid() &&
                message->serverReceivedTime.secsTo(time) > 600)
            {
                break;
            }
            modCase.messages.prepend(message->messageText);
        }

        ModerationAssistant::instance().record(channel->getName(),
                                               std::move(modCase));
    });
}

void Connection::onChannelModerate(
    const lib::messages::Metadata &metadata,
    const lib::payload::channel_moderate::v2::Payload &payload)
{
    (void)metadata;

    auto channelPtr = getApp()->getTwitch()->getChannelOrEmpty(
        payload.event.broadcasterUserLogin.qt());
    if (channelPtr->isEmpty())
    {
        qCDebug(LOG)
            << "Channel moderate event for broadcaster we're not interested in"
            << payload.event.broadcasterUserLogin.qt();
        return;
    }

    auto *channel = dynamic_cast<TwitchChannel *>(channelPtr.get());
    if (channel == nullptr)
    {
        qCDebug(LOG)
            << "Channel moderate event for broadcaster is not a Twitch channel?"
            << payload.event.broadcasterUserLogin.qt();
        return;
    }

    auto now = chronoToQDateTime(metadata.messageTimestamp);

    std::visit(
        [&](auto &&action) {
            using Action = std::remove_cvref_t<decltype(action)>;

            static_assert(CanMakeModMessage<Action> ||
                              CanHandleModMessage<Action> ||
                              std::is_same_v<Action, std::string>,
                          "All actions must be handled");

            if constexpr (std::is_same_v<Action, std::string>)
            {
                qCWarning(LOG) << "Unhandled moderation action:"
                               << QUtf8StringView(action);
            }

            if constexpr (CanMakeModMessage<Action>)
            {
                // FIXME: This message should still be added, but instead hidden during layout if the setting is enabled.
                if (getSettings()->hideDeletionActions)
                {
                    return;
                }
                EventSubMessageBuilder builder(channel, now);
                builder->loginName = payload.event.moderatorUserLogin.qt();
                makeModerateMessage(builder, payload.event, action);
                auto msg = builder.release();
                runInGuiThread([channel, msg] {
                    channel->addMessage(msg, MessageContext::Original);
                });
            }

            if constexpr (CanHandleModMessage<Action>)
            {
                handleModerateMessage(channel, now, payload.event, action);
            }

            // Timeouts and bans also go to the moderation assistant, which
            // learns from them in channels it has been switched on for. That
            // includes actions coming in through shared chat: the messages
            // that led to them were in this chat too.
            namespace moderate = lib::payload::channel_moderate::v2;
            if constexpr (std::is_same_v<Action, moderate::Timeout> ||
                          std::is_same_v<Action, moderate::Ban>)
            {
                int seconds = 0;
                if constexpr (std::is_same_v<Action, moderate::Timeout>)
                {
                    const std::chrono::system_clock::time_point chronoNow{
                        std::chrono::milliseconds{now.toMSecsSinceEpoch()}};
                    seconds = std::max(
                        1, static_cast<int>(
                               std::chrono::round<std::chrono::seconds>(
                                   action.expiresAt - chronoNow)
                                   .count()));
                }
                recordModerationCase(channelPtr, now,
                                     payload.event.moderatorUserLogin.qt(),
                                     action.userLogin.qt(), action.reason.qt(),
                                     seconds);
            }
        },
        payload.event.action);
}

namespace {

/// ChattiFlexii: AutoMod's categories, as the AutoMod banner names them
QString automodCategoryName(const QString &category)
{
    const auto key = category.toLower();
    if (key.contains("aggress"))
    {
        return QStringLiteral("Aggression");
    }
    if (key.contains("bully"))
    {
        return QStringLiteral("Mobbing");
    }
    if (key.contains("disab"))
    {
        return QStringLiteral("Behinderung");
    }
    if (key.contains("sexual") || key.contains("sex_"))
    {
        return QStringLiteral("Sexuelles");
    }
    if (key.contains("misogyny") || key.contains("gender"))
    {
        return QStringLiteral("Frauenfeindlich");
    }
    if (key.contains("race") || key.contains("religion") ||
        key.contains("ethnic") || key.contains("identity") ||
        key.contains("discrim"))
    {
        return QStringLiteral("Diskriminierung");
    }
    if (key.contains("swear") || key.contains("profan"))
    {
        return QStringLiteral("Vulgär");
    }
    return category.isEmpty() ? QStringLiteral("AutoMod") : category;
}

}  // namespace

void Connection::onAutomodMessageHold(
    const lib::messages::Metadata &metadata,
    const lib::payload::automod_message_hold::v2::Payload &payload)
{
    auto *channel = dynamic_cast<TwitchChannel *>(
        getApp()
            ->getTwitch()
            ->getChannelOrEmpty(payload.event.broadcasterUserLogin.qt())
            .get());
    if (!channel || channel->isEmpty())
    {
        qCDebug(LOG)
            << "Automod message hold for broadcaster we're not interested in"
            << payload.event.broadcasterUserLogin.qt();
        return;
    }

    auto time = chronoToQDateTime(metadata.messageTimestamp);
    auto header = makeAutomodHoldMessageHeader(channel, time, payload.event);
    auto body = makeAutomodHoldMessageBody(channel, time, payload.event);

    auto messageText = payload.event.message.text.qt();
    auto userLogin = payload.event.userLogin.qt();

    // ChattiFlexii: kept for the AutoMod banner, with what AutoMod saw
    TwitchChannel::HeldMessage held{
        .id = payload.event.messageID.qt(),
        .userId = payload.event.userID.qt(),
        .userLogin = userLogin,
        .userName = payload.event.userName.qt(),
        .text = messageText,
        .heldAt = time,
    };
    std::visit(
        [&held](const auto &reason) {
            using Reason = std::decay_t<decltype(reason)>;
            if constexpr (std::is_same_v<Reason, lib::automod::AutomodReason>)
            {
                held.category = reason.category.qt();
                held.level = reason.level;
                held.reason = automodCategoryName(held.category) +
                              QStringLiteral(", Stufe %1").arg(reason.level);
            }
            else
            {
                held.blockedTerm = true;
                QStringList terms;
                for (const auto &term : reason.termsFound)
                {
                    terms.push_back(codepointSlice(held.text,
                                                   term.boundary.startPos,
                                                   term.boundary.endPos + 1)
                                        .toString());
                }
                held.reason =
                    terms.isEmpty()
                        ? QStringLiteral("Blockierter Begriff")
                        : QStringLiteral("Blockierter Begriff: „%1“")
                              .arg(terms.join(QStringLiteral("“, „")));
            }
        },
        payload.event.reason);

    runInGuiThread([channel, messageText, userLogin, header, body, held] {
        channel->addHeldMessage(held);
        auto [highlighted, highlightResult] = getApp()->getHighlights()->check(
            {}, {}, userLogin, messageText, body->flags);
        if (highlighted)
        {
            MessageBuilder::triggerHighlights(
                channel,
                {
                    .customSound =
                        highlightResult.customSoundUrl.value_or<QUrl>({}),
                    .playSound = highlightResult.playSound,
                    .windowAlert = highlightResult.alert,
                });
        }

        channel->addMessage(header, MessageContext::Original);
        channel->addMessage(body, MessageContext::Original);

        getApp()->getTwitch()->getAutomodChannel()->addMessage(
            header, MessageContext::Original);
        getApp()->getTwitch()->getAutomodChannel()->addMessage(
            body, MessageContext::Original);

        if (getSettings()->showAutomodInMentions)
        {
            getApp()->getTwitch()->getMentionsChannel()->addMessage(
                header, MessageContext::Original);
            getApp()->getTwitch()->getMentionsChannel()->addMessage(
                body, MessageContext::Original);
        }
    });
}
void Connection::onAutomodMessageUpdate(
    const lib::messages::Metadata & /*metadata*/,
    const lib::payload::automod_message_update::v2::Payload &payload)
{
    auto *channel = dynamic_cast<TwitchChannel *>(
        getApp()
            ->getTwitch()
            ->getChannelOrEmpty(payload.event.broadcasterUserLogin.qt())
            .get());
    if (!channel || channel->isEmpty())
    {
        qCDebug(LOG)
            << "Automod message hold for broadcaster we're not interested in"
            << payload.event.broadcasterUserLogin.qt();
        return;
    }

    // Gray out approve/deny button upon "ALLOWED" and "DENIED" statuses
    // They are versions of automod_message_(denied|approved) but for mods.
    auto id = "automod_" + payload.event.messageID.qt();
    runInGuiThread([channel, id, messageId = payload.event.messageID.qt()] {
        channel->disableMessage(id);
        channel->removeHeldMessage(messageId);
    });
}

void Connection::onChannelSuspiciousUserMessage(
    const lib::messages::Metadata &metadata,
    const lib::payload::channel_suspicious_user_message::v1::Payload &payload)
{
    // monitored chats are received over irc; in the future, we will use eventsub instead
    // ChattiFlexii: their message comes over IRC, but where Twitch suspects
    // ban evasion or a ban in a shared channel, the warning line goes above
    // it here - the moderator would not know otherwise
    const bool monitored = payload.event.lowTrustStatus !=
                           lib::suspicious_users::Status::Restricted;
    const bool worthSaying =
        std::ranges::any_of(payload.event.types, [](auto type) {
            return type == lib::suspicious_users::Type::BanEvaderDetector ||
                   type == lib::suspicious_users::Type::SharedChannelBan;
        });
    if (monitored && !worthSaying)
    {
        qCInfo(LOG) << "Ignoring low trust status message from user"
                    << payload.event.userLogin.qt() << "because status is"
                    << static_cast<std::uint8_t>(payload.event.lowTrustStatus);
        return;
    }

    auto *channel = dynamic_cast<TwitchChannel *>(
        getApp()
            ->getTwitch()
            ->getChannelOrEmpty(payload.event.broadcasterUserLogin.qt())
            .get());
    if (!channel || channel->isEmpty())
    {
        qCDebug(LOG)
            << "Suspicious message for broadcaster we're not interested in"
            << payload.event.broadcasterUserLogin.qt();
        return;
    }

    auto time = chronoToQDateTime(metadata.messageTimestamp);
    auto header = makeSuspiciousUserMessageHeader(channel, time, payload.event);
    // A monitored message itself arrives over IRC - only the warning here
    auto body = monitored ? MessagePtr()
                          : makeSuspiciousUserMessageBody(channel, time,
                                                          payload.event);

    runInGuiThread([channel, header, body] {
        channel->addMessage(header, MessageContext::Original);
        if (body)
        {
            channel->addMessage(body, MessageContext::Original);
        }
    });
}

void Connection::onChannelSuspiciousUserUpdate(
    const lib::messages::Metadata &metadata,
    const lib::payload::channel_suspicious_user_update::v1::Payload &payload)
{
    auto *channel = dynamic_cast<TwitchChannel *>(
        getApp()
            ->getTwitch()
            ->getChannelOrEmpty(payload.event.broadcasterUserLogin.qt())
            .get());
    if (!channel || channel->isEmpty())
    {
        qCDebug(LOG) << "Channel Suspicious User Update for broadcaster we're "
                        "not interested in"
                     << payload.event.broadcasterUserLogin.qt();
        return;
    }

    auto time = chronoToQDateTime(metadata.messageTimestamp);
    auto message = makeSuspiciousUserUpdate(channel, time, payload.event);

    runInGuiThread([channel, message] {
        channel->addMessage(message, MessageContext::Original);
    });
}

void Connection::onChannelChatUserMessageHold(
    const lib::messages::Metadata &metadata,
    const lib::payload::channel_chat_user_message_hold::v1::Payload &payload)
{
    auto *channel = dynamic_cast<TwitchChannel *>(
        getApp()
            ->getTwitch()
            ->getChannelOrEmpty(payload.event.broadcasterUserLogin.qt())
            .get());
    if (!channel || channel->isEmpty())
    {
        qCDebug(LOG) << "Channel Chat User Message Hold for broadcaster we're "
                        "not interested in"
                     << payload.event.broadcasterUserLogin.qt();
        return;
    }

    auto time = chronoToQDateTime(metadata.messageTimestamp);
    auto message = makeUserMessageHeldMessage(channel, time, payload.event);

    runInGuiThread([channel, message] {
        channel->addMessage(message, MessageContext::Original);
    });
}

void Connection::onChannelChatUserMessageUpdate(
    const lib::messages::Metadata &metadata,
    const lib::payload::channel_chat_user_message_update::v1::Payload &payload)
{
    auto *channel = dynamic_cast<TwitchChannel *>(
        getApp()
            ->getTwitch()
            ->getChannelOrEmpty(payload.event.broadcasterUserLogin.qt())
            .get());
    if (!channel || channel->isEmpty())
    {
        qCDebug(LOG)
            << "Channel Chat User Message Update for broadcaster we're "
               "not interested in"
            << payload.event.broadcasterUserLogin.qt();
        return;
    }

    auto time = chronoToQDateTime(metadata.messageTimestamp);
    auto message = makeUserMessageUpdateMessage(channel, time, payload.event);

    runInGuiThread([channel, message] {
        channel->addMessage(message, MessageContext::Original);
    });
}

QString Connection::getSessionID() const
{
    return this->sessionID;
}

bool Connection::isSubscribedTo(const SubscriptionRequest &request) const
{
    return this->subscriptions.contains(request);
}

void Connection::markRequestSubscribed(const SubscriptionRequest &request)
{
    assert((this->twitchUserID.isEmpty() ||
            this->twitchUserID == request.ownerTwitchUserID) &&
           "A subscription was made when another user's subscriptions were "
           "still active");

    this->twitchUserID = request.ownerTwitchUserID;

    this->subscriptions.emplace(request);
}

void Connection::markRequestUnsubscribed(const SubscriptionRequest &request)
{
    this->subscriptions.erase(request);

    if (this->subscriptions.empty())
    {
        // TODO: Verify that it's fine for us to reuse a connection for another
        // user after all old subscriptions are gone
        this->twitchUserID.clear();
    }
}

bool Connection::canHandleSubscriptionFrom(
    const QString &otherTwitchUserID) const
{
    return this->twitchUserID.isEmpty() ||
           this->twitchUserID == otherTwitchUserID;
}

void Connection::debug()
{
    for (const auto &request : this->subscriptions)
    {
        qCInfo(LOG).noquote().nospace()
            << this->getSessionID() << " -> " << request;
    }
}

}  // namespace chatterino::eventsub
