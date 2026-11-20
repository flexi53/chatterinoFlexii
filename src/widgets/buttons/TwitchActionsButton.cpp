// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/buttons/TwitchActionsButton.hpp"

#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "providers/twitch/api/ModGql.hpp"
#include "singletons/Theme.hpp"

#include <QEvent>
#include <QFontMetricsF>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace chatterino {

namespace {

/// How often the balance is asked for again while nothing here changed it -
/// watching earns points slowly
constexpr auto REFRESH_EVERY = std::chrono::minutes(5);

/// Room around the coin and the number inside the pill, unscaled
constexpr int PADDING = 6;
constexpr int GAP = 4;

}  // namespace

TwitchActionsButton::TwitchActionsButton(BaseWidget *parent)
    : Button(parent)
{
    this->refreshTooltip();

    this->refresh_.setInterval(REFRESH_EVERY);
    QObject::connect(&this->refresh_, &QTimer::timeout, this, [this] {
        this->fetch();
    });

    // Whoever asked - this button, the window, another split - the number
    // here follows
    this->connections_.managedConnect(
        modgql::balanceChanged(), [this](const QString &channel, qint64 points) {
            if (channel != this->channel_)
            {
                return;
            }
            this->balance_ = points;
            this->refreshTooltip();
            this->fitWidth();
            this->update();
        });
    this->connections_.managedConnect(modgql::loginChanged(), [this] {
        this->loggedIn_ = modgql::currentLogin().has_value();
        this->balance_.reset();
        this->refreshTooltip();
        this->fitWidth();
        this->update();
        this->fetch();
    });

    QPointer<TwitchActionsButton> self(this);
    modgql::whenReady(this, [self](bool loggedIn) {
        if (!self)
        {
            return;
        }
        self->loggedIn_ = loggedIn;
        self->refreshTooltip();
        self->fetch();
    });
}

void TwitchActionsButton::setChannel(const QString &channelLogin)
{
    const auto channel = channelLogin.toLower();
    if (channel == this->channel_)
    {
        return;
    }
    this->channel_ = channel;
    this->balance_.reset();
    this->pointsName_.clear();
    this->channelId_.clear();
    this->claimId_.clear();
    this->setIcon({});
    this->refreshTooltip();
    this->fitWidth();
    this->update();
    this->fetch();
}

void TwitchActionsButton::setBaseSize(QSize size)
{
    this->baseSize_ = size;
    this->setFixedHeight(size.height());
    this->fitWidth();
}

QString TwitchActionsButton::pointsText(qint64 points)
{
    // The whole number, as twitch.tv shows it beside the chat
    return QLocale(QLocale::German).toString(points);
}

void TwitchActionsButton::fetch()
{
    if (!this->loggedIn_ || this->channel_.isEmpty())
    {
        this->refresh_.stop();
        return;
    }
    this->refresh_.start();
    // The balance comes back through balanceChanged; a channel without
    // points just leaves the coin alone
    QPointer<TwitchActionsButton> self(this);
    modgql::channelPoints(
        this->channel_,
        [self, channel = this->channel_](const modgql::ChannelPoints &points) {
            if (self && self->channel_ == channel)
            {
                self->setIcon(points.iconUrl);
                self->pointsName_ = points.name;
                self->setClaim(points.channelId, points.claimId);
                self->refreshTooltip();
            }
        },
        [](const QString &) {});
}

void TwitchActionsButton::setClaim(const QString &channelId,
                                   const QString &claimId)
{
    this->channelId_ = channelId;
    if (claimId == this->claimId_)
    {
        return;
    }
    this->claimId_ = claimId;
    this->refreshTooltip();
    this->update();
}

