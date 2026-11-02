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

    /// Emitted whenever this widget becomes shown or hidden
    pajlada::Signals::NoArgSignal visibilityChanged;

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void fetch();
    void refresh();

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
