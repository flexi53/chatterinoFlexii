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
    /// Whom this channel last gave one to, the newest first, none twice
    QStringList recent() const;
    /// Puts @a target at the front of recent()
    void remember(const QString &target) const;
    /// A row of names to click into the field, under @a caption
    void addChips(const QString &caption, const QStringList &names);
    void send();
    void startRaid(const QString &target);

    Kind kind_;
    std::weak_ptr<TwitchChannel> channel_;
    QLineEdit *name_{};
    QPushButton *send_{};
};

}  // namespace chatterino
