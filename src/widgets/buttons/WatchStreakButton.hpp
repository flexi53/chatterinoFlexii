// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "providers/twitch/api/ModGql.hpp"
#include "widgets/buttons/Button.hpp"

#include <QDateTime>

#include <QString>
#include <QTimer>

#include <functional>

namespace chatterino {

/// ChattiFlexii, Eingabefeld: your watch streak in this channel - a flame
/// with the number of streams in a row. Gold once the stream on now has
/// counted, outlined in amber while it is live and has not, grey while the
/// channel is offline. Twitch counts it for watching in its player, not
/// for the chat. A streak just reached can be shared in the chat from its
/// menu, as on twitch.tv - a dot on the flame says so. Needs the Twitch
/// app login under Twitch-Extras.
class WatchStreakButton : public Button
{
public:
    explicit WatchStreakButton(BaseWidget *parent = nullptr);

    /// The channel it shows the streak for, by login
    void setChannel(const QString &login);

    /// Whether there is a streak to show
    bool hasStreak() const;

    /// Fires when that changes - the input bar shows or hides it then
    std::function<void()> onStreakChanged;

    /// How wide it wants to be at @a height, for the number beside it
    int wantedWidth(int height) const;

protected:
    void paintContent(QPainter &painter) override;

private:
    void refresh();
    void show(const modgql::WatchStreak &streak);
    void clicked();
    void share();

    QString login_;
    int value_ = 0;
    bool live_ = false;
    bool counted_ = false;
    /// Until when the streak just reached can still be shared, invalid
    /// while there is none or it was shared
    QDateTime shareUntil_;
    QString channelId_;
    QString milestoneId_;
    QTimer poll_;
};

}  // namespace chatterino
