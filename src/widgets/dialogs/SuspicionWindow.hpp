// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "messages/Message.hpp"
#include "widgets/dialogs/ModToolWindow.hpp"

#include <QStringList>

#include <vector>

class QLabel;
class QListWidget;

namespace chatterino {

class ChannelView;

/// ChattiFlexii: why Twitch holds someone for suspicious - "Warum?" in the
/// line "Verdächtig:", or /verdacht <user>. What Twitch said goes into
/// plain words; then what can be looked up: the channels sharing their
/// bans and what the person did there where you moderate, bans and
/// timeouts in the other channels you moderate, the account's age and
/// former names, who marked them by hand. A channel picked in the list
/// shows the person's last messages there.
class SuspicionWindow : public ModToolWindow
{
public:
    /// @a why is what the line knew - "restricted" or "monitored", then
    /// "likely", "possible", "shared", "manual" - and @a sharedIds the
    /// channels whose bans count here. Both are empty for /verdacht by hand.
    SuspicionWindow(const QString &channelLogin, const QString &channelId,
                    const QString &login, const QString &userId,
                    const QStringList &why, const QStringList &sharedIds,
                    QWidget *parent);

private:
    struct Row {
        QString channelId;
        QString channelLogin;
        bool moderated = false;
    };

    void start();
    void showReasons();
    void loadAccount();
    void loadChannels();
    void loadManual();
    void loadMessages(const QString &channelId, const QString &channelLogin);
    void showMessages(const std::vector<MessagePtr> &messages,
                      const QString &none);

    QString channelId_;
    QString login_;
    QString userId_;
    QStringList why_;
    QStringList sharedIds_;
    std::vector<Row> rows_;
    /// The channel whose messages show, so a late answer for another
    /// one is dropped
    QString shownChannelId_;

    QLabel *who_{};
    QLabel *reasons_{};
    QLabel *account_{};
    QLabel *manual_{};
    QLabel *channelsNote_{};
    QListWidget *channels_{};
    QLabel *messagesHeading_{};
    QLabel *messagesNote_{};
    ChannelView *messages_{};
};

}  // namespace chatterino
