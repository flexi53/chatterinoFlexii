// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/chattibadges/ChattiBadges.hpp"

#include "Application.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "messages/Emote.hpp"
#include "messages/Image.hpp"
#include "providers/seventv/SeventvPaints.hpp"
#include "providers/seventv/paints/GoldPaint.hpp"
#include "providers/seventv/paints/LinearGradientPaint.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "singletons/Settings.hpp"
#include "util/PostToThread.hpp"

#include <QBuffer>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QPainter>
#include <QStringBuilder>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <chrono>
#include <unordered_set>

namespace chatterino {

namespace {

/// How often the list is fetched again - a badge just approved shows up
/// everywhere within this
constexpr auto RELOAD_EVERY = std::chrono::minutes(10);
constexpr int BADGE_SIDE = 72;
constexpr int TIMEOUT_MS = 20000;
/// The server writes a hello down once a day; asking more often is wasted
constexpr auto HELLO_EVERY = std::chrono::hours(20);

/// One of the two badges everyone can get, shown as high as a badge is
EmotePtr statusBadge(const QString &image, const QString &name,
                     const QString &tooltip)
{
    return std::make_shared<const Emote>(Emote{
        .name = EmoteName{u"chatti:" % name},
        .images = ImageSet{Image::fromUrl(Url{image}, 18.0 / BADGE_SIDE,
                                          QSize(BADGE_SIDE, BADGE_SIDE))},
        .tooltip = Tooltip{tooltip},
        .homePage = Url{},
    });
}

/// What went wrong, as the server says it, or as the network does
QString errorOf(const NetworkResult &result)
{
    const auto said = result.parseJson().value("error").toString();
    if (!said.isEmpty())
    {
        return said;
    }
    return QStringLiteral("Der Badge-Server antwortet nicht (%1).")
        .arg(result.formatError());
}

/// A request to the server, with the login of the account here where
/// @a signedIn - or nothing, where there is no server or no login
std::optional<NetworkRequest> request(const QString &path,
                                      NetworkRequestType type, bool signedIn,
                                      const chattibadges::Failed &failed)
{
    const auto base = chattibadges::server();
    if (base.isEmpty())
    {
        failed(QStringLiteral("Es ist noch kein Badge-Server eingetragen."));
        return std::nullopt;
    }
    auto built = NetworkRequest(QUrl(base + path), type).timeout(TIMEOUT_MS);
    if (signedIn)
    {
        const auto account = getApp()->getAccounts()->twitch.getCurrent();
        if (account->isAnon())
        {
            failed(QStringLiteral("Dafür musst du bei Twitch eingeloggt "
                                  "sein."));
            return std::nullopt;
        }
        built = std::move(built).header("Authorization",
                                        "OAuth " + account->getOAuthToken());
    }
    return built;
}

/// Runs @a built, handing a success to @a done and anything else to
/// @a failed
void send(NetworkRequest built, QObject *caller,
          std::function<void(const QJsonObject &)> done,
          chattibadges::Failed failed)
{
    std::move(built)
        .caller(caller)
        .onSuccess([done](const NetworkResult &result) {
            done(result.parseJson());
        })
        .onError([failed](const NetworkResult &result) {
            failed(errorOf(result));
        })
        .execute();
}

}  // namespace

ChattiBadges::ChattiBadges()
{
    this->timer_ = new QTimer;
    this->timer_->setInterval(RELOAD_EVERY);
    QObject::connect(this->timer_, &QTimer::timeout, [this] {
        this->reload();
    });
    this->timer_->start();

    // A server put in or changed is asked at once
    getSettings()->chattiBadgesServer.connect(
        [this](const QString &, auto) {
            this->reload();
        },
        this->connections_, false);
    // Switched on or off under Chatti-Badge: the server hears it at once
    getSettings()->chattiBadgeShowUse.connect(
        [this](const bool &, auto) {
            this->sayHello(true);
        },
        this->connections_, false);

    this->reload();
}

ChattiBadges::~ChattiBadges()
{
    delete this->timer_;
}

std::optional<EmotePtr> ChattiBadges::getBadge(const UserId &id)
{
    std::shared_lock lock(this->mutex_);
    auto it = this->badgeMap_.find(id.string);
    if (it != this->badgeMap_.end())
    {
        return it->second;
    }
    return std::nullopt;
}

std::optional<EmotePtr> ChattiBadges::getStatusBadge(const UserId &id)
{
    std::shared_lock lock(this->mutex_);
    auto it = this->statusMap_.find(id.string);
    if (it != this->statusMap_.end())
    {
        return it->second;
    }
    return std::nullopt;
}

void ChattiBadges::sayHello(bool now)
{
    auto *app = tryGetApp();
    if (app == nullptr || app->getAccounts() == nullptr)
    {
        return;
    }
    const auto account = app->getAccounts()->twitch.getCurrent();
    if (account == nullptr || account->isAnon() ||
        chattibadges::server().isEmpty())
    {
        return;
    }
    const auto login = account->getUserName();
    const auto at = std::chrono::steady_clock::now();
    if (!now && login == this->helloLogin_ && at - this->helloAt_ < HELLO_EVERY)
    {
        return;
    }
    this->helloLogin_ = login;
    this->helloAt_ = at;

    const bool shown = getSettings()->chattiBadgeShowUse;
    NetworkRequest(QUrl(chattibadges::server() + QStringLiteral("/hello")),
                   shown ? NetworkRequestType::Post
                         : NetworkRequestType::Delete)
        .timeout(TIMEOUT_MS)
        .header("Authorization", "OAuth " + account->getOAuthToken())
        .onSuccess([this, now](const NetworkResult &) {
            // Switched by hand: the badge comes or goes without waiting
            if (now)
            {
                this->reload();
            }
        })
        .onError([](const NetworkResult &result) {
            qCWarning(chatterinoChattiBadges)
                << "Could not tell the badge server about this account:"
                << result.formatError();
        })
        .execute();
}

void ChattiBadges::reload()
{
    const auto base = chattibadges::server();
    if (base.isEmpty())
    {
        return;
    }

    NetworkRequest(QUrl(base + QStringLiteral("/badges")))
        .timeout(TIMEOUT_MS)
        .concurrent()
        .onSuccess([this](const NetworkResult &result) {
            std::unordered_map<QString, EmotePtr> badgeMap;
            const auto answer = result.parseJson();
            const auto users = answer.value("users").toObject();
            for (auto it = users.begin(); it != users.end(); ++it)
            {
                const auto user = it.value().toObject();
                const auto image = user.value("image").toString();
                if (image.isEmpty())
                {
                    continue;
                }
                const auto login = user.value("login").toString();
                // One picture, as wide as the server says - a PNG made 72
                // px here, a GIF as it came - shown as high as a badge is
                const auto side =
                    std::max(1, user.value("size").toInt(BADGE_SIDE));
                auto emote = std::make_shared<const Emote>(Emote{
                    .name = EmoteName{u"chatti:" % login},
                    .images = ImageSet{Image::fromUrl(
                        Url{image}, 18.0 / side, QSize(side, side))},
                    // The program it was uploaded with - ChattiFlexii, or a
                    // friend's own that uses the same server
                    .tooltip = Tooltip{
                        user.value("client")
                            .toString(QStringLiteral("ChattiFlexii")) +
                        QStringLiteral("-Badge")},
                    .homePage = Url{},
                });
                badgeMap.emplace(it.key(), std::move(emote));
            }

            // The user and the supporter badge - one picture each, shared
            // by everyone who wears it
            std::unordered_map<QString, EmotePtr> statusMap;
            const auto images = answer.value("statusImages").toObject();
            const auto user = images.value("user").toString();
            const auto supporter = images.value("supporter").toString();
            const auto userBadge =
                user.isEmpty() ? nullptr
                               : statusBadge(user, QStringLiteral("Nutzer"),
                                             QStringLiteral(
                                                 "ChattiFlexii-Nutzer"));
            const auto supporterBadge =
                supporter.isEmpty()
                    ? nullptr
                    : statusBadge(supporter, QStringLiteral("Supporter"),
                                  QStringLiteral("ChattiFlexii-Supporter"));
            const auto status = answer.value("status").toObject();
            for (auto it = status.begin(); it != status.end(); ++it)
            {
                const auto &badge = it.value().toString() == u"supporter"
                                        ? supporterBadge
                                        : userBadge;
                if (badge)
                {
                    statusMap.emplace(it.key(), badge);
                }
            }

            // ChattiFlexii: supporters' name colours, drawn the way 7TV
            // paints are - one colour, or a gradient of up to three
            std::unordered_map<QString, std::shared_ptr<Paint>> paints;
            std::unordered_set<QString> first;
            const auto painted = answer.value("paints").toObject();
            for (auto it = painted.begin(); it != painted.end(); ++it)
            {
                const auto paint = it.value().toObject();
                const auto colors = paint.value("colors").toArray();
                const auto login = it.key().toLower();
                if (paint.value("first").toBool())
                {
                    first.insert(login);
                }
                // The supporters' animated gold
                if (paint.value("gold").toBool())
                {
                    paints.emplace(login, std::make_shared<GoldPaint>(
                                              QStringLiteral("chatti-gold:") +
                                              login));
                    continue;
                }
                if (colors.isEmpty())
                {
                    continue;
                }
                QGradientStops stops;
                for (int i = 0; i < colors.size(); ++i)
                {
                    const QColor color(colors.at(i).toString());
                    if (!color.isValid())
                    {
                        continue;
                    }
                    stops.append(
                        {colors.size() == 1 ? 0.0 : double(i) / (colors.size() - 1),
                         color});
                }
                if (stops.size() == 1)
                {
                    stops.append({1.0, stops.first().second});
                }
                if (stops.isEmpty())
                {
                    continue;
                }
                paints.emplace(
                    login, std::make_shared<LinearGradientPaint>(
                               QStringLiteral("ChattiFlexii-Supporter"),
                               QStringLiteral("chatti:") + login, std::nullopt,
                               stops, false,
                               float(paint.value("angle").toDouble(90)),
                               std::vector<PaintDropShadow>{}));
            }
            getApp()->getSeventvPaints()->setChattiPaints(std::move(paints),
                                                          std::move(first));

            std::unique_lock lock(this->mutex_);
            this->badgeMap_ = std::move(badgeMap);
            this->statusMap_ = std::move(statusMap);
            qCDebug(chatterinoChattiBadges)
                << "Loaded" << this->badgeMap_.size() << "ChattiFlexii badges"
                << "and" << this->statusMap_.size() << "users";
            lock.unlock();
            // Here, on the way, so it needs no timer of its own - on the GUI
            // thread, where the account and the switch live
            runInGuiThread([this] {
                this->sayHello();
            });
        })
        .onError([](const NetworkResult &result) {
            qCWarning(chatterinoChattiBadges)
                << "Failed to load ChattiFlexii badges:"
                << result.formatError();
        })
        .execute();
}

namespace chattibadges {

QString server()
{
    auto base = getSettings()->chattiBadgesServer.getValue().trimmed();
    while (base.endsWith(u'/'))
    {
        base.chop(1);
    }
    return base;
}

QByteArray badgePng(const QImage &picture)
{
    QImage badge(BADGE_SIDE, BADGE_SIDE, QImage::Format_ARGB32_Premultiplied);
    badge.fill(Qt::transparent);
    if (!picture.isNull())
    {
        const auto fitted =
            picture.scaled(BADGE_SIDE, BADGE_SIDE, Qt::KeepAspectRatio,
                           Qt::SmoothTransformation);
        QPainter painter(&badge);
        painter.drawImage((BADGE_SIDE - fitted.width()) / 2,
                          (BADGE_SIDE - fitted.height()) / 2, fitted);
    }
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    badge.save(&buffer, "PNG");
    return png;
}

void me(QObject *caller, std::function<void(const Me &)> done, Failed failed)
{
    auto built = request(QStringLiteral("/me"), NetworkRequestType::Get, true,
                         failed);
    if (!built)
    {
        return;
    }
    send(
        std::move(*built), caller,
        [done](const QJsonObject &answer) {
            Me me{
                .userId = answer.value("userId").toString(),
                .login = answer.value("login").toString(),
                .approved = answer.value("approved").toString(),
                .pending = answer.value("pending").toString(),
                .isAdmin = answer.value("isAdmin").toBool(),
                .supporter = answer.value("supporter").toBool(),
            };
            const auto paint = answer.value("paint").toObject();
            for (const auto &color : paint.value("colors").toArray())
            {
                me.paintColors.append(color.toString());
            }
            me.paintAngle = paint.value("angle").toInt(90);
            me.paintFirst = paint.value("first").toBool();
            me.paintGold = paint.value("gold").toBool();
            me.paintHidden = paint.value("hidden").toBool();
            done(me);
        },
        failed);
}

void upload(const QByteArray &picture, bool animated, QObject *caller,
            std::function<void()> done, Failed failed)
{
    auto built = request(QStringLiteral("/upload"), NetworkRequestType::Post,
                         true, failed);
    if (!built)
    {
        return;
    }
    send(std::move(*built)
             .header("Content-Type", animated ? "image/gif" : "image/png")
             .header("X-Badge-Client", "ChattiFlexii")
             .payload(picture),
         caller,
         [done](const QJsonObject &) {
             if (auto *badges = getApp()->getChattiBadges())
             {
                 badges->reload();
             }
             done();
         },
         failed);
}

void removeMine(QObject *caller, std::function<void()> done, Failed failed)
{
    auto built = request(QStringLiteral("/mine"), NetworkRequestType::Delete,
                         true, failed);
    if (!built)
    {
        return;
    }
    send(
        std::move(*built), caller,
        [done](const QJsonObject &) {
            if (auto *badges = getApp()->getChattiBadges())
            {
                badges->reload();
            }
            done();
        },
        failed);
}

void waiting(QObject *caller,
             std::function<void(const std::vector<Waiting> &)> done,
             Failed failed)
{
    auto built = request(QStringLiteral("/pending"), NetworkRequestType::Get,
                         true, failed);
    if (!built)
    {
        return;
    }
    send(
        std::move(*built), caller,
        [done](const QJsonObject &answer) {
            std::vector<Waiting> found;
            for (const auto &value : answer.value("pending").toArray())
            {
                const auto entry = value.toObject();
                found.push_back(Waiting{
                    .userId = entry.value("userId").toString(),
                    .login = entry.value("login").toString(),
                    .image = entry.value("image").toString(),
                    .client = entry.value("client").toString(
                        QStringLiteral("ChattiFlexii")),
                });
            }
            done(found);
        },
        failed);
}

void approve(const QString &userId, QObject *caller, std::function<void()> done,
             Failed failed)
{
    auto built = request(QStringLiteral("/approve/") + userId,
                         NetworkRequestType::Post, true, failed);
    if (!built)
    {
        return;
    }
    send(
        std::move(*built), caller,
        [done](const QJsonObject &) {
            if (auto *badges = getApp()->getChattiBadges())
            {
                badges->reload();
            }
            done();
        },
        failed);
}

void reject(const QString &userId, QObject *caller, std::function<void()> done,
            Failed failed)
{
    auto built = request(QStringLiteral("/reject/") + userId,
                         NetworkRequestType::Post, true, failed);
    if (!built)
    {
        return;
    }
    send(
        std::move(*built), caller,
        [done](const QJsonObject &) {
            done();
        },
        failed);
}

void supporters(QObject *caller,
                std::function<void(const std::vector<Supporter> &)> done,
                Failed failed)
{
    auto built = request(QStringLiteral("/supporters"),
                         NetworkRequestType::Get, true, failed);
    if (!built)
    {
        return;
    }
    send(
        std::move(*built), caller,
        [done](const QJsonObject &answer) {
            std::vector<Supporter> found;
            for (const auto &value : answer.value("supporters").toArray())
            {
                const auto entry = value.toObject();
                found.push_back(Supporter{
                    .userId = entry.value("userId").toString(),
                    .login = entry.value("login").toString(),
                });
            }
            done(found);
        },
        failed);
}

void addSupporter(const QString &login, QObject *caller,
                  std::function<void()> done, Failed failed)
{
    auto built = request(
        QStringLiteral("/supporters/") +
            QString::fromUtf8(QUrl::toPercentEncoding(login.trimmed())),
        NetworkRequestType::Post, true, failed);
    if (!built)
    {
        return;
    }
    send(
        std::move(*built), caller,
        [done](const QJsonObject &) {
            if (auto *badges = getApp()->getChattiBadges())
            {
                badges->reload();
            }
            done();
        },
        failed);
}

void removeSupporter(const QString &userId, QObject *caller,
                     std::function<void()> done, Failed failed)
{
    auto built = request(QStringLiteral("/supporters/") + userId,
                         NetworkRequestType::Delete, true, failed);
    if (!built)
    {
        return;
    }
    send(
        std::move(*built), caller,
        [done](const QJsonObject &) {
            if (auto *badges = getApp()->getChattiBadges())
            {
                badges->reload();
            }
            done();
        },
        failed);
}

void setPaint(const QStringList &colors, int angle, bool first, bool gold,
              bool hidden, QObject *caller, std::function<void()> done, Failed failed)
{
    auto built = request(QStringLiteral("/paint"), NetworkRequestType::Post,
                         true, failed);
    if (!built)
    {
        return;
    }
    QJsonArray list;
    for (const auto &color : colors)
    {
        list.append(color);
    }
    send(
        std::move(*built).json(QJsonObject{{"colors", list},
                                           {"angle", angle},
                                           {"first", first},
                                           {"gold", gold},
                                           {"hidden", hidden}}),
        caller,
        [done](const QJsonObject &) {
            done();
        },
        failed);
}

void removePaint(QObject *caller, std::function<void()> done, Failed failed)
{
    auto built = request(QStringLiteral("/paint"), NetworkRequestType::Delete,
                         true, failed);
    if (!built)
    {
        return;
    }
    send(
        std::move(*built), caller,
        [done](const QJsonObject &) {
            done();
        },
        failed);
}

void supportOffer(QObject *caller, std::function<void(const SupportOffer &)> done,
                  Failed failed)
{
    auto built = request(QStringLiteral("/support"), NetworkRequestType::Get,
                         false, failed);
    if (!built)
    {
        return;
    }
    send(
        std::move(*built), caller,
        [done](const QJsonObject &answer) {
            done(SupportOffer{
                .url = answer.value("url").toString(),
                .amount = answer.value("amount").toInt(5),
            });
        },
        failed);
}

void donations(QObject *caller,
               std::function<void(const std::vector<Donation> &)> done,
               Failed failed)
{
    auto built = request(QStringLiteral("/donations"), NetworkRequestType::Get,
                         true, failed);
    if (!built)
    {
        return;
    }
    send(
        std::move(*built), caller,
        [done](const QJsonObject &answer) {
            std::vector<Donation> found;
            for (const auto &value : answer.value("donations").toArray())
            {
                const auto entry = value.toObject();
                found.push_back(Donation{
                    .id = entry.value("id").toString(),
                    .at = entry.value("at").toString(),
                    .from = entry.value("from").toString(),
                    .message = entry.value("message").toString(),
                    .amount = entry.value("amount").toString(),
                    .currency = entry.value("currency").toString(),
                    .status = entry.value("status").toString(),
                    .login = entry.value("login").toString(),
                });
            }
            done(found);
        },
        failed);
}

void grantDonation(const QString &donationId, const QString &login,
                   QObject *caller, std::function<void()> done, Failed failed)
{
    auto built = request(
        QStringLiteral("/donations/%1/grant/%2")
            .arg(QString::fromUtf8(QUrl::toPercentEncoding(donationId)),
                 QString::fromUtf8(QUrl::toPercentEncoding(login.trimmed()))),
        NetworkRequestType::Post, true, failed);
    if (!built)
    {
        return;
    }
    send(
        std::move(*built), caller,
        [done](const QJsonObject &) {
            done();
        },
        failed);
}

}  // namespace chattibadges

}  // namespace chatterino
