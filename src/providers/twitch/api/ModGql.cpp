// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/twitch/api/ModGql.hpp"

#include "common/Credentials.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "util/Helpers.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QUrlQuery>
#include <QUuid>

#include <algorithm>
#include <memory>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace {

using namespace chatterino;
using namespace chatterino::modgql;

// Twitch's Android TV app - the login is made for it, and its interface
// takes it
constexpr auto TV_CLIENT_ID = "ue6666qo983tsx6so1t0vnawi233wa";
constexpr auto TV_USER_AGENT =
    "Mozilla/5.0 (Linux; Android 7.1; Smart Box C1) AppleWebKit/537.36 "
    "(KHTML, like Gecko) Chrome/108.0.0.0 Safari/537.36";
constexpr auto TV_ORIGIN = "https://android.tv.twitch.tv";
constexpr auto TV_REFERER = "https://android.tv.twitch.tv/";
constexpr auto TV_SCOPES = "chat:read channel:moderate "
                           "channel:manage:predictions channel:manage:polls";

// The website - the poll and prediction calls go the way it sends them
constexpr auto WEB_CLIENT_ID = "kimne78kx3ncx6brgo4mv6wki5h1ko";
constexpr auto WEB_CLIENT_VERSION = "ef928475-9403-42f2-8a34-55784bd08e16";
constexpr auto WEB_USER_AGENT =
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
    "(KHTML, like Gecko) Chrome/108.0.0.0 Safari/537.36";

constexpr auto GQL_URL = "https://gql.twitch.tv/gql";
constexpr int TIMEOUT_MS = 15 * 1000;

// Kept as one secret, so the login and its renewal go together
constexpr auto CREDENTIAL_PROVIDER = "twitchmod";
constexpr auto CREDENTIAL_NAME = "login";

struct Saved {
    QString accessToken;
    QString refreshToken;
    QString userId;
    QString login;
};

Saved &saved()
{
    static Saved instance;
    return instance;
}

void store()
{
    const auto &s = saved();
    if (s.accessToken.isEmpty())
    {
        Credentials::instance().erase(CREDENTIAL_PROVIDER, CREDENTIAL_NAME);
        return;
    }
    QJsonObject root{
        {"access", s.accessToken},
        {"refresh", s.refreshToken},
        {"userId", s.userId},
        {"login", s.login},
    };
    Credentials::instance().set(
        CREDENTIAL_PROVIDER, CREDENTIAL_NAME,
        QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact)));
}

QString withoutDashes(QString uuid)
{
    return uuid.remove('{').remove('}').remove('-');
}

const QString &deviceId()
{
    static const QString id = withoutDashes(generateUuid());
    return id;
}

const QString &sessionId()
{
    static const QString id = withoutDashes(generateUuid());
    return id;
}

NetworkRequest tvRequest(const QString &url)
{
    return NetworkRequest(QUrl(url), NetworkRequestType::Post)
        .timeout(TIMEOUT_MS)
        .hideRequestBody()
        .header("Client-Id", TV_CLIENT_ID)
        .header("Accept", "application/json")
        .header("Content-Type", "application/x-www-form-urlencoded")
        .header("Origin", TV_ORIGIN)
        .header("Referer", TV_REFERER)
        .header("User-Agent", TV_USER_AGENT)
        .header("X-Device-Id", deviceId());
}

QJsonObject persisted(const QString &operation, const QString &hash,
                      const QJsonObject &variables)
{
    return {
        {"operationName", operation},
        {"variables", variables},
        {"extensions",
         QJsonObject{{"persistedQuery",
                      QJsonObject{{"version", 1}, {"sha256Hash", hash}}}}},
    };
}

NetworkRequest gqlRequest(const QJsonObject &payload, bool asTv)
{
    auto request =
        NetworkRequest(QUrl(GQL_URL), NetworkRequestType::Post)
            .timeout(TIMEOUT_MS)
            .hideRequestBody()
            .header("Client-Id", asTv ? TV_CLIENT_ID : WEB_CLIENT_ID)
            .header("Client-Session-Id", sessionId())
            .header("Client-Version", WEB_CLIENT_VERSION)
            .header("User-Agent", asTv ? TV_USER_AGENT : WEB_USER_AGENT)
            .header("X-Device-Id", deviceId())
            .header("Authorization", "OAuth " + saved().accessToken)
            .json(QJsonArray{payload});
    if (asTv)
    {
        request = std::move(request)
                      .header("Origin", TV_ORIGIN)
                      .header("Referer", TV_REFERER);
    }
    return request;
}

/// The first answer of a batch, or the answer itself
QJsonObject firstAnswer(const QJsonValue &root)
{
    if (root.isArray())
    {
        return root.toArray().at(0).toObject();
    }
    return root.toObject();
}

/// What went wrong according to the answer, empty when nothing did
QString errorOf(const QJsonObject &answer, const QString &field)
{
    const auto errors = answer.value("errors").toArray();
    if (!errors.isEmpty())
    {
        const auto message = errors.at(0).toObject().value("message").toString();
        return message.isEmpty() ? QStringLiteral("unbekannter Fehler")
                                 : message;
    }
    if (field.isEmpty())
    {
        return {};
    }
    const auto payload =
        answer.value("data").toObject().value(field).toObject();
    // Some answers name the error as a plain word rather than an object
    if (const auto word = payload.value("error").toString(); !word.isEmpty())
    {
        return word;
    }
    const auto error = payload.value("error").toObject();
    if (!error.isEmpty())
    {
        auto message = error.value("message").toString();
        if (message.isEmpty())
        {
            message = error.value("code").toString();
        }
        return message.isEmpty() ? QStringLiteral("unbekannter Fehler")
                                 : message;
    }
    return {};
}

/// Says in German what Twitch said, where it said something we know
QString explain(const QString &error)
{
    if (error.contains("FORBIDDEN", Qt::CaseInsensitive) ||
        error.contains("UNAUTHORIZED", Qt::CaseInsensitive) ||
        error.contains("not authorized", Qt::CaseInsensitive))
    {
        return QStringLiteral(
            "Twitch erlaubt das diesem Account in diesem Kanal nicht.");
    }
    if (error.contains("PersistedQueryNotFound", Qt::CaseInsensitive))
    {
        return QStringLiteral(
            "Twitch hat seine Schnittstelle geändert - das muss in "
            "ChattiFlexii nachgezogen werden.");
    }
    if (error.contains("ACTIVE", Qt::CaseInsensitive) &&
        error.contains("EXISTS", Qt::CaseInsensitive))
    {
        return QStringLiteral("Es läuft schon eine.");
    }
    // Twitch's own codes, in words - the code stays at the end for asking
    if (error.contains("CHANNEL_POINTS_NOT_ENABLED", Qt::CaseInsensitive))
    {
        return QStringLiteral(
            "In diesem Kanal sind Kanalpunkte aus - Wetten gehen nur mit "
            "Kanalpunkten, also bei Affiliates und Partnern. (%1)")
            .arg(error);
    }
    if (error.contains("AUTOMOD", Qt::CaseInsensitive))
    {
        return QStringLiteral("AutoMod hat den Text abgelehnt - anders "
                              "formulieren. (%1)")
            .arg(error);
    }
    if (error.contains("INVALID", Qt::CaseInsensitive))
    {
        return QStringLiteral("Twitch nimmt den Text so nicht an - Länge und "
                              "Zeichen prüfen. (%1)")
            .arg(error);
    }
    if (error.contains("ELIGIBLE", Qt::CaseInsensitive) ||
        error.contains("AFFILIATE", Qt::CaseInsensitive) ||
        error.contains("PARTNER", Qt::CaseInsensitive))
    {
        return QStringLiteral("Das gibt es bei Twitch nur für Affiliates und "
                              "Partner. (%1)")
            .arg(error);
    }
    if (error.contains("TOKENS_REQUIRED", Qt::CaseInsensitive))
    {
        return QStringLiteral(
            "Deine Gratis-Stimme ist schon abgegeben - weitere Stimmen "
            "kosten Kanalpunkte. (%1)")
            .arg(error);
    }
    if (error.contains("INSUFFICIENT", Qt::CaseInsensitive))
    {
        return QStringLiteral("Nicht genug Kanalpunkte. (%1)").arg(error);
    }
    if (error.compare("UNKNOWN", Qt::CaseInsensitive) == 0)
    {
        return QStringLiteral(
            "Twitch hat ohne Grund abgelehnt. Umfragen und Wetten gehen nur "
            "in Kanälen von Affiliates und Partnern - dort kurz warten und "
            "nochmal. (UNKNOWN)");
    }
    if (!error.contains(' '))
    {
        // A bare code is still better said as what it is
        return QStringLiteral("Twitch hat abgelehnt: %1").arg(error);
    }
    return error;
}

/// Sends a call that changes something and reports how it went
void mutate(const QJsonObject &payload, const QString &field, bool asTv,
            Done onDone, Failed onError)
{
    if (saved().accessToken.isEmpty())
    {
        onError("Nicht bei Twitch angemeldet.");
        return;
    }
    gqlRequest(payload, asTv)
        .onSuccess([field, onDone, onError](const NetworkResult &result) {
            const auto answer = firstAnswer(result.parseJsonValue());
            const auto error = errorOf(answer, field);
            if (!error.isEmpty())
            {
                qCWarning(chatterinoTwitch)
                    << "Mod GQL" << field << "failed:" << error;
                onError(explain(error));
                return;
            }
            onDone();
        })
        .onError([onError](const NetworkResult &result) {
            onError(result.status() == 401
                        ? QStringLiteral("Die Anmeldung bei Twitch ist "
                                         "abgelaufen.")
                        : "Netzwerkfehler: " + result.formatError());
        })
        .execute();
}

void validate(std::function<void(bool, QString, QString)> onDone)
{
    NetworkRequest(QUrl("https://id.twitch.tv/oauth2/validate"))
        .timeout(TIMEOUT_MS)
        .header("Authorization", "OAuth " + saved().accessToken)
        .onSuccess([onDone](const NetworkResult &result) {
            const auto json = result.parseJson();
            onDone(true, json.value("user_id").toString(),
                   json.value("login").toString());
        })
        .onError([onDone](const NetworkResult &) {
            onDone(false, {}, {});
        })
        .execute();
}

void refresh(std::function<void(bool)> onDone)
{
    if (saved().refreshToken.isEmpty())
    {
        onDone(false);
        return;
    }
    QUrlQuery body;
    body.addQueryItem("client_id", TV_CLIENT_ID);
    body.addQueryItem("grant_type", "refresh_token");
    body.addQueryItem("refresh_token", saved().refreshToken);
    tvRequest("https://id.twitch.tv/oauth2/token")
        .payload(body.toString(QUrl::FullyEncoded).toUtf8())
        .onSuccess([onDone](const NetworkResult &result) {
            const auto json = result.parseJson();
            const auto access = json.value("access_token").toString();
            if (access.isEmpty())
            {
                onDone(false);
                return;
            }
            saved().accessToken = access;
            const auto renewed = json.value("refresh_token").toString();
            if (!renewed.isEmpty())
            {
                saved().refreshToken = renewed;
            }
            store();
            onDone(true);
        })
        .onError([onDone](const NetworkResult &) {
            onDone(false);
        })
        .execute();
}

