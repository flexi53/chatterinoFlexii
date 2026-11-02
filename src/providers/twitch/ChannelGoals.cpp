// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/twitch/ChannelGoals.hpp"

#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"

#include <QJsonArray>
#include <QJsonObject>

namespace chatterino::channelgoals {

namespace {

constexpr auto WEB_CLIENT_ID = "kimne78kx3ncx6brgo4mv6wki5h1ko";

const QString QUERY = QStringLiteral(
    "query($login: String!) { user(login: $login) { channel { "
    "goals(first: 10) { edges { node { id contributionType "
    "currentContributions targetContributions description state } } } } } }");

}  // namespace

QString Goal::typeName() const
{
    if (this->type == u"SUBS")
    {
        return QStringLiteral("Sub-Ziel");
    }
    if (this->type == u"SUB_POINTS")
    {
        return QStringLiteral("Sub-Punkte-Ziel");
    }
    if (this->type == u"FOLLOWERS")
    {
        return QStringLiteral("Follower-Ziel");
    }
    if (this->type == u"NEW_SUBS")
    {
        return QStringLiteral("Neue Subs");
    }
    if (this->type == u"NEW_SUB_POINTS")
    {
        return QStringLiteral("Neue Sub-Punkte");
    }
    if (this->type == u"NEW_FOLLOWERS")
    {
        return QStringLiteral("Neue Follower");
    }
    if (this->type == u"NEW_CHEERERS" || this->type == u"NEW_BITS")
    {
        return QStringLiteral("Bits-Ziel");
    }
    return QStringLiteral("Ziel");
}

void fetch(const QString &channelLogin, QObject *caller,
           std::function<void(std::vector<Goal>)> done)
{
    NetworkRequest(QUrl(QStringLiteral("https://gql.twitch.tv/gql")),
                   NetworkRequestType::Post)
        .header("Client-Id", WEB_CLIENT_ID)
        .json(QJsonObject{
            {"query", QUERY},
            {"variables", QJsonObject{{"login", channelLogin.toLower()}}},
        })
        .timeout(15000)
        .caller(caller)
        .onSuccess([done](const NetworkResult &result) {
            std::vector<Goal> goals;
            const auto edges = result.parseJson()
                                   .value("data")
                                   .toObject()
                                   .value("user")
                                   .toObject()
                                   .value("channel")
                                   .toObject()
                                   .value("goals")
                                   .toObject()
                                   .value("edges")
                                   .toArray();
            for (const auto &edge : edges)
            {
                const auto node = edge.toObject().value("node").toObject();
                if (node.value("state").toString() != u"ACTIVE")
                {
                    continue;
                }
                goals.push_back({
                    .id = node.value("id").toString(),
                    .type = node.value("contributionType").toString(),
                    .description = node.value("description").toString(),
                    .current = node.value("currentContributions").toInt(),
                    .target = node.value("targetContributions").toInt(),
                });
            }
            done(std::move(goals));
        })
        .onError([done](const NetworkResult &) {
            done({});
        })
        .execute();
}

}  // namespace chatterino::channelgoals
