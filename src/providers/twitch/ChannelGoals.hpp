// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QObject>
#include <QString>

#include <functional>
#include <vector>

namespace chatterino::channelgoals {

/// ChattiFlexii: a goal the channel set itself - "1.000 Subs", say - as
/// twitch.tv shows it over the chat
struct Goal {
    QString id;
    /// SUBS, SUB_POINTS, FOLLOWERS, NEW_SUBS, ... as Twitch says it
    QString type;
    QString description;
    int current = 0;
    int target = 0;

    /// "Sub-Ziel", "Follower-Ziel" - what the goal counts, in German
    QString typeName() const;
};

/// Asks Twitch which goals @a channelLogin has running. Needs no login -
/// every viewer sees them. @a done gets the running ones only, none when
/// there are none or Twitch could not be asked.
void fetch(const QString &channelLogin, QObject *caller,
           std::function<void(std::vector<Goal>)> done);

}  // namespace chatterino::channelgoals