/// What a reward Twitch has in every channel is called here, what it asks
/// for, and whether it needs a text - for the ones ChattiFlexii can redeem
struct AutomaticReward {
    QString title;
    QString prompt;
    bool needsText = false;
};

std::optional<AutomaticReward> automaticReward(const QString &type)
{
    if (type == "SEND_HIGHLIGHTED_MESSAGE")
    {
        return AutomaticReward{
            QStringLiteral("Nachricht hervorheben"),
            QStringLiteral("Deine Nachricht steht hervorgehoben im Chat."),
            true};
    }
    if (type == "SINGLE_MESSAGE_BYPASS_SUB_MODE")
    {
        return AutomaticReward{
            QStringLiteral("Im Sub-Modus schreiben"),
            QStringLiteral("Eine Nachricht, auch wenn nur Subs schreiben "
                           "dürfen."),
            true};
    }
    if (type == "RANDOM_SUB_EMOTE_UNLOCK")
    {
        return AutomaticReward{
            QStringLiteral("Zufälliges Emote freischalten"),
            QStringLiteral("Ein zufälliges Sub-Emote des Kanals für 24 "
                           "Stunden."),
            false};
    }
    if (type == "CHOSEN_SUB_EMOTE_UNLOCK")
    {
        return AutomaticReward{
            QStringLiteral("Emote wählen und freischalten"),
            QStringLiteral("Ein Sub-Emote des Kanals deiner Wahl für 24 "
                           "Stunden."),
            false};
    }
    return std::nullopt;
}

/// The answer of a reward Twitch has everywhere: what went wrong, or the
/// balance left
void redeemAutomatic(const QJsonObject &payload, const QString &field,
                     std::function<void(qint64)> onDone, Failed onError)
{
    gqlRequest(payload, true)
        .onSuccess([field, onDone, onError](const NetworkResult &result) {
            const auto answer = firstAnswer(result.parseJsonValue());
            const auto error = errorOf(answer, field);
            if (!error.isEmpty())
            {
                onError(explain(error));
                return;
            }
            onDone(answer.value("data")
                       .toObject()
                       .value(field)
                       .toObject()
                       .value("balance")
                       .toInteger(-1));
        })
        .onError([onError](const NetworkResult &result) {
            onError("Netzwerkfehler: " + result.formatError());
        })
        .execute();
}

}  // namespace

namespace chatterino::modgql {

void load(QObject *receiver, Done done)
{
    static bool loaded = false;
    if (loaded)
    {
        done();
        return;
    }
    Credentials::instance().get(
        CREDENTIAL_PROVIDER, CREDENTIAL_NAME, receiver,
        [done](const QString &value) {
            loaded = true;
            const auto root = QJsonDocument::fromJson(value.toUtf8()).object();
            saved() = {
                .accessToken = root.value("access").toString(),
                .refreshToken = root.value("refresh").toString(),
                .userId = root.value("userId").toString(),
                .login = root.value("login").toString(),
            };
            done();
        });
}

std::optional<Login> currentLogin()
{
    const auto &s = saved();
    if (s.accessToken.isEmpty())
    {
        return std::nullopt;
    }
    return Login{.userId = s.userId, .login = s.login};
}

void logout()
{
    const bool hadOne = !saved().accessToken.isEmpty();
    saved() = {};
    store();
    if (hadOne)
    {
        loginChanged().invoke();
    }
}

pajlada::Signals::NoArgSignal &loginChanged()
{
    static pajlada::Signals::NoArgSignal signal;
    return signal;
}

pajlada::Signals::Signal<QString, qint64> &balanceChanged()
{
    static pajlada::Signals::Signal<QString, qint64> signal;
    return signal;
}

void whenReady(QObject *receiver, std::function<void(bool)> done)
{
    // Checked with Twitch once per run; whoever asks while that is under
    // way is answered along with the first
    enum class State {
        Unknown,
        Checking,
        Known,
    };
    static State state = State::Unknown;
    static std::vector<std::pair<QPointer<QObject>, std::function<void(bool)>>>
        waiting;

    if (state == State::Known)
    {
        done(currentLogin().has_value());
        return;
    }
    waiting.emplace_back(receiver, std::move(done));
    if (state == State::Checking)
    {
        return;
    }
    state = State::Checking;

    // Not tied to whoever asked first - if that is gone before the keychain
    // answers, the others still want to know
    static auto *anchor = new QObject;
    load(anchor, [] {
        checkLogin([](const std::optional<Login> &login) {
            state = State::Known;
            auto answered = std::move(waiting);
            waiting.clear();
            for (auto &[who, callback] : answered)
            {
                if (who)
                {
                    callback(login.has_value());
                }
            }
        });
    });
}

void startDeviceLogin(std::function<void(DeviceCode)> onCode, Failed onError)
{
    QUrlQuery body;
    body.addQueryItem("client_id", TV_CLIENT_ID);
    body.addQueryItem("scopes", TV_SCOPES);
    tvRequest("https://id.twitch.tv/oauth2/device")
        .payload(body.toString(QUrl::FullyEncoded).toUtf8())
        .onSuccess([onCode, onError](const NetworkResult &result) {
            const auto json = result.parseJson();
            DeviceCode code{
                .deviceCode = json.value("device_code").toString(),
                .userCode = json.value("user_code").toString(),
                .verificationUri = json.value("verification_uri").toString(),
                .intervalSeconds = std::max(3, json.value("interval").toInt(5)),
            };
            if (code.deviceCode.isEmpty() || code.userCode.isEmpty() ||
                code.verificationUri.isEmpty())
            {
                onError("Twitch hat keinen Code geschickt.");
                return;
            }
            onCode(code);
        })
        .onError([onError](const NetworkResult &result) {
            onError("Twitch hat keinen Code geschickt: " +
                    result.formatError());
        })
        .execute();
}

void pollDeviceLogin(const QString &deviceCode,
                     std::function<void(DeviceState, QString)> onState)
{
    QUrlQuery body;
    body.addQueryItem("client_id", TV_CLIENT_ID);
    body.addQueryItem("device_code", deviceCode);
    body.addQueryItem("grant_type",
                      "urn:ietf:params:oauth:grant-type:device_code");

    auto handle = [onState](const NetworkResult &result) {
        const auto json = result.parseJson();
        const auto access = json.value("access_token").toString();
        if (!access.isEmpty())
        {
            saved() = {
                .accessToken = access,
                .refreshToken = json.value("refresh_token").toString(),
            };
            validate([onState](bool ok, const QString &userId,
                               const QString &login) {
                if (!ok)
                {
                    saved() = {};
                    onState(DeviceState::Failed,
                            "Twitch hat die Anmeldung nicht bestätigt.");
                    return;
                }
                saved().userId = userId;
                saved().login = login;
                store();
                loginChanged().invoke();
                onState(DeviceState::Done, {});
            });
            return;
        }

        // Twitch says it under either name
        auto error = json.value("message").toString();
        if (error.isEmpty())
        {
            error = json.value("error").toString();
        }
        if (error == "authorization_pending")
        {
            onState(DeviceState::Pending, {});
        }
        else if (error == "slow_down")
        {
            onState(DeviceState::SlowDown, {});
        }
        else if (error == "expired_token" || error == "invalid device code")
        {
            onState(DeviceState::Failed,
                    "Der Code ist abgelaufen - fang noch einmal an.");
        }
        else
        {
            onState(DeviceState::Failed,
                    error.isEmpty() ? QStringLiteral("Anmeldung fehlgeschlagen.")
                                    : "Anmeldung fehlgeschlagen: " + error);
        }
    };

    tvRequest("https://id.twitch.tv/oauth2/token")
        .payload(body.toString(QUrl::FullyEncoded).toUtf8())
        .onSuccess(handle)
        .onError(handle)
        .execute();
}

void checkLogin(std::function<void(std::optional<Login>)> onChecked)
{
    if (saved().accessToken.isEmpty())
    {
        onChecked(std::nullopt);
        return;
    }
    validate([onChecked](bool ok, const QString &userId, const QString &login) {
        if (ok)
        {
            saved().userId = userId;
            saved().login = login;
            onChecked(currentLogin());
            return;
        }
        // Run out - renew it once, and forget it if that does not work
        refresh([onChecked](bool renewed) {
            if (!renewed)
            {
                logout();
                onChecked(std::nullopt);
                return;
            }
            validate([onChecked](bool ok, const QString &userId,
                                 const QString &login) {
                if (!ok)
                {
                    logout();
                    onChecked(std::nullopt);
                    return;
                }
                saved().userId = userId;
                saved().login = login;
                store();
                onChecked(currentLogin());
            });
        });
    });
}

void createPoll(const QString &channelId, const QString &title,
                const QStringList &choices, int durationSeconds,
                std::optional<int> pointsPerVote, Done onDone, Failed onError)
{
    QJsonArray choiceArray;
    for (const auto &choice : choices)
    {
        choiceArray.append(QJsonObject{{"title", choice}});
    }
    const QJsonObject input{
        {"title", title},
        {"durationSeconds", durationSeconds},
        {"ownedBy", channelId},
        // Twitch turns the call down when this is on
        {"multichoiceEnabled", false},
        {"isCommunityPointsVotingEnabled", pointsPerVote.has_value()},
        {"communityPointsCost", pointsPerVote.value_or(0)},
        {"choices", choiceArray},
    };
    mutate(persisted("CreatePoll",
                     "4b1461a13fe166a59044961db192747d606f71a89abc3bfdecf79fe8"
                     "62d205cf",
                     {{"input", input}}),
           "createPoll", false, std::move(onDone), std::move(onError));
}

void endPoll(const QString &pollId, Done onDone, Failed onError)
{
    // The website's own way of doing it is turned down - the TV app's works
    mutate(persisted("TerminatePoll",
                     "2701ef0594dae5f532ce68e58cc3036a6d020755eef49927f98c1401"
                     "7fd819b2",
                     {{"input", QJsonObject{{"pollID", pollId}}}}),
           "terminatePoll", true, std::move(onDone), std::move(onError));
}

void createPrediction(const QString &channelId, const QString &title,
                      const QStringList &outcomes, int windowSeconds,
                      Done onDone, Failed onError)
{
    QJsonArray outcomeArray;
    for (qsizetype i = 0; i < outcomes.size(); i++)
    {
        // Blue against pink with two, as on Twitch; blue for all otherwise
        const auto color =
            outcomes.size() == 2 && i == 1 ? "PINK" : "BLUE";
        outcomeArray.append(
            QJsonObject{{"title", outcomes.at(i)}, {"color", color}});
    }
    const QJsonObject input{
        {"channelID", channelId},
        {"title", title},
        {"predictionWindowSeconds", windowSeconds},
        {"outcomes", outcomeArray},
    };
    mutate(persisted("createPredictionEvent",
                     "92268878ac4abe722bcdcba85a4e43acdd7a99d86b05851759e1d8f3"
                     "85cc32ea",
                     {{"input", input}}),
           "createPredictionEvent", false, std::move(onDone),
           std::move(onError));
}

void lockPrediction(const QString &predictionId, Done onDone, Failed onError)
{
    mutate(persisted("LockPrediction",
                     "1f2b1eb44af35f055308e78ffbe81c2f958408f9b32d076a759a84ab"
                     "213285d4",
                     {{"input", QJsonObject{{"id", predictionId}}}}),
           "lockPredictionEvent", false, std::move(onDone),
           std::move(onError));
}

void cancelPrediction(const QString &predictionId, Done onDone, Failed onError)
{
    mutate(persisted("DeletePrediction",
                     "35d375614e426624456ee7be4a2e0fbc0a410c0a91c21f6044cb3cd5"
                     "c38c4e4d",
                     {{"input", QJsonObject{{"id", predictionId}}}}),
           "cancelPredictionEvent", false, std::move(onDone),
           std::move(onError));
}

void resolvePrediction(const QString &predictionId, const QString &outcomeId,
                       Done onDone, Failed onError)
{
    mutate(persisted("ResolvePrediction",
                     "10c803ec11bb8c2957d66bc6a47349dc3c5f51d694585b5ebc37ba65"
                     "6da413c1",
                     {{"input", QJsonObject{{"eventID", predictionId},
                                            {"outcomeID", outcomeId}}}}),
           "resolvePredictionEvent", false, std::move(onDone),
           std::move(onError));
}

void voteInPoll(const QString &pollId, const QString &choiceId,
                int channelPoints, Done onDone, Failed onError)
{
    static const auto *mutation = R"(
        mutation VoteInPoll($input: VoteInPollInput!) {
            voteInPoll(input: $input) { error { code } }
        }
    )";
    const auto send = [pollId, choiceId](bool withTokens, int points,
                                         Done done, Failed failed) {
        QJsonObject input{
            {"pollID", pollId},
            {"choiceID", choiceId},
            {"userID", saved().userId},
            {"voteID", withoutDashes(generateUuid())},
        };
        // Twitch's website sends the tokens with every vote (0 = the free
        // one) - without them a vote can come back TOKENS_REQUIRED
        if (withTokens)
        {
            input.insert("tokens", QJsonObject{{"bits", 0},
                                               {"channelPoints", points}});
        }
        mutate({{"query", mutation},
                {"variables", QJsonObject{{"input", input}}}},
               "voteInPoll", false, std::move(done), std::move(failed));
    };
    // Should Twitch not know the field, the vote goes once more without it
    send(true, channelPoints, onDone,
         [send, onDone, onError](const QString &error) {
             if (error.contains("tokens", Qt::CaseInsensitive) &&
                 !error.contains("TOKENS_REQUIRED", Qt::CaseInsensitive))
             {
                 send(false, 0, onDone, onError);
                 return;
             }
             onError(error);
         });
}

