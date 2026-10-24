// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/twitch/TitleHistory.hpp"

#include "singletons/Settings.hpp"
#include "util/PostToThread.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace chatterino::titlehistory {

namespace {

/// Enough to scroll back a few weeks
constexpr int KEEP = 30;

QJsonObject all()
{
    return QJsonDocument::fromJson(
               getSettings()->titleHistory.getValue().toUtf8())
        .object();
}

}  // namespace

void note(const QString &login, const QString &title, const QString &game,
          const QString &gameId)
{
    if (login.isEmpty() || title.trimmed().isEmpty())
    {
        return;
    }
    // Settings are written in the GUI thread
    runInGuiThread([login = login.toLower(), title, game, gameId] {
        auto everything = all();
        auto list = everything.value(login).toArray();
        const auto last = list.isEmpty() ? QJsonObject()
                                         : list.first().toObject();
        if (last.value("title").toString() == title &&
            last.value("game").toString() == game)
        {
            return;
        }
        list.prepend(QJsonObject{
            {"title", title},
            {"game", game},
            {"gameId", gameId},
            {"seen", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
        });
        while (list.size() > KEEP)
        {
            list.removeLast();
        }
        everything[login] = list;
        getSettings()->titleHistory.setValue(QString::fromUtf8(
            QJsonDocument(everything).toJson(QJsonDocument::Compact)));
    });
}

std::vector<Entry> entries(const QString &login)
{
    std::vector<Entry> result;
    for (const auto &value : all().value(login.toLower()).toArray())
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

}  // namespace chatterino::titlehistory