bool TwitchActionsButton::claimBonus()
{
    if (this->claimId_.isEmpty() || this->channelId_.isEmpty())
    {
        return false;
    }
    if (this->claiming_)
    {
        return true;
    }
    this->claiming_ = true;
    QPointer<TwitchActionsButton> self(this);
    modgql::claimBonus(
        this->channel_, this->channelId_, this->claimId_,
        [self, claim = this->claimId_](qint64) {
            if (!self)
            {
                return;
            }
            self->claiming_ = false;
            if (self->claimId_ == claim)
            {
                self->setClaim(self->channelId_, {});
            }
        },
        [self](const QString &error) {
            if (!self)
            {
                return;
            }
            self->claiming_ = false;
            // Gone already - taken on twitch.tv, say: forget it and ask anew
            self->setClaim(self->channelId_, {});
            self->setToolTip("Bonus nicht abgeholt: " + error);
            self->fetch();
        });
    return true;
}

void TwitchActionsButton::setIcon(const QString &url)
{
    if (url == this->iconUrl_)
    {
        return;
    }
    this->iconUrl_ = url;
    this->icon_ = {};
    this->update();
    if (url.isEmpty())
    {
        return;
    }

    NetworkRequest(url, NetworkRequestType::Get)
        .cache()
        .caller(this)
        .onSuccess([this, url](const NetworkResult &result) {
            QPixmap icon;
            if (url == this->iconUrl_ && icon.loadFromData(result.getData()))
            {
                this->icon_ = icon;
                this->update();
            }
        })
        .execute();
}

void TwitchActionsButton::refreshTooltip()
{
    if (!this->loggedIn_)
    {
        this->setToolTip(QStringLiteral(
            "Kanalpunkte, und als Mod Umfragen und Vorhersagen starten. "
            "Braucht die Anmeldung unter Einstellungen → Twitch-Extras."));
        return;
    }
    if (!this->claimId_.isEmpty())
    {
        this->setToolTip(QStringLiteral(
            "Bonus-Truhe da - klicken zum Abholen. Danach öffnet ein Klick "
            "wieder die Belohnungen."));
        return;
    }
    if (this->balance_)
    {
        this->setToolTip(
            QStringLiteral("%1 %2 in #%3 - klicken für die Belohnungen")
                .arg(QLocale(QLocale::German).toString(*this->balance_),
                     this->pointsName_.isEmpty() ? QStringLiteral("Kanalpunkte")
                                                 : this->pointsName_,
                     this->channel_));
        return;
    }
    this->setToolTip(QStringLiteral("Kanalpunkte dieses Kanals"));
}

void TwitchActionsButton::fitWidth()
{
    if (!this->baseSize_.isValid())
    {
        return;
    }
    if (!this->balance_)
    {
        this->setFixedWidth(this->baseSize_.width());
        return;
    }
    // Laid out as paintContent draws it: the pill's edge, room, the coin, a
    // gap, the number, room, the edge - and a little air, so the last digit
    // is never cut off by rounding
    const auto scale = this->scale();
    const QFontMetricsF metrics(this->font());
    const auto text = metrics.horizontalAdvance(pointsText(*this->balance_));
    const auto coin = this->baseSize_.height() - (10 * scale);
    const auto needed = (2 * scale) + (PADDING * 2 * scale) + coin +
                        (GAP * scale) + text + (3 * scale);
    this->setFixedWidth(
        std::max(this->baseSize_.width(), int(std::ceil(needed))));
}

void TwitchActionsButton::changeEvent(QEvent *event)
{
    Button::changeEvent(event);
    if (event->type() == QEvent::FontChange)
    {
        this->fitWidth();
    }
}

