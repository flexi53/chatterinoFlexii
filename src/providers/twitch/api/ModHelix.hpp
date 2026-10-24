// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QDateTime>
#include <QString>

#include <functional>
#include <vector>

class QObject;

namespace chatterino::modhelix {

/// ChattiFlexii: Twitch's official API for what moderators do beyond the
/// chat commands - with the chat account's own login, whose scopes cover it

using Failed = std::function<void(const QString &)>;

struct ModeratedChannel {
    QString id;
    QString login;
    QString displayName;
};

/// Every channel the chat account moderates, its own included
void moderatedChannels(const QObject *caller,
                       std::function<void(std::vector<ModeratedChannel>)> onDone,
                       Failed onError);

struct UnbanRequest {
    QString id;
    QString userId;
    QString userLogin;
    QString userName;
    QString text;
    /// "pending", "approved", "denied", "acknowledged" or "canceled"
    QString status;
    QDateTime createdAt;
    QString moderatorName;
    QString resolutionText;
    QDateTime resolvedAt;
};

/// The unban requests of a channel with @a status, newest first
void unbanRequests(const QString &broadcasterId, const QString &status,
                   const QObject *caller,
                   std::function<void(std::vector<UnbanRequest>)> onDone,
                   Failed onError);

/// Accepts (unbans) or turns down one request, with a note the person sees
void resolveUnbanRequest(const QString &broadcasterId, const QString &requestId,
                         bool approve, const QString &note,
                         const QObject *caller, std::function<void()> onDone,
                         Failed onError);

/// What a channel streams under: its title, category and language
struct ChannelInfo {
    QString title;
    QString gameId;
    QString gameName;
    QString language;
};
void channelInfo(const QString &broadcasterId, const QObject *caller,
                 std::function<void(ChannelInfo)> onDone, Failed onError);

struct Category {
    QString id;
    QString name;
    QString boxArt;
};
/// Twitch's categories matching @a query, the best first
void searchCategories(const QString &query, const QObject *caller,
                      std::function<void(std::vector<Category>)> onDone,
                      Failed onError);

/// Title and category of one's own channel - only the broadcaster's login
/// may; editors go through modgql
void updateOwnChannel(const QString &broadcasterId, const QString &title,
                      const QString &gameId, const QObject *caller,
                      std::function<void()> onDone, Failed onError);

/// An ad break in one's own channel, @a seconds long
void startOwnCommercial(const QString &broadcasterId, int seconds,
                        const QObject *caller,
                        std::function<void(int retryAfter)> onDone,
                        Failed onError);

}  // namespace chatterino::modhelix
