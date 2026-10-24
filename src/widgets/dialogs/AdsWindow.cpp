// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/AdsWindow.hpp"

#include "providers/twitch/api/ModHelix.hpp"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace chatterino {

namespace {

constexpr int LENGTHS[] = {30, 60, 90, 120, 180};
/// More than this an hour is not offered, whatever Twitch would allow
constexpr int MOST_MINUTES = 12;

QString minutesText(int minutes)
{
    if (minutes <= 0)
    {
        return QStringLiteral("Keine geplante Werbung");
    }
    return minutes == 1 ? QStringLiteral("1 Minute pro Stunde")
                        : QStringLiteral("%1 Minuten pro Stunde").arg(minutes);
}

}  // namespace

AdsWindow::AdsWindow(const QString &channelLogin, const QString &channelId,
                     bool isBroadcaster, QWidget *parent)
    : ModToolWindow(QStringLiteral("ads"), channelLogin,
                    QStringLiteral("Werbung"), QSize(420, 300), parent)
    , channelId_(channelId)
    , broadcaster_(isBroadcaster)
{
    auto *box = this->body();

    this->role_ = this->mutedLabel();
    box->addWidget(this->role_);

    box->addWidget(new QLabel(QStringLiteral("<b>Werbung pro Stunde</b>")));
    this->minutes_ = new QLabel;
    auto font = this->minutes_->font();
    font.setPointSizeF(font.pointSizeF() * 1.3);
    font.setBold(true);
    this->minutes_->setFont(font);
    box->addWidget(this->minutes_);
    this->slider_ = new QSlider(Qt::Horizontal);
    this->slider_->setRange(0, 3);
    this->slider_->setPageStep(1);
    this->slider_->setTickPosition(QSlider::TicksBelow);
    this->slider_->setTickInterval(1);
    this->slider_->setEnabled(false);
    box->addWidget(this->slider_);

    box->addSpacing(10);
    auto *row = new QHBoxLayout;
    this->length_ = new QComboBox;
    for (const auto seconds : LENGTHS)
    {
        this->length_->addItem(
            seconds < 60 ? QStringLiteral("%1 Sekunden").arg(seconds)
            : seconds % 60 == 0
                ? QStringLiteral("%1 Minute%2")
                      .arg(seconds / 60)
                      .arg(seconds == 60 ? QString() : QStringLiteral("n"))
                : QStringLiteral("%1,5 Minuten").arg(seconds / 60),
            seconds);
    }
    this->length_->setCurrentIndex(2);
    row->addWidget(this->length_);
    this->run_ = this->accentButton(QStringLiteral("Werbung jetzt schalten"));
    row->addWidget(this->run_, 1);
    box->addLayout(row);
    box->addStretch(1);

    // Shown while dragged, written to Twitch once let go
    QObject::connect(this->slider_, &QSlider::valueChanged, this,
                     [this](int minutes) {
                         this->showMinutes(minutes);
                     });
    QObject::connect(this->slider_, &QSlider::sliderReleased, this, [this] {
        this->savePlan(this->slider_->value());
    });
    QObject::connect(this->slider_, &QSlider::actionTriggered, this,
                     [this](int action) {
                         // Clicks and keys move it without a release
                         if (action != QAbstractSlider::SliderMove)
                         {
                             QMetaObject::invokeMethod(
                                 this,
                                 [this] {
                                     this->savePlan(this->slider_->value());
                                 },
                                 Qt::QueuedConnection);
                         }
                     });
    QObject::connect(this->run_, &QPushButton::clicked, this, [this] {
        this->runAd();
    });

    this->showRole();
    if (this->broadcaster_)
    {
        this->loadPlan();
    }
    else if (modgql::currentLogin())
    {
        QPointer<AdsWindow> self(this);
        modgql::isEditor(
            channelLogin,
            [self](bool editor) {
                if (!self)
                {
                    return;
                }
                self->editor_ = editor;
                self->showRole();
                if (editor)
                {
                    self->loadPlan();
                }
            },
            [](const QString &) {});
    }
}

void AdsWindow::showRole()
{
    const bool may = this->broadcaster_ || this->editor_;
    if (may)
    {
        this->role_->setText(this->broadcaster_
                                 ? QStringLiteral("Dein Kanal.")
                                 : QStringLiteral("Du bist hier Editor."));
    }
    else
    {
        this->role_->setText(QStringLiteral(
            "Werbung steuern dürfen bei Twitch nur der Streamer und Editoren. "
            "Als Editor brauchst du die Anmeldung unter Einstellungen → "
            "Twitch-Extras."));
    }
    this->run_->setEnabled(may);
    this->length_->setEnabled(may);
    this->slider_->setEnabled(may && this->planLoaded_);
}

