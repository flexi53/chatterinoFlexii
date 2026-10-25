// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/buttons/SubBadgeButton.hpp"

#include "Application.hpp"
#include "messages/Emote.hpp"
#include "messages/Image.hpp"
#include "providers/twitch/TwitchBadges.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "widgets/TooltipWidget.hpp"

#include <QDesktopServices>
#include <QPainter>
#include <QUrl>

namespace chatterino {

namespace {

constexpr int PICTURE_WAIT_MS = 400;
constexpr int MAX_WAITS = 15;

/// The channel's own sub (or founder) badge worn, else Twitch's general one
std::optional<EmotePtr> subBadge(const TwitchChannel &channel)
{
    const auto &set = channel.ownSubSet();
    const auto &version = channel.ownSubVersion();
    if (auto own = channel.twitchBadge(set, version))
    {
        return own;
    }
    return getApp()->getTwitchBadges()->badge(set, version);
}

}  // namespace

SubBadgeButton::SubBadgeButton(BaseWidget *parent)
    : Button(parent)
    , tooltip_(new TooltipWidget(this))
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
        this->waits_ = 0;
        this->waitForPicture_.start();
    }
    this->update();
    if (this->mouseOver())
    {
        this->showTooltip();
    }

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
    const auto badge = subBadge(*twitch);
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

void SubBadgeButton::mouseOverUpdated()
{
    if (this->mouseOver())
    {
        this->showTooltip();
    }
    else
    {
        this->tooltip_->hide();
    }
}

void SubBadgeButton::showTooltip()
{
    auto channel = this->channel_.lock();
    auto *twitch = dynamic_cast<TwitchChannel *>(channel.get());
    if (!this->hasBadge_ || twitch == nullptr)
    {
        this->tooltip_->hide();
        return;
    }

    const auto badge = subBadge(*twitch);
    const bool founder = twitch->ownSubSet() == QStringLiteral("founder");
    QStringList lines;
    if (badge && !(*badge)->tooltip.string.isEmpty())
    {
        lines.append((*badge)->tooltip.string);
    }
    else
    {
        lines.append(founder ? QStringLiteral("Founder")
                             : QStringLiteral("Abonnent"));
    }

    // The version is tier and months in one for higher tiers, e.g. 2012 for
    // a Tier 2 sub of a year; the founder badge does not tell the tier
    const auto &version = twitch->ownSubVersion();
    const auto tier = !founder && version.length() > 3 ? version.at(0)
                                                       : QChar('1');
    const auto months = twitch->ownSubMonths();
    QString sub = founder ? QStringLiteral("Einer der ersten Subs in #%1")
                                .arg(twitch->getName())
                          : QStringLiteral("Sub in #%1").arg(twitch->getName());
    if (tier != '1')
    {
        sub += QStringLiteral(" - Tier %1").arg(tier);
    }
    lines.append(sub);
    if (months > 0)
    {
        lines.append(QStringLiteral("Seit %1 %2")
                         .arg(months)
                         .arg(months == 1 ? QStringLiteral("Monat")
                                          : QStringLiteral("Monaten")));
    }
    lines.append(QStringLiteral("Klick öffnet die Sub-Seite."));

    this->tooltip_->setOne(
        {badge ? (*badge)->images.getImage(3.0) : nullptr, lines.join('\n')});
    this->tooltip_->setWordWrap(false);
    this->tooltip_->adjustSize();

    // As the split header does it: on Windows show() comes first, elsewhere
    // after moving, so the window does not jump
#ifdef Q_OS_WIN
    this->tooltip_->show();
#endif
    // Above the badge, since the input bar sits at the bottom
    const auto pos =
        this->mapToGlobal(this->rect().topLeft()) +
        QPoint((this->width() - this->tooltip_->width()) / 2,
               -this->tooltip_->height() - 2);
    this->tooltip_->moveTo(pos, widgets::BoundsChecking::CursorPosition);
#ifndef Q_OS_WIN
    this->tooltip_->show();
#endif
}

}  // namespace chatterino