void makePrediction(const QString &predictionId, const QString &outcomeId,
                    int points, Done onDone, Failed onError)
{
    const QJsonObject input{
        {"eventID", predictionId},
        {"outcomeID", outcomeId},
        {"points", points},
        {"transactionID", withoutDashes(generateUuid())},
    };
    mutate(persisted("MakePrediction",
                     "b44682ecc88358817009f20e69d75081b1e58825bb40aa53d5dbadcc"
                     "17c881d8",
                     {{"input", input}}),
           "makePrediction", false, std::move(onDone), std::move(onError));
}

void channelPoints(const QString &channelLogin,
                   std::function<void(ChannelPoints)> onPoints,
                   Failed onError)
{
    if (saved().accessToken.isEmpty())
    {
        onError("Nicht bei Twitch angemeldet.");
        return;
    }
    gqlRequest(persisted("ChannelPointsContext",
                         "7fe050e3761eb2cf258d70ee1a21cbd76fa8cf3d7e7b12fc437e"
                         "7029d446b5e3",
                         {{"channelLogin", channelLogin},
                          {"includeGoalTypes", QJsonArray{"CREATOR", "BOOST"}}}),
               true)
        .onSuccess([channelLogin, onPoints,
                    onError](const NetworkResult &result) {
            const auto answer = firstAnswer(result.parseJsonValue());
            const auto error = errorOf(answer, {});
            if (!error.isEmpty())
            {
                onError(explain(error));
                return;
            }
            const auto community =
                answer.value("data").toObject().value("community").toObject();
            const auto channel = community.value("channel").toObject();
            const auto settings =
                channel.value("communityPointsSettings").toObject();
            if (channel.isEmpty() || settings.isEmpty())
            {
                onError("Dieser Kanal hat keine Kanalpunkte.");
                return;
            }

            ChannelPoints points;
            points.channelId = community.value("id").toString();
            points.balance = channel.value("self")
                                 .toObject()
                                 .value("communityPoints")
                                 .toObject()
                                 .value("balance")
                                 .toInteger();
            points.claimId = channel.value("self")
                                 .toObject()
                                 .value("communityPoints")
                                 .toObject()
                                 .value("availableClaim")
                                 .toObject()
                                 .value("id")
                                 .toString();
            points.name = settings.value("name").toString();
            const auto icon = settings.value("image").toObject();
            points.iconUrl = icon.value("url4x").toString(
                icon.value("url2x").toString(icon.value("url").toString()));
            for (const auto &value : settings.value("customRewards").toArray())
            {
                const auto reward = value.toObject();
                auto image = reward.value("image").toObject();
                if (image.isEmpty())
                {
                    image = reward.value("defaultImage").toObject();
                }
                Reward entry{
                    .id = reward.value("id").toString(),
                    .title = reward.value("title").toString(),
                    .prompt = reward.value("prompt").toString(),
                    .cost = reward.value("cost").toInt(),
                    .color = reward.value("backgroundColor").toString(),
                    .imageUrl = image.value("url2x").toString(
                        image.value("url").toString()),
                    .enabled = reward.value("isEnabled").toBool(true) &&
                               !reward.value("isPaused").toBool(false),
                    .inStock = reward.value("isInStock").toBool(true),
                    .needsText =
                        reward.value("isUserInputRequired").toBool(false),
                };
                if (entry.cost > 0 &&
                    reward.value("pricingType").toString("POINTS") == "POINTS")
                {
                    points.rewards.push_back(std::move(entry));
                }
            }
            // And those Twitch has in every channel - the ones that can be
            // had for points and need nothing but a text or an emote
            for (const auto &value :
                 settings.value("automaticRewards").toArray())
            {
                const auto reward = value.toObject();
                const auto type = reward.value("type").toString();
                const auto known = automaticReward(type);
                if (!known ||
                    reward.value("pricingType").toString("POINTS") != "POINTS")
                {
                    continue;
                }
                auto image = reward.value("image").toObject();
                if (image.isEmpty())
                {
                    image = reward.value("defaultImage").toObject();
                }
                auto cost = reward.value("cost").toInt(-1);
                if (cost <= 0)
                {
                    cost = reward.value("defaultCost").toInt(0);
                }
                Reward entry{
                    .type = type,
                    .id = reward.value("id").toString(),
                    .title = known->title,
                    .prompt = known->prompt,
                    .cost = cost,
                    .color = reward.value("backgroundColor")
                                 .toString(reward.value("defaultBackgroundColor")
                                               .toString()),
                    .imageUrl = image.value("url2x").toString(
                        image.value("url").toString()),
                    .enabled = reward.value("isEnabled").toBool(false) &&
                               !reward.value("isPaused").toBool(false),
                    .inStock = reward.value("isInStock").toBool(true),
                    .needsText = known->needsText,
                };
                if (entry.cost > 0)
                {
                    points.rewards.push_back(std::move(entry));
                }
            }

            std::ranges::sort(points.rewards,
                              [](const Reward &a, const Reward &b) {
                                  return a.cost < b.cost;
                              });
            balanceChanged().invoke(channelLogin.toLower(), points.balance);
            onPoints(std::move(points));
        })
        .onError([onError](const NetworkResult &result) {
            onError("Netzwerkfehler: " + result.formatError());
        })
        .execute();
}

void claimBonus(const QString &channelLogin, const QString &channelId,
                const QString &claimId, std::function<void(qint64)> onDone,
                Failed onError)
{
    if (saved().accessToken.isEmpty())
    {
        onError("Nicht bei Twitch angemeldet.");
        return;
    }
    static const auto *mutation = R"(
        mutation ChattiClaimBonus($input: ClaimCommunityPointsInput!) {
            claimCommunityPoints(input: $input) {
                currentPoints error { code }
            }
        }
    )";
    const QJsonObject input{{"channelID", channelId}, {"claimID", claimId}};
    gqlRequest({{"query", mutation}, {"variables", QJsonObject{{"input", input}}}},
               true)
        .onSuccess([channelLogin, onDone, onError](const NetworkResult &result) {
            const auto answer = firstAnswer(result.parseJsonValue());
            const auto error = errorOf(answer, "claimCommunityPoints");
            if (!error.isEmpty())
            {
                qCWarning(chatterinoTwitch)
                    << "Mod GQL claimCommunityPoints failed:" << error;
                onError(explain(error));
                return;
            }
            const auto balance = answer.value("data")
                                     .toObject()
                                     .value("claimCommunityPoints")
                                     .toObject()
                                     .value("currentPoints")
                                     .toInteger(-1);
            if (balance >= 0)
            {
                balanceChanged().invoke(channelLogin.toLower(), balance);
            }
            onDone(balance);
        })
        .onError([onError](const NetworkResult &result) {
            onError("Netzwerkfehler: " + result.formatError());
        })
        .execute();
}

void dropsInProgress(std::function<void(std::vector<Drop>)> onDrops,
                     Failed onError)
{
    dropInventory(
        [onDrops](DropInventory inventory) {
            onDrops(std::move(inventory.inProgress));
        },
        std::move(onError));
}

