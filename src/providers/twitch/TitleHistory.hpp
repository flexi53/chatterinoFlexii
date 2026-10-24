// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QDateTime>
#include <QString>

#include <vector>

/// ChattiFlexii: the titles a channel streamed under, with their category -
/// noted as ChattiFlexii sees them change, so the stream window can offer
/// one used before. Twitch keeps no such list itself.
namespace chatterino::titlehistory {

struct Entry {
    QString title;
    QString game;
    QString gameId;
    QDateTime seen;
};

/// Notes what @a login streams under now; nothing when it is what was
/// noted last
void note(const QString &login, const QString &title, const QString &game,
          const QString &gameId);

/// What @a login streamed under, the latest first
std::vector<Entry> entries(const QString &login);

}  // namespace chatterino::titlehistory
