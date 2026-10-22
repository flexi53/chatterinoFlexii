// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/CrossBanWindow.hpp"

#include "Application.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "providers/twitch/api/Helix.hpp"
#include "providers/twitch/api/ModHelix.hpp"
#include "providers/twitch/TwitchAccount.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>

#include <memory>

namespace chatterino {

namespace {

constexpr int ID_ROLE = Qt::UserRole;
constexpr int LOGIN_ROLE = Qt::UserRole + 1;

}  // namespace

CrossBanWindow::CrossBanWindow(const QString &target, bool ban,
                               const QString &reason,
                               const QString &fromChannel, QWidget *parent)
    : ModToolWindow(QStringLiteral("crossban"), fromChannel,
                    ban ? QStringLiteral("%1 überall bannen").arg(target)
                        : QStringLiteral("%1 überall entbannen").arg(target),
                    QSize(420, 520), parent)
    , target_(target.toLower())
    , ban_(ban)
    , fromChannel_(fromChannel.toLower())
{
    auto *box = this->body();

    box->addWidget(this->mutedLabel(
        ban ? QStringLiteral("Bannt %1 dauerhaft in jedem Kanal, den du "
                             "anhakst. Zur Auswahl stehen alle Kanäle, in "
                             "denen du Mod bist.")
                  .arg(this->target_)
            : QStringLiteral("Hebt den Bann von %1 in jedem Kanal auf, den du "
                             "anhakst.")
                  .arg(this->target_)));

    if (ban)
    {
        this->reason_ = new QLineEdit(reason);
        this->reason_->setPlaceholderText(QStringLiteral("Grund (optional)"));
        this->reason_->setMaxLength(500);
        box->addWidget(this->reason_);
    }

    auto *row = new QHBoxLayout;
    this->filter_ = new QLineEdit;
    this->filter_->setPlaceholderText(QStringLiteral("Kanäle filtern …"));
    this->filter_->setClearButtonEnabled(true);
    row->addWidget(this->filter_, 1);
    auto *all = this->quietButton(QStringLiteral("Alle"));
    auto *none = this->quietButton(QStringLiteral("Keine"));
    row->addWidget(all);
    row->addWidget(none);
    box->addLayout(row);

    this->list_ = new QListWidget;
    this->list_->setSelectionMode(QAbstractItemView::NoSelection);
    box->addWidget(this->list_, 1);

    this->go_ = this->accentButton({});
    box->addWidget(this->go_, 0, Qt::AlignRight);
    this->go_->setEnabled(false);

    QObject::connect(this->filter_, &QLineEdit::textChanged, this,
                     [this](const QString &text) {
                         for (int i = 0; i < this->list_->count(); ++i)
                         {
                             auto *item = this->list_->item(i);
                             item->setHidden(
                                 !text.isEmpty() &&
                                 !item->text().contains(text,
                                                        Qt::CaseInsensitive));
                         }
                     });
    // Alle and Keine reach what the filter shows, so "filter, then all"
    // ticks just those
    const auto tickShown = [this](bool on) {
        for (int i = 0; i < this->list_->count(); ++i)
        {
            auto *item = this->list_->item(i);
            if (!item->isHidden())
            {
                item->setCheckState(on ? Qt::Checked : Qt::Unchecked);
            }
        }
    };
    QObject::connect(all, &QPushButton::clicked, this, [tickShown] {
        tickShown(true);
    });
    QObject::connect(none, &QPushButton::clicked, this, [tickShown] {
        tickShown(false);
    });
    QObject::connect(this->list_, &QListWidget::itemChanged, this, [this] {
        this->refreshButton();
    });
    QObject::connect(this->go_, &QPushButton::clicked, this, [this] {
        this->run();
    });

    this->refreshButton();
    this->loadChannels();
}

void CrossBanWindow::loadChannels()
{
    this->say(QStringLiteral("Frage Twitch, wo du Mod bist …"));
    QPointer<CrossBanWindow> self(this);
    modhelix::moderatedChannels(
        this,
        [self](std::vector<modhelix::ModeratedChannel> channels) {
            if (!self)
            {
                return;
            }
            std::ranges::sort(channels, [](const auto &a, const auto &b) {
                return a.login < b.login;
            });
            // Where it was opened first, ticked
            const auto from = std::ranges::find(
                channels, self->fromChannel_, &modhelix::ModeratedChannel::login);
            if (from != channels.end())
            {
                std::rotate(channels.begin(), from, from + 1);
            }
            for (const auto &channel : channels)
            {
                auto *item = new QListWidgetItem(
                    channel.displayName.compare(channel.login,
                                                Qt::CaseInsensitive) == 0
                        ? channel.displayName
                        : QStringLiteral("%1 (%2)").arg(channel.displayName,
                                                        channel.login));
                item->setData(ID_ROLE, channel.id);
                item->setData(LOGIN_ROLE, channel.login);
                item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
                item->setCheckState(channel.login == self->fromChannel_
                                        ? Qt::Checked
                                        : Qt::Unchecked);
                self->list_->addItem(item);
            }
            self->say(channels.empty()
                          ? QStringLiteral("Du bist in keinem Kanal Mod.")
                          : QStringLiteral("Mod in %1 Kanälen.")
                                .arg(channels.size()));
            self->refreshButton();
        },
        [self](const QString &error) {
            if (self)
            {
                self->say(error, true);
            }
        });
}

void CrossBanWindow::refreshButton()
{
    int ticked = 0;
    for (int i = 0; i < this->list_->count(); ++i)
    {
        if (this->list_->item(i)->checkState() == Qt::Checked)
        {
            ticked++;
        }
    }
    const auto where = ticked == 1 ? QStringLiteral("1 Kanal")
                                   : QStringLiteral("%1 Kanälen").arg(ticked);
    this->go_->setText(this->ban_ ? QStringLiteral("In %1 bannen").arg(where)
                                  : QStringLiteral("In %1 entbannen").arg(where));
    this->go_->setEnabled(ticked > 0 && !this->running_);
}

void CrossBanWindow::run()
{
    struct Job {
        QListWidgetItem *item;
        QString channelId;
    };
    auto jobs = std::make_shared<std::vector<Job>>();
    for (int i = 0; i < this->list_->count(); ++i)
    {
        auto *item = this->list_->item(i);
        if (item->checkState() == Qt::Checked)
        {
            jobs->push_back({item, item->data(ID_ROLE).toString()});
        }
    }
    if (jobs->empty())
    {
        return;
    }

    this->running_ = true;
    this->refreshButton();
    this->say(QStringLiteral("Suche %1 …").arg(this->target_));

    const auto me = getApp()->getAccounts()->twitch.getCurrent()->getUserId();
    const auto reason = this->reason_ != nullptr ? this->reason_->text().trimmed()
                                                 : QString();
    QPointer<CrossBanWindow> self(this);

    getHelix()->getUserByName(
        this->target_,
        [self, jobs, me, reason](const HelixUser &user) {
            if (!self)
            {
                return;
            }
            auto left = std::make_shared<int>(int(jobs->size()));
            auto failed = std::make_shared<int>(0);
            const auto finished = [self, left, failed, total = jobs->size()] {
                if (!self || --*left > 0)
                {
                    return;
                }
                self->running_ = false;
                self->refreshButton();
                const auto good = int(total) - *failed;
                self->say(*failed == 0
                              ? QStringLiteral("Fertig: in %1 von %1 Kanälen.")
                                    .arg(good)
                              : QStringLiteral("In %1 von %2 Kanälen geklappt "
                                               "- woran es sonst lag, steht "
                                               "neben dem Kanal.")
                                    .arg(good)
                                    .arg(total),
                          *failed > 0);
            };
            for (const auto &job : *jobs)
            {
                QPointer<CrossBanWindow> guard(self);
                auto *item = job.item;
                const auto base = item->text().section(QStringLiteral("  ·"), 0, 0);
                const auto mark = [guard, item, base, finished,
                                   failed](bool ok, const QString &why) {
                    if (!guard)
                    {
                        return;
                    }
                    item->setText(ok ? base + QStringLiteral("  · ✓")
                                     : base + QStringLiteral("  · ✗ ") + why);
                    item->setCheckState(ok ? Qt::Unchecked : Qt::Checked);
                    if (!ok)
                    {
                        (*failed)++;
                    }
                    finished();
                };
                if (self->ban_)
                {
                    getHelix()->banUser(
                        job.channelId, me, user.id, std::nullopt, reason,
                        [mark] {
                            mark(true, {});
                        },
                        [mark](auto error, const QString &message) {
                            mark(false,
                                 error == HelixBanUserError::TargetBanned
                                     ? QStringLiteral("schon gebannt")
                                     : message.isEmpty()
                                         ? QStringLiteral("ging nicht")
                                         : message);
                        });
                }
                else
                {
                    getHelix()->unbanUser(
                        job.channelId, me, user.id,
                        [mark] {
                            mark(true, {});
                        },
                        [mark](auto, const QString &message) {
                            mark(false, message.isEmpty()
                                            ? QStringLiteral("ging nicht")
                                            : message);
                        });
                }
            }
        },
        [self] {
            if (!self)
            {
                return;
            }
            self->running_ = false;
            self->refreshButton();
            self->say(QStringLiteral("Den Account %1 gibt es nicht.")
                          .arg(self->target_),
                      true);
        });
}

}  // namespace chatterino
