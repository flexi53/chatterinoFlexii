// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QString>

namespace chatterino {

struct CommandContext;

}  // namespace chatterino

/// ChattiFlexii: the moderator tools beyond Twitch's own chat commands
namespace chatterino::commands {

/// /namehistory <user> - the names the account went by
QString nameHistory(const CommandContext &ctx);
/// /crossban <user> [reason] and /crossunban <user> - in many channels
QString crossBan(const CommandContext &ctx);
QString crossUnban(const CommandContext &ctx);
/// /unbanrequests - the channel's unban requests
QString unbanRequests(const CommandContext &ctx);
/// /verdacht <user> - why Twitch holds them suspicious; the line
/// "Verdächtig:" hands along what it knew
QString suspicion(const CommandContext &ctx);
/// /modlogs [range] - what the moderators did, e.g. /modlogs 7d
QString modLogs(const CommandContext &ctx);
/// /stats [range] - the mod log, starting a week back, e.g. /stats 30d
QString modStats(const CommandContext &ctx);
/// /raidsend - the raid set up goes now
QString raidSend(const CommandContext &ctx);
/// /leadmod, /unleadmod, /editor, /uneditor <user> - roles the broadcaster
/// gives
QString leadMod(const CommandContext &ctx);
QString unleadMod(const CommandContext &ctx);
QString editor(const CommandContext &ctx);
QString uneditor(const CommandContext &ctx);
/// /streaminfo - title, category and ad breaks, for the broadcaster and
/// editors
QString streamInfo(const CommandContext &ctx);
/// /ads - minutes of ads an hour, and an ad break now
QString ads(const CommandContext &ctx);
/// ChattiFlexii: your drops, to see how far they are and take them
QString drops(const CommandContext &ctx);

}  // namespace chatterino::commands
