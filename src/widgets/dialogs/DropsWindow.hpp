// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "providers/twitch/api/ModGql.hpp"
#include "widgets/dialogs/ModToolWindow.hpp"

#include <vector>

class QLabel;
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
    /// With @a channelLogin, the drops watching that channel counts towards,
    /// as twitch.tv's drops button shows them; without, all of yours
    explicit DropsWindow(QWidget *parent, const QString &channelLogin = {});

private:
    void load();
    void fill(const std::vector<modgql::Drop> &drops);
    void claim(const modgql::Drop &drop, QPushButton *button);
    /// Twitch's picture at @a url into @a label, @a size wide and high
    void picture(QLabel *label, const QString &url, int size);

    QString channel_;

    QVBoxLayout *list_{};
    QPushButton *reload_{};
};

}  // namespace chatterino
