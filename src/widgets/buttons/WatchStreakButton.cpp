// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/buttons/WatchStreakButton.hpp"

#include "providers/twitch/api/ModGql.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>

namespace chatterino {

namespace {

/// Often enough to see a stream count within minutes
constexpr int POLL_MS = 3 * 60 * 1000;

QJsonObject seen()
{
    return QJsonDocument::fromJson(
               getSettings()->watchStreakSeen.getValue().toUtf8())
        .object();
}

void keepSeen(const QJsonObject &all)
{
    getSettings()->watchStreakSeen.setValue(
        QString::fromUtf8(QJsonDocument(all).toJson(QJsonDocument::Compact)));
}

/// Twitch's flame, in a box of side 18
QPainterPath flame()
{
    QPainterPath path;
    path.moveTo(11, 4.5);
    path.lineTo(9, 2);
    path.lineTo(4.8, 6.9);
    path.cubicTo(3.64, 8.25, 3, 9.98, 3, 11.77);
    path.cubicTo(3, 15.21, 5.79, 18, 9.23, 18);
    path.lineTo(10.88, 18);
    path.cubicTo(14.26, 18, 17, 15.26, 17, 11.88);
    path.cubicTo(17, 10.02, 16.35, 8.22, 15.16, 6.79);
    path.lineTo(12, 3);
    path.closeSubpath();
    return path;
}

}  // namespace

WatchStreakButton::WatchStreakButton(BaseWidget *parent)
    : Button(parent)
{
    this->poll_.setInterval(POLL_MS);
    QObject::connect(&this->poll_, &QTimer::timeout, this, [this] {
        this->refresh();
    });
    QObject::connect(this, &Button::leftClicked, this, [this] {
        this->clicked();
    });
    // Asked again when the login comes or goes
    std::ignore = modgql::loginChanged().connect(
        [self = QPointer<WatchStreakButton>(this)] {
            if (self)
            {
                self->refresh();
            }
        });
}

void WatchStreakButton::setChannel(const QString &login)
{
    if (login.toLower() == this->login_)
    {
        return;
    }
    this->login_ = login.toLower();
    const bool had = this->value_ > 0;
    this->value_ = 0;
    this->live_ = false;
    this->counted_ = false;
    this->shareUntil_ = {};
    if (had && this->onStreakChanged)
    {
        this->onStreakChanged();
    }
    this->refresh();
    if (this->login_.isEmpty())
    {
        this->poll_.stop();
    }
    else
    {
        this->poll_.start();
    }
}

bool WatchStreakButton::hasStreak() const
{
    return this->value_ > 0;
}

int WatchStreakButton::wantedWidth(int height) const
{
    const QFontMetrics metrics(this->font());
    return height + metrics.horizontalAdvance(QString::number(this->value_)) +
           int(6 * this->scale());
}

void WatchStreakButton::refresh()
{
    if (this->login_.isEmpty() || !modgql::currentLogin())
    {
        return;
    }
    QPointer<WatchStreakButton> self(this);
    const auto login = this->login_;
    modgql::watchStreak(
        login,
        [self, login](const modgql::WatchStreak &streak) {
            if (self && self->login_ == login)
            {
                // A streak that lapsed keeps its number at Twitch - it is
                // not shown, as Twitch does not show it either
                auto shown = streak;
                if (!streak.active)
                {
                    shown.value = 0;
                }
                self->show(shown);
            }
        },
        [](const QString &) {});
}

void WatchStreakButton::show(const modgql::WatchStreak &streak)
{
    const auto value = streak.value;
    const auto &liveStreamId = streak.liveStreamId;
    const auto &shareUntil = streak.shareUntil;
    const auto &state = streak.state;
    const bool had = this->value_ > 0;

    // Whether the stream on now counted: the number went up while it was
    // on - seen now or on an earlier look, also before a restart
    auto all = seen();
    auto mine = all.value(this->login_).toObject();
    const auto before = mine.value("value").toInt(-1);
    if (before >= 0 && value > before)
    {
        mine["countedIn"] = liveStreamId;
    }
    mine["value"] = value;
    // What Twitch called it, to see what its words mean
    mine["state"] = state;
    all[this->login_] = mine;
    keepSeen(all);

    this->value_ = value;
    this->live_ = !liveStreamId.isEmpty();
    const bool shareable = shareUntil.isValid() &&
                           shareUntil > QDateTime::currentDateTimeUtc();
    this->counted_ =
        this->live_ &&
        (mine.value("countedIn").toString() == liveStreamId || shareable);
    // Shared already - from here or on twitch.tv, where Twitch then
    // stops handing out the time
    const bool shared = mine.value("sharedUntil").toString() ==
                        shareUntil.toString(Qt::ISODate);
    this->shareUntil_ =
        shareable && !shared && value > 0 && !streak.milestoneId.isEmpty()
            ? shareUntil
            : QDateTime();
    this->channelId_ = streak.channelId;
    this->milestoneId_ = streak.milestoneId;

    QString tip = QStringLiteral("Watch-Streak in #%1: %2 %3 in Folge")
                      .arg(this->login_)
                      .arg(value)
                      .arg(value == 1 ? QStringLiteral("Stream")
                                      : QStringLiteral("Streams"));
    if (!this->live_)
    {
        tip += QStringLiteral("\nGerade offline - beim nächsten Stream "
                              "weiterschauen, damit sie bleibt.");
    }
    else if (this->counted_)
    {
        tip += QStringLiteral("\nDieser Stream hat schon gezählt.");
    }
    else
    {
        tip += QStringLiteral(
            "\nDieser Stream hat noch nicht gezählt - schau ihn ein paar "
            "Minuten im Twitch-Player, der Chat allein zählt nicht.\n"
            "(Hat er schon gezählt, bevor ChattiFlexii lief, merkt es das "
            "erst beim nächsten Stream.)");
    }
    if (this->shareUntil_.isValid())
    {
        tip += QStringLiteral("\nKlicken, um sie im Chat zu teilen.");
    }
    this->setToolTip(tip);
    // Wider for a longer number
    if (this->height() > 0)
    {
        this->setFixedWidth(this->wantedWidth(this->height()));
    }
    this->update();

    if (had != (this->value_ > 0) && this->onStreakChanged)
    {
        this->onStreakChanged();
    }
}

void WatchStreakButton::clicked()
{
    if (!this->shareUntil_.isValid() ||
        this->shareUntil_ <= QDateTime::currentDateTimeUtc())
    {
        this->refresh();
        return;
    }
    // A menu rather than at once: everyone in the chat sees it
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction(QStringLiteral("Watch-Streak im Chat teilen (%1)")
                        .arg(this->value_),
                    this, [this] {
                        this->share();
                    });
    menu->addAction(QStringLiteral("Neu laden"), this, [this] {
        this->refresh();
    });
    menu->popup(this->mapToGlobal(QPoint(0, 0)) -
                QPoint(0, menu->sizeHint().height()));
}

void WatchStreakButton::share()
{
    QPointer<WatchStreakButton> self(this);
    const auto login = this->login_;
    const auto until = this->shareUntil_;
    modgql::shareWatchStreak(
        this->channelId_, this->milestoneId_,
        [self, login, until] {
            if (!self || self->login_ != login)
            {
                return;
            }
            auto all = seen();
            auto mine = all.value(login).toObject();
            mine["sharedUntil"] = until.toString(Qt::ISODate);
            all[login] = mine;
            keepSeen(all);
            self->shareUntil_ = {};
            self->refresh();
        },
        [self](const QString &error) {
            if (self)
            {
                self->setToolTip(
                    QStringLiteral("Teilen ging nicht: %1").arg(error));
            }
        });
}

void WatchStreakButton::paintContent(QPainter &painter)
{
    if (this->value_ <= 0)
    {
        return;
    }
    painter.setRenderHint(QPainter::Antialiasing);
    const auto scale = this->scale();
    const qreal side = this->height() - (6 * scale);
    const QRectF box((3 * scale), (this->height() - side) / 2, side, side);

    const QColor gold("#ffb31a");
    const QColor grey = getTheme()->isLightTheme() ? QColor("#8a8a8a")
                                                   : QColor("#9a94a3");
    painter.save();
    painter.translate(box.topLeft());
    painter.scale(side / 18.0, side / 18.0);
    if (!this->live_)
    {
        painter.fillPath(flame(), grey);
    }
    else if (this->counted_)
    {
        painter.fillPath(flame(), gold);
    }
    else
    {
        // Still to watch: outlined, so it asks for attention without
        // looking done
        QPen pen(gold);
        pen.setWidthF(1.6);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(flame());
    }
    if (this->shareUntil_.isValid())
    {
        // Ready to share, as Twitch marks it
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor("#eb0400"));
        painter.drawEllipse(QPointF(15.5, 3.5), 2.6, 2.6);
    }
    painter.restore();

    auto font = this->font();
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(!this->live_ ? grey
                   : this->counted_
                       ? gold
                       : (getTheme()->isLightTheme() ? QColor("#333333")
                                                     : QColor("#e6e6e6")));
    painter.drawText(QRectF(box.right() + (2 * scale), 0,
                            this->width() - box.right(), this->height()),
                     Qt::AlignVCenter | Qt::AlignLeft,
                     QString::number(this->value_));
}

}  // namespace chatterino
