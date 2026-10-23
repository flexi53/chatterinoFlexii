// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/twitch/BotBadge.hpp"

#include "Application.hpp"
#include "common/Credentials.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "singletons/Settings.hpp"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QUrl>
#include <QUrlQuery>

#include <vector>

namespace chatterino::botbadge {

namespace {

const QString CREDENTIAL_PROVIDER = QStringLiteral("chattiflexii");
const QString CREDENTIAL_NAME = QStringLiteral("botClientSecret");
constexpr int TIMEOUT_MS = 10000;

struct State {
    QString secret;
    bool loaded = false;
    /// The app's own token, and until when it holds
    QString appToken;
    QDateTime appTokenUntil;
};

State &state()
{
    static State it;
    return it;
}

QString clientId()
{
    return getSettings()->botClientId.getValue().trimmed();
}

void withAppToken(std::function<void(QString)> onToken,
                  std::function<void(QString)> onError)
{
    auto &now = state();
    if (!now.appToken.isEmpty() &&
        now.appTokenUntil > QDateTime::currentDateTimeUtc())
    {
        onToken(now.appToken);
        return;
    }
    QUrlQuery query;
    query.addQueryItem("client_id", clientId());
    query.addQueryItem("client_secret", now.secret);
    query.addQueryItem("grant_type", "client_credentials");
    NetworkRequest(QUrl("https://id.twitch.tv/oauth2/token"),
                   NetworkRequestType::Post)
        .timeout(TIMEOUT_MS)
        .hideRequestBody()
        .header("Content-Type", "application/x-www-form-urlencoded")
        .payload(query.toString(QUrl::FullyEncoded).toUtf8())
        .onSuccess([onToken, onError](const NetworkResult &result) {
            const auto root = result.parseJson();
            const auto token = root.value("access_token").toString();
            if (token.isEmpty())
            {
                onError(QStringLiteral("Twitch gab für die App kein Token "
                                       "heraus."));
                return;
            }
            auto &now = state();
            now.appToken = token;
            // A minute early, so it never runs out on the way
            now.appTokenUntil = QDateTime::currentDateTimeUtc().addSecs(
                std::max(60, root.value("expires_in").toInt() - 60));
            onToken(token);
        })
        .onError([onError](const NetworkResult &result) {
            onError(result.status() == 400 || result.status() == 403
                        ? QStringLiteral("Client-ID oder Secret stimmen "
                                         "nicht - schau unter Einstellungen "
                                         "→ Twitch-Extras → Bot-Badge.")
                        : "Netzwerkfehler: " + result.formatError());
        })
        .execute();
}

}  // namespace

bool ready()
{
    return !clientId().isEmpty() && !state().secret.isEmpty();
}

void load(std::function<void()> then)
{
    static bool asked = false;
    static std::vector<std::function<void()>> waiting;
    if (state().loaded)
    {
        if (then)
        {
            then();
        }
        return;
    }
    if (then)
    {
        waiting.push_back(std::move(then));
    }
    if (asked)
    {
        return;
    }
    asked = true;
    Credentials::instance().get(CREDENTIAL_PROVIDER, CREDENTIAL_NAME, qApp,
                                [](const QString &secret) {
                                    auto &now = state();
                                    // A secret typed in meanwhile wins
                                    if (now.secret.isEmpty())
                                    {
                                        now.secret = secret;
                                    }
                                    now.loaded = true;
                                    auto answered = std::move(waiting);
                                    waiting.clear();
                                    for (auto &callback : answered)
                                    {
                                        callback();
                                    }
                                });
}

void setSecret(const QString &secret)
{
    auto &now = state();
    now.secret = secret.trimmed();
    now.appToken.clear();
    if (now.secret.isEmpty())
    {
        Credentials::instance().erase(CREDENTIAL_PROVIDER, CREDENTIAL_NAME);
    }
    else
    {
        Credentials::instance().set(CREDENTIAL_PROVIDER, CREDENTIAL_NAME,
                                    now.secret);
    }
}

bool hasSecret()
{
    return !state().secret.isEmpty();
}

QString allowUrl()
{
    QUrlQuery query;
    query.addQueryItem("client_id", clientId());
    query.addQueryItem("redirect_uri", "http://localhost");
    query.addQueryItem("response_type", "token");
    query.addQueryItem("scope", "user:bot user:write:chat");
    query.addQueryItem("force_verify", "true");
    QUrl url("https://id.twitch.tv/oauth2/authorize");
    url.setQuery(query);
    return url.toString();
}

void send(const std::shared_ptr<TwitchChannel> &channel,
          const QString &message)
{
    if (channel == nullptr || message.trimmed().isEmpty())
    {
        return;
    }
    if (!ready())
    {
        channel->addSystemMessage(QStringLiteral(
            "Für das Bot-Badge fehlen Client-ID und Secret deiner Twitch-App - "
            "unter Einstellungen → Twitch-Extras → Bot-Badge."));
        return;
    }
    const auto broadcaster = channel->roomId();
    const auto sender = getApp()->getAccounts()->twitch.getCurrent()->getUserId();
    if (broadcaster.isEmpty() || sender.isEmpty())
    {
        channel->addSystemMessage(
            QStringLiteral("Der Kanal ist noch nicht ganz geladen."));
        return;
    }

    std::weak_ptr<TwitchChannel> weak = channel;
    withAppToken(
        [weak, broadcaster, sender, message](const QString &token) {
            NetworkRequest(QUrl("https://api.twitch.tv/helix/chat/messages"),
                           NetworkRequestType::Post)
                .timeout(TIMEOUT_MS)
                .header("Accept", "application/json")
                .header("Client-ID", clientId())
                .header("Authorization", "Bearer " + token)
                .json(QJsonObject{
                    {"broadcaster_id", broadcaster},
                    {"sender_id", sender},
                    {"message", message},
                })
                .onSuccess([weak](const NetworkResult &result) {
                    const auto first = result.parseJson()
                                           .value("data")
                                           .toArray()
                                           .at(0)
                                           .toObject();
                    auto channel = weak.lock();
                    if (channel == nullptr || first.value("is_sent").toBool())
                    {
                        return;
                    }
                    const auto why = first.value("drop_reason")
                                         .toObject()
                                         .value("message")
                                         .toString();
                    channel->addSystemMessage(
                        QStringLiteral("Twitch hat die Bot-Nachricht nicht "
                                       "genommen%1")
                            .arg(why.isEmpty() ? QStringLiteral(".")
                                               : QStringLiteral(": ") + why));
                })
                .onError([weak](const NetworkResult &result) {
                    auto channel = weak.lock();
                    if (channel == nullptr)
                    {
                        return;
                    }
                    if (result.status() == 401)
                    {
                        state().appToken.clear();
                    }
                    const auto message =
                        result.parseJson().value("message").toString();
                    channel->addSystemMessage(
                        result.status() == 403
                            ? QStringLiteral(
                                  "Twitch lässt dich hier nicht als Bot "
                                  "schreiben. Du musst der App einmal das "
                                  "Schreiben als Bot erlauben (Einstellungen "
                                  "→ Twitch-Extras → Bot-Badge), und im Kanal "
                                  "Mod sein - oder der Streamer erlaubt der "
                                  "App den Kanal.")
                            : QStringLiteral("Bot-Nachricht ging nicht: %1")
                                  .arg(message.isEmpty() ? result.formatError()
                                                         : message));
                })
                .execute();
        },
        [weak](const QString &error) {
            if (auto channel = weak.lock())
            {
                channel->addSystemMessage(error);
            }
        });
}

}  // namespace chatterino::botbadge
