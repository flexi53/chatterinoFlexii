// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/twitch/api/ModHelix.hpp"

#include "Application.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "providers/twitch/TwitchAccount.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QUrl>
#include <QUrlQuery>

#include <memory>

namespace chatterino::modhelix {

namespace {

constexpr int TIMEOUT_MS = 10000;
/// Enough for anyone - a page holds 100
constexpr int MAX_PAGES = 20;

std::shared_ptr<TwitchAccount> account()
{
    return getApp()->getAccounts()->twitch.getCurrent();
}

NetworkRequest helix(const QString &path, const QUrlQuery &query,
                     NetworkRequestType type = NetworkRequestType::Get)
{
    QUrl url("https://api.twitch.tv/helix/" + path);
    url.setQuery(query);
    const auto me = account();
    return NetworkRequest(url, type)
        .timeout(TIMEOUT_MS)
        .header("Accept", "application/json")
        .header("Client-ID", me->getOAuthClient())
        .header("Authorization", "Bearer " + me->getOAuthToken());
}

/// What Twitch said went wrong, in a sentence
QString problem(const NetworkResult &result)
{
    const auto message = result.parseJson().value("message").toString();
    if (result.status() == 401)
    {
        return QStringLiteral("Twitch lässt das mit deinem Login nicht zu - "
                              "melde dich einmal neu an, damit die Rechte "
                              "dafür dabei sind.");
    }
    if (result.status() == 403)
    {
        return QStringLiteral("Dafür musst du in dem Kanal Mod sein.");
    }
    return message.isEmpty() ? "Netzwerkfehler: " + result.formatError()
                             : message;
}

QDateTime timeOf(const QJsonObject &object, const char *key)
{
    return QDateTime::fromString(object.value(key).toString(), Qt::ISODate);
}

void channelsPage(const QString &userId, const QString &after, int page,
                  std::shared_ptr<std::vector<ModeratedChannel>> found,
                  QPointer<const QObject> caller,
                  std::function<void(std::vector<ModeratedChannel>)> onDone,
                  Failed onError)
{
    QUrlQuery query;
    query.addQueryItem("user_id", userId);
    query.addQueryItem("first", "100");
    if (!after.isEmpty())
    {
        query.addQueryItem("after", after);
    }
    helix("moderation/channels", query)
        .onSuccess([=](const NetworkResult &result) {
            if (caller.isNull())
            {
                return;
            }
            const auto root = result.parseJson();
            for (const auto &value : root.value("data").toArray())
            {
                const auto channel = value.toObject();
                found->push_back({
                    .id = channel.value("broadcaster_id").toString(),
                    .login = channel.value("broadcaster_login").toString(),
                    .displayName = channel.value("broadcaster_name").toString(),
                });
            }
            const auto next = root.value("pagination")
                                  .toObject()
                                  .value("cursor")
                                  .toString();
            if (!next.isEmpty() && page + 1 < MAX_PAGES)
            {
                channelsPage(userId, next, page + 1, found, caller, onDone,
                             onError);
                return;
            }
            onDone(*found);
        })
        .onError([=](const NetworkResult &result) {
            if (!caller.isNull())
            {
                onError(problem(result));
            }
        })
        .execute();
}

void requestsPage(const QString &broadcasterId, const QString &status,
                  const QString &after, int page,
                  std::shared_ptr<std::vector<UnbanRequest>> found,
                  QPointer<const QObject> caller,
                  std::function<void(std::vector<UnbanRequest>)> onDone,
                  Failed onError)
{
    QUrlQuery query;
    query.addQueryItem("broadcaster_id", broadcasterId);
    query.addQueryItem("moderator_id", account()->getUserId());
    query.addQueryItem("status", status);
    query.addQueryItem("first", "100");
    if (!after.isEmpty())
    {
        query.addQueryItem("after", after);
    }
    helix("moderation/unban_requests", query)
        .onSuccess([=](const NetworkResult &result) {
            if (caller.isNull())
            {
                return;
            }
            const auto root = result.parseJson();
            for (const auto &value : root.value("data").toArray())
            {
                const auto request = value.toObject();
                found->push_back({
                    .id = request.value("id").toString(),
                    .userId = request.value("user_id").toString(),
                    .userLogin = request.value("user_login").toString(),
                    .userName = request.value("user_name").toString(),
                    .text = request.value("text").toString(),
                    .status = request.value("status").toString(),
                    .createdAt = timeOf(request, "created_at"),
                    .moderatorName = request.value("moderator_name").toString(),
                    .resolutionText =
                        request.value("resolution_text").toString(),
                    .resolvedAt = timeOf(request, "resolved_at"),
                });
            }
            const auto next = root.value("pagination")
                                  .toObject()
                                  .value("cursor")
                                  .toString();
            if (!next.isEmpty() && page + 1 < MAX_PAGES)
            {
                requestsPage(broadcasterId, status, next, page + 1, found,
                             caller, onDone, onError);
                return;
            }
            std::ranges::sort(*found, [](const auto &a, const auto &b) {
                return a.createdAt > b.createdAt;
            });
            onDone(*found);
        })
        .onError([=](const NetworkResult &result) {
            if (!caller.isNull())
            {
                onError(problem(result));
            }
        })
        .execute();
}

}  // namespace

void moderatedChannels(const QObject *caller,
                       std::function<void(std::vector<ModeratedChannel>)> onDone,
                       Failed onError)
{
    const auto me = account();
    if (me->isAnon())
    {
        onError(QStringLiteral("Dafür musst du angemeldet sein."));
        return;
    }
    channelsPage(me->getUserId(), {}, 0,
                 std::make_shared<std::vector<ModeratedChannel>>(), caller,
                 std::move(onDone), std::move(onError));
}

void unbanRequests(const QString &broadcasterId, const QString &status,
                   const QObject *caller,
                   std::function<void(std::vector<UnbanRequest>)> onDone,
                   Failed onError)
{
    if (account()->isAnon())
    {
        onError(QStringLiteral("Dafür musst du angemeldet sein."));
        return;
    }
    requestsPage(broadcasterId, status, {}, 0,
                 std::make_shared<std::vector<UnbanRequest>>(), caller,
                 std::move(onDone), std::move(onError));
}

void resolveUnbanRequest(const QString &broadcasterId, const QString &requestId,
                         bool approve, const QString &note,
                         const QObject *caller, std::function<void()> onDone,
                         Failed onError)
{
    QUrlQuery query;
    query.addQueryItem("broadcaster_id", broadcasterId);
    query.addQueryItem("moderator_id", account()->getUserId());
    query.addQueryItem("unban_request_id", requestId);
    query.addQueryItem("status", approve ? "approved" : "denied");
    if (!note.trimmed().isEmpty())
    {
        query.addQueryItem("resolution_text", note.trimmed().left(500));
    }
    QPointer<const QObject> guard(caller);
    helix("moderation/unban_requests", query, NetworkRequestType::Patch)
        .onSuccess([guard, onDone](const NetworkResult &) {
            if (!guard.isNull())
            {
                onDone();
            }
        })
        .onError([guard, onError](const NetworkResult &result) {
            if (!guard.isNull())
            {
                onError(problem(result));
            }
        })
        .execute();
}

void channelInfo(const QString &broadcasterId, const QObject *caller,
                 std::function<void(ChannelInfo)> onDone, Failed onError)
{
    QUrlQuery query;
    query.addQueryItem("broadcaster_id", broadcasterId);
    QPointer<const QObject> guard(caller);
    helix("channels", query)
        .onSuccess([guard, onDone, onError](const NetworkResult &result) {
            if (guard.isNull())
            {
                return;
            }
            const auto first =
                result.parseJson().value("data").toArray().at(0).toObject();
            if (first.isEmpty())
            {
                onError(QStringLiteral("Twitch kennt den Kanal nicht."));
                return;
            }
            onDone({
                .title = first.value("title").toString(),
                .gameId = first.value("game_id").toString(),
                .gameName = first.value("game_name").toString(),
                .language = first.value("broadcaster_language").toString(),
            });
        })
        .onError([guard, onError](const NetworkResult &result) {
            if (!guard.isNull())
            {
                onError(problem(result));
            }
        })
        .execute();
}

void searchCategories(const QString &text, const QObject *caller,
                      std::function<void(std::vector<Category>)> onDone,
                      Failed onError)
{
    QUrlQuery query;
    query.addQueryItem("query", text);
    query.addQueryItem("first", "20");
    QPointer<const QObject> guard(caller);
    helix("search/categories", query)
        .onSuccess([guard, onDone](const NetworkResult &result) {
            if (guard.isNull())
            {
                return;
            }
            std::vector<Category> found;
            for (const auto &value : result.parseJson().value("data").toArray())
            {
                const auto category = value.toObject();
                found.push_back({
                    .id = category.value("id").toString(),
                    .name = category.value("name").toString(),
                    .boxArt = category.value("box_art_url").toString(),
                });
            }
            onDone(std::move(found));
        })
        .onError([guard, onError](const NetworkResult &result) {
            if (!guard.isNull())
            {
                onError(problem(result));
            }
        })
        .execute();
}

void updateOwnChannel(const QString &broadcasterId, const QString &title,
                      const QString &gameId, const QObject *caller,
                      std::function<void()> onDone, Failed onError)
{
    QUrlQuery query;
    query.addQueryItem("broadcaster_id", broadcasterId);
    QJsonObject body{{"title", title}};
    if (!gameId.isEmpty())
    {
        body.insert("game_id", gameId);
    }
    QPointer<const QObject> guard(caller);
    helix("channels", query, NetworkRequestType::Patch)
        .json(body)
        .onSuccess([guard, onDone](const NetworkResult &) {
            if (!guard.isNull())
            {
                onDone();
            }
        })
        .onError([guard, onError](const NetworkResult &result) {
            if (!guard.isNull())
            {
                onError(problem(result));
            }
        })
        .execute();
}

void startOwnCommercial(const QString &broadcasterId, int seconds,
                        const QObject *caller,
                        std::function<void(int retryAfter)> onDone,
                        Failed onError)
{
    QPointer<const QObject> guard(caller);
    helix("channels/commercial", {}, NetworkRequestType::Post)
        .json(QJsonObject{{"broadcaster_id", broadcasterId},
                          {"length", seconds}})
        .onSuccess([guard, onDone](const NetworkResult &result) {
            if (guard.isNull())
            {
                return;
            }
            const auto first =
                result.parseJson().value("data").toArray().at(0).toObject();
            onDone(first.value("retry_after").toInt());
        })
        .onError([guard, onError](const NetworkResult &result) {
            if (!guard.isNull())
            {
                onError(problem(result));
            }
        })
        .execute();
}

}  // namespace chatterino::modhelix
