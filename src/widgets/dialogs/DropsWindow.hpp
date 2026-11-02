// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "providers/twitch/api/ModGql.hpp"
#include "widgets/dialogs/ModToolWindow.hpp"

#include <vector>

class QPushButton;
class QVBoxLayout;

namespace chatterino {

/// ChattiFlexii: your drops, as twitch.tv/drops/inventory shows them - each
/// campaign you have begun, how far each of its drops is, and "Abholen" on
/// those that are earned. Watching is what fills them; this only shows them
/// and takes what is earned. Needs the login under Twitch-Extras.
class DropsWindow : public ModToolWindow
{
public:
    explicit DropsWindow(QWidget *parent);

private:
    void load();
    void fill(const std::vector<modgql::Drop> &drops);
    void claim(const modgql::Drop &drop, QPushButton *button);

    QVBoxLayout *list_{};
    QPushButton *reload_{};
};

}  // namespace chatterino