void dropInventory(std::function<void(DropInventory)> onDone, Failed onError)
{
    if (saved().accessToken.isEmpty())
    {
        onError("Nicht bei Twitch angemeldet.");
        return;
    }
    static const auto *query = R"(
        query ChattiDrops {
            currentUser {
                inventory {
                    gameEventDrops { id totalCount }
                    dropCampaignsInProgress {
                        id name endAt imageURL game { displayName }
                        timeBasedDrops {
                            id name requiredMinutesWatched requiredSubs
                            benefitEdges { benefit { id name imageAssetURL } }
                            self {
                                currentMinutesWatched currentSubs
                                dropInstanceID isClaimed
                            }
                        }
                    }
                }
            }
        }
    )";
    gqlRequest({{"query", query}}, true)
        .onSuccess([onDone, onError](const NetworkResult &result) {
            const auto answer = firstAnswer(result.parseJsonValue());
            const auto error = errorOf(answer, {});
            if (!error.isEmpty())
            {
                onError(explain(error));
                return;
            }
            DropInventory inventory;
            auto &drops = inventory.inProgress;
            const auto all = answer.value("data")
                                 .toObject()
                                 .value("currentUser")
                                 .toObject()
                                 .value("inventory")
                                 .toObject();
            for (const auto &value : all.value("gameEventDrops").toArray())
            {
                const auto reward = value.toObject();
                inventory.awarded[reward.value("id").toString()] +=
                    std::max(1, reward.value("totalCount").toInt(1));
            }
            const auto campaigns =
                all.value("dropCampaignsInProgress").toArray();
            for (const auto &value : campaigns)
            {
                const auto campaign = value.toObject();
                for (const auto &dropValue :
                     campaign.value("timeBasedDrops").toArray())
                {
                    const auto drop = dropValue.toObject();
                    const auto self = drop.value("self").toObject();
                    const auto benefit = drop.value("benefitEdges")
                                             .toArray()
                                             .at(0)
                                             .toObject()
                                             .value("benefit")
                                             .toObject();
                    auto name = benefit.value("name").toString();
                    if (name.isEmpty())
                    {
                        name = drop.value("name").toString();
                    }
                    drops.push_back({
                        .campaignId = campaign.value("id").toString(),
                        .dropId = drop.value("id").toString(),
                        .campaignImageUrl =
                            campaign.value("imageURL").toString(),
                        .benefitId = benefit.value("id").toString(),
                        .campaign = campaign.value("name").toString(),
                        .game = campaign.value("game")
                                    .toObject()
                                    .value("displayName")
                                    .toString(),
                        .name = name,
                        .imageUrl = benefit.value("imageAssetURL").toString(),
                        .required =
                            drop.value("requiredMinutesWatched").toInt(),
                        .watched = self.value("currentMinutesWatched").toInt(),
                        .requiredSubs = drop.value("requiredSubs").toInt(),
                        .subs = self.value("currentSubs").toInt(),
                        .instanceId = self.value("dropInstanceID").toString(),
                        .claimed = self.value("isClaimed").toBool(),
                        .endsAt = QDateTime::fromString(
                            campaign.value("endAt").toString(), Qt::ISODate),
                    });
                }
            }
            onDone(std::move(inventory));
        })
        .onError([onError](const NetworkResult &result) {
            onError(result.status() == 401
                        ? QStringLiteral("Die Anmeldung bei Twitch ist "
                                         "abgelaufen.")
                        : "Netzwerkfehler: " + result.formatError());
        })
        .execute();
}

void claimDrop(const QString &instanceId, Done onDone, Failed onError)
{
    static const auto *mutation = R"(
        mutation ChattiClaimDrop($input: ClaimDropRewardsInput!) {
            claimDropRewards(input: $input) { status }
        }
    )";
    const QJsonObject input{{"dropInstanceID", instanceId}};
    mutate({{"query", mutation}, {"variables", QJsonObject{{"input", input}}}},
           "claimDropRewards", true, std::move(onDone), std::move(onError));
}

void redeemReward(const QString &channelId, const Reward &reward,
                  const QString &text, std::function<void(qint64)> onDone,
                  Failed onError, const QString &emoteId)
{
    if (saved().accessToken.isEmpty())
    {
        onError("Nicht bei Twitch angemeldet.");
        return;
    }

    // Those Twitch has in every channel each go their own way
    if (!reward.type.isEmpty())
    {
        QJsonObject input{
            {"channelID", channelId},
            {"cost", reward.cost},
            {"transactionID", withoutDashes(generateUuid())},
        };
        if (reward.type == "SEND_HIGHLIGHTED_MESSAGE")
        {
            input.insert("message", text);
            redeemAutomatic(
                persisted("SendHighlightedChatMessage",
                          "bb187d763156dc5c25c6457e1b32da6c5033cb7504854e6d33"
                          "a8b876d10444b6",
                          {{"input", input}}),
                "sendHighlightedChatMessage", std::move(onDone),
                std::move(onError));
            return;
        }
        if (reward.type == "SINGLE_MESSAGE_BYPASS_SUB_MODE")
        {
            static const auto *mutation = R"(
                mutation SendSubsOnlyMessage(
                    $input: SendChatMessageThroughSubscriberModeInput!
                ) {
                    sendChatMessageThroughSubscriberMode(input: $input) {
                        balance error { code }
                    }
                }
            )";
            input.insert("message", text);
            redeemAutomatic({{"query", mutation},
                             {"variables", QJsonObject{{"input", input}}}},
                            "sendChatMessageThroughSubscriberMode",
                            std::move(onDone), std::move(onError));
            return;
        }
        if (reward.type == "RANDOM_SUB_EMOTE_UNLOCK")
        {
            redeemAutomatic(
                persisted("UnlockRandomSubscriberEmote",
                          "f548e89966b21d0094f3dc35233232eb6ec76d63e02594c8a4"
                          "94407712a85350",
                          {{"input", input}}),
                "unlockRandomSubscriberEmote", std::move(onDone),
                std::move(onError));
            return;
        }
        if (reward.type == "CHOSEN_SUB_EMOTE_UNLOCK")
        {
            static const auto *mutation = R"(
                mutation UnlockChosenSubscriberEmote(
                    $input: UnlockChosenSubscriberEmoteInput!
                ) {
                    unlockChosenSubscriberEmote(input: $input) {
                        balance error { code }
                    }
                }
            )";
            input.insert("emoteID", emoteId);
            redeemAutomatic({{"query", mutation},
                             {"variables", QJsonObject{{"input", input}}}},
                            "unlockChosenSubscriberEmote", std::move(onDone),
                            std::move(onError));
            return;
        }
        onError("Diese Belohnung kann ChattiFlexii nicht einlösen.");
        return;
    }

    QJsonObject input{
        {"channelID", channelId},
        {"cost", reward.cost},
        {"pricingType", "POINTS"},
        {"rewardID", reward.id},
        {"title", reward.title},
        {"transactionID", withoutDashes(generateUuid())},
        {"prompt", reward.prompt.trimmed().isEmpty()
                       ? QJsonValue(QJsonValue::Null)
                       : QJsonValue(reward.prompt)},
    };
    if (!text.trimmed().isEmpty())
    {
        input.insert("textInput", text);
    }
    gqlRequest(persisted("RedeemCustomReward",
                         "d56249a7adb4978898ea3412e196688d4ac3cea1c0c2dfd65561"
                         "d229ea5dcc42",
                         {{"input", input}}),
               true)
        .onSuccess([onDone, onError](const NetworkResult &result) {
            const auto answer = firstAnswer(result.parseJsonValue());
            const auto error =
                errorOf(answer, "redeemCommunityPointsCustomReward");
            if (!error.isEmpty())
            {
                onError(explain(error));
                return;
            }
            onDone(answer.value("data")
                       .toObject()
                       .value("redeemCommunityPointsCustomReward")
                       .toObject()
                       .value("balance")
                       .toInteger(-1));
        })
        .onError([onError](const NetworkResult &result) {
            onError("Netzwerkfehler: " + result.formatError());
        })
        .execute();
}

void addEditor(const QString &channelId, const QString &targetLogin,
               Done onDone, Failed onError)
{
    mutate(persisted("AddEditorUser",
                     "3b52bf904ff9ce1b000ac2358080f538fbd1972c1869804f0d0f345d"
                     "1a56676c",
                     {{"input", QJsonObject{{"channelID", channelId},
                                            {"targetUserLogin", targetLogin}}}}),
           "addEditor", true, std::move(onDone), std::move(onError));
}

void removeEditor(const QString &channelId, const QString &targetLogin,
                  Done onDone, Failed onError)
{
    mutate(persisted("RemoveEditorUser",
                     "4699d38183050854dba547d07e340e72bf1f04578f1037a38a1189fa"
                     "1827790f",
                     {{"input", QJsonObject{{"channelID", channelId},
                                            {"targetUserLogin", targetLogin}}}}),
           "removeEditor", true, std::move(onDone), std::move(onError));
}

void createRaid(const QString &sourceId, const QString &targetId, Done onDone,
                Failed onError)
{
    static const auto *mutation = R"(
        mutation ChattiCreateRaid($input: CreateRaidInput!) {
            createRaid(input: $input) { error { code } raid { id } }
        }
    )";
    const QJsonObject input{{"sourceID", sourceId}, {"targetID", targetId}};
    mutate({{"query", mutation}, {"variables", QJsonObject{{"input", input}}}},
           "createRaid", true, std::move(onDone), std::move(onError));
}

void goRaid(const QString &channelId, Done onDone, Failed onError)
{
    mutate(persisted("GoRaid",
                     "878ca88bed0c5a5f0687ad07562cffc0bf6a3136f15e5015c0f5f5f7"
                     "f367f70a",
                     {{"input", QJsonObject{{"sourceID", channelId}}}}),
           "goRaid", false, std::move(onDone), std::move(onError));
}

void cancelRaid(const QString &channelId, Done onDone, Failed onError)
{
    mutate(persisted("CancelRaid",
                     "42a2a699ac85256d72fff2471c75803f7ffbc767ba790725de5ad5d6"
                     "e0163648",
                     {{"input", QJsonObject{{"sourceID", channelId}}}}),
           "cancelRaid", false, std::move(onDone), std::move(onError));
}

namespace {

/// One page of what was done to someone, then the next, up to a limit -
/// someone with hundreds of timeouts needs no exact count
void modRecordPage(const QString &channelId, const QString &targetId,
                   const QString &cursor, int pagesLeft, ModRecord record,
                   std::function<void(ModRecord)> onRecord, Failed onError)
{
    static const auto *query = R"(
        query ChattiModRecord($channelID: ID!, $targetID: ID!, $after: Cursor) {
            viewerCardModLogs(channelID: $channelID, targetID: $targetID) {
                targetedActions(first: 100, after: $after) {
                    ... on ModLogsTargetedActionsConnection {
                        edges { cursor node { type timestamp } }
                        pageInfo { hasNextPage }
                    }
                }
            }
        }
    )";
    QJsonObject variables{{"channelID", channelId}, {"targetID", targetId}};
    if (!cursor.isEmpty())
    {
        variables.insert("after", cursor);
    }
    gqlRequest({{"query", query}, {"variables", variables}}, true)
        .onSuccess([channelId, targetId, pagesLeft, record, onRecord,
                    onError](const NetworkResult &result) mutable {
            const auto answer = firstAnswer(result.parseJsonValue());
            const auto error = errorOf(answer, {});
            if (!error.isEmpty())
            {
                onError(explain(error));
                return;
            }
            const auto actions = answer.value("data")
                                     .toObject()
                                     .value("viewerCardModLogs")
                                     .toObject()
                                     .value("targetedActions")
                                     .toObject();
            QString next;
            for (const auto &value : actions.value("edges").toArray())
            {
                const auto edge = value.toObject();
                const auto node = edge.value("node").toObject();
                next = edge.value("cursor").toString();
                // Twitch does not say its names for the kinds, so they are
                // told apart by what they contain - an UN... takes one back
                const auto type = node.value("type").toString().toUpper();
                if (type.startsWith(u"UN"))
                {
                    continue;
                }
                if (type.contains(u"TIMEOUT"))
                {
                    record.timeouts++;
                }
                else if (type.contains(u"BAN"))
                {
                    record.bans++;
                }
                else if (type.contains(u"WARN"))
                {
                    record.warnings++;
                }
                else
                {
                    continue;
                }
                const auto at = QDateTime::fromString(
                    node.value("timestamp").toString(), Qt::ISODateWithMs);
                if (at.isValid() && (!record.last.isValid() || at > record.last))
                {
                    record.last = at;
                    record.lastType = type;
                }
            }
            const bool more = actions.value("pageInfo")
                                  .toObject()
                                  .value("hasNextPage")
                                  .toBool();
            if (more && !next.isEmpty() && pagesLeft > 1)
            {
                modRecordPage(channelId, targetId, next, pagesLeft - 1, record,
                              std::move(onRecord), std::move(onError));
                return;
            }
            onRecord(record);
        })
        .onError([onError](const NetworkResult &result) {
            onError("Netzwerkfehler: " + result.formatError());
        })
        .execute();
}

}  // namespace

