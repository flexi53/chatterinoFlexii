// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QDateTime>
#include <QString>

#include <functional>
#include <vector>

class QObject;

namespace chatterino::namehistory {

/// ChattiFlexii: one name a Twitch account went by, and when it was seen
/// under it - from logs.zonian.dev, which keeps what it saw in the chats it
/// logs. Twitch itself does not say.
struct Name {
    QString login;
    QDateTime firstSeen;
    QDateTime lastSeen;
};

/// The names of the account with @a userId - or "login:name" for whoever
/// had that name - newest first. Kept for the
/// session, so a user card opened again asks no one.
void fetch(const QString &userId, const QObject *caller,
           std::function<void(std::vector<Name>)> onDone,
           std::function<void(const QString &)> onError);

/// "fx_flexii (bis März 2025), flexii_alt (bis Mai 2024)" - the names
/// before the current one, for a line on the user card; empty when there
/// were none
QString formerNames(const std::vector<Name> &names, const QString &current);

}  // namespace chatterino::namehistory
