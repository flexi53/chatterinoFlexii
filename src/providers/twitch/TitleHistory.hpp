// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QDateTime>
#include <QJsonArray>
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

/// What @a login streamed under, the latest first - each title with each
/// category once
std::vector<Entry> entries(const QString &login);

/// The categories @a login streamed in, the latest first, each once
std::vector<Entry> games(const QString &login, int most);

/// One entry per title and category, the latest first. A title seen without
/// its category goes where the same title is known with one: Twitch tells
/// a changed title alone, before the category comes along.
QJsonArray tidy(const QJsonArray &list);

}  // namespace chatterino::titlehistory
