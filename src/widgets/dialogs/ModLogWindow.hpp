// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "providers/twitch/api/ModGql.hpp"
#include "widgets/dialogs/ModToolWindow.hpp"

#include <vector>

class QButtonGroup;
class QLabel;
class QLineEdit;
class QListWidget;

namespace chatterino {

/// ChattiFlexii: what the moderators of a channel did over a while - /modlogs
/// or the split's menu. Counted by kind and by moderator on top, every
/// action below, to be narrowed by kind and searched; copied or saved as
/// text or JSON. Goes through the Twitch app login under Twitch-Extras.
class ModLogWindow : public ModToolWindow
{
public:
    /// @a hours is how far back it starts looking, @a search what it starts
    /// searched for
    ModLogWindow(const QString &channelLogin, const QString &channelId,
                 int hours, QWidget *parent, const QString &search = {});

    /// "24h", "7d", "30m" or a number of hours; 0 for what it cannot read
    static int hoursOf(const QString &range);

private:
    void load();
    void loadPage(const QString &cursor, int generation, int page);
    /// What the filters let through, and the counts over all of it
    void refresh();
    std::vector<const modgql::ModAction *> shown() const;
    QString asText() const;
    void save();

    QString channelId_;
    int hours_;
    std::vector<modgql::ModAction> actions_;
    int generation_ = 0;

    QButtonGroup *range_{};
    QButtonGroup *kind_{};
    QLineEdit *search_{};
    QLabel *summary_{};
    QListWidget *list_{};
};

}  // namespace chatterino
