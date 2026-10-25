// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "widgets/buttons/Button.hpp"

#include <pajlada/signals/scoped-connection.hpp>
#include <QTimer>

#include <memory>
#include <optional>

namespace chatterino {

class Channel;
class TooltipWidget;

/// ChattiFlexii, Eingabefeld: the sub badge you wear in this channel, as the
/// chat shows it next to your name - with how many months it stands for.
/// Only there while you are subscribed; a click opens the channel's sub
/// page.
class SubBadgeButton : public Button
{
public:
    explicit SubBadgeButton(BaseWidget *parent = nullptr);

    /// The channel it shows the badge for - the one its split shows
    void setChannel(const std::shared_ptr<Channel> &channel);

    /// Whether you are subscribed where it points, so it has a badge to show
    bool hasBadge() const;

    /// Fires when that changes - the input bar shows or hides it then
    std::function<void()> onBadgeChanged;

protected:
    void paintContent(QPainter &painter) override;
    void mouseOverUpdated() override;

private:
    void refresh();
    /// As the chat shows it over the badge: the picture, its name, the tier
    /// and the months
    void showTooltip();

    std::weak_ptr<Channel> channel_;
    std::optional<pajlada::Signals::ScopedConnection> subChanged_;
    bool hasBadge_ = false;
    /// The picture may still be on its way - looked at again until it is
    QTimer waitForPicture_;
    int waits_ = 0;
    TooltipWidget *tooltip_;
};

}  // namespace chatterino
