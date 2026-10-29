// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "widgets/splits/SplitBanner.hpp"

#include <pajlada/signals/signal.hpp>
#include <pajlada/signals/signalholder.hpp>

class QLabel;

namespace chatterino {

class TwitchChannel;

/// ChattiFlexii: for moderators, that ads run in the channel right now -
/// the viewers are watching them instead of the stream. Twitch tells every
/// viewer when a break begins but not how long it runs, so the card goes
/// away by itself after 30 seconds, the shortest break there is.
class AdBannerWidget : public SplitBanner
{
    Q_OBJECT

public:
    explicit AdBannerWidget(QWidget *parent = nullptr);

    void setChannel(TwitchChannel *channel);

    /// Emitted whenever this widget becomes shown or hidden
    pajlada::Signals::NoArgSignal visibilityChanged;

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void scaleChangedEvent(float newScale) override;

    void tickCountdown() override;

private:
    void refresh();

    TwitchChannel *channel_ = nullptr;
    QLabel *textLabel_ = nullptr;

    pajlada::Signals::SignalHolder signalHolder_;
    pajlada::Signals::SignalHolder connections_;
};

}  // namespace chatterino
