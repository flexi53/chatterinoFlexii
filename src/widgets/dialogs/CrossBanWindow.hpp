// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "widgets/dialogs/ModToolWindow.hpp"

class QLineEdit;
class QListWidget;
class QPushButton;

namespace chatterino {

/// ChattiFlexii: bans someone in many of the channels you moderate at
/// once, or unbans them there - /crossban and /crossunban, or from the
/// user card. The channels come from Twitch; the one it was opened in is
/// ticked, the rest are picked.
class CrossBanWindow : public ModToolWindow
{
public:
    CrossBanWindow(const QString &target, bool ban, const QString &reason,
                   const QString &fromChannel, QWidget *parent);

private:
    void loadChannels();
    void run();
    /// How many are ticked, on the button
    void refreshButton();

    QString target_;
    bool ban_;
    QString fromChannel_;

    QLineEdit *filter_{};
    QLineEdit *reason_{};
    QListWidget *list_{};
    QPushButton *go_{};
    bool running_ = false;
};

}  // namespace chatterino
