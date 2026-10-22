// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/twitch/NameHistory.hpp"

#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QPointer>
#include <QUrl>

#include <algorithm>

namespace chatterino::namehistory {

namespace {

constexpr int TIMEOUT_MS = 20000;

QHash<QString, std::vector<Name>> &known()
{
    static QHash<QString, std::vector<Name>> names;
    return names;
}

QDateTime timeOf(const QJsonObject &entry, const char *key)
{
    const auto text = entry.value(key).toString();
    auto time = QDateTime::fromString(text, Qt::ISODateWithMs);
    if (!time.isValid())
    {
        time = QDateTime::fromString(text, Qt::ISODate);
    }
    return time;
}

}  // namespace

void fetch(const QString &userId, const QObject *caller,
           std::function<void(std::vector<Name>)> onDone,
           std::function<void(const QString &)> onError)
{
    // An id, or "login:name" for a name that no longer belongs to anyone
    const auto name = userId.startsWith(QStringLiteral("login:"))
                          ? userId.mid(6)
                          : userId;
    const bool plain = !name.isEmpty() && name.size() <= 30 &&
                       std::ranges::all_of(name, [](QChar c) {
                           return (c.isLetterOrNumber() && c.unicode() < 128) ||
                                  c == '_';
                       });
    if (!plain)
    {
        onError(QStringLiteral("Unbekannter Account."));
        return;
    }
    if (const auto it = known().find(userId); it != known().end())
    {
        onDone(*it);
        return;
    }

    QPointer<const QObject> guard(caller);
    NetworkRequest(QUrl("https://logs.zonian.dev/namehistory/" + userId))
        .timeout(TIMEOUT_MS)
        .onSuccess([guard, userId, onDone, onError](const NetworkResult &result) {
            const auto document = QJsonDocument::fromJson(result.getData());
            if (!document.isArray())
            {
                if (!guard.isNull())
                {
                    onError(QStringLiteral(
                        "Der Namensverlauf kam nicht lesbar zurück."));
                }
                return;
            }
            std::vector<Name> names;
            for (const auto &value : document.array())
            {
                const auto entry = value.toObject();
                Name name{
                    .login = entry.value("user_login").toString(),
                    .firstSeen = timeOf(entry, "first_timestamp"),
                    .lastSeen = timeOf(entry, "last_timestamp"),
                };
                if (!name.login.isEmpty())
                {
                    names.push_back(std::move(name));
                }
            }
            std::ranges::sort(names, [](const Name &a, const Name &b) {
                return a.lastSeen > b.lastSeen;
            });
            known().insert(userId, names);
            if (!guard.isNull())
            {
                onDone(std::move(names));
            }
        })
        .onError([guard, onError](const NetworkResult &result) {
            if (guard.isNull())
            {
                return;
            }
            onError(result.status() == 404
                        ? QStringLiteral("Zu dem Account ist nichts bekannt.")
                        : "Namensverlauf nicht erreichbar: " +
                              result.formatError());
        })
        .execute();
}

QString formerNames(const std::vector<Name> &names, const QString &current)
{
    QStringList parts;
    const QLocale german(QLocale::German);
    for (const auto &name : names)
    {
        if (name.login.compare(current, Qt::CaseInsensitive) == 0)
        {
            continue;
        }
        parts.push_back(
            name.lastSeen.isValid()
                ? QStringLiteral("%1 (bis %2)")
                      .arg(name.login,
                           german.toString(name.lastSeen.toLocalTime().date(),
                                           QStringLiteral("MMM yyyy")))
                : name.login);
    }
    return parts.join(QStringLiteral(", "));
}

}  // namespace chatterino::namehistory
