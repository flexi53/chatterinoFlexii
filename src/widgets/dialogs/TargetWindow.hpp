// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "widgets/dialogs/ModToolWindow.hpp"

#include <memory>

class QLineEdit;
class QPushButton;

namespace chatterino {

class TwitchChannel;

/// ChattiFlexii: whom a shoutout or a raid goes to - a name to type in, or
/// one of the few suggested: who raided last for a shoutout, the chats open
/// here that are live for a raid. From the moderator menu in the header.
class TargetWindow : public ModToolWindow
{
public:
    enum class Kind {
        Shoutout,
        Raid,
    };

    TargetWindow(Kind kind, const std::shared_ptr<TwitchChannel> &channel,
                 QWidget *parent);

private:
    /// The names offered under the field, best first
    QStringList suggestions() const;
    void send();
    void startRaid(const QString &target);

    Kind kind_;
    std::weak_ptr<TwitchChannel> channel_;
    QLineEdit *name_{};
    QPushButton *send_{};
};

}  // namespace chatterino