void TwitchActionsButton::paintContent(QPainter &painter)
{
    const auto *theme = getTheme();
    const auto scale = this->scale();
    painter.setRenderHint(QPainter::Antialiasing);

    QColor text = theme->messages.textColors.regular;
    text.setAlpha(this->mouseOver() ? 255 : 210);
    // The colour Twitch gives its points, a touch deeper on a light theme
    const bool chest = !this->claimId_.isEmpty();
    const QColor coinColor =
        chest ? (theme->isLightTheme() ? QColor("#b07d00") : QColor("#f5c542"))
        : theme->isLightTheme() ? QColor("#7a3fd1")
                                : QColor("#bf94ff");

    const QRectF whole(this->rect());
    const qreal side =
        std::min(whole.height() - (10 * scale), whole.width() - (12 * scale));

    // With a number it is a pill - coin and number side by side
    QRectF coin(0, 0, side, side);
    if (this->balance_)
    {
        auto pill = whole.adjusted(1 * scale, 3 * scale, -1 * scale,
                                   -3 * scale);
        QColor fill = coinColor;
        fill.setAlpha(this->mouseOver() ? (chest ? 90 : 55) : (chest ? 70 : 32));
        painter.setPen(Qt::NoPen);
        painter.setBrush(fill);
        painter.drawRoundedRect(pill, pill.height() / 2, pill.height() / 2);
        coin.moveCenter(
            QPointF(pill.left() + (PADDING * scale) + (side / 2),
                    pill.center().y()));
    }
    else
    {
        coin.moveCenter(whole.center());
    }

    // A chest waiting outshines the coin
    if (chest)
    {
        this->paintChest(painter, coin);
    }
    // The channel's own picture for its points, where it has one
    else if (!this->icon_.isNull())
    {
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        const auto size =
            this->icon_.size().scaled(coin.size().toSize(), Qt::KeepAspectRatio);
        QRectF at(QPointF(), size);
        at.moveCenter(coin.center());
        painter.drawPixmap(at, this->icon_, QRectF(this->icon_.rect()));
    }
    else
    {
        this->paintCoin(painter, coin, coinColor);
    }

    if (this->balance_)
    {
        painter.setPen(text);
        painter.setFont(this->font());
        const QRectF label(coin.right() + (GAP * scale), whole.top(),
                           whole.right() - coin.right() - (GAP * scale) -
                               (PADDING * scale),
                           whole.height());
        painter.drawText(label,
                         Qt::AlignVCenter | Qt::AlignLeft | Qt::TextDontClip,
                         pointsText(*this->balance_));
    }
}

void TwitchActionsButton::paintCoin(QPainter &painter, const QRectF &coin,
                                    const QColor &color) const
{
    // Twitch's coin: a ring with a notch, so it reads as the points one
    QPen pen(color);
    pen.setWidthF(1.6 * this->scale());
    pen.setCapStyle(Qt::RoundCap);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    const auto inset = coin.width() * 0.08;
    const auto ring = coin.adjusted(inset, inset, -inset, -inset);
    painter.drawArc(ring, 120 * 16, 300 * 16);
    painter.setBrush(color);
    painter.setPen(Qt::NoPen);
    const auto dot = ring.width() * 0.16;
    painter.drawEllipse(ring.center(), dot, dot);
}

void TwitchActionsButton::paintChest(QPainter &painter, const QRectF &box) const
{
    // A small gift box as twitch.tv draws it: body, lid, ribbon
    const QColor gold("#f5c542");
    const QColor dark("#8a5a00");
    const auto w = box.width();
    const QRectF lid(box.left() + w * 0.08, box.top() + w * 0.22, w * 0.84,
                     w * 0.24);
    const QRectF body(box.left() + w * 0.16, lid.bottom(), w * 0.68,
                      box.bottom() - lid.bottom() - w * 0.06);
    QPen pen(dark);
    pen.setWidthF(std::max(1.0, 1.0 * this->scale()));
    painter.setPen(pen);
    painter.setBrush(gold);
    painter.drawRoundedRect(body, w * 0.06, w * 0.06);
    painter.drawRoundedRect(lid, w * 0.06, w * 0.06);
    painter.setPen(Qt::NoPen);
    painter.setBrush(dark);
    const QRectF ribbon(box.center().x() - w * 0.06, lid.top(), w * 0.12,
                        body.bottom() - lid.top());
    painter.drawRect(ribbon);
    // The bow on top
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(QRectF(box.center().x() - w * 0.24, box.top() + w * 0.04,
                               w * 0.22, w * 0.18));
    painter.drawEllipse(QRectF(box.center().x() + w * 0.02, box.top() + w * 0.04,
                               w * 0.22, w * 0.18));
}

}  // namespace chatterino
