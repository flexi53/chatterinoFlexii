// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <pajlada/signals/signal.hpp>
#include <QDateTime>
#include <QHash>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>
#include <vector>

class QObject;

/// ChattiFlexii: polls, predictions and channel points, the way the website
/// has them.
///
/// Twitch's public API lets only the broadcaster start a poll or a
/// prediction, and lets nobody vote, predict or redeem a reward. The website
/// does all of it through Twitch's own, internal interface - which takes a
/// login from one of Twitch's own apps. This signs in as the Android TV app
/// with a device code, the way Moltorino and Bajerino (MIT) do, and speaks to
/// that interface. It is separate from the account Chatterino chats with,
/// and only used for what is here.
namespace chatterino::modgql {

using Done = std::function<void()>;
using Failed = std::function<void(const QString &)>;

/// Who is signed in, if anyone
struct Login {
    QString userId;
    QString login;
};

/// What Twitch hands out to start a device login
struct DeviceCode {
    QString deviceCode;
    QString userCode;
    QString verificationUri;
    int intervalSeconds = 5;
};

/// Whether the device login has come through yet
enum class DeviceState {
    Pending,
    SlowDown,
    Done,
    Failed,
};

/// A reward of a channel that can be bought with its points
struct Reward {
    /// Empty for the channel's own rewards; for those Twitch has in every
    /// channel what it is, as SEND_HIGHLIGHTED_MESSAGE
    QString type;
    QString id;
    QString title;
    QString prompt;
    int cost = 0;
    QString color;
    QString imageUrl;
    bool enabled = true;
    bool inStock = true;
    bool needsText = false;
};

/// A subscriber emote of a channel, which points can unlock for a day
struct SubEmote {
    QString id;
    QString token;
};

/// What you have in a channel and can buy there
struct ChannelPoints {
    QString channelId;
    qint64 balance = 0;
    /// The channel's own picture for its points, empty where it keeps
    /// Twitch's coin
    QString iconUrl;
    /// What the channel calls its points - "Papapoints", say - empty
    /// where they are just Kanalpunkte
    QString name;
    std::vector<Reward> rewards;
    /// The bonus chest twitch.tv offers beside the chat while you watch,
    /// empty while there is none
    QString claimId;
};

/// One message as Twitch keeps it for the moderators of a channel
struct ModLogMessage {
    QString id;
    QDateTime sentAt;
    QString text;
    QString senderLogin;
    QString senderDisplayName;
    QString senderColor;
    bool deleted = false;
    /// Who deleted it, where it was
    QString deletedBy;
};

/// A note a moderator left about someone, which the channel's other
/// moderators see too
struct ModComment {
    QString id;
    QDateTime time;
    QString text;
    QString authorLogin;
    QString authorDisplayName;
    QString authorColor;
};

/// Reads the saved login, if any, and calls @a done once it is known
/// What Twitch allows for GIFs in a channel: whether they may be sent
/// there, the key to search GIPHY with and how tame the GIFs must be
struct GifPicker {
    QString apiKey;
    /// GIPHY's rating to search with - "g", "pg" or "pg-13"
    QString rating;
};

/// How sending a GIF went. @a cooldownSeconds is how long until the next
/// one may go out, sent or not.
struct GifSent {
    bool sent = false;
    QString error;
    int cooldownSeconds = 0;
};

void load(QObject *receiver, Done done);
/// The account signed in, or nothing
std::optional<Login> currentLogin();
/// Forgets the login
void logout();

/// Loads the saved login and checks it with Twitch once per run, then calls
/// @a done with whether someone is signed in. Later calls answer at once.
void whenReady(QObject *receiver, std::function<void(bool)> done);

/// The login came, went or was found to have run out
pajlada::Signals::NoArgSignal &loginChanged();

/// Someone's balance in a channel became known: the channel's login and the
/// points. Comes with every answer of channelPoints, so whatever shows the
/// balance stays up to date with whatever asked.
pajlada::Signals::Signal<QString, qint64> &balanceChanged();

/// ChattiFlexii: one drop of a campaign you are watching towards - what it
/// gives, how far you are, and whether it can be had now
struct Drop {
    /// Twitch's ids, to match a channel's campaigns with your progress
    QString campaignId;
    QString dropId;
    /// The campaign's own picture, as twitch.tv shows it at the top
    QString campaignImageUrl;
    /// What it gives, as Twitch counts rewards you got
    QString benefitId;
    QString campaign;
    QString game;
    QString name;
    QString imageUrl;
    int required = 0;
    int watched = 0;
    /// Drops earned by gifting or buying subs rather than watching
    int requiredSubs = 0;
    int subs = 0;
    /// What Twitch claims it under, once it is earned
    QString instanceId;
    bool claimed = false;
    QDateTime endsAt;