void modRecord(const QString &channelId, const QString &targetId,
               std::function<void(ModRecord)> onRecord, Failed onError)
{
    if (saved().accessToken.isEmpty())
    {
        onError("Nicht bei Twitch angemeldet.");
        return;
    }
    modRecordPage(channelId, targetId, {}, 5, {}, std::move(onRecord),
                  std::move(onError));
}

void modLogMessages(const QString &channelId, const QString &senderId,
                    std::function<void(std::vector<ModLogMessage>)> onMessages,
                    Failed onError)
{
    if (saved().accessToken.isEmpty())
    {
        onError("Nicht bei Twitch angemeldet.");
        return;
    }
    gqlRequest(persisted("ViewerCardModLogsMessagesBySender",
                         "eb4e9869e1bb0b3ed553e1ed657fa09f8553781093569c3a5813"
                         "ad09ee9c0776",
                         {{"channelID", channelId}, {"senderID", senderId}}),
               true)
        .onSuccess([onMessages, onError](const NetworkResult &result) {
            const auto answer = firstAnswer(result.parseJsonValue());
            const auto error = errorOf(answer, {});
            if (!error.isEmpty())
            {
                onError(explain(error));
                return;
            }
            const auto edges = answer.value("data")
                                   .toObject()
                                   .value("viewerCardModLogs")
                                   .toObject()
                                   .value("messages")
                                   .toObject()
                                   .value("edges")
                                   .toArray();
            std::vector<ModLogMessage> messages;
            for (const auto &value : edges)
            {
                const auto node = value.toObject().value("node").toObject();
                const auto sender = node.value("sender").toObject();
                ModLogMessage message{
                    .id = node.value("id").toString(),
                    .sentAt = QDateTime::fromString(
                        node.value("sentAt").toString(), Qt::ISODateWithMs),
                    .text = node.value("content")
                                .toObject()
                                .value("text")
                                .toString(),
                    .senderLogin = sender.value("login").toString(),
                    .senderDisplayName = sender.value("displayName").toString(),
                    .senderColor = sender.value("chatColor").toString(),
                    .deleted = node.value("isDeleted").toBool(false),
                    .deletedBy = node.value("lastUpdatedBy")
                                     .toObject()
                                     .value("displayName")
                                     .toString(),
                };
                if (!message.id.isEmpty() && !message.text.isEmpty())
                {
                    messages.push_back(std::move(message));
                }
            }
            std::ranges::sort(messages, [](const auto &a, const auto &b) {
                return a.sentAt < b.sentAt;
            });
            onMessages(std::move(messages));
        })
        .onError([onError](const NetworkResult &result) {
            onError("Netzwerkfehler: " + result.formatError());
        })
        .execute();
}

void modComments(const QString &channelId, const QString &targetId,
                 std::function<void(std::vector<ModComment>)> onComments,
                 Failed onError)
{
    if (saved().accessToken.isEmpty())
    {
        onError("Nicht bei Twitch angemeldet.");
        return;
    }
    static const auto *query = R"(
        query ChattiModeratorComments($channelID: ID!, $targetID: ID!) {
            viewerCardModLogs(channelID: $channelID, targetID: $targetID) {
                comments(first: 50) {
                    ... on ModLogsCommentConnection {
                        edges { node {
                            id timestamp text
                            author { login displayName chatColor }
                        } }
                    }
                    ... on ModLogsCommentsError { code }
                    __typename
                }
            }
        }
    )";
    gqlRequest({{"query", query},
                {"variables", QJsonObject{{"channelID", channelId},
                                          {"targetID", targetId}}}},
               false)
        .onSuccess([onComments, onError](const NetworkResult &result) {
            const auto answer = firstAnswer(result.parseJsonValue());
            const auto error = errorOf(answer, {});
            if (!error.isEmpty())
            {
                onError(explain(error));
                return;
            }
            const auto comments = answer.value("data")
                                      .toObject()
                                      .value("viewerCardModLogs")
                                      .toObject()
                                      .value("comments")
                                      .toObject();
            if (comments.value("__typename").toString().endsWith("Error"))
            {
                onError(explain(comments.value("code").toString(
                    QStringLiteral("Twitch gibt die Kommentare nicht "
                                   "heraus."))));
                return;
            }
            std::vector<ModComment> found;
            for (const auto &value : comments.value("edges").toArray())
            {
                const auto node = value.toObject().value("node").toObject();
                const auto author = node.value("author").toObject();
                ModComment comment{
                    .id = node.value("id").toString(),
                    .time = QDateTime::fromString(
                        node.value("timestamp").toString(), Qt::ISODateWithMs),
                    .text = node.value("text").toString(),
                    .authorLogin = author.value("login").toString(),
                    .authorDisplayName = author.value("displayName").toString(),
                    .authorColor = author.value("chatColor").toString(),
                };
                if (!comment.id.isEmpty())
                {
                    found.push_back(std::move(comment));
                }
            }
            std::ranges::sort(found, [](const auto &a, const auto &b) {
                return a.time < b.time;
            });
            onComments(std::move(found));
        })
        .onError([onError](const NetworkResult &result) {
            onError("Netzwerkfehler: " + result.formatError());
        })
        .execute();
}

void addModComment(const QString &channelId, const QString &targetId,
                   const QString &text, Done onDone, Failed onError)
{
    static const auto *mutation = R"(
        mutation ChattiCreateModeratorComment(
            $input: CreateModeratorCommentInput!
        ) {
            createModeratorComment(input: $input) { comment { id } }
        }
    )";
    const QJsonObject input{
        {"channelID", channelId},
        {"targetID", targetId},
        {"text", text},
        {"isShareable", false},
    };
    mutate({{"query", mutation}, {"variables", QJsonObject{{"input", input}}}},
           "createModeratorComment", false, std::move(onDone),
           std::move(onError));
}

void subEmotes(const QString &channelId,
               std::function<void(std::vector<SubEmote>)> onEmotes,
               Failed onError)
{
    if (saved().accessToken.isEmpty())
    {
        onError("Nicht bei Twitch angemeldet.");
        return;
    }
    gqlRequest(persisted("EmotePicker_EmotePicker_UserSubscriptionProducts",
                         "511bebfb513d0127d24a7fe49aa2b7717306a611e1f4269a93e0"
                         "cc76e8a65a81",
                         {{"channelOwnerID", channelId}}),
               true)
        .onSuccess([onEmotes, onError](const NetworkResult &result) {
            const auto answer = firstAnswer(result.parseJsonValue());
            const auto error = errorOf(answer, {});
            if (!error.isEmpty())
            {
                onError(explain(error));
                return;
            }
            std::vector<SubEmote> emotes;
            QSet<QString> seen;
            const auto products = answer.value("data")
                                      .toObject()
                                      .value("user")
                                      .toObject()
                                      .value("subscriptionProducts")
                                      .toArray();
            for (const auto &product : products)
            {
                for (const auto &value :
                     product.toObject().value("emotes").toArray())
                {
                    const auto emote = value.toObject();
                    SubEmote found{
                        .id = emote.value("id").toString(),
                        .token = emote.value("token").toString(),
                    };
                    if (found.id.isEmpty() || found.token.isEmpty() ||
                        seen.contains(found.id))
                    {
                        continue;
                    }
                    seen.insert(found.id);
                    emotes.push_back(std::move(found));
                }
            }
            onEmotes(std::move(emotes));
        })
        .onError([onError](const NetworkResult &result) {
            onError("Netzwerkfehler: " + result.formatError());
        })
        .execute();
}

void gifPicker(const QString &channelId, std::function<void(GifPicker)> onPicker,
               Failed onError)
{
    if (saved().accessToken.isEmpty())
    {
        onError("Nicht bei Twitch angemeldet.");
        return;
    }
    static const auto *query = R"(
        query ChattiGifPickerConfig($channelID: ID!) {
            gifPickerConfig(channelID: $channelID) {
                isEnabled isAllowlisted apiKey contentRating
            }
        }
    )";
    gqlRequest({{"query", query},
                {"variables", QJsonObject{{"channelID", channelId}}}},
               true)
        .onSuccess([onPicker, onError](const NetworkResult &result) {
            const auto answer = firstAnswer(result.parseJsonValue());
            const auto error = errorOf(answer, {});
            if (!error.isEmpty())
            {
                onError(explain(error));
                return;
            }
            const auto config = answer.value("data")
                                    .toObject()
                                    .value("gifPickerConfig")
                                    .toObject();
            if (!config.value("isEnabled").toBool() ||
                !config.value("isAllowlisted").toBool())
            {
                onError("In diesem Kanal gibt es keine GIFs.");
                return;
            }
            const auto key = config.value("apiKey").toString();
            if (key.isEmpty())
            {
                onError("Twitch hat keinen Schlüssel für die GIF-Suche "
                        "geschickt. Versuch es gleich noch einmal.");
                return;
            }
            // Twitch names the rating its own way; GIPHY wants its words
            const auto rating = config.value("contentRating").toString();
            onPicker({
                .apiKey = key,
                .rating = rating == "PG_13"  ? QStringLiteral("pg-13")
                          : rating == "G_PG" ? QStringLiteral("pg")
                                             : QStringLiteral("g"),
            });
        })
        .onError([onError](const NetworkResult &result) {
            onError(result.status() == 401
                        ? QStringLiteral("Die Anmeldung bei Twitch ist "
                                         "abgelaufen.")
                        : "Netzwerkfehler: " + result.formatError());
        })
        .execute();
}

