// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "providers/twitch/api/ModHelix.hpp"
#include "widgets/dialogs/ModToolWindow.hpp"

#include <vector>

class QGridLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTimer;

namespace chatterino {

/// ChattiFlexii: the stream's title and category - what the broadcaster and
/// editors change on the dashboard. The broadcaster goes
/// through their own login, an editor through the Twitch app login under
/// Twitch-Extras; plain moderators are told Twitch leaves it to those two.
class StreamManageWindow : public ModToolWindow
{
public:
    StreamManageWindow(const QString &channelLogin, const QString &channelId,
                       bool isBroadcaster, QWidget *parent);

private:
    void load();
    void search();
    void save();
    /// Who may change things here, said on the window
    void showRole();
    void showHistory();

    QString channelId_;
    bool broadcaster_;
    bool editor_ = false;
    modhelix::ChannelInfo info_;
    modhelix::Category chosen_;
    std::vector<modhelix::Category> found_;

    QLabel *role_{};
    QLineEdit *title_{};
    QLabel *titleCount_{};
    QLineEdit *categorySearch_{};
    QListWidget *categories_{};
    /// The titles used before, with their category, to take one again
    QListWidget *history_{};
    QLabel *categoryChosen_{};
    /// The categories streamed in lately, a click away
    QWidget *recentGames_{};
    QGridLayout *recentGamesGrid_{};
    QPushButton *save_{};
    QTimer *searchDelay_{};
};

}  // namespace chatterino
