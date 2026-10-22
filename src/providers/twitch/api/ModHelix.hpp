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

}  // namespace chatterino::modhelix
