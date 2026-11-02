// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "controllers/commands/builtin/twitch/ModTools.hpp"

#include "Application.hpp"
#include "common/Channel.hpp"
#include "controllers/commands/CommandContext.hpp"
#include "providers/twitch/api/Helix.hpp"
#include "providers/twitch/api/ModGql.hpp"
#include "providers/twitch/NameHistory.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "singletons/WindowManager.hpp"
#include "util/Twitch.hpp"
#include "widgets/dialogs/AdsWindow.hpp"
#include "widgets/dialogs/CrossBanWindow.hpp"
#include "widgets/dialogs/DropsWindow.hpp"
#include "widgets/dialogs/ModLogWindow.hpp"
#include "widgets/dialogs/StreamManageWindow.hpp"
#include "widgets/dialogs/SuspicionWindow.hpp"
#include "widgets/dialogs/UnbanRequestsWindow.hpp"
#include "widgets/Window.hpp"

#include <QLocale>

namespace chatterino::commands {

namespace {

/// The user named in the command, without @ and in lower case
QString userIn(const CommandContext &ctx)
{
    auto name = ctx.words.value(1);
    stripUserName(name);
    return name.toLower();
}

/// Says @a problem in the channel and hands back false where the command
/// cannot run here
bool usable(const CommandContext &ctx, bool needsMod, const QString &usage = {})
{
    if (ctx.channel == nullptr)
    {
        return false;
    }
    if (ctx.twitchChannel == nullptr)
    {
        ctx.channel->addSystemMessage(
            QStringLiteral("Das geht nur in Twitch-Kanälen."));
        return false;
    }
    if (needsMod && !ctx.twitchChannel->hasModRights())
    {
        ctx.channel->addSystemMessage(
            QStringLiteral("Dafür musst du hier Mod sein."));
        return false;
    }
    if (!usage.isEmpty() && ctx.words.size() < 2)
    {
        ctx.channel->addSystemMessage(usage);
        return false;
    }
    return true;
}

bool hasTvLogin(const CommandContext &ctx)
{
    if (modgql::currentLogin())
    {
        return true;
    }
    ctx.channel->addSystemMessage(QStringLiteral(
        "Das geht über die Anmeldung unter Einstellungen → Twitch-Extras."));
    return false;
}

QWidget *mainWindow()
{
    return &getApp()->getWindows()->getMainWindow();
}

/// How a role call went, said in the channel
std::pair<modgql::Done, modgql::Failed> report(ChannelPtr channel,
                                               const QString &done)
{
    return {
        [channel, done] {
            channel->addSystemMessage(done);
        },
        [channel](const QString &error) {
            channel->addSystemMessage(error);
        },
    };
}

QString leadModRole(const CommandContext &ctx, bool give)
{
    const auto usage = give ? QStringLiteral("Benutzung: /leadmod <user>")
                            : QStringLiteral("Benutzung: /unleadmod <user>");
    if (!usable(ctx, false, usage) || !hasTvLogin(ctx))
    {
        return "";
    }
    const auto target = userIn(ctx);
    const auto channelId = ctx.twitchChannel->roomId();
    auto channel = ctx.channel;
    getHelix()->getUserByName(
        target,
        [channel, channelId, target, give](const HelixUser &user) {
            auto [done, failed] = report(
                channel, give ? QStringLiteral("%1 ist jetzt Lead-Mod.")
                                    .arg(user.displayName)
                              : QStringLiteral("%1 ist kein Lead-Mod mehr.")
                                    .arg(user.displayName));
            if (give)
            {
                modgql::assignLeadMod(channelId, user.id, done, failed);
            }
            else
            {
                modgql::unassignLeadMod(channelId, user.id, done, failed);
            }
        },
        [channel, target] {
            channel->addSystemMessage(
                QStringLiteral("Den Account %1 gibt es nicht.").arg(target));
        });
    return "";
}

QString editorRole(const CommandContext &ctx, bool give)
{
    const auto usage = give ? QStringLiteral("Benutzung: /editor <user>")
                            : QStringLiteral("Benutzung: /uneditor <user>");
    if (!usable(ctx, false, usage) || !hasTvLogin(ctx))
    {
        return "";
    }
    const auto target = userIn(ctx);
    auto [done, failed] =
        report(ctx.channel, give ? QStringLiteral("%1 ist jetzt Editor.")
                                       .arg(target)
                                 : QStringLiteral("%1 ist kein Editor mehr.")
                                       .arg(target));
    if (give)
    {
        modgql::addEditor(ctx.twitchChannel->roomId(), target, done, failed);
    }
    else
    {
        modgql::removeEditor(ctx.twitchChannel->roomId(), target, done, failed);
    }
    return "";
}

}  // namespace

QString nameHistory(const CommandContext &ctx)
{
    if (ctx.channel == nullptr)
    {
        return "";
    }
    if (ctx.words.size() < 2)
    {
        ctx.channel->addSystemMessage(
            QStringLiteral("Benutzung: /namehistory <user>"));
        return "";
    }
    const auto target = userIn(ctx);
    auto channel = ctx.channel;

    const auto show = [channel, target](const QString &key) {
        namehistory::fetch(
            key, nullptr,
            [channel, target](const std::vector<namehistory::Name> &names) {
                if (names.empty())
                {
                    channel->addSystemMessage(
                        QStringLiteral("Zu %1 ist kein Namensverlauf "
                                       "bekannt.")
                            .arg(target));
                    return;
                }
                const QLocale german(QLocale::German);
                QStringList lines;
                for (const auto &name : names)
                {
                    lines.push_back(
                        QStringLiteral("%1 (%2 – %3)")
                            .arg(name.login,
                                 german.toString(
                                     name.firstSeen.toLocalTime().date(),
                                     QLocale::ShortFormat),
                                 german.toString(
                                     name.lastSeen.toLocalTime().date(),
                                     QLocale::ShortFormat)));
                }
                channel->addSystemMessage(
                    QStringLiteral("Namen von %1: %2")
                        .arg(target, lines.join(QStringLiteral(", "))));
            },
            [channel](const QString &error) {
                channel->addSystemMessage(error);
            });
    };

    // By id where the name still belongs to someone; otherwise by the name,
    // for whoever had it before
    getHelix()->getUserByName(
        target,
        [show](const HelixUser &user) {
            show(user.id);
        },
        [show, target] {
            show(QStringLiteral("login:") + target);
        });
    return "";
}

QString crossBan(const CommandContext &ctx)
{
    if (!usable(ctx, false,
                QStringLiteral("Benutzung: /crossban <user> [Grund]")))
    {
        return "";
    }
    auto *window =
        new CrossBanWindow(userIn(ctx), true, ctx.words.mid(2).join(' '),
                           ctx.twitchChannel->getName(), mainWindow());
    window->showNear(mainWindow());
    return "";
}

QString crossUnban(const CommandContext &ctx)
{
    if (!usable(ctx, false, QStringLiteral("Benutzung: /crossunban <user>")))
    {
        return "";
    }
    auto *window = new CrossBanWindow(userIn(ctx), false, {},
                                      ctx.twitchChannel->getName(),
                                      mainWindow());
    window->showNear(mainWindow());
    return "";
}

QString unbanRequests(const CommandContext &ctx)
{
    if (!usable(ctx, true))
    {
        return "";
    }
    auto *window = new UnbanRequestsWindow(ctx.twitchChannel->getName(),
                                           ctx.twitchChannel->roomId(),
                                           mainWindow());
    window->showNear(mainWindow());
    return "";
}

QString suspicion(const CommandContext &ctx)
{
    if (!usable(ctx, true, QStringLiteral("Benutzung: /verdacht <user>")))
    {
        return "";
    }
    // From the line: the id, what Twitch said and the sharing channels
    const auto why = ctx.words.value(3);
    const auto shared = ctx.words.value(4);
    auto *window = new SuspicionWindow(
        ctx.twitchChannel->getName(), ctx.twitchChannel->roomId(),
        userIn(ctx), ctx.words.value(2),
        why.isEmpty() ? QStringList() : why.split(',', Qt::SkipEmptyParts),
        shared.isEmpty() || shared == QStringLiteral("-")
            ? QStringList()
            : shared.split(',', Qt::SkipEmptyParts),
        mainWindow());
    window->showNear(mainWindow());
    return "";
}

QString modLogs(const CommandContext &ctx)
{
    if (!usable(ctx, true) || !hasTvLogin(ctx))
    {
        return "";
    }
    int hours = 24;
    if (ctx.words.size() > 1)
    {
        hours = ModLogWindow::hoursOf(ctx.words.value(1));
        if (hours <= 0)
        {
            ctx.channel->addSystemMessage(QStringLiteral(
                "Benutzung: /modlogs [Zeitraum], etwa /modlogs 7d oder "
                "/modlogs 12h"));
            return "";
        }
    }
    auto *window =
        new ModLogWindow(ctx.twitchChannel->getName(),
                         ctx.twitchChannel->roomId(), hours, mainWindow());
    window->showNear(mainWindow());
    return "";
}

QString modStats(const CommandContext &ctx)
{
    if (!usable(ctx, true) || !hasTvLogin(ctx))
    {
        return "";
    }
    int hours = 24 * 7;
    if (ctx.words.size() > 1)
    {
        hours = ModLogWindow::hoursOf(ctx.words.value(1));
        if (hours <= 0)
        {
            ctx.channel->addSystemMessage(QStringLiteral(
                "Benutzung: /stats [Zeitraum], etwa /stats 24h oder "
                "/stats 30d"));
            return "";
        }
    }
    auto *window =
        new ModLogWindow(ctx.twitchChannel->getName(),
                         ctx.twitchChannel->roomId(), hours, mainWindow());
    window->showNear(mainWindow());
    return "";
}

QString raidSend(const CommandContext &ctx)
{
    if (!usable(ctx, false) || !hasTvLogin(ctx))
    {
        return "";
    }
    auto [done, failed] =
        report(ctx.channel, QStringLiteral("Der Raid geht jetzt los."));
    modgql::goRaid(ctx.twitchChannel->roomId(), done, failed);
    return "";
}

QString leadMod(const CommandContext &ctx)
{
    return leadModRole(ctx, true);
}

QString unleadMod(const CommandContext &ctx)
{
    return leadModRole(ctx, false);
}

QString editor(const CommandContext &ctx)
{
    return editorRole(ctx, true);
}

QString uneditor(const CommandContext &ctx)
{
    return editorRole(ctx, false);
}

QString ads(const CommandContext &ctx)
{
    if (!usable(ctx, false))
    {
        return "";
    }
    auto *window =
        new AdsWindow(ctx.twitchChannel->getName(), ctx.twitchChannel->roomId(),
                      ctx.twitchChannel->isBroadcaster(), mainWindow());
    window->showNear(mainWindow());
    return "";
}

QString streamInfo(const CommandContext &ctx)
{
    if (!usable(ctx, false))
    {
        return "";
    }
    auto *window = new StreamManageWindow(
        ctx.twitchChannel->getName(), ctx.twitchChannel->roomId(),
        ctx.twitchChannel->isBroadcaster(), mainWindow());
    window->showNear(mainWindow());
    return "";
}

QString drops(const CommandContext &ctx)
{
    // Your own, from any chat - nothing to do with the channel it is typed in
    std::ignore = ctx;
    auto *window = new DropsWindow(mainWindow());
    window->showNear(mainWindow());
    return "";
}

}  // namespace chatterino::commands