void sendGif(const QString &channelId, const QString &gifId,
             const QString &gifUrl, const QString &searchTerm,
             std::function<void(GifSent)> onDone)
{
    if (saved().accessToken.isEmpty())
    {
        onDone({.error = "Nicht bei Twitch angemeldet."});
        return;
    }
    static const auto *mutation = R"(
        mutation ChattiSendGifMessage($input: SendGifMessageInput!) {
            sendGifMessage(input: $input) {
                error secondsUntilCanSend message { id }
            }
        }
    )";
    QJsonObject input{
        {"channelID", channelId},
        {"gifID", gifId},
        {"gifURL", gifUrl},
    };
    if (!searchTerm.isEmpty())
    {
        input.insert("searchTerm", searchTerm);
    }
    gqlRequest({{"query", mutation},
                {"variables", QJsonObject{{"input", input}}}},
               true)
        .onSuccess([onDone](const NetworkResult &result) {
            const auto answer = firstAnswer(result.parseJsonValue());
            const auto error = errorOf(answer, {});
            if (!error.isEmpty())
            {
                onDone({.error = explain(error)});
                return;
            }
            const auto sent = answer.value("data")
                                  .toObject()
                                  .value("sendGifMessage")
                                  .toObject();
            const auto wait = sent.value("secondsUntilCanSend").toDouble();
            const int cooldown =
                std::isfinite(wait)
                    ? int(std::ceil(std::clamp(wait, 0.0, 86400.0)))
                    : 0;
            const auto refused = sent.value("error").toString();
            if (refused.isEmpty() &&
                !sent.value("message").toObject().value("id").toString().isEmpty())
            {
                onDone({.sent = true, .cooldownSeconds = cooldown});
                return;
            }
            qCWarning(chatterinoTwitch) << "sendGifMessage refused:" << refused;
            // What Twitch says back is a code; this is what it means
            QString why;
            if (cooldown > 0)
            {
                why = QStringLiteral("Zwischen zwei GIFs musst du kurz warten.");
            }
            else if (refused == "TEMPORARILY_UNAVAILABLE")
            {
                why = QStringLiteral(
                    "GIFs gehen bei Twitch gerade nicht. Versuch es später.");
            }
            else
            {
                why = QStringLiteral(
                    "Twitch hat das GIF nicht angenommen. GIFs senden dürfen "
                    "nur Tier-2- und Tier-3-Subs, und der Chat darf es nicht "
                    "gerade verbieten (etwa Emote-only).");
            }
            onDone({.error = why, .cooldownSeconds = cooldown});
        })
        .onError([onDone](const NetworkResult &result) {
            onDone({.error = result.status() == 401
                                 ? QStringLiteral("Die Anmeldung bei Twitch "
                                                  "ist abgelaufen.")
                                 : QStringLiteral(
                                       "Unklar, ob das GIF angekommen ist - "
                                       "schau in den Chat, bevor du es noch "
                                       "einmal schickst.")});
        })
        .execute();
}

void assignLeadMod(const QString &channelId, const QString &targetId,
                   Done onDone, Failed onError)
{
    mutate(persisted("AssignChannelRole",
                     "2d373c90d0d0e6d4fe771bc6136febe6a148eb3d5700d2a0575883a0"
                     "43fbd581",
                     {{"input", QJsonObject{{"channelID", channelId},
                                            {"targetUserID", targetId},
                                            {"roleID", "lead_mod"}}}}),
           "assignChannelRole", true, std::move(onDone), std::move(onError));
}

void unassignLeadMod(const QString &channelId, const QString &targetId,
                     Done onDone, Failed onError)
{
    mutate(persisted("UnassignChannelRole",
                     "5edbf17877acdb91e65243b5148cfd15b98adc6d8f980492dcde9a7f"
                     "2e8255e2",
                     {{"input", QJsonObject{{"channelID", channelId},
                                            {"targetUserID", targetId},
                                            {"roleID", "lead_mod"}}}}),
           "unassignChannelRole", true, std::move(onDone), std::move(onError));
}

void deleteModComment(const QString &channelId, const QString &commentId,
                      Done onDone, Failed onError)
{
    static const auto *mutation = R"(
        mutation ChattiDeleteModeratorComment(
            $input: DeleteModeratorCommentInput!
        ) {
            deleteModeratorComment(input: $input) { comment { id } }
        }
    )";
    const QJsonObject input{
        {"ID", commentId},
        {"channelID", channelId},
    };
    mutate({{"query", mutation}, {"variables", QJsonObject{{"input", input}}}},
           "deleteModeratorComment", false, std::move(onDone),
           std::move(onError));
}

namespace {

/// The words of one part of a log line, as Twitch hands them in pieces
QJsonArray fragmentsOf(const QJsonObject &node, const char *field)
{
    const auto part = node.value(field).toObject();
    auto fragments = part.value("localizedStringFragments").toArray();
    if (fragments.isEmpty())
    {
        fragments = part.value("fragments").toArray();
    }
    return fragments;
}

QString wordOf(const QJsonObject &token)
{
    for (const auto *key : {"text", "localizedText", "displayName", "login"})
    {
        const auto word = token.value(key).toString();
        if (!word.isEmpty())
        {
            return word;
        }
    }
    return {};
}

QString textOf(const QJsonArray &fragments)
{
    QString text;
    for (const auto &value : fragments)
    {
        const auto fragment = value.toObject();
        auto word = wordOf(fragment.value("token").toObject());
        if (word.isEmpty())
        {
            word = fragment.value("text").toString();
        }
        text += word;
    }
    return text.simplified();
}

/// The people named in a part, in order
QStringList peopleIn(const QJsonArray &fragments)
{
    QStringList people;
    for (const auto &value : fragments)
    {
        const auto token = value.toObject().value("token").toObject();
        const auto login = token.value("login").toString();
        const auto name = token.value("displayName").toString();
        if (!login.isEmpty() || !name.isEmpty() ||
            token.value("__typename").toString() == "User")
        {
            const auto who = name.isEmpty() ? (login.isEmpty() ? wordOf(token)
                                                               : login)
                                            : name;
            if (!who.isEmpty())
            {
                people.push_back(who);
            }
        }
    }
    return people;
}

QString kindOf(const QString &category, const QString &icon,
               const QString &text)
{
    const auto cat = category.toUpper();
    const auto ico = icon.toUpper();
    const auto lower = text.toLower();
    if (ico == "BAN" || ico == "UNBAN" || cat.contains("BANS_AND_UNBANS"))
    {
        return ico == "UNBAN" || lower.contains("unban")
                   ? QStringLiteral("unban")
                   : QStringLiteral("ban");
    }
    if (ico == "TIMEOUT" || ico == "UNTIMEOUT" ||
        cat.contains("TIMEOUTS_AND_UNTIMEOUTS"))
    {
        return ico == "UNTIMEOUT" || lower.contains("untimeout") ||
                       lower.contains("timeout removed")
                   ? QStringLiteral("untimeout")
                   : QStringLiteral("timeout");
    }
    if (cat.contains("DELETE") || ico.contains("DELETE") ||
        lower.contains("deleted"))
    {
        return QStringLiteral("delete");
    }
    return QStringLiteral("other");
}

}  // namespace

void modActions(const QString &channelId, const QString &cursor,
                std::function<void(std::vector<ModAction>, QString next)>
                    onPage,
                Failed onError)
{
    if (saved().accessToken.isEmpty())
    {
        onError("Nicht bei Twitch angemeldet.");
        return;
    }
    gqlRequest(persisted("ModActionsList",
                         "f09041ba19fdd3d0ceb6e9b9163d5d903eddd625e1b156e8af6d"
                         "eb207ed3e77e",
                         {{"channelID", channelId},
                          {"after", cursor.isEmpty() ? QJsonValue()
                                                     : QJsonValue(cursor)}}),
               true)
        .onSuccess([onPage, onError](const NetworkResult &result) {
            const auto answer = firstAnswer(result.parseJsonValue());
            const auto error = errorOf(answer, {});
            if (!error.isEmpty())
            {
                onError(explain(error));
                return;
            }
            const auto logs = answer.value("data")
                                  .toObject()
                                  .value("channel")
                                  .toObject()
                                  .value("moderationActionLogs")
                                  .toObject();
            if (logs.isEmpty())
            {
                onError("Twitch gibt das Mod-Log dieses Kanals nicht heraus - "
                        "bist du hier Mod?");
                return;
            }
            std::vector<ModAction> actions;
            QString next;
            for (const auto &value : logs.value("edges").toArray())
            {
                const auto edge = value.toObject();
                const auto node = edge.value("node").toObject();
                const auto content = fragmentsOf(node, "content");
                const auto title = fragmentsOf(node, "title");
                ModAction action{
                    .id = node.value("id").toString(),
                    .time = QDateTime::fromString(
                        node.value("createdAt").toString(), Qt::ISODateWithMs),
                    .text = textOf(content),
                };
                if (action.text.isEmpty())
                {
                    action.text = textOf(fragmentsOf(node, "contentBody"));
                }
                if (action.text.isEmpty())
                {
                    action.text = textOf(title);
                }
                action.kind = kindOf(node.value("filterCategoryID").toString(),
                                     node.value("icon").toString(),
                                     action.text);
                // Whom it was about stands in the title, who did it in the
                // line after "by" - or as the one the entry belongs to
                const auto targets = peopleIn(title);
                action.target = targets.value(0);
                for (const auto &who : peopleIn(content))
                {
                    if (who.compare(action.target, Qt::CaseInsensitive) != 0)
                    {
                        action.moderator = who;
                        break;
                    }
                }
                // Your own entries Twitch writes as "You ..." - no name in them
                if (action.moderator.isEmpty() &&
                    (action.text.startsWith("You ", Qt::CaseInsensitive) ||
                     action.text.startsWith("Du ", Qt::CaseInsensitive)))
                {
                    if (const auto me = currentLogin())
                    {
                        action.moderator = me->login;
                    }
                }
                if (action.moderator.isEmpty())
                {
                    const auto user = node.value("user").toObject();
                    const auto name = user.value("displayName").toString(
                        user.value("login").toString());
                    if (name.compare(action.target, Qt::CaseInsensitive) != 0)
                    {
                        action.moderator = name;
                    }
                }
                next = edge.value("cursor").toString();
                actions.push_back(std::move(action));
            }
            const bool more = logs.value("pageInfo")
                                  .toObject()
                                  .value("hasNextPage")
                                  .toBool(!next.isEmpty());
            onPage(std::move(actions), more ? next : QString());
        })
        .onError([onError](const NetworkResult &result) {
            onError("Netzwerkfehler: " + result.formatError());
        })
        .execute();
}

void isEditor(const QString &channelLogin, std::function<void(bool)> onDone,
              Failed onError)
{
    if (saved().accessToken.isEmpty())
    {
        onError("Nicht bei Twitch angemeldet.");
        return;
    }
    static const auto *query = R"(
        query ChattiIsChannelEditor($login: String!) {
            user(login: $login) { id self { isEditor } }
        }
    )";
    gqlRequest({{"query", query},
                {"variables", QJsonObject{{"login", channelLogin}}}},
               true)
        .onSuccess([onDone, onError](const NetworkResult &result) {
            const auto answer = firstAnswer(result.parseJsonValue());
            const auto error = errorOf(answer, {});
            if (!error.isEmpty())
            {
                onError(explain(error));
                return;
            }
            onDone(answer.value("data")
                       .toObject()
                       .value("user")
                       .toObject()
                       .value("self")
                       .toObject()
                       .value("isEditor")
                       .toBool());
        })
        .onError([onError](const NetworkResult &result) {
            onError("Netzwerkfehler: " + result.formatError());
        })
        .execute();
}

void updateBroadcast(const QString &channelId, const QString &title,
                     const QString &gameId, const QString &gameName,
                     const QString &language, Done onDone, Failed onError)
{
    static const auto *mutation = R"(
        mutation ChattiUpdateBroadcastSettings(
            $input: UpdateBroadcastSettingsInput!
        ) {
            updateBroadcastSettings(input: $input) {
                broadcastSettings { id title }
                error
            }
        }
    )";
    QJsonObject input{
        {"userID", channelId},
        {"status", title},
        {"broadcasterLanguage", language.isEmpty() ? QStringLiteral("de")
                                                   : language},
    };
    if (!gameId.isEmpty())
    {
        input.insert("categoryID", gameId);
        input.insert("game", gameName);
    }
    mutate({{"query", mutation}, {"variables", QJsonObject{{"input", input}}}},
           "updateBroadcastSettings", true, std::move(onDone),
           std::move(onError));
}

