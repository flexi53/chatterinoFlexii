// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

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

/// ChattiFlexii: the unban requests of a channel you moderate - /unbanrequests
/// or the split's menu. The open ones first; one picked shows what the
/// person wrote, and a note goes along with Entbannen or Ablehnen.
class UnbanRequestsWindow : public ModToolWindow
{
public:
    UnbanRequestsWindow(const QString &channelLogin, const QString &channelId,
                        QWidget *parent);

private:
    void load();
    void showPicked();
    void resolve(bool approve);

    QString channelId_;
    std::vector<modhelix::UnbanRequest> requests_;

    QButtonGroup *which_{};
    QListWidget *list_{};
    QWidget *details_{};
    QLabel *who_{};
    QLabel *text_{};
    QLabel *outcome_{};
    QLineEdit *note_{};
    QPushButton *approve_{};
    QPushButton *deny_{};
    QWidget *actions_{};
};

}  // namespace chatterino
