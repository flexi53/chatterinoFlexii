// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/twitch/TitleHistory.hpp"

#include "singletons/Settings.hpp"
#include "util/PostToThread.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

namespace chatterino::titlehistory {

namespace {

/// Enough to scroll back a few weeks, now that each title comes once
constexpr int KEEP = 40;

/// Read from the setting once and kept: it is hundreds of kilobytes, and
/// every channel's stream update looks at it. Only touched on the GUI thread.
QJsonObject &all()
{
    static QJsonObject everything = QJsonDocument::fromJson(
                                        getSettings()->titleHistory.getValue()
                                            .toUtf8())
                                        .object();
    return everything;
}

void save(const QString &login, const QJsonArray &list)
{
    all()[login] = list;
    getSettings()->titleHistory.setValue(QString::fromUtf8(
        QJsonDocument(all()).toJson(QJsonDocument::Compact)));
}

}  // namespace

QJsonArray tidy(const QJsonArray &list)
{
    QSet<QString> withGame;
    for (const auto &value : list)
    {
        const auto entry = value.toObject();
        if (!entry.value("game").toString().isEmpty())
        {
            withGame.insert(entry.value("title").toString());
        }
    }
    QJsonArray out;
    QSet<QString> seen;
    for (const auto &value : list)
    {
        const auto entry = value.toObject();
        const auto title = entry.value("title").toString();
        const auto game = entry.value("game").toString();
        if (title.trimmed().isEmpty() ||
            (game.isEmpty() && withGame.contains(title)))
        {
            continue;
        }
        const auto key = title + QChar('\n') + game;
        if (seen.contains(key))
        {
            continue;
        }
        seen.insert(key);
        out.append(entry);
    }
    return out;
}

void note(const QString &login, const QString &title, const QString &game,
          const QString &gameId)
{
    if (login.isEmpty() || title.trimmed().isEmpty())
    {
        return;
    }
    // Settings are written in the GUI thread
    runInGuiThread([login = login.toLower(), title, game, gameId] {
        const auto before = all().value(login).toArray();
        // The common case, seen with every stream update: nothing new
        if (!before.isEmpty())
        {
            const auto top = before.first().toObject();
            if (top.value("title").toString() == title &&
                (top.value("game").toString() == game || game.isEmpty()))
            {
                return;
            }
        }
        auto list = tidy(before);
        // A title alone keeps the category it was seen with
        auto category = game;
        auto categoryId = gameId;
        if (category.isEmpty())
        {
            for (const auto &value : list)
            {
                const auto entry = value.toObject();
                if (entry.value("title").toString() == title &&
                    !entry.value("game").toString().isEmpty())
                {
                    category = entry.value("game").toString();
                    categoryId = entry.value("gameId").toString();
                    break;
                }
            }
        }
        const auto top = list.isEmpty() ? QJsonObject()
                                        : list.first().toObject();
        if (top.value("title").toString() == title &&
            top.value("game").toString() == category)
        {
            // Nothing new - only written when the old list needed tidying
            if (list.size() != before.size())
            {
                save(login, list);
            }
            return;
        }
        // Used again: it moves to the top instead of coming twice
        QJsonArray kept;
        for (const auto &value : list)
        {
            const auto entry = value.toObject();
            const auto sameTitle = entry.value("title").toString() == title;
            const auto entryGame = entry.value("game").toString();
            if (sameTitle && (entryGame == category || entryGame.isEmpty()))
            {
                continue;
            }
            kept.append(entry);
        }
        kept.prepend(QJsonObject{
            {"title", title},
            {"game", category},
            {"gameId", categoryId},
            {"seen", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
        });
        while (kept.size() > KEEP)
        {
            kept.removeLast();
        }
        save(login, kept);
    });
}

std::vector<Entry> entries(const QString &login)
{
    std::vector<Entry> result;
    for (const auto &value : tidy(all().value(login.toLower()).toArray()))
    {
        const auto entry = value.toObject();
        result.push_back({
            .title = entry.value("title").toString(),
            .game = entry.value("game").toString(),
            .gameId = entry.value("gameId").toString(),
            .seen = QDateTime::fromString(entry.value("seen").toString(),
                                          Qt::ISODate),
        });
    }
    return result;
}

std::vector<Entry> games(const QString &login, int most)
{
    std::vector<Entry> result;
    QSet<QString> seen;
    for (const auto &entry : entries(login))
    {
        if (entry.game.isEmpty() || entry.gameId.isEmpty() ||
            seen.contains(entry.game))
        {
            continue;
        }
        seen.insert(entry.game);
        result.push_back(entry);
        if (static_cast<int>(result.size()) >= most)
        {
            break;
        }
    }
    return result;
}

}  // namespace chatterino::titlehistory