void startAd(const QString &channelId, int seconds, Done onDone,
             Failed onError)
{
    static const auto *mutation = R"(
        mutation ChattiStartAd($input: StartAdInput!) {
            startAd(input: $input) {
                adSession { id lengthSeconds }
                error { code retryAfterSeconds }
            }
        }
    )";
    const QJsonObject input{
        {"channelID", channelId},
        {"lengthSeconds", seconds},
        {"trigger", "QUICK_ACTION"},
        {"commercialID",
         QUuid::createUuid().toString(QUuid::Id128).toLower()},
    };
    mutate({{"query", mutation}, {"variables", QJsonObject{{"input", input}}}},
           "startAd", true, std::move(onDone), std::move(onError));
}

void watchStreak(const QString &channelLogin,
                 std::function<void(WatchStreak)> onDone, Failed onError)
{
    if (saved().accessToken.isEmpty())
    {
        onError("Nicht bei Twitch angemeldet.");
        return;
    }
    static const auto *query = R"(
        query ChattiWatchStreak($login: String!) {
            user(login: $login) {
                id
                stream { id }
                channel {
                    self {
                        viewerMilestones { id value category state }
                        watchStreakMilestone { expiresAt }
                    }
                }
            }
        }
    )";
    gqlRequest({{"query", query},
                {"variables", QJsonObject{{"login", channelLogin}}}},
               true)
        .onSuccess([onDone, onError](const NetworkResult &result) {
            const auto answer = firstAnswer(result.parseJsonValue());
            const auto error = errorOf(answer, {});
            if (!error.isEmpty())
            {
                onError(explain(error));
                return;
            }
            const auto user =
                answer.value("data").toObject().value("user").toObject();
            const auto self = user.value("channel")
                                  .toObject()
                                  .value("self")
                                  .toObject();
            WatchStreak streak;
            streak.liveStreamId =
                user.value("stream").toObject().value("id").toString();
            streak.channelId = user.value("id").toString();

            // A list of milestones, or one - the watch streak among them
            const auto milestones = self.value("viewerMilestones");
            QJsonArray all = milestones.isArray()
                                 ? milestones.toArray()
                                 : QJsonArray{milestones.toObject()};
            for (const auto &value : all)
            {
                const auto milestone = value.toObject();
                const auto category = milestone.value("category").toString();
                if (all.size() > 1 &&
                    !category.contains("WATCH", Qt::CaseInsensitive) &&
                    !category.contains("STREAK", Qt::CaseInsensitive))
                {
                    continue;
                }
                streak.value = milestone.value("value").toVariant().toInt();
                streak.milestoneId = milestone.value("id").toString();
                streak.state = milestone.value("state").toString();
                // Lapsed, ended, reset - whatever word Twitch uses for a
                // streak that no longer counts
                const auto state = streak.state.toUpper();
                for (const auto *gone : {"EXPIRE", "INACTIVE", "BROKEN",
                                         "LOST", "END", "RESET", "NONE",
                                         "LAPSE", "MISSED", "OVER"})
                {
                    if (state.contains(QLatin1String(gone)))
                    {
                        streak.active = false;
                    }
                }
                break;
            }
            streak.shareUntil = QDateTime::fromString(
                self.value("watchStreakMilestone")
                    .toObject()
                    .value("expiresAt")
                    .toString(),
                Qt::ISODate);
            onDone(streak);
        })
        .onError([onError](const NetworkResult &result) {
            onError("Netzwerkfehler: " + result.formatError());
        })
        .execute();
}

void banStatuses(const QStringList &channelIds, const QString &userId,
                 std::function<void(std::vector<BanStatus>)> onDone,
                 Failed onError)
{
    if (saved().accessToken.isEmpty())
    {
        onError("Nicht bei Twitch angemeldet.");
        return;
    }
    // Ids are numbers - anything else would not belong in the query
    const auto isId = [](const QString &id) {
        return !id.isEmpty() && std::ranges::all_of(id, [](QChar c) {
                   return c.isDigit();
               });
    };
    if (!isId(userId))
    {
        onDone({});
        return;
    }
    QStringList ids;
    for (const auto &id : channelIds)
    {
        if (isId(id) && !ids.contains(id))
        {
            ids.append(id);
        }
    }
    if (ids.isEmpty())
    {
        onDone({});
        return;
    }

    // One question for many channels, each under a name of its own; a
    // channel Twitch will not answer for spoils only its own part
    constexpr int PER_QUERY = 25;
    const auto found = std::make_shared<std::vector<BanStatus>>();
    const auto left = std::make_shared<int>(
        int((ids.size() + PER_QUERY - 1) / PER_QUERY));
    const auto anyAnswer = std::make_shared<bool>(false);
    const auto lastError = std::make_shared<QString>();
    const auto finish = [found, left, anyAnswer, lastError, onDone,
                         onError] {
        if (--*left > 0)
        {
            return;
        }
        if (!*anyAnswer && !lastError->isEmpty())
        {
            onError(*lastError);
            return;
        }
        onDone(*found);
    };

    for (qsizetype start = 0; start < ids.size(); start += PER_QUERY)
    {
        const auto part = ids.mid(start, PER_QUERY);
        QString query = QStringLiteral("query ChattiBanStatuses {");
        for (qsizetype i = 0; i < part.size(); ++i)
        {
            query += QStringLiteral(
                         " c%1: chatRoomBanStatus(channelID: \"%2\", "
                         "userID: \"%3\") { createdAt expiresAt isPermanent "
                         "reason moderator { login displayName } }")
                         .arg(i)
                         .arg(part[i], userId);
        }
        query += QStringLiteral(" }");
        gqlRequest({{"query", query}}, true)
            .onSuccess([part, found, anyAnswer, lastError,
                        finish](const NetworkResult &result) {
                const auto answer = firstAnswer(result.parseJsonValue());
                const auto data = answer.value("data").toObject();
                if (data.isEmpty())
                {
                    *lastError = explain(errorOf(answer, {}));
                }
                else
                {
                    *anyAnswer = true;
                }
                for (qsizetype i = 0; i < part.size(); ++i)
                {
                    const auto ban =
                        data.value(QStringLiteral("c%1").arg(i)).toObject();
                    if (ban.isEmpty())
                    {
                        continue;
                    }
                    const auto moderator = ban.value("moderator").toObject();
                    found->push_back({
                        .channelId = part[i],
                        .createdAt = QDateTime::fromString(
                            ban.value("createdAt").toString(), Qt::ISODate),
                        .expiresAt = QDateTime::fromString(
                            ban.value("expiresAt").toString(), Qt::ISODate),
                        .permanent = ban.value("isPermanent").toBool(),
                        .reason = ban.value("reason").toString(),
                        .moderator = moderator.value("displayName").toString(
                            moderator.value("login").toString()),
                    });
                }
                finish();
            })
            .onError([lastError, finish](const NetworkResult &result) {
                *lastError = "Netzwerkfehler: " + result.formatError();
                finish();
            })
            .execute();
    }
}

void shareWatchStreak(const QString &channelId, const QString &milestoneId,
                      Done onDone, Failed onError)
{
    // Field names found by asking Twitch's validation without a login
    static const auto *mutation = R"(
        mutation ChattiShareViewerMilestone(
            $input: ShareViewerMilestoneInput!
        ) {
            shareViewerMilestone(input: $input) { error { code } }
        }
    )";
    const QJsonObject input{
        {"channelID", channelId},
        {"milestoneID", milestoneId},
    };
    mutate({{"query", mutation}, {"variables", QJsonObject{{"input", input}}}},
           "shareViewerMilestone", true, std::move(onDone),
           std::move(onError));
}

void adSchedule(const QString &channelLogin,
                std::function<void(AdSchedule)> onDone, Failed onError)
{
    if (saved().accessToken.isEmpty())
    {
        onError("Nicht bei Twitch angemeldet.");
        return;
    }
    static const auto *query = R"(
        query ChattiAdSchedule($login: String!) {
            user(login: $login) {
                adProperties {
                    density {
                        isAdScheduleEnabled
                        interval { desiredSeconds minSeconds maxSeconds }
                        duration { desiredSeconds minSeconds maxSeconds }
                        snooze { currentAmount maxAmount refreshAt durationSeconds }
                        adSchedule { durationSeconds runAtTime }
                    }
                }
            }
        }
    )";
    gqlRequest({{"query", query},
                {"variables", QJsonObject{{"login", channelLogin}}}},
               true)
        .onSuccess([onDone, onError](const NetworkResult &result) {
            const auto answer = firstAnswer(result.parseJsonValue());
            const auto error = errorOf(answer, {});
            if (!error.isEmpty())
            {
                onError(explain(error));
                return;
            }
            const auto density = answer.value("data")
                                     .toObject()
                                     .value("user")
                                     .toObject()
                                     .value("adProperties")
                                     .toObject()
                                     .value("density")
                                     .toObject();
            if (density.isEmpty())
            {
                onError("Twitch zeigt den Werbeplan nur dem Streamer und "
                        "Editoren.");
                return;
            }
            const auto config = [&density](const char *key) {
                return density.value(key).toObject();
            };
            AdSchedule plan{
                .enabled = density.value("isAdScheduleEnabled").toBool(),
                .durationSeconds = config("duration").value("desiredSeconds").toInt(),
                .durationMin = config("duration").value("minSeconds").toInt(),
                .durationMax = config("duration").value("maxSeconds").toInt(),
                .intervalSeconds = config("interval").value("desiredSeconds").toInt(),
                .intervalMin = config("interval").value("minSeconds").toInt(),
                .intervalMax = config("interval").value("maxSeconds").toInt(),
                .snoozesLeft = config("snooze").value("currentAmount").toInt(),
                .snoozesMax = config("snooze").value("maxAmount").toInt(),
                .snoozeSeconds = config("snooze").value("durationSeconds").toInt(),
                .snoozeRefill = QDateTime::fromString(
                    config("snooze").value("refreshAt").toString(), Qt::ISODate),
            };
            for (const auto &value : density.value("adSchedule").toArray())
            {
                const auto slot = value.toObject();
                const auto when = QDateTime::fromString(
                    slot.value("runAtTime").toString(), Qt::ISODate);
                if (when.isValid() &&
                    when > QDateTime::currentDateTimeUtc() &&
                    (!plan.nextAd.isValid() || when < plan.nextAd))
                {
                    plan.nextAd = when;
                    plan.nextAdSeconds = slot.value("durationSeconds").toInt();
                }
            }
            onDone(plan);
        })
        .onError([onError](const NetworkResult &result) {
            onError("Netzwerkfehler: " + result.formatError());
        })
        .execute();
}

