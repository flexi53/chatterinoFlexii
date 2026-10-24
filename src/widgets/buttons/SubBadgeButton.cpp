// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/buttons/SubBadgeButton.hpp"

#include "Application.hpp"
#include "messages/Emote.hpp"
#include "messages/Image.hpp"
#include "providers/twitch/TwitchBadges.hpp"
#include "providers/twitch/TwitchChannel.hpp"

#include <QDesktopServices>
#include <QPainter>
#include <QUrl>

namespace chatterino {

namespace {

constexpr int PICTURE_WAIT_MS = 400;
constexpr int MAX_WAITS = 15;

/// The channel's own sub badge for @a version, else Twitch's general one
std::optional<EmotePtr> subBadge(const TwitchChannel &channel,
                                 const QString &version)
{
    if (auto own = channel.twitchBadge(QStringLiteral("subscriber"), version))
    {
        return own;
    }
    return getApp()->getTwitchBadges()->badge(QStringLiteral("subscriber"),
                                              version);
}

}  // namespace

SubBadgeButton::SubBadgeButton(BaseWidget *parent)
    : Button(parent)
{
    this->waitForPicture_.setInterval(PICTURE_WAIT_MS);
    QObject::connect(&this->waitForPicture_, &QTimer::timeout, this, [this] {
        this->update();
        if (++this->waits_ >= MAX_WAITS)
        {
            this->waitForPicture_.stop();
        }
    });

    QObject::connect(this, &Button::leftClicked, this, [this] {
        auto channel = this->channel_.lock();
        if (auto *twitch = dynamic_cast<TwitchChannel *>(channel.get()))
        {
            QDesktopServices::openUrl(QUrl(twitch->subscriptionUrl()));
        }
    });
}

void SubBadgeButton::setChannel(const std::shared_ptr<Channel> &channel)
{
    if (channel == this->channel_.lock())
    {
        return;
    }
    this->channel_ = channel;
    this->subChanged_.reset();
    if (auto *twitch = dynamic_cast<TwitchChannel *>(channel.get()))
    {
        this->subChanged_.emplace(twitch->ownSubChanged.connect([this] {
            QMetaObject::invokeMethod(
                this,
                [this] {
                    this->refresh();
                },
                Qt::QueuedConnection);
        }));
    }
    this->refresh();
}

bool SubBadgeButton::hasBadge() const
{
    return this->hasBadge_;
}

void SubBadgeButton::refresh()
{
    auto channel = this->channel_.lock();
    auto *twitch = dynamic_cast<TwitchChannel *>(channel.get());
    const bool had = this->hasBadge_;
    this->hasBadge_ = twitch != nullptr && !twitch->ownSubVersion().isEmpty();

    if (this->hasBadge_)
    {
        const auto months = twitch->ownSubMonths();
        auto tip = months > 0
                       ? QStringLiteral("Sub in #%1 seit %2 %3")
                             .arg(twitch->getName())
                             .arg(months)
                             .arg(months == 1 ? QStringLiteral("Monat")
                                              : QStringLiteral("Monaten"))
                       : QStringLiteral("Sub in #%1").arg(twitch->getName());
        if (const auto badge = subBadge(*twitch, twitch->ownSubVersion()))
        {
            tip = (*badge)->tooltip.string + QStringLiteral(" - ") + tip;
        }
        this->setToolTip(tip + QStringLiteral("\nKlick öffnet die Sub-Seite."));
        this->waits_ = 0;
        this->waitForPicture_.start();
    }
    this->update();

    if (had != this->hasBadge_ && this->onBadgeChanged)
    {
        this->onBadgeChanged();
    }
}

void SubBadgeButton::paintContent(QPainter &painter)
{
    auto channel = this->channel_.lock();
    auto *twitch = dynamic_cast<TwitchChannel *>(channel.get());
    if (!this->hasBadge_ || twitch == nullptr)
    {
        return;
    }
    const auto badge = subBadge(*twitch, twitch->ownSubVersion());
    if (!badge)
    {
        return;
    }

    const auto scale = this->scale();
    // As big as the icons next to it, inside the same padding
    const qreal side =
        std::min(this->width() - (12 * scale), this->height() - (4 * scale));
    QRectF box(0, 0, side, side);
    box.moveCenter(QRectF(this->rect()).center());

    const auto image = (*badge)->images.getImageOrLoaded(
        static_cast<float>(side * this->devicePixelRatioF() / 18.0));
    const auto pixmap = image->pixmapOrLoad();
    if (!pixmap)
    {
        return;
    }
    this->waitForPicture_.stop();
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setOpacity(this->mouseOver() ? 1.0 : 0.9);
    painter.drawPixmap(box, *pixmap, QRectF(pixmap->rect()));
}

}  // namespace chatterino