    bool claimable() const
    {
        return !this->claimed && !this->instanceId.isEmpty();
    }
};

/// The drops of every campaign you have begun, as twitch.tv/drops/inventory
/// lists them
void dropsInProgress(std::function<void(std::vector<Drop>)> onDrops,
                     Failed onError);
/// Takes the earned drop under @a instanceId
void claimDrop(const QString &instanceId, Done onDone, Failed onError);

/// Starts a device login: the user enters the code on Twitch's page
void startDeviceLogin(std::function<void(DeviceCode)> onCode, Failed onError);
/// Asks whether the code from startDeviceLogin has been entered yet
void pollDeviceLogin(const QString &deviceCode,
                     std::function<void(DeviceState, QString)> onState);

/// Checks the saved login is still good, renewing it where it has run out
void checkLogin(std::function<void(std::optional<Login>)> onChecked);

void createPoll(const QString &channelId, const QString &title,
                const QStringList &choices, int durationSeconds,
                std::optional<int> pointsPerVote, Done onDone,
                Failed onError);
void endPoll(const QString &pollId, Done onDone, Failed onError);
/// Votes for @a choiceId with the signed-in account. @a channelPoints = 0 is
/// the free vote; more is an extra vote paid with channel points.
void voteInPoll(const QString &pollId, const QString &choiceId,
                int channelPoints, Done onDone, Failed onError);

void createPrediction(const QString &channelId, const QString &title,
                      const QStringList &outcomes, int windowSeconds,
                      Done onDone, Failed onError);
void lockPrediction(const QString &predictionId, Done onDone, Failed onError);
void cancelPrediction(const QString &predictionId, Done onDone,
                      Failed onError);
void resolvePrediction(const QString &predictionId, const QString &outcomeId,
                       Done onDone, Failed onError);
/// Puts @a points on @a outcomeId
void makePrediction(const QString &predictionId, const QString &outcomeId,
                    int points, Done onDone, Failed onError);

/// Sends the raid the channel with the id @a channelId is setting up now,
/// rather than when the wait is over - or calls it off
void goRaid(const QString &channelId, Done onDone, Failed onError);
/// ChattiFlexii: sets up a raid from @a sourceId to @a targetId, as an
/// editor can on twitch.tv
void createRaid(const QString &sourceId, const QString &targetId, Done onDone,
                Failed onError);
void cancelRaid(const QString &channelId, Done onDone, Failed onError);

/// Makes @a targetLogin an editor of the channel with the id @a channelId,
/// or takes that back - only the broadcaster may
void addEditor(const QString &channelId, const QString &targetLogin,
               Done onDone, Failed onError);
void removeEditor(const QString &channelId, const QString &targetLogin,
                  Done onDone, Failed onError);

/// What @a senderId wrote in the channel with the id @a channelId, as Twitch
/// keeps it for its moderators - deleted messages included. Oldest first.
/// Lead moderator, the role between mod and broadcaster - by user id
void assignLeadMod(const QString &channelId, const QString &targetId,
                   Done onDone, Failed onError);
void unassignLeadMod(const QString &channelId, const QString &targetId,
                     Done onDone, Failed onError);

/// One line of the channel's moderation log, as Twitch's mod view lists it
struct ModAction {
    QString id;
    QDateTime time;
    /// What happened, as Twitch writes it - "x banned y" and the like
    QString text;
    /// "ban", "timeout", "unban", "untimeout", "delete" or "other"
    QString kind;
    QString moderator;
    QString target;
};

/// One page of the moderation log, newest first. @a cursor is empty for
/// the first; the page hands back the next one, empty at the end.
void modActions(const QString &channelId, const QString &cursor,
                std::function<void(std::vector<ModAction>, QString next)>
                    onPage,
                Failed onError);

/// ChattiFlexii: how often moderators acted on someone in a channel, as
/// Twitch's own mod card counts it - over all the time it keeps
struct ModRecord {
    int timeouts = 0;
    int bans = 0;
    int warnings = 0;
    /// The latest of them, and what it was
    QDateTime last;
    QString lastType;
};
/// Counts what moderators did to @a targetId in @a channelId. Only for
/// moderators of the channel.
void modRecord(const QString &channelId, const QString &targetId,
               std::function<void(ModRecord)> onRecord, Failed onError);

void modLogMessages(const QString &channelId, const QString &senderId,
                    std::function<void(std::vector<ModLogMessage>)> onMessages,
                    Failed onError);
/// The notes moderators left about @a targetId in the channel, oldest first
void modComments(const QString &channelId, const QString &targetId,
                 std::function<void(std::vector<ModComment>)> onComments,
                 Failed onError);
/// Leaves a note about @a targetId the channel's other moderators see
/// Whether someone is banned or timed out in a channel, and why - as the
/// moderators of that channel see it
struct BanStatus {
    QString channelId;
    QDateTime createdAt;
    /// Until when a timeout runs; invalid for a ban
    QDateTime expiresAt;
    bool permanent = false;
    QString reason;
    QString moderator;
};
/// The bans and timeouts of @a userId in each of @a channelIds that Twitch
/// tells the login of - those it moderates. Channels with neither are left
/// out, so are those Twitch would not say for.
void banStatuses(const QStringList &channelIds, const QString &userId,
                 std::function<void(std::vector<BanStatus>)> onDone,
                 Failed onError);

/// Whether the Twitch app login is an editor of the channel - who may
/// change its title and category and run ads besides the broadcaster
void isEditor(const QString &channelLogin, std::function<void(bool)> onDone,
              Failed onError);
/// Title and category, as an editor changes them on the dashboard.
/// @a language is the channel's, which Twitch wants along with them.
void updateBroadcast(const QString &channelId, const QString &title,
                     const QString &gameId, const QString &gameName,
                     const QString &language, Done onDone, Failed onError);
/// An ad break of @a seconds, as an editor starts one
void startAd(const QString &channelId, int seconds, Done onDone,
             Failed onError);

/// Your watch streak in a channel, as Twitch keeps it
struct WatchStreak {
    /// Streams in a row; 0 for none
    int value = 0;
    /// What Twitch says of it - a streak that lapsed keeps its last number,
    /// so this tells whether it still counts
    QString state;
    bool active = true;
    /// The stream on now, empty while offline
    QString liveStreamId;
    /// The channel's id and the milestone's, to share it by
    QString channelId;
    QString milestoneId;
    /// Until when a streak milestone just reached can be shared - set
    /// right after this stream counted
    QDateTime shareUntil;
};
void watchStreak(const QString &channelLogin,
                 std::function<void(WatchStreak)> onDone, Failed onError);
/// Shares the watch streak just reached in the chat, as Twitch's own
/// "Teilen" does - everyone in the channel sees it
void shareWatchStreak(const QString &channelId, const QString &milestoneId,
                      Done onDone, Failed onError);

/// A channel's ad plan, as the Ads Manager on the dashboard shows it
struct AdSchedule {
    bool enabled = false;
    /// How long a break is, and how far apart they are - with what Twitch
    /// allows for this channel
    int durationSeconds = 0;
    int durationMin = 0;
    int durationMax = 0;
    int intervalSeconds = 0;
    int intervalMin = 0;
    int intervalMax = 0;
    /// Snoozes left, how many there can be, and when the next one comes
    int snoozesLeft = 0;
    int snoozesMax = 0;
    int snoozeSeconds = 0;
    QDateTime snoozeRefill;
    /// When the next break runs, and how long - invalid when none is due
    QDateTime nextAd;
    int nextAdSeconds = 0;
};
void adSchedule(const QString &channelLogin,
                std::function<void(AdSchedule)> onDone, Failed onError);
/// Sets the plan: on or off, the length of a break and the time between
void setAdSchedule(const QString &channelId, bool enabled,
                   int durationSeconds, int intervalSeconds, Done onDone,
                   Failed onError);
/// Pushes the next break back, using one snooze
void snoozeAd(const QString &channelId, Done onDone, Failed onError);

/// Who may make clips in a channel - Twitch says it to anyone, no login
struct ClipRules {
    bool enabled = true;
    /// Nobody restricted: everyone may
    bool everyone = true;
    bool followers = false;
    bool subscribers = false;
    /// How long a follower must have followed; 0 for not at all
    int followMinutes = 0;
};
void clipRules(const QString &channelLogin,
               std::function<void(ClipRules)> onDone, Failed onError);

/// The drops of every campaign watching @a channelLogin counts towards right
/// now - Twitch's own choice, as its drops button in the chat shows them.
/// With the Twitch app login they come with your progress, and the flag
/// says so; without, or where Twitch would not say, they come bare.
void channelDrops(const QString &channelLogin,
                  std::function<void(std::vector<Drop>, bool)> onDone,
                  Failed onError);

/// Your drops inventory: the campaigns you are working on, and how often
/// you got each reward, by its id
struct DropInventory {
    std::vector<Drop> inProgress;
    QHash<QString, int> awarded;
};
void dropInventory(std::function<void(DropInventory)> onDone, Failed onError);

/// Puts what you did - in any channel, as drops count for you and not for
/// a channel - onto the drops @a drops of one channel
void applyInventory(std::vector<Drop> &drops, const DropInventory &mine);

/// The drops of @a channelLogin with your own progress on them, wherever you
/// earned it; the flag says whether your progress is in
void channelDropsForMe(const QString &channelLogin,
                       std::function<void(std::vector<Drop>, bool)> onDone,
                       Failed onError);

void deleteModComment(const QString &channelId, const QString &commentId,
                      Done onDone, Failed onError);
void addModComment(const QString &channelId, const QString &targetId,
                   const QString &text, Done onDone, Failed onError);

/// Your balance and the rewards on offer in @a channelLogin
void channelPoints(const QString &channelLogin,
                   std::function<void(ChannelPoints)> onPoints,
                   Failed onError);
/// Opens the bonus chest @a claimId in @a channelLogin; hands back the
/// balance after it
void claimBonus(const QString &channelLogin, const QString &channelId,
                const QString &claimId, std::function<void(qint64)> onDone,
                Failed onError);
/// The channel's subscriber emotes, to pick one to unlock
void subEmotes(const QString &channelId,
               std::function<void(std::vector<SubEmote>)> onEmotes,
               Failed onError);

/// Buys @a reward, with @a text where it asks for some, and @a emoteId for
/// the one that unlocks a chosen emote. Calls back with the balance left.
/// Works for the channel's own rewards and for those Twitch has everywhere.
/// Twitch's GIF picker for @a channelId - fails where the channel does not
/// take GIFs
void gifPicker(const QString &channelId, std::function<void(GifPicker)> onPicker,
               Failed onError);
/// Sends one GIF from GIPHY as a chat message, the way Twitch's own picker
/// does - only for Tier 2 and 3 subs, one every 30 seconds
void sendGif(const QString &channelId, const QString &gifId,
             const QString &gifUrl, const QString &searchTerm,
             std::function<void(GifSent)> onDone);

void redeemReward(const QString &channelId, const Reward &reward,
                  const QString &text, std::function<void(qint64)> onDone,
                  Failed onError, const QString &emoteId = {});

}  // namespace chatterino::modgql
