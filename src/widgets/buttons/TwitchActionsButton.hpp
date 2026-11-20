// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "widgets/buttons/Button.hpp"

#include <pajlada/signals/signalholder.hpp>
#include <QPixmap>
#include <QSize>
#include <QString>
#include <QTimer>

#include <optional>

namespace chatterino {

/// Your channel points in the channel its split shows, as a small pill
/// beside the input - the way Moltorino has it. A click opens the window
/// with the rewards, and for moderators the forms to start a poll or a
/// prediction. Without the Twitch app login under Twitch-Extras it shows
/// the coin alone.
class TwitchActionsButton : public Button
{
public:
    explicit TwitchActionsButton(BaseWidget *parent = nullptr);

    /// The channel whose points it shows
    void setChannel(const QString &channelLogin);

    /// The size the other buttons beside the input have, unscaled for the
    /// look - the pill is as high, and wider where the number needs it
    void setBaseSize(QSize size);

    /// "1.412.345" - the whole number, with the dots between thousands
    static QString pointsText(qint64 points);

    /// Opens the bonus chest when there is one - true if it did, so the
    /// click is spent on that and not on the window
    bool claimBonus();

protected:
    void paintContent(QPainter &painter) override;
    /// A new font needs a new width
    void changeEvent(QEvent *event) override;

private:
    void fetch();
    void refreshTooltip();
    /// Makes room for the number, or takes it back
    void fitWidth();

    /// Shows the channel's own picture for its points instead of the coin,
    /// none for Twitch's
    void setIcon(const QString &url);
    /// Twitch's own coin, filling @a coin
    void paintCoin(QPainter &painter, const QRectF &coin,
                   const QColor &color) const;
    /// The bonus chest, gold, filling @a box
    void paintChest(QPainter &painter, const QRectF &box) const;
    void setClaim(const QString &channelId, const QString &claimId);

    QString channel_;
    std::optional<qint64> balance_;
    /// The channel's points picture, and where it came from
    QString iconUrl_;
    QPixmap icon_;
    /// What the channel calls its points, empty for Kanalpunkte
    QString pointsName_;
    /// Where the chest is to be opened, and the chest itself - empty
    /// while twitch.tv offers none
    QString channelId_;
    QString claimId_;
    bool claiming_ = false;
    bool loggedIn_ = false;
    QSize baseSize_;
    QTimer refresh_;

    pajlada::Signals::SignalHolder connections_;
};

}  // namespace chatterino
