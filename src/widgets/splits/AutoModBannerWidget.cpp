// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/splits/AutoModBannerWidget.hpp"

#include "Application.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "messages/Message.hpp"
#include "providers/twitch/api/Helix.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "singletons/Settings.hpp"

#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QShortcut>
#include <QShowEvent>
#include <QVBoxLayout>

using namespace Qt::Literals;

namespace chatterino {

namespace {

/// How long the timeout button sends someone away
constexpr int TIMEOUT_SECONDS = 600;
/// How many of the person's own messages stand under theirs
constexpr int CONTEXT_LINES = 3;
constexpr size_t CONTEXT_SCAN = 500;
/// How long a held message waits for a decision before it goes - Twitch
/// lets them run out after about this long, and does not always say so
constexpr qint64 EXPIRE_SECONDS = 5 * 60;
/// How long the banner stays up for one message before it goes away by
/// itself, like the others - the message still waits in the chat
constexpr qint64 SHOW_SECONDS = 30;

const QKeySequence ALLOW_KEY(u"Ctrl+Alt+A"_s);
const QKeySequence DENY_KEY(u"Ctrl+Alt+D"_s);
const QKeySequence TIMEOUT_KEY(u"Ctrl+Alt+T"_s);
const QKeySequence BAN_KEY(u"Ctrl+Alt+B"_s);
const QKeySequence SKIP_KEY(u"Ctrl+Alt+S"_s);

QString keyText(const QKeySequence &key)
{
    return key.toString(QKeySequence::NativeText);
}

bool passes(const TwitchChannel::HeldMessage &held)
{
    const auto kind = getSettings()->autoModBannerKind.getValue();
    if (kind == 1 && !held.blockedTerm)
    {
        return false;
    }
    if (kind == 2 && held.blockedTerm)
    {
        return false;
    }
    return held.blockedTerm ||
           held.level >= getSettings()->autoModBannerMinLevel.getValue();
}

QString ago(const QDateTime &time)
{
    const auto seconds = time.secsTo(QDateTime::currentDateTime());
    if (seconds < 60)
    {
        return u"gerade eben"_s;
    }
    if (seconds < 3600)
    {
        return u"vor %1 Min."_s.arg(seconds / 60);
    }
    return u"vor %1 Std."_s.arg(seconds / 3600);
}

}  // namespace

AutoModBannerWidget::AutoModBannerWidget(QWidget *parent)
    : SplitBanner(parent)
    , messageLabel_(new QLabel(this))
    , reasonLabel_(new QLabel(this))
    , contextLabel_(new QLabel(this))
{
    this->filterButton_ = this->addHeaderButton(
        u"Filter"_s, u"Welche zurückgehaltenen Nachrichten hier stehen"_s);
    this->filterButton_->show();
    QObject::connect(this->filterButton_, &QPushButton::clicked, this, [this] {
        this->showFilterMenu();
    });

    this->messageLabel_->setWordWrap(true);
    this->messageLabel_->setTextFormat(Qt::RichText);
    this->messageLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    this->contentBox()->addWidget(this->messageLabel_);
    this->reasonLabel_->setStyleSheet(MUTED_STYLE);
    this->reasonLabel_->setTextFormat(Qt::RichText);
    this->reasonLabel_->setWordWrap(true);
    this->contentBox()->addWidget(this->reasonLabel_);
    this->contextLabel_->setStyleSheet(MUTED_STYLE);
    this->contextLabel_->setWordWrap(true);
    this->contextLabel_->setTextFormat(Qt::RichText);
    this->contentBox()->addWidget(this->contextLabel_);

    auto *row = new QHBoxLayout;
    row->setSpacing(4);
    const auto button = [this, row](const QString &text, const QString &tip,
                                    const QKeySequence &key) {
        auto *made = new QPushButton(text, this);
        made->setCursor(Qt::PointingHandCursor);
        made->setToolTip(tip + u" (%1)"_s.arg(keyText(key)));
        made->setFocusPolicy(Qt::NoFocus);
        row->addWidget(made);
        return made;
    };
    this->allowButton_ = button(u"Erlauben"_s,
                                u"Die Nachricht erscheint im Chat"_s, ALLOW_KEY);
    this->denyButton_ = button(u"Ablehnen"_s,
                               u"Die Nachricht bleibt weg"_s, DENY_KEY);
    this->timeoutButton_ =
        button(u"+ Timeout"_s,
               u"Ablehnen und die Person für 10 Minuten in den Timeout"_s,
               TIMEOUT_KEY);
    this->banButton_ = button(u"+ Bann"_s, u"Ablehnen und die Person bannen"_s,
                              BAN_KEY);
    row->addStretch(1);
    this->skipButton_ =
        button(u"Überspringen"_s,
               u"Erst die nächste - diese kommt danach wieder"_s, SKIP_KEY);
    this->contentBox()->addLayout(row);

    QObject::connect(this->allowButton_, &QPushButton::clicked, this, [this] {
        this->decide(true, 0);
    });
    QObject::connect(this->denyButton_, &QPushButton::clicked, this, [this] {
        this->decide(false, 0);
    });
    QObject::connect(this->timeoutButton_, &QPushButton::clicked, this,
                     [this] {
                         this->decide(false, TIMEOUT_SECONDS);
                     });
    QObject::connect(this->banButton_, &QPushButton::clicked, this, [this] {
        this->decide(false, -1);
    });
    QObject::connect(this->skipButton_, &QPushButton::clicked, this, [this] {
        this->skip();
    });

    this->hide();

    for (auto *setting : {&getSettings()->autoModBannerKind,
                          &getSettings()->autoModBannerMinLevel})
    {
        setting->connect(
            [this] {
                this->refresh();
            },
            this->connections_, false);
    }
    getSettings()->showAutoModBanner.connect(
        [this] {
            this->refresh();
        },
        this->connections_, false);

    this->scaleChangedEvent(this->scale());
}

void AutoModBannerWidget::attachShortcuts(QWidget *host)
{
    const auto add = [this, host](const QKeySequence &key, auto action) {
        auto *shortcut = new QShortcut(key, host);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        QObject::connect(shortcut, &QShortcut::activated, this,
                         [this, action] {
                             if (this->isVisible())
                             {
                                 action();
                             }
                         });
    };
    add(ALLOW_KEY, [this] {
        this->decide(true, 0);
    });
    add(DENY_KEY, [this] {
        this->decide(false, 0);
    });
    add(TIMEOUT_KEY, [this] {
        this->decide(false, TIMEOUT_SECONDS);
    });
    add(BAN_KEY, [this] {
        this->decide(false, -1);
    });
    add(SKIP_KEY, [this] {
        this->skip();
    });
}

void AutoModBannerWidget::setChannel(TwitchChannel *channel)
{
    this->signalHolder_.clear();
    this->channel_ = channel;
    this->skipped_.clear();
    this->note_.clear();
    this->shownId_.clear();
    this->newestSeen_.clear();
    this->setDismissed(false);

    if (channel != nullptr)
    {
        this->signalHolder_.managedConnect(channel->heldMessagesChanged,
                                           [this] {
                                               this->refresh();
                                           });
        this->signalHolder_.managedConnect(channel->userStateChanged, [this] {
            this->refresh();
        });
    }

    this->refresh();
}

QString AutoModBannerWidget::current() const
{
    if (this->channel_ == nullptr)
    {
        return {};
    }
    // Skipped ones come again once nothing else is left
    QString fallback;
    for (const auto &held : this->channel_->heldMessages())
    {
        if (!passes(held))
        {
            continue;
        }
        if (!this->skipped_.contains(held.id))
        {
            return held.id;
        }
        if (fallback.isEmpty())
        {
            fallback = held.id;
        }
    }
    return fallback;
}

void AutoModBannerWidget::refresh()
{
    const auto id = this->current();
    if (id.isEmpty() || !getSettings()->showAutoModBanner ||
        !this->channel_->hasModRights())
    {
        this->stopCountdown();
        this->setTimeShare(-1);
        this->hide();
        return;
    }
    // Put away after its time; a message held back after that opens it again
    const auto &newest = this->channel_->heldMessages().back().id;
    if (newest != this->newestSeen_)
    {
        this->newestSeen_ = newest;
        this->setDismissed(false);
    }
    if (this->isDismissed())
    {
        this->stopCountdown();
        this->hide();
        return;
    }
    if (id != this->shownId_)
    {
        this->shownId_ = id;
        this->shownSince_ = QDateTime::currentDateTime();
    }
    const auto &all = this->channel_->heldMessages();
    const auto it = std::ranges::find(all, id, &TwitchChannel::HeldMessage::id);
    const auto &held = *it;
    const auto waiting = std::ranges::count_if(all, passes);

    this->headerLabel()->setText(
        waiting == 1 ? u"AutoMod hält <b>1</b> Nachricht zurück"_s
                     : u"AutoMod hält <b>%1</b> Nachrichten zurück"_s.arg(
                           waiting));

    const auto name = held.userName.isEmpty() ? held.userLogin : held.userName;
    this->messageLabel_->setText(u"<b>%1</b>: %2"_s.arg(
        name.toHtmlEscaped(), held.text.toHtmlEscaped()));

    auto reason = u"%1 · %2"_s.arg(held.reason, ago(held.heldAt)).toHtmlEscaped();
    if (!this->note_.isEmpty())
    {
        reason += u" · <span style=\"color:%1\">%2</span>"_s.arg(
            this->noteIsError_ ? u"#ff6b6b"_s : u"#3ecf8e"_s,
            this->note_.toHtmlEscaped());
    }
    this->reasonLabel_->setText(reason);

    // What they wrote before, so the held message is not judged alone
    QStringList lines;
    const auto snapshot = this->channel_->getMessageSnapshot(CONTEXT_SCAN);
    for (auto message = snapshot.rbegin(); message != snapshot.rend();
         ++message)
    {
        if ((*message)->loginName.compare(held.userLogin,
                                          Qt::CaseInsensitive) != 0 ||
            (*message)->messageText.isEmpty())
        {
            continue;
        }
        lines.prepend(u"%1 %2"_s.arg(
            (*message)->serverReceivedTime.toLocalTime().toString(u"HH:mm"_s),
            (*message)->messageText.toHtmlEscaped()));
        if (lines.size() == CONTEXT_LINES)
        {
            break;
        }
    }
    this->contextLabel_->setText(
        lines.isEmpty() ? u"Noch nichts anderes von %1 im Chat."_s.arg(
                              name.toHtmlEscaped())
                        : u"Zuletzt von %1:<br>"_s.arg(name.toHtmlEscaped()) +
                              lines.join(u"<br>"_s));
    this->contextLabel_->setVisible(true);
    this->skipButton_->setVisible(waiting > 1);

    this->show();
    this->startCountdown();
}

void AutoModBannerWidget::tickCountdown()
{
    if (this->channel_ == nullptr)
    {
        return;
    }
    const auto now = QDateTime::currentDateTime();
    QStringList expired;
    for (const auto &held : this->channel_->heldMessages())
    {
        if (held.heldAt.secsTo(now) >= EXPIRE_SECONDS)
        {
            expired.push_back(held.id);
        }
    }
    // Removing one refreshes the banner, which shows the next or hides it
    for (const auto &id : expired)
    {
        this->skipped_.remove(id);
        this->channel_->removeHeldMessage(id);
    }

    const auto id = this->current();
    const auto &all = this->channel_->heldMessages();
    const auto it = std::ranges::find(all, id, &TwitchChannel::HeldMessage::id);
    if (it == all.end())
    {
        this->setTimeShare(-1);
        return;
    }
    const auto left = SHOW_SECONDS - this->shownSince_.secsTo(now);
    if (left <= 0)
    {
        this->setDismissed(true);
        this->stopCountdown();
        this->setTimeShare(-1);
        this->hide();
        return;
    }
    this->setTimeShare(double(left) / double(SHOW_SECONDS));
}

void AutoModBannerWidget::decide(bool allow, int punish)
{
    const auto id = this->current();
    if (id.isEmpty() || this->channel_ == nullptr)
    {
        return;
    }
    const auto &all = this->channel_->heldMessages();
    const auto it = std::ranges::find(all, id, &TwitchChannel::HeldMessage::id);
    const auto held = *it;
    const auto me = getApp()->getAccounts()->twitch.getCurrent()->getUserId();
    const auto roomId = this->channel_->roomId();
    QPointer<AutoModBannerWidget> self(this);
    auto *channel = this->channel_;

    this->note_.clear();
    getHelix()->manageAutoModMessages(
        me, held.id, allow ? u"ALLOW"_s : u"DENY"_s,
        [self, channel, id] {
            if (self && self->channel_ == channel)
            {
                channel->removeHeldMessage(id);
            }
        },
        [self, channel, id](HelixAutoModMessageError error) {
            if (!self || self->channel_ != channel)
            {
                return;
            }
            // Decided by someone else already - nothing left to do here
            if (error == HelixAutoModMessageError::MessageAlreadyProcessed ||
                error == HelixAutoModMessageError::MessageNotFound)
            {
                channel->removeHeldMessage(id);
                return;
            }
            self->note_ =
                error == HelixAutoModMessageError::UserNotAuthorized
                    ? u"Das darfst du hier nicht mehr."_s
                    : u"Twitch hat das nicht angenommen."_s;
            self->noteIsError_ = true;
            self->refresh();
        });

    if (punish != 0 && !held.userId.isEmpty())
    {
        getHelix()->banUser(
            roomId, me, held.userId,
            punish > 0 ? std::optional<int>(punish) : std::nullopt,
            u"AutoMod"_s, [] {},
            [self](auto, const QString &message) {
                if (!self)
                {
                    return;
                }
                self->note_ = message.isEmpty()
                                  ? u"Strafe ging nicht durch."_s
                                  : message;
                self->noteIsError_ = true;
                self->refresh();
            });
    }
}

void AutoModBannerWidget::skip()
{
    const auto id = this->current();
    if (id.isEmpty())
    {
        return;
    }
    this->skipped_.insert(id);
    // Once everything was skipped, round again from the start
    if (this->current() == id)
    {
        this->skipped_.clear();
        this->skipped_.insert(id);
    }
    this->note_.clear();
    this->refresh();
}

void AutoModBannerWidget::showFilterMenu()
{
    QMenu menu(this);
    const auto kind = getSettings()->autoModBannerKind.getValue();
    for (const auto &[text, value] :
         {std::pair{"Alles", 0}, std::pair{"Nur blockierte Begriffe", 1},
          std::pair{"Nur AutoMod selbst", 2}})
    {
        auto *action = menu.addAction(QString::fromUtf8(text), [value] {
            getSettings()->autoModBannerKind.setValue(value);
        });
        action->setCheckable(true);
        action->setChecked(kind == value);
    }
    menu.addSeparator();
    const auto level = getSettings()->autoModBannerMinLevel.getValue();
    for (int value = 0; value <= 4; ++value)
    {
        auto *action = menu.addAction(
            value == 0 ? u"Jede Stufe"_s : u"Ab Stufe %1"_s.arg(value),
            [value] {
                getSettings()->autoModBannerMinLevel.setValue(value);
            });
        action->setCheckable(true);
        action->setChecked(level == value);
    }
    menu.exec(QCursor::pos());
}

void AutoModBannerWidget::showEvent(QShowEvent *event)
{
    SplitBanner::showEvent(event);
    this->visibilityChanged.invoke();
}

void AutoModBannerWidget::hideEvent(QHideEvent *event)
{
    SplitBanner::hideEvent(event);
    this->visibilityChanged.invoke();
}

void AutoModBannerWidget::scaleChangedEvent(float newScale)
{
    SplitBanner::scaleChangedEvent(newScale);

    for (auto *label :
         {this->messageLabel_, this->reasonLabel_, this->contextLabel_})
    {
        QFont font = label->font();
        font.setPointSizeF((label == this->messageLabel_ ? 10.0F : 9.0F) *
                           newScale);
        label->setFont(font);
    }
}

}  // namespace chatterino