void setAdSchedule(const QString &channelId, bool enabled,
                   int durationSeconds, int intervalSeconds, Done onDone,
                   Failed onError)
{
    static const auto *mutation = R"(
        mutation ChattiSetChannelAdSchedule($input: SetChannelAdScheduleInput!) {
            setChannelAdSchedule(input: $input) { targetChannelID }
        }
    )";
    const QJsonObject input{
        {"targetChannelID", channelId},
        {"isAdScheduleEnabled", enabled},
        {"scheduledAdDurationPreferenceSeconds", durationSeconds},
        {"scheduledAdIntervalPreferenceSeconds", intervalSeconds},
    };
    mutate({{"query", mutation}, {"variables", QJsonObject{{"input", input}}}},
           "setChannelAdSchedule", true, std::move(onDone), std::move(onError));
}

void snoozeAd(const QString &channelId, Done onDone, Failed onError)
{
    static const auto *mutation = R"(
        mutation ChattiSnoozeAd($input: SnoozeAdInput!) {
            snoozeAd(input: $input) { status }
        }
    )";
    // SUCCESS or ERROR, as a plain word - ERROR is turned into a message
    gqlRequest({{"query", mutation},
                {"variables",
                 QJsonObject{{"input",
                              QJsonObject{{"targetChannelID", channelId}}}}}},
               true)
        .onSuccess([onDone, onError](const NetworkResult &result) {
            const auto answer = firstAnswer(result.parseJsonValue());
            const auto error = errorOf(answer, {});
            if (!error.isEmpty())
            {
                onError(explain(error));
                return;
            }
            const auto status = answer.value("data")
                                    .toObject()
                                    .value("snoozeAd")
                                    .toObject()
                                    .value("status")
                                    .toString();
            if (status != "SUCCESS")
            {
                onError("Twitch hat die Werbung nicht verschoben - keine "
                        "Snoozes mehr übrig?");
                return;
            }
            onDone();
        })
        .onError([onError](const NetworkResult &result) {
            onError("Netzwerkfehler: " + result.formatError());
        })
        .execute();
}

void clipRules(const QString &channelLogin,
               std::function<void(ClipRules)> onDone, Failed onError)
{
    static const auto *query = R"(
        query ChattiClipRules($login: String!) {
            user(login: $login) {
                channel {
                    clipsSettings {
                        isClipsCreationEnabled
                        creationRestrictedTo { isFollower isSubscriber }
                        creationRestrictionOptions { followingLengthMinutes }
                    }
                }
            }
        }
    )";
    // Public - asked without a login, so it works for everyone
    NetworkRequest(QUrl(GQL_URL), NetworkRequestType::Post)
        .timeout(TIMEOUT_MS)
        .header("Client-Id", WEB_CLIENT_ID)
        .json(QJsonObject{{"query", query},
                          {"variables", QJsonObject{{"login", channelLogin}}}})
        .onSuccess([onDone, onError](const NetworkResult &result) {
            const auto settings = result.parseJson()
                                      .value("data")
                                      .toObject()
                                      .value("user")
                                      .toObject()
                                      .value("channel")
                                      .toObject()
                                      .value("clipsSettings")
                                      .toObject();
            if (settings.isEmpty())
            {
                onError("Twitch nennt die Clip-Einstellung nicht.");
                return;
            }
            ClipRules rules;
            rules.enabled = settings.value("isClipsCreationEnabled").toBool(true);
            const auto restricted =
                settings.value("creationRestrictedTo").toObject();
            if (!restricted.isEmpty())
            {
                rules.followers = restricted.value("isFollower").toBool();
                rules.subscribers = restricted.value("isSubscriber").toBool();
                rules.everyone = !rules.followers && !rules.subscribers;
            }
            rules.followMinutes = std::max(
                0, settings.value("creationRestrictionOptions")
                       .toObject()
                       .value("followingLengthMinutes")
                       .toInt());
            onDone(rules);
        })
        .onError([onError](const NetworkResult &result) {
            onError("Netzwerkfehler: " + result.formatError());
        })
        .execute();
}

namespace {

std::vector<Drop> dropsOfChannel(const QJsonObject &data)
{
    std::vector<Drop> drops;
    for (const auto &value : data.value("channel")
                                 .toObject()
                                 .value("viewerDropCampaigns")
                                 .toArray())
    {
        const auto campaign = value.toObject();
        for (const auto &dropValue : campaign.value("timeBasedDrops").toArray())
        {
            const auto drop = dropValue.toObject();
            const auto self = drop.value("self").toObject();
            const auto benefit = drop.value("benefitEdges")
                                     .toArray()
                                     .at(0)
                                     .toObject()
                                     .value("benefit")
                                     .toObject();
            // The drop's own name says which of several alike rewards it
            // is - "Sub 2 Emote" - the reward's often not
            auto name = drop.value("name").toString();
            if (name.isEmpty())
            {
                name = benefit.value("name").toString();
            }
            drops.push_back({
                .campaignId = campaign.value("id").toString(),
                .dropId = drop.value("id").toString(),
                .campaignImageUrl = campaign.value("imageURL").toString(),
                .benefitId = benefit.value("id").toString(),
                .campaign = campaign.value("name").toString(),
                .game = campaign.value("game")
                            .toObject()
                            .value("displayName")
                            .toString(),
                .name = name,
                .imageUrl = benefit.value("imageAssetURL").toString(),
                .required = drop.value("requiredMinutesWatched").toInt(),
                .watched = self.value("currentMinutesWatched").toInt(),
                .requiredSubs = drop.value("requiredSubs").toInt(),
                .subs = self.value("currentSubs").toInt(),
                .instanceId = self.value("dropInstanceID").toString(),
                .claimed = self.value("isClaimed").toBool(),
                .endsAt = QDateTime::fromString(
                    campaign.value("endAt").toString(), Qt::ISODate),
            });
        }
    }
    return drops;
}

void publicChannelDrops(const QString &channelLogin,
                        std::function<void(std::vector<Drop>, bool)> onDone,
                        Failed onError)
{
    static const auto *query = R"(
        query ChattiChannelDrops($login: String!) {
            channel(name: $login) {
                viewerDropCampaigns {
                    id name endAt imageURL game { displayName }
                    timeBasedDrops {
                        id name requiredMinutesWatched requiredSubs
                        benefitEdges { benefit { id name imageAssetURL } }
                    }
                }
            }
        }
    )";
    NetworkRequest(QUrl(GQL_URL), NetworkRequestType::Post)
        .timeout(TIMEOUT_MS)
        .header("Client-Id", WEB_CLIENT_ID)
        .json(QJsonObject{{"query", query},
                          {"variables", QJsonObject{{"login", channelLogin}}}})
        .onSuccess([onDone](const NetworkResult &result) {
            onDone(dropsOfChannel(
                       result.parseJson().value("data").toObject()),
                   false);
        })
        .onError([onError](const NetworkResult &result) {
            onError("Netzwerkfehler: " + result.formatError());
        })
        .execute();
}

}  // namespace

void channelDrops(const QString &channelLogin,
                  std::function<void(std::vector<Drop>, bool)> onDone,
                  Failed onError)
{
    if (saved().accessToken.isEmpty())
    {
        publicChannelDrops(channelLogin, std::move(onDone), std::move(onError));
        return;
    }
    // Logged in, the same question also says how far you are with each -
    // watched, subs gifted, taken - straight from Twitch
    static const auto *query = R"(
        query ChattiMyChannelDrops($login: String!) {
            channel(name: $login) {
                viewerDropCampaigns {
                    id name endAt imageURL game { displayName }
                    timeBasedDrops {
                        id name requiredMinutesWatched requiredSubs
                        benefitEdges { benefit { id name imageAssetURL } }
                        self {
                            currentMinutesWatched currentSubs
                            dropInstanceID isClaimed
                        }
                    }
                }
            }
        }
    )";
    gqlRequest({{"query", query},
                {"variables", QJsonObject{{"login", channelLogin}}}},
               true)
        .onSuccess([channelLogin, onDone, onError](const NetworkResult &result) {
            const auto answer = firstAnswer(result.parseJsonValue());
            const auto data = answer.value("data").toObject();
            if (data.value("channel").isObject())
            {
                onDone(dropsOfChannel(data), true);
                return;
            }
            qCWarning(chatterinoTwitch)
                << "Own channel drops failed:" << errorOf(answer, {});
            publicChannelDrops(channelLogin, onDone, onError);
        })
        .onError([channelLogin, onDone, onError](const NetworkResult &) {
            publicChannelDrops(channelLogin, onDone, onError);
        })
        .execute();
}

void applyInventory(std::vector<Drop> &drops, const DropInventory &mine)
{
    // The same drop where you work on its campaign
    QHash<QString, const Drop *> byId;
    for (const auto &drop : mine.inProgress)
    {
        byId.insert(drop.dropId, &drop);
    }
    for (auto &drop : drops)
    {
        if (const auto *own = byId.value(drop.dropId))
        {
            drop.watched = std::max(drop.watched, own->watched);
            drop.subs = std::max(drop.subs, own->subs);
            if (drop.instanceId.isEmpty())
            {
                drop.instanceId = own->instanceId;
            }
            drop.claimed = drop.claimed || own->claimed;
        }
    }

    // Subs count for the whole campaign - three gifted reach every drop
    // that needs three or fewer
    QHash<QString, int> campaignSubs;
    for (const auto &drop : drops)
    {
        auto &most = campaignSubs[drop.campaignId];
        most = std::max(most, drop.subs);
    }
    for (auto &drop : drops)
    {
        drop.subs = std::max(drop.subs, campaignSubs.value(drop.campaignId));
    }

    // Rewards you already got - a campaign gone from your list once done
    // leaves them behind. Alike rewards share an id, so the cheapest ones
    // of that kind count as the ones got.
    QHash<QString, std::vector<Drop *>> byReward;
    for (auto &drop : drops)
    {
        if (!drop.benefitId.isEmpty())
        {
            byReward[drop.benefitId].push_back(&drop);
        }
    }
    for (auto it = byReward.begin(); it != byReward.end(); ++it)
    {
        auto got = mine.awarded.value(it.key());
        if (got <= 0)
        {
            continue;
        }
        auto &same = it.value();
        std::ranges::stable_sort(same, [](const Drop *a, const Drop *b) {
            return std::pair(a->requiredSubs, a->required) <
                   std::pair(b->requiredSubs, b->required);
        });
        for (auto *drop : same)
        {
            if (got <= 0)
            {
                break;
            }
            drop->claimed = true;
            got--;
        }
    }
}

void channelDropsForMe(const QString &channelLogin,
                       std::function<void(std::vector<Drop>, bool)> onDone,
                       Failed onError)
{
    channelDrops(
        channelLogin,
        [onDone](std::vector<Drop> drops, bool) {
            if (drops.empty() || saved().accessToken.isEmpty())
            {
                onDone(std::move(drops), false);
                return;
            }
            dropInventory(
                [onDone, drops](const DropInventory &mine) mutable {
                    applyInventory(drops, mine);
                    onDone(std::move(drops), true);
                },
                [onDone, drops](const QString &) mutable {
                    onDone(std::move(drops), false);
                });
        },
        std::move(onError));
}

}  // namespace chatterino::modgql
