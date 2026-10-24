// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "providers/twitch/api/ModGql.hpp"
#include "widgets/dialogs/ModToolWindow.hpp"

class QComboBox;
class QLabel;
class QPushButton;
class QSlider;

namespace chatterino {

/// ChattiFlexii: the channel's ads, as an editor sees them on twitch.tv -
/// a slider for how many minutes of ads run each hour, and a button to run
/// one now for a chosen length. Broadcaster and editors only; plain
/// moderators are told Twitch leaves it to those two.
class AdsWindow : public ModToolWindow
{
public:
    AdsWindow(const QString &channelLogin, const QString &channelId,
              bool isBroadcaster, QWidget *parent);

private:
    void loadPlan();
    /// The plan for @a minutes an hour, written to Twitch
    void savePlan(int minutes);
    void runAd();
    void showRole();
    void showMinutes(int minutes);

    QString channelId_;
    bool broadcaster_;
    bool editor_ = false;
    modgql::AdSchedule plan_;
    bool planLoaded_ = false;

    QLabel *role_{};
    QLabel *minutes_{};
    QSlider *slider_{};
    QComboBox *length_{};
    QPushButton *run_{};
};

}  // namespace chatterino
