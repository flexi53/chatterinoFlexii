// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "widgets/splits/SplitBanner.hpp"

#include <pajlada/signals/signal.hpp>
#include <pajlada/signals/signalholder.hpp>
#include <QString>
#include <QTimer>

#include <vector>

class QPushButton;

namespace chatterino {

class TwitchChannel;
class VoteBarWidget;

/// ChattiFlexii: the goals the channel set itself - subs, followers - each
/// as a bar of how far it has come, the way twitch.tv shows them over the
/// chat. Every viewer sees them. Put away, it stays away until the channel
/// sets a goal of another kind.
class GoalBannerWidget : public SplitBanner
{
    Q_OBJECT

public:
    explicit GoalBannerWidget(QWidget *parent = nullptr);

    void setChannel(TwitchChannel *channel);

    /// Whether the channel has a goal running - the button in the split
    /// header is there only then
    bool hasGoals() const;
    /// Brings it back after it was put away, or puts it away - the button
    /// in the split header
    void toggleUserPinned();

    /// Emitted whenever this widget becomes shown or hidden
    pajlada::Signals::NoArgSignal visibilityChanged;
    /// Emitted whenever what Twitch says about the goals changes
    pajlada::Signals::NoArgSignal goalsChanged;

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void fetch();
    void refresh();
    /// The goals shown now, as one text - put away for these
    QString goalIds() const;

    TwitchChannel *channel_ = nullptr;
    QString login_;
    /// What Twitch said last: the goals running now, and which ones those
    /// were when the banner was put away
    struct Shown {
        QString id;
        QString title;
        QString right;
        double share = 0;
    };
    std::vector<Shown> goals_;
    QString dismissedFor_;
    std::vector<VoteBarWidget *> bars_;
    QPushButton *hideButton_ = nullptr;
    QTimer poll_;

    pajlada::Signals::SignalHolder connections_;
};

}  // namespace chatterino
