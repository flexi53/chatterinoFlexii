// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/hallofbadges/HallOfBadges.hpp"

#include "common/CachedCredential.hpp"
#include "common/Credentials.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"

#include <QDesktopServices>
#include <QJsonArray>
#include <QPointer>
#include <QRandomGenerator>
#include <QTimer>
#include <QUrl>

#include <memory>

namespace chatterino::hallofbadges {

namespace {

const QString SITE = QStringLiteral("https://hallofbadges.de");
/// The list, kept by the chatti-badges server
const QString LIST =
    QStringLiteral("https://chatti-badges.chattiflexii.workers.dev/"
                   "hallofbadges/badges");

/// How long the browser has to confirm, and how often it is asked
constexpr int CONNECT_SECONDS = 10 * 60;
constexpr int POLL_SECONDS = 3;

/// Read from the keychain once per start, not every quarter hour
CachedCredential &credential()
{
    static CachedCredential cached(QStringLiteral("hallofbadges"),
                                   QStringLiteral("token"));
    return cached;
}

QDateTime timeOf(const QJsonValue &value)
{
    auto time = QDateTime::fromString(value.toString(), Qt::ISODate);
    if (!time.isValid())
    {
        time = QDateTime::fromString(value.toString(), Qt::ISODateWithMs);
    }
    return time;
}

std::vector<Badge> listOf(const QJsonArray &array)
{
    std::vector<Badge> result;
    for (const auto &entry : array)
    {
        auto badge = normalize(entry.toObject());
        if (!badge.id.isEmpty())
        {
            result.push_back(std::move(badge));
        }
    }
    return result;
}

QString randomCode()
{
    static const QString letters = QStringLiteral(
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789");
    QString code;
    for (int i = 0; i < 40; ++i)
    {
        code.append(letters.at(QRandomGenerator::system()->bounded(
            int(letters.size()))));
    }
    return code;
}

}  // namespace

Badge normalize(const QJsonObject &object)
{
    Badge badge;
    badge.id = object.value("id").toString();
    badge.setId = object.value("set_id").toString();
    badge.title = object.value("title").toString();
    badge.url = object.value("url").toString();
    badge.image = object.value("image").toString();
    badge.how = object.value("how").toString();
    badge.start = timeOf(object.value("start"));
    badge.end = timeOf(object.value("end"));
    const auto price = object.value("price").toString().toLower();
    if (price == QStringLiteral("paid"))
    {
        badge.paid = true;
    }
    else if (price == QStringLiteral("free"))
    {
        badge.paid = false;
    }
    const auto holders = object.value("holders");
    badge.holders = holders.isDouble() ? holders.toInt() : -1;
    return badge;
}

void badges(QObject *caller,
            std::function<void(std::vector<Badge>, std::vector<Badge>)> done,
            std::function<void(const QString &)> failed)
{
    NetworkRequest(QUrl(LIST), NetworkRequestType::Get)
        .header("Accept", "application/json")
        .timeout(20000)
        .caller(caller)
        .onSuccess([done, failed](const NetworkResult &result) {
            const auto answer = result.parseJson();
            if (!answer.value("claimable").isArray())
            {
                failed(QStringLiteral("HallOfBadges hat gerade keine Liste "
                                      "geschickt."));
                return;
            }
            done(listOf(answer.value("claimable").toArray()),
                 listOf(answer.value("upcoming").toArray()));
        })
        .onError([failed](const NetworkResult &result) {
            failed(QStringLiteral("HallOfBadges war nicht zu erreichen: ") +
                   result.formatError());
        })
        .execute();
}

bool canStore()
{
    return Credentials::canKeep();
}

void loadToken(QObject *receiver, std::function<void(const QString &)> done)
{
    if (!canStore())
    {
        done({});
        return;
    }
    credential().get(receiver, std::move(done));
}

void storeToken(const QString &token)
{
    if (canStore() && !token.isEmpty())
    {
        credential().set(token);
    }
}

void connect(QObject *caller, std::function<void(const QString &)> done,
             std::function<void(const QString &)> failed)
{
    if (!canStore())
    {
        failed(QStringLiteral("Geht nur mit dem Schlüsselbund des Systems - "
                              "in der portablen Version nicht."));
        return;
    }
    const auto code = randomCode();
    QDesktopServices::openUrl(
        QUrl(SITE + QStringLiteral("/verbinden/chatti?code=") + code));

    // Asked every few seconds until the browser confirmed, the time ran out
    // or the one waiting is gone
    auto *timer = new QTimer(caller);
    timer->setInterval(POLL_SECONDS * 1000);
    auto asked = std::make_shared<int>(0);
    auto busy = std::make_shared<bool>(false);
    QObject::connect(
        timer, &QTimer::timeout, timer, [timer, code, asked, busy, done,
                                         failed] {
            if (*busy)
            {
                return;
            }
            if (++*asked > CONNECT_SECONDS / POLL_SECONDS)
            {
                timer->deleteLater();
                failed(QStringLiteral("Nicht bestätigt - versuch es gern "
                                      "noch einmal."));
                return;
            }
            *busy = true;
            const QPointer<QTimer> guard(timer);
            NetworkRequest(QUrl(SITE + QStringLiteral("/api/chatti/connect"
                                                      "?code=") +
                                code),
                           NetworkRequestType::Get)
                .timeout(15000)
                .onSuccess([guard, busy, done](const NetworkResult &result) {
                    *busy = false;
                    if (guard.isNull())
                    {
                        return;
                    }
                    const auto answer = result.parseJson();
                    const auto token = answer.value("token").toString();
                    if (token.isEmpty())
                    {
                        return;
                    }
                    guard->deleteLater();
                    credential().set(token);
                    done(answer.value("login").toString());
                })
                .onError([busy](const NetworkResult &) {
                    // Tried again with the next tick
                    *busy = false;
                })
                .execute();
        });
    timer->start();
}

void disconnect()
{
    loadToken(nullptr, [](const QString &token) {
        if (token.isEmpty())
        {
            return;
        }
        NetworkRequest(QUrl(SITE + QStringLiteral("/api/chatti/me")),
                       NetworkRequestType::Delete)
            .header("Authorization", QStringLiteral("Bearer ") + token)
            .timeout(15000)
            .execute();
    });
    credential().erase();
}

void me(const QString &token, QObject *caller, std::function<void(Me)> done,
        std::function<void(const QString &)> failed)
{
    // The access goes in a header, never in the address - that would end
    // up in every log on the way
    NetworkRequest(QUrl(SITE + QStringLiteral("/api/chatti/me")),
                   NetworkRequestType::Get)
        .header("Authorization", QStringLiteral("Bearer ") + token)
        .header("Accept", "application/json")
        .timeout(30000)
        .caller(caller)
        .onSuccess([done](const NetworkResult &result) {
            const auto answer = result.parseJson();
            Me me{
                .login = answer.value("login").toString(),
                .name = answer.value("name").toString(),
                .profile = answer.value("profile").toString(),
                .points = answer.value("points").toInt(),
                .level = answer.value("level").toInt(),
                .missing = {},
            };
            for (const auto &id : answer.value("missing").toArray())
            {
                me.missing.insert(id.toString());
            }
            done(std::move(me));
        })
        .onError([failed](const NetworkResult &result) {
            const auto status = result.status().value_or(0);
            if (status == 401)
            {
                credential().erase();
                failed(QStringLiteral("HallOfBadges kennt die Verbindung "
                                      "nicht mehr - bitte neu verbinden."));
            }
            else if (status == 429)
            {
                failed(QStringLiteral("HallOfBadges will nur einmal in der "
                                      "Minute gefragt werden."));
            }
            else
            {
                failed(QStringLiteral("HallOfBadges war nicht zu erreichen: ") +
                       result.formatError());
            }
        })
        .execute();
}

}  // namespace chatterino::hallofbadges
