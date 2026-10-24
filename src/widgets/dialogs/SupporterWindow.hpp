// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "widgets/dialogs/ModToolWindow.hpp"

class QLabel;
class QPushButton;

namespace chatterino {

/// ChattiFlexii: "Supporter werden" - what it brings (the golden, sparkling
/// F in every ChattiFlexii), how: 5 euros on Ko-fi with your Twitch name as
/// the message, and a button to go there. The F comes by itself once
/// Ko-fi has told the badge server.
class SupporterWindow : public ModToolWindow
{
public:
    explicit SupporterWindow(QWidget *parent);

private:
    QLabel *badge_{};
    QLabel *steps_{};
    QPushButton *go_{};
    QString url_;
};

}  // namespace chatterino
