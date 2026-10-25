// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "messages/Message.hpp"
#include "providers/twitch/api/ModHelix.hpp"
#include "widgets/dialogs/ModToolWindow.hpp"

#include <vector>

class QButtonGroup;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QWidget;

namespace chatterino {

class ChannelView;

/// ChattiFlexii: the unban requests of a channel you moderate - /unbanrequests
/// or the split's menu. The requests on the left; one picked shows on the
/// right how often the person was banned and timed out, what they wrote, and below it their last messages in the
/// channel - deleted ones too, to see why they were banned. A note goes
/// along with Entbannen or Ablehnen.
class UnbanRequestsWindow : public ModToolWindow
{
public:
    UnbanRequestsWindow(const QString &channelLogin, const QString &channelId,
                        QWidget *parent);

private:
    void load();
    void showPicked();
    void resolve(bool approve);
    /// The last messages of the person picked: what Twitch keeps for the
    /// moderators, or what this chat saw of them without the Twitch login
    void loadMessages(const modhelix::UnbanRequest &request);
    /// How often the person picked was banned and timed out in the channel
    void loadRecord(const modhelix::UnbanRequest &request);
    void showMessages(const std::vector<MessagePtr> &messages,
                      const QString &none);

    QString channelId_;
    std::vector<modhelix::UnbanRequest> requests_;

    QButtonGroup *which_{};
    QListWidget *list_{};
    QWidget *details_{};
    QLabel *who_{};
    QLabel *record_{};
    QLabel *text_{};
    QLabel *outcome_{};
    QLineEdit *note_{};
    QPushButton *approve_{};
    QPushButton *deny_{};
    QWidget *actions_{};
    QLabel *messagesNote_{};
    ChannelView *messages_{};
};

}  // namespace chatterino