void AdsWindow::showMinutes(int minutes)
{
    this->minutes_->setText(minutesText(minutes));
}

void AdsWindow::loadPlan()
{
    if (!modgql::currentLogin())
    {
        this->minutes_->setText(QStringLiteral("-"));
        this->say(QStringLiteral("Den Werbeplan zeigt Twitch über die "
                                 "Anmeldung unter Einstellungen → "
                                 "Twitch-Extras."));
        return;
    }
    QPointer<AdsWindow> self(this);
    modgql::adSchedule(
        this->channelLogin_,
        [self](const modgql::AdSchedule &plan) {
            if (!self)
            {
                return;
            }
            self->plan_ = plan;
            self->planLoaded_ = true;
            // The most minutes an hour Twitch allows: the longest break as
            // often as it may come
            const auto most =
                plan.intervalMin > 0
                    ? plan.durationMax * 60 / plan.intervalMin
                    : MOST_MINUTES;
            self->slider_->blockSignals(true);
            self->slider_->setRange(0, std::clamp(most, 1, MOST_MINUTES));
            const auto now =
                plan.enabled && plan.intervalSeconds > 0
                    ? int(std::lround(double(plan.durationSeconds) * 60 /
                                      plan.intervalSeconds))
                    : 0;
            self->slider_->setValue(now);
            self->slider_->blockSignals(false);
            self->showMinutes(now);
            self->showRole();
        },
        [self](const QString &error) {
            if (self)
            {
                self->say(error, true);
            }
        });
}

void AdsWindow::savePlan(int minutes)
{
    if (!this->planLoaded_)
    {
        return;
    }
    const auto &plan = this->plan_;
    int duration = std::clamp(plan.durationSeconds > 0 ? plan.durationSeconds
                                                       : 90,
                              std::max(30, plan.durationMin),
                              std::max(30, plan.durationMax));
    int interval = plan.intervalSeconds;
    if (minutes > 0)
    {
        // The break stays as long as it is where it can; the gap follows
        interval = duration * 60 / minutes;
        if (interval < plan.intervalMin || interval > plan.intervalMax)
        {
            interval = std::clamp(interval, plan.intervalMin, plan.intervalMax);
            duration = std::clamp(int(std::lround(minutes * interval / 60.0 /
                                                  30.0)) *
                                      30,
                                  std::max(30, plan.durationMin),
                                  std::max(30, plan.durationMax));
        }
    }

    QPointer<AdsWindow> self(this);
    this->say(QStringLiteral("Speichert …"));
    modgql::setAdSchedule(
        this->channelId_, minutes > 0, duration, interval,
        [self, minutes] {
            if (self)
            {
                self->say(QStringLiteral("Gespeichert: %1.")
                              .arg(minutesText(minutes)));
                self->loadPlan();
            }
        },
        [self](const QString &error) {
            if (self)
            {
                self->say(error, true);
                self->loadPlan();
            }
        });
}

void AdsWindow::runAd()
{
    const auto seconds = this->length_->currentData().toInt();
    // It cuts into the stream for everyone watching - asked once more
    if (QMessageBox::question(
            this, QStringLiteral("Werbung schalten"),
            QStringLiteral("Jetzt %1 Werbung in #%2 schalten?")
                .arg(this->length_->currentText(), this->channelLogin_)) !=
        QMessageBox::Yes)
    {
        return;
    }
    QPointer<AdsWindow> self(this);
    this->say(QStringLiteral("Startet …"));
    const auto failed = [self](const QString &error) {
        if (self)
        {
            self->say(error, true);
        }
    };
    if (this->broadcaster_)
    {
        modhelix::startOwnCommercial(
            this->channelId_, seconds, this,
            [self](int retryAfter) {
                if (self)
                {
                    self->say(retryAfter > 0
                                  ? QStringLiteral("Werbung läuft. Die nächste "
                                                   "geht in %1 Minuten.")
                                        .arg((retryAfter + 59) / 60)
                                  : QStringLiteral("Werbung läuft."));
                }
            },
            failed);
        return;
    }
    modgql::startAd(
        this->channelId_, seconds,
        [self] {
            if (self)
            {
                self->say(QStringLiteral("Werbung läuft."));
            }
        },
        failed);
}

}  // namespace chatterino
