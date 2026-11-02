// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/DropsWindow.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include <algorithm>

namespace chatterino {

namespace {

QString minutesText(int minutes)
{
    if (minutes < 60)
    {
        return QStringLiteral("%1 Min.").arg(minutes);
    }
    return minutes % 60 == 0
               ? QStringLiteral("%1 Std.").arg(minutes / 60)
               : QStringLiteral("%1 Std. %2 Min.")
                     .arg(minutes / 60)
                     .arg(minutes % 60);
}

}  // namespace

DropsWindow::DropsWindow(QWidget *parent)
    : ModToolWindow(QStringLiteral("drops"), QString(),
                    QStringLiteral("Drops"), QSize(460, 520), parent)
{
    auto *box = this->body();

    auto *top = new QHBoxLayout;
    top->addWidget(
        this->mutedLabel(QStringLiteral(
            "Die Kampagnen, für die du schon zugeschaut hast. Der "
            "Fortschritt kommt vom Zuschauen im Stream - hier holst du ab, "
            "was fertig ist.")),
        1);
    this->reload_ = this->quietButton(QStringLiteral("Neu laden"));
    top->addWidget(this->reload_, 0, Qt::AlignTop);
    box->addLayout(top);

    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *inner = new QWidget;
    this->list_ = new QVBoxLayout(inner);
    this->list_->setContentsMargins(0, 0, 0, 0);
    this->list_->setSpacing(10);
    this->list_->addStretch(1);
    scroll->setWidget(inner);
    box->addWidget(scroll, 1);

    QObject::connect(this->reload_, &QPushButton::clicked, this, [this] {
        this->load();
    });

    this->load();
}

void DropsWindow::load()
{
    this->say(QStringLiteral("Lade Drops …"));
    this->reload_->setEnabled(false);
    QPointer<DropsWindow> self(this);
    modgql::dropsInProgress(
        [self](const std::vector<modgql::Drop> &drops) {
            if (!self)
            {
                return;
            }
            self->reload_->setEnabled(true);
            self->fill(drops);
        },
        [self](const QString &error) {
            if (!self)
            {
                return;
            }
            self->reload_->setEnabled(true);
            self->fill({});
            self->say(error + QStringLiteral(
                                  " Die Anmeldung steht unter Einstellungen "
                                  "→ Twitch-Extras."),
                      true);
        });
}

void DropsWindow::fill(const std::vector<modgql::Drop> &drops)
{
    // Everything but the stretch at the end goes
    while (this->list_->count() > 1)
    {
        auto *item = this->list_->takeAt(0);
        if (auto *widget = item->widget())
        {
            widget->deleteLater();
        }
        delete item;
    }

    QString campaign;
    int at = 0;
    int earned = 0;
    for (const auto &drop : drops)
    {
        // A heading for each campaign: the game and until when it runs
        if (drop.campaign != campaign)
        {
            campaign = drop.campaign;
            auto title = QStringLiteral("<b>%1</b>").arg(
                (drop.game.isEmpty() ? drop.campaign : drop.game)
                    .toHtmlEscaped());
            if (!drop.game.isEmpty() && drop.campaign != drop.game)
            {
                title += QStringLiteral(" · ") + drop.campaign.toHtmlEscaped();
            }
            if (drop.endsAt.isValid())
            {
                title += QStringLiteral("<br><span style=\"color: #adadb8\">"
                                        "bis %1</span>")
                             .arg(drop.endsAt.toLocalTime().toString(
                                 QStringLiteral("dd.MM. HH:mm")));
            }
            auto *heading = new QLabel(title);
            heading->setWordWrap(true);
            this->list_->insertWidget(at++, heading);
        }

        auto *row = new QWidget;
        auto *line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);

        auto *texts = new QVBoxLayout;
        auto *name = new QLabel(drop.name.toHtmlEscaped());
        name->setWordWrap(true);
        texts->addWidget(name);
        auto *bar = new QProgressBar;
        bar->setRange(0, std::max(1, drop.required));
        bar->setValue(std::min(drop.watched, std::max(1, drop.required)));
        bar->setTextVisible(false);
        bar->setFixedHeight(6);
        texts->addWidget(bar);
        texts->addWidget(this->mutedLabel(
            drop.claimed ? QStringLiteral("Abgeholt")
                         : QStringLiteral("%1 von %2")
                               .arg(minutesText(drop.watched),
                                    minutesText(drop.required))));
        line->addLayout(texts, 1);

        if (drop.claimable())
        {
            earned++;
            auto *claim = this->accentButton(QStringLiteral("Abholen"));
            QObject::connect(claim, &QPushButton::clicked, this,
                             [this, drop, claim] {
                                 this->claim(drop, claim);
                             });
            line->addWidget(claim, 0, Qt::AlignVCenter);
        }
        this->list_->insertWidget(at++, row);
    }

    if (drops.empty())
    {
        this->list_->insertWidget(
            0, this->mutedLabel(QStringLiteral(
                   "Gerade läuft keine Kampagne, für die du schon "
                   "zugeschaut hast.")));
    }
    this->say(earned == 0 ? QString()
              : earned == 1
                  ? QStringLiteral("Ein Drop wartet aufs Abholen.")
                  : QStringLiteral("%1 Drops warten aufs Abholen.").arg(earned));
}

void DropsWindow::claim(const modgql::Drop &drop, QPushButton *button)
{
    button->setEnabled(false);
    QPointer<DropsWindow> self(this);
    QPointer<QPushButton> claimButton(button);
    modgql::claimDrop(
        drop.instanceId,
        [self, name = drop.name] {
            if (!self)
            {
                return;
            }
            self->say(QStringLiteral("„%1“ abgeholt.").arg(name));
            self->load();
        },
        [self, claimButton](const QString &error) {
            if (claimButton)
            {
                claimButton->setEnabled(true);
            }
            if (self)
            {
                self->say(QStringLiteral("Abholen ging nicht: ") + error,
                          true);
            }
        });
}

}  // namespace chatterino
