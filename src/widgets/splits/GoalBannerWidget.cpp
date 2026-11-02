// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/splits/GoalBannerWidget.hpp"

#include "providers/twitch/ChannelGoals.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "singletons/Settings.hpp"
#include "util/Helpers.hpp"
#include "widgets/splits/VoteBannerWidget.hpp"

#include <QLabel>
#include <QPushButton>
#include <QStringList>
#include <QVBoxLayout>

#include <algorithm>
#include <chrono>

using namespace std::chrono_literals;
using namespace Qt::Literals;

namespace {

/// Twitch says nothing when a goal moves, so it is asked again now and then
constexpr auto ASK_EVERY = 90s;
const QColor GOAL_COLOR{0x00, 0xa8, 0x8f};

}  // namespace

namespace chatterino {

GoalBannerWidget::GoalBannerWidget(QWidget *parent)
    : SplitBanner(parent)
{
    this->hideButton_ = this->addHeaderButton(
        u"Ausblenden"_s,
        u"Blendet die Ziele aus, bis der Kanal ein neues setzt"_s);
    this->hideButton_->show();
    QObject::connect(this->hideButton_, &QPushButton::clicked, this, [this] {
        this->toggleUserPinned();
    });

    this->hide();

    this->poll_.setInterval(ASK_EVERY);
    QObject::connect(&this->poll_, &QTimer::timeout, this, [this] {
        this->fetch();
    });

    getSettings()->showGoalBanner.connect(
        [this] {
            this->fetch();
        },
        this->connections_, false);
}

void GoalBannerWidget::setChannel(TwitchChannel *channel)
{
    this->channel_ = channel;
    const auto login = channel == nullptr ? QString() : channel->getName();
    if (login == this->login_)
    {
        return;
    }
    this->login_ = login;
    this->goals_.clear();
    this->dismissedFor_.clear();
    this->goalsChanged.invoke();
    this->fetch();
}

bool GoalBannerWidget::hasGoals() const
{
    return !this->goals_.empty() && getSettings()->showGoalBanner;
}

QString GoalBannerWidget::goalIds() const
{
    QStringList ids;
    for (const auto &goal : this->goals_)
    {
        ids.append(goal.id);
    }
    return ids.join(u',');
}

void GoalBannerWidget::toggleUserPinned()
{
    if (this->isVisible())
    {
        // Away until the channel sets another goal, or the button brings it
        this->dismissedFor_ = this->goalIds();
        this->hide();
        return;
    }
    this->dismissedFor_.clear();
    this->refresh();
}

void GoalBannerWidget::fetch()
{
    if (this->login_.isEmpty() || !getSettings()->showGoalBanner)
    {
        this->poll_.stop();
        this->goals_.clear();
        this->goalsChanged.invoke();
        this->refresh();
        return;
    }
    this->poll_.start();

    channelgoals::fetch(
        this->login_, this,
        [this, login = this->login_](std::vector<channelgoals::Goal> goals) {
            if (login != this->login_)
            {
                return;
            }
            this->goals_.clear();
            for (const auto &goal : goals)
            {
                const auto target = std::max(1, goal.target);
                this->goals_.push_back({
                    .id = goal.id,
                    .title = goal.description.trimmed().isEmpty()
                                 ? goal.typeName()
                                 : u"%1 · %2"_s.arg(goal.typeName(),
                                                    goal.description.trimmed()),
                    .right = u"%1 / %2"_s.arg(localizeNumbers(goal.current),
                                              localizeNumbers(goal.target)),
                    .share = std::clamp(double(goal.current) / target, 0.0,
                                        1.0),
                });
            }
            this->goalsChanged.invoke();
            this->refresh();
        });
}

void GoalBannerWidget::refresh()
{
    if (this->goals_.empty() || !getSettings()->showGoalBanner ||
        this->goalIds() == this->dismissedFor_)
    {
        this->hide();
        return;
    }

    this->headerLabel()->setText(this->goals_.size() == 1
                                     ? u"<b>Kanalziel</b>"_s
                                     : u"<b>Kanalziele</b>"_s);

    while (this->bars_.size() < this->goals_.size())
    {
        auto *bar = new VoteBarWidget(this);
        this->contentBox()->addWidget(bar);
        this->bars_.push_back(bar);
    }
    for (size_t i = 0; i < this->bars_.size(); i++)
    {
        auto *bar = this->bars_[i];
        if (i >= this->goals_.size())
        {
            bar->hide();
            continue;
        }
        const auto &goal = this->goals_[i];
        bar->setBar(goal.title, goal.right, goal.share, GOAL_COLOR, true);
        bar->show();
    }
    this->show();
}

void GoalBannerWidget::showEvent(QShowEvent *event)
{
    SplitBanner::showEvent(event);
    this->visibilityChanged.invoke();
}

void GoalBannerWidget::hideEvent(QHideEvent *event)
{
    SplitBanner::hideEvent(event);
    this->visibilityChanged.invoke();
}

}  // namespace chatterino
