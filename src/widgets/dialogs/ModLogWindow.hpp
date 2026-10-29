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
class QPushButton;
class QTreeWidget;

namespace chatterino {

/// ChattiFlexii: what the moderators of a channel did over a while -
/// /modlogs, /stats or the split's menu. On top one row per moderator with
/// their bans, timeouts, deleted messages, lifted ones and the rest, sorted
/// by a click on a column; a click on a row shows only that moderator's
/// actions below, a click on one of their numbers only those of that kind.
/// Below every action, to be narrowed by kind and searched; copied or saved
/// as text or JSON. Goes through the Twitch app login under Twitch-Extras.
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
    /// The table of moderators, counted over everything loaded
    void rebuildTable();
    /// What the filters let through
    void refresh();
    std::vector<const modgql::ModAction *> shown() const;
    QString asText() const;
    QString tableAsText() const;
    void save();

    QString channelId_;
    int hours_;
    std::vector<modgql::ModAction> actions_;
    int generation_ = 0;
    /// The moderator picked in the table, in lower case - empty for all
    QString moderator_;

    QButtonGroup *range_{};
    QButtonGroup *kind_{};
    QLineEdit *search_{};
    QTreeWidget *table_{};
    QPushButton *allModerators_{};
    QLabel *summary_{};
    QListWidget *list_{};
};

}  // namespace chatterino
