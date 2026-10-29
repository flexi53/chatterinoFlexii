// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/splits/AdBannerWidget.hpp"

#include "providers/twitch/TwitchChannel.hpp"
#include "singletons/Settings.hpp"

#include <QLabel>
#include <QVBoxLayout>

using namespace Qt::Literals;

namespace {

/// How long the card stays up - no break is shorter
constexpr qint64 SHOW_SECONDS = 30;

}  // namespace

namespace chatterino {

AdBannerWidget::AdBannerWidget(QWidget *parent)
    : SplitBanner(parent)
    , textLabel_(new QLabel(this))
{
    this->headerLabel()->setText(u"<b>Werbung läuft</b>"_s);

    this->textLabel_->setStyleSheet(MUTED_STYLE);
    this->textLabel_->setWordWrap(true);
    this->contentBox()->addWidget(this->textLabel_);

    this->hide();

    getSettings()->showAdBanner.connect(
        [this] {
            this->refresh();
        },
        this->connections_, false);

    this->scaleChangedEvent(this->scale());
}

void AdBannerWidget::setChannel(TwitchChannel *channel)
{
    this->signalHolder_.clear();
    this->channel_ = channel;

    if (channel != nullptr)
    {
        this->signalHolder_.managedConnect(channel->adBreakStarted, [this] {
            this->refresh();
        });
        this->signalHolder_.managedConnect(channel->userStateChanged, [this] {
            this->refresh();
        });
    }

    this->refresh();
}

void AdBannerWidget::refresh()
{
    if (this->channel_ == nullptr || !getSettings()->showAdBanner ||
        !this->channel_->hasModRights())
    {
        this->stopCountdown();
        this->setTimeShare(-1);
        this->hide();
        return;
    }
    const auto started = this->channel_->adBreakStartedAt();
    if (!started.isValid() ||
        started.secsTo(QDateTime::currentDateTime()) >= SHOW_SECONDS)
    {
        this->stopCountdown();
        this->setTimeShare(-1);
        this->hide();
        return;
    }

    this->textLabel_->setText(
        u"Seit %1 sehen die Zuschauer Werbung statt des Streams."_s.arg(
            started.toString(u"HH:mm:ss"_s)));
    this->show();
    this->startCountdown();
}

void AdBannerWidget::tickCountdown()
{
    if (this->channel_ == nullptr)
    {
        return;
    }
    const auto started = this->channel_->adBreakStartedAt();
    const auto left =
        SHOW_SECONDS - started.secsTo(QDateTime::currentDateTime());
    if (!started.isValid() || left <= 0)
    {
        this->refresh();
        return;
    }
    this->setTimeShare(double(left) / double(SHOW_SECONDS));
}

void AdBannerWidget::showEvent(QShowEvent *event)
{
    SplitBanner::showEvent(event);
    this->visibilityChanged.invoke();
}

void AdBannerWidget::hideEvent(QHideEvent *event)
{
    SplitBanner::hideEvent(event);
    this->visibilityChanged.invoke();
}

void AdBannerWidget::scaleChangedEvent(float newScale)
{
    SplitBanner::scaleChangedEvent(newScale);

    QFont font = this->textLabel_->font();
    font.setPointSizeF(9.0F * newScale);
    this->textLabel_->setFont(font);
}

}  // namespace chatterino
