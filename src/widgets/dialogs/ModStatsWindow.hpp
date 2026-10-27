// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "providers/twitch/api/ModGql.hpp"
#include "widgets/dialogs/ModToolWindow.hpp"

#include <vector>

class QButtonGroup;
class QTreeWidget;

namespace chatterino {

/// ChattiFlexii: how much each moderator of a channel did over a while -
/// /stats or the split's menu. One row per moderator with their bans,
/// timeouts, deleted messages, lifted ones and the rest, sorted by a click
/// on a column; a double click opens the mod log searched for them. Read
/// from the same mod log as /modlogs, through the Twitch app login under
/// Twitch-Extras.
class ModStatsWindow : public ModToolWindow
{
public:
    /// @a hours is how far back it starts looking
    ModStatsWindow(const QString &channelLogin, const QString &channelId,
                   int hours, QWidget *parent);

private:
    void load();
    void loadPage(const QString &cursor, int generation, int page);
    void refresh();
    QString asText() const;

    QString channelId_;
    int hours_;
    std::vector<modgql::ModAction> actions_;
    int generation_ = 0;

    QButtonGroup *range_{};
    QTreeWidget *table_{};
};

}  // namespace chatterino
