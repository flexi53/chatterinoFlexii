// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/GifPopup.hpp"

#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "providers/twitch/api/ModGql.hpp"
#include "providers/twitch/ProfilePictures.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "util/RoundPixmap.hpp"
#include "util/UiStyle.hpp"
#include "widgets/dialogs/SettingsDialog.hpp"
#include "widgets/Label.hpp"

#include <QBuffer>
#include <QButtonGroup>
#include <QDateTime>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QGridLayout>
#include <QHash>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QMovie>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QSizeGrip>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <functional>
#include <utility>

namespace chatterino {

namespace {

constexpr int AVATAR_SIZE = 44;
constexpr int TILE_WIDTH = 124;
constexpr int TILE_COLUMNS = 3;
constexpr int GIF_TILE_HEIGHT = 96;
/// How long a search waits for the typing to stop
constexpr int GIF_SEARCH_DELAY_MS = 400;

/// The pages, in the order they are added
enum Page {
    LoginPage = 0,
    GifPage = 1,
};

/// When the next GIF may go out, by channel id - Twitch lets one through
/// every 30 seconds, whichever window it was sent from
QHash<QString, QDateTime> &gifWaits()
{
    static QHash<QString, QDateTime> waits;
    return waits;
}

class GifTile : public QWidget
{
public:
    GifTile(giphy::Gif gif, QWidget *parent)
        : QWidget(parent)
        , gif_(std::move(gif))
    {
        this->setFixedSize(TILE_WIDTH, GIF_TILE_HEIGHT);
        this->setCursor(Qt::PointingHandCursor);
        this->setToolTip(this->gif_.title +
                         QStringLiteral("\n\nKlick: schicken · Rechtsklick: "
                                        "Favorit"));
        this->fetch(this->gif_.still, [this](const QByteArray &bytes) {
            this->still_.loadFromData(bytes);
            this->update();
        });
    }

    std::function<void()> onClick;
    std::function<void()> onFavorite;

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);

        const QRectF whole = QRectF(this->rect()).adjusted(1, 1, -1, -1);
        QPainterPath round;
        round.addRoundedRect(whole, 8, 8);
        painter.setClipPath(round);
        painter.fillRect(whole, getTheme()->isLightTheme()
                                    ? QColor(0, 0, 0, 18)
                                    : QColor(255, 255, 255, 14));

        // The moving one while the pointer is on it, the still one otherwise;
        // either fills the tile, the middle of it showing
        const auto frame = this->movie_ != nullptr && this->hovered_
                               ? this->movie_->currentPixmap()
                               : this->still_;
        if (!frame.isNull())
        {
            const auto size =
                QSizeF(frame.size()).scaled(whole.size(),
                                            Qt::KeepAspectRatioByExpanding);
            QRectF where(QPointF(), size);
            where.moveCenter(whole.center());
            painter.drawPixmap(where, frame, QRectF(frame.rect()));
        }
        painter.setClipping(false);

        if (giphy::isFavorite(this->gif_.id))
        {
            auto font = this->font();
            font.setPointSizeF(font.pointSizeF() * 1.2);
            painter.setFont(font);
            const QRectF star(whole.right() - 24, whole.top() + 3, 21, 21);
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(0, 0, 0, 120));
            painter.drawEllipse(star);
            painter.setPen(QColor("#ffd34d"));
            painter.drawText(star, Qt::AlignCenter, QStringLiteral("★"));
        }

        if (this->hovered_)
        {
            painter.setPen(QPen(getTheme()->accent, 2));
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(whole.adjusted(1, 1, -1, -1), 7, 7);
        }
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        event->accept();
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (!this->rect().contains(event->position().toPoint()))
        {
            return;
        }
        if (event->button() == Qt::LeftButton && this->onClick)
        {
            auto onClick = this->onClick;
            onClick();
        }
        else if (event->button() == Qt::RightButton)
        {
            QMenu menu;
            auto *favorite = menu.addAction(
                giphy::isFavorite(this->gif_.id)
                    ? QStringLiteral("Aus den Favoriten nehmen")
                    : QStringLiteral("Zu den Favoriten"));
            if (menu.exec(event->globalPosition().toPoint()) == favorite &&
                this->onFavorite)
            {
                auto onFavorite = this->onFavorite;
                onFavorite();
                this->update();
            }
        }
    }

    void enterEvent(QEnterEvent * /*event*/) override
    {
        this->hovered_ = true;
        if (this->movie_ != nullptr)
        {
            this->movie_->setPaused(false);
        }
        else if (!this->fetchingMoving_ && !this->gif_.moving.isEmpty())
        {
            // Only fetched once the pointer comes - two dozen moving GIFs at
            // once would cost more than the window is worth
            this->fetchingMoving_ = true;
            this->fetch(this->gif_.moving, [this](const QByteArray &bytes) {
                this->movingBytes_ = bytes;
                this->buffer_ = new QBuffer(&this->movingBytes_, this);
                this->movie_ = new QMovie(this->buffer_, {}, this);
                QObject::connect(this->movie_, &QMovie::frameChanged, this,
                                 [this] {
                                     this->update();
                                 });
                this->movie_->start();
                this->movie_->setPaused(!this->hovered_);
            });
        }
        this->update();
    }

    void leaveEvent(QEvent * /*event*/) override
    {
        this->hovered_ = false;
        if (this->movie_ != nullptr)
        {
            this->movie_->setPaused(true);
        }
        this->update();
    }

private:
    void fetch(const QString &url, std::function<void(QByteArray)> done)
    {
        if (url.isEmpty())
        {
            return;
        }
        NetworkRequest(QUrl(url))
            .timeout(15000)
            .caller(this)
            .onSuccess([done](const NetworkResult &result) {
                done(result.getData());
            })
            .execute();
    }

    giphy::Gif gif_;
    bool hovered_ = false;
    bool fetchingMoving_ = false;
    QPixmap still_;
    QByteArray movingBytes_;
    QBuffer *buffer_{};
    QMovie *movie_{};
};


QLabel *mutedLabel(const QString &text = {})
{
    auto *label = new QLabel(text);
    label->setWordWrap(true);
    label->setStyleSheet(
        QStringLiteral("color: %1;")
            .arg(getTheme()->messages.textColors.system.name()));
    return label;
}

}  // namespace

GifPopup::GifPopup(const std::shared_ptr<TwitchChannel> &channel,
                   QWidget *parent)
    : BasePopup(
          {
              BaseWindow::EnableCustomFrame,
              BaseWindow::DisableLayoutSave,
              BaseWindow::BoundsCheckOnShow,
          },
          parent)
    , channel_(channel)
    , channelLogin_(channel->getName().toLower())
    , channelId_(channel->roomId())
{
    this->setWindowTitle(QStringLiteral("GIFs – #%1").arg(this->channelLogin_));
    this->setAttribute(Qt::WA_DeleteOnClose);
    this->setMinimumWidth(TILE_WIDTH * TILE_COLUMNS + 80);

    auto *layout = new QVBoxLayout(this->getLayoutContainer());
    // Look -> Style: Compact keeps less room, as the alert windows do
    const auto margin = uistyle::alertMargin();
    layout->setContentsMargins(margin, margin, margin, margin);
    layout->setSpacing(uistyle::compact() ? 5 : 8);

    this->buildHead(layout);

    this->pages_ = new QStackedWidget;
    this->pages_->addWidget(this->buildLoginPage());
    this->pages_->addWidget(this->buildGifPage());
    layout->addWidget(this->pages_, 1);

    auto *bottom = new QHBoxLayout;
    this->status_ = new QLabel;
    this->status_->setWordWrap(true);
    bottom->addWidget(this->status_, 1);
    // Something to grab, since the window's size is meant to be changed
    bottom->addWidget(new QSizeGrip(this), 0, Qt::AlignBottom | Qt::AlignRight);
    layout->addLayout(bottom);

    this->connections_.managedConnect(modgql::loginChanged(), [this] {
        this->loggedIn_ = modgql::currentLogin().has_value();
        this->showState();
    });

    this->applyStyles();

    // The size a viewer last dragged it to
    const auto width = getSettings()->gifWindowWidth.getValue();
    const auto height = getSettings()->gifWindowHeight.getValue();
    if (width > 0 && height > 0)
    {
        this->resize(width, height);
    }
    else
    {
        this->resize(this->minimumWidth(), 460);
    }

    QPointer<GifPopup> self(this);
    modgql::whenReady(this, [self](bool loggedIn) {
        if (!self)
        {
            return;
        }
        self->loggedIn_ = loggedIn;
        self->showState();
    });
    this->showState();
}

void GifPopup::placeAbove(const QWidget *anchor)
{
    // Where it was last moved to, as the alert windows do - bounds checked,
    // so a place on a screen since unplugged still ends up on one
    if (getSettings()->gifWindowPositionSaved)
    {
        this->moveTo(QPoint(getSettings()->gifWindowX.getValue(),
                            getSettings()->gifWindowY.getValue()),
                     widgets::BoundsChecking::DesiredPosition);
        return;
    }
    if (anchor == nullptr)
    {
        return;
    }
    const auto corner = anchor->mapToGlobal(QPoint(anchor->width(), 0));
    this->moveTo(QPoint(corner.x() - this->width(),
                        corner.y() - this->height() - 6),
                 widgets::BoundsChecking::DesiredPosition);
}

void GifPopup::showEvent(QShowEvent *event)
{
    BasePopup::showEvent(event);
    // What it came up with, so a size or place given to it by hand can be
    // told apart - the first time only
    if (!this->shownSize_.isValid())
    {
        this->shownSize_ = this->size();
        this->shownPos_ = this->pos();
    }
    if (this->search_->isVisible())
    {
        this->search_->setFocus();
    }
}

void GifPopup::hideEvent(QHideEvent *event)
{
    // Kept only where it was changed by hand, as the alert windows do
    if (this->shownSize_.isValid() && this->size() != this->shownSize_)
    {
        getSettings()->gifWindowWidth.setValue(this->width());
        getSettings()->gifWindowHeight.setValue(this->height());
    }
    if (this->shownSize_.isValid() && this->pos() != this->shownPos_)
    {
        getSettings()->gifWindowX.setValue(this->x());
        getSettings()->gifWindowY.setValue(this->y());
        getSettings()->gifWindowPositionSaved.setValue(true);
    }
    BasePopup::hideEvent(event);
}

void GifPopup::buildHead(QVBoxLayout *layout)
{
    // The channel, laid out like the top of the points window
    auto *head = new QHBoxLayout;
    head->setSpacing(12);

    this->avatar_ = new QLabel;
    this->avatar_->setFixedSize(AVATAR_SIZE, AVATAR_SIZE);
    head->addWidget(this->avatar_, 0, Qt::AlignTop);
    {
        const auto ratio = this->devicePixelRatioF();
        const auto side = qRound(AVATAR_SIZE * ratio);
        QPointer<QLabel> avatar(this->avatar_);
        profilepictures::pixmap(this->channelLogin_, side, this,
                                [avatar, side, ratio](const QPixmap &picture) {
                                    if (!avatar)
                                    {
                                        return;
                                    }
                                    auto round = roundPixmap(picture, side);
                                    round.setDevicePixelRatio(ratio);
                                    avatar->setPixmap(round);
                                });
    }

    auto *who = new QVBoxLayout;
    who->setSpacing(2);
    this->name_ = new Label(profilepictures::displayName(this->channelLogin_));
    this->name_->setFontStyle(FontStyle::UiMediumBold);
    this->name_->setPadding(QMargins(0, 0, 0, 0));
    who->addWidget(this->name_);
    this->details_ = mutedLabel(
        QStringLiteral("#%1 · GIFs schicken").arg(this->channelLogin_));
    who->addWidget(this->details_);
    who->addStretch(1);
    head->addLayout(who, 1);
    {
        QPointer<Label> name(this->name_);
        profilepictures::whenKnown(this->channelLogin_, this,
                                   [name](const TwitchProfile &profile) {
                                       if (name)
                                       {
                                           name->setText(profile.displayName);
                                       }
                                   });
    }

    layout->addLayout(head);
}

QWidget *GifPopup::buildLoginPage()
{
    // Until the login is there, the window shows only that, rather than
    // tiles that look as if they should work
    auto *page = new QWidget;
    auto *box = new QVBoxLayout(page);
    box->setContentsMargins(16, 16, 16, 16);
    box->addStretch(1);
    auto *title = new QLabel(QStringLiteral("Noch nicht angemeldet"));
    auto font = title->font();
    font.setBold(true);
    font.setPointSizeF(font.pointSizeF() * 1.1);
    title->setFont(font);
    box->addWidget(title, 0, Qt::AlignHCenter);
    auto *text = mutedLabel(QStringLiteral(
        "GIFs schicken läuft wie Kanalpunkte, Umfragen und Wetten über eine "
        "eigene Anmeldung als Twitch-App. Die machst du einmal unter "
        "Einstellungen → Twitch-Extras: Code holen, auf twitch.tv/activate "
        "eingeben, fertig. Danach geht es hier von selbst weiter."));
    text->setAlignment(Qt::AlignHCenter);
    box->addWidget(text);
    box->addSpacing(8);
    auto *open = new QPushButton(QStringLiteral("Jetzt anmelden …"));
    open->setCursor(Qt::PointingHandCursor);
    this->accentButtons_.push_back(open);
    QObject::connect(open, &QPushButton::clicked, this, [this] {
        SettingsDialog::showDialog(this, SettingsDialogPreference::TwitchExtras);
    });
    box->addWidget(open, 0, Qt::AlignHCenter);
    box->addStretch(1);
    return page;
}

void GifPopup::applyStyles()
{
    const auto *theme = getTheme();
    const auto quiet = uistyle::quietButtonStyle();
    for (auto *button : this->quietButtons_)
    {
        button->setStyleSheet(quiet);
    }
    const auto accent = theme->accent;
    for (auto *button : this->accentButtons_)
    {
        button->setStyleSheet(uistyle::accentButtonStyle(accent));
        auto font = button->font();
        font.setBold(true);
        button->setFont(font);
        auto *glow = new QGraphicsDropShadowEffect(button);
        glow->setOffset(0, 0);
        glow->setBlurRadius(14);
        glow->setColor(accent);
        button->setGraphicsEffect(glow);
    }
    this->details_->setStyleSheet(
        QStringLiteral("color: %1;")
            .arg(theme->messages.textColors.system.name()));
}

void GifPopup::themeChangedEvent()
{
    BasePopup::themeChangedEvent();
    if (this->details_ != nullptr)
    {
        this->applyStyles();
    }
}

void GifPopup::showState()
{
    if (!this->loggedIn_)
    {
        this->pages_->setCurrentIndex(LoginPage);
        return;
    }
    this->pages_->setCurrentIndex(GifPage);
    this->loadPicker();
    this->showWait();
}

void GifPopup::say(const QString &text, bool error)
{
    this->status_->setStyleSheet(
        error ? QStringLiteral("color: #ff6b6b;")
              : QStringLiteral("color: %1;")
                    .arg(getTheme()->messages.textColors.system.name()));
    this->status_->setText(text);
}

pajlada::Signals::Signal<QString> &GifPopup::requested()
{
    static pajlada::Signals::Signal<QString> signal;
    return signal;
}

QWidget *GifPopup::buildGifPage()
{
    auto *page = new QWidget;
    auto *box = new QVBoxLayout(page);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(6);

    auto *row = new QHBoxLayout;
    row->setSpacing(4);
    this->search_ = new QLineEdit;
    this->search_->setPlaceholderText(QStringLiteral("GIPHY durchsuchen …"));
    this->search_->setMaxLength(giphy::MAX_SEARCH);
    this->search_->setClearButtonEnabled(true);
    row->addWidget(this->search_, 1);
    auto *which = new QButtonGroup(page);
    which->setExclusive(true);
    this->trending_ = new QPushButton(QStringLiteral("Beliebt"));
    this->favorites_ = new QPushButton(QStringLiteral("★ Favoriten"));
    for (auto *button : {this->trending_, this->favorites_})
    {
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
        this->quietButtons_.push_back(button);
        which->addButton(button);
        row->addWidget(button);
    }
    this->trending_->setChecked(true);
    box->addLayout(row);

    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setStyleSheet(QStringLiteral("QScrollArea, QScrollArea > QWidget "
                                         "> QWidget { background: "
                                         "transparent; }"));
    auto *inner = new QWidget;
    auto *list = new QVBoxLayout(inner);
    list->setContentsMargins(0, 0, 0, 0);
    this->empty_ = mutedLabel();
    this->empty_->hide();
    list->addWidget(this->empty_);
    this->grid_ = new QGridLayout;
    this->grid_->setSpacing(8);
    this->grid_->setAlignment(Qt::AlignTop | Qt::AlignHCenter);
    list->addLayout(this->grid_);
    this->more_ = new QPushButton(QStringLiteral("Mehr laden"));
    this->more_->setCursor(Qt::PointingHandCursor);
    this->more_->hide();
    this->quietButtons_.push_back(this->more_);
    list->addWidget(this->more_, 0, Qt::AlignHCenter);
    list->addStretch(1);
    scroll->setWidget(inner);
    box->addWidget(scroll, 1);

    // GIPHY asks to be named where its GIFs are shown
    auto *credit = mutedLabel(QStringLiteral("GIFs von GIPHY"));
    credit->setAlignment(Qt::AlignRight);
    box->addWidget(credit);

    this->delay_ = new QTimer(this);
    this->delay_->setSingleShot(true);
    this->delay_->setInterval(GIF_SEARCH_DELAY_MS);
    QObject::connect(this->delay_, &QTimer::timeout, this, [this] {
        this->loadGifs(false);
    });
    QObject::connect(this->search_, &QLineEdit::textChanged, this, [this] {
        // Typing searches - away from the favourites, which have no search
        if (this->favorites_->isChecked())
        {
            this->trending_->setChecked(true);
        }
        this->delay_->start();
    });
    QObject::connect(this->trending_, &QPushButton::clicked, this, [this] {
        this->loadGifs(false);
    });
    QObject::connect(this->favorites_, &QPushButton::clicked, this, [this] {
        this->loadGifs(false);
    });
    QObject::connect(this->more_, &QPushButton::clicked, this, [this] {
        this->loadGifs(true);
    });

    this->waitTimer_ = new QTimer(this);
    this->waitTimer_->setInterval(1000);
    QObject::connect(this->waitTimer_, &QTimer::timeout, this, [this] {
        this->showWait();
    });

    return page;
}

void GifPopup::loadPicker()
{
    if (!this->key_.isEmpty() || this->pickerLoading_ ||
        !this->loggedIn_)
    {
        return;
    }
    if (this->channelId_.isEmpty())
    {
        this->empty_->setText(
            QStringLiteral("Der Kanal ist noch nicht ganz geladen. Versuch es "
                           "gleich noch einmal."));
        this->empty_->show();
        return;
    }
    this->pickerLoading_ = true;
    this->empty_->setText(QStringLiteral("Frage Twitch nach den GIFs …"));
    this->empty_->show();

    QPointer<GifPopup> self(this);
    modgql::gifPicker(
        this->channelId_,
        [self](const modgql::GifPicker &picker) {
            if (!self)
            {
                return;
            }
            self->pickerLoading_ = false;
            self->key_ = picker.apiKey;
            self->rating_ = picker.rating;
            self->loadGifs(false);
        },
        [self](const QString &error) {
            if (!self)
            {
                return;
            }
            self->pickerLoading_ = false;
            self->empty_->setText(error);
            self->empty_->show();
        });
}

void GifPopup::loadGifs(bool more)
{
    if (this->key_.isEmpty())
    {
        this->loadPicker();
        return;
    }
    this->delay_->stop();

    if (!more)
    {
        this->offset_ = 0;
        this->count_ = 0;
        while (auto *item = this->grid_->takeAt(0))
        {
            if (auto *widget = item->widget())
            {
                widget->deleteLater();
            }
            delete item;
        }
    }
    this->more_->hide();

    const bool favorites = this->favorites_->isChecked();
    const auto search = favorites ? QString() : this->search_->text().trimmed();
    const auto ids = favorites ? giphy::favorites() : QStringList();
    if (favorites && ids.isEmpty())
    {
        this->empty_->setText(QStringLiteral(
            "Noch keine Favoriten. Ein Rechtsklick auf ein GIF macht es zu "
            "einem."));
        this->empty_->show();
        return;
    }
    this->empty_->setText(QStringLiteral("Lädt …"));
    this->empty_->setVisible(!more);

    const auto request = ++this->request_;
    QPointer<GifPopup> self(this);
    giphy::page(
        this->key_, this->rating_, search, ids, this->offset_, this,
        [self, request, search](std::vector<giphy::Gif> gifs, bool hasMore) {
            if (!self || request != self->request_)
            {
                return;
            }
            self->offset_ += giphy::PAGE_SIZE;
            self->empty_->setVisible(gifs.empty() && self->count_ == 0);
            self->empty_->setText(
                search.isEmpty()
                    ? QStringLiteral("Keine GIFs gefunden.")
                    : QStringLiteral("Nichts gefunden zu „%1“.").arg(search));
            for (auto &gif : gifs)
            {
                auto *tile = new GifTile(gif, nullptr);
                tile->onClick = [self, gif] {
                    if (self)
                    {
                        self->sendGif(gif);
                    }
                };
                tile->onFavorite = [self, id = gif.id] {
                    if (!giphy::toggleFavorite(id) && self)
                    {
                        self->say(QStringLiteral("Mehr als %1 Favoriten gehen "
                                                 "nicht - nimm erst einen "
                                                 "heraus.")
                                      .arg(giphy::MAX_FAVORITES),
                                  true);
                    }
                };
                self->grid_->addWidget(tile, self->count_ / TILE_COLUMNS,
                                          self->count_ % TILE_COLUMNS);
                self->count_++;
            }
            self->more_->setVisible(hasMore);
        },
        [self, request](const QString &error) {
            if (!self || request != self->request_)
            {
                return;
            }
            self->empty_->setText(error);
            self->empty_->show();
        });
}

void GifPopup::sendGif(const giphy::Gif &gif)
{
    auto &until = gifWaits()[this->channelId_];
    if (until.isValid() && until > QDateTime::currentDateTimeUtc())
    {
        this->showWait();
        return;
    }
    // Held until Twitch answers, so a second click does not send it twice
    until = QDateTime::currentDateTimeUtc().addSecs(60);
    this->say(QStringLiteral("Schicke „%1“ …").arg(gif.title));

    QPointer<GifPopup> self(this);
    const auto channelId = this->channelId_;
    const auto search =
        this->favorites_->isChecked() ? QString() : this->search_->text();
    modgql::sendGif(
        channelId, gif.id, gif.url, search.trimmed(),
        [self, channelId, title = gif.title](const modgql::GifSent &result) {
            gifWaits()[channelId] =
                QDateTime::currentDateTimeUtc().addSecs(result.cooldownSeconds);
            if (!self)
            {
                return;
            }
            if (result.sent)
            {
                self->say(QStringLiteral("„%1“ geschickt.").arg(title));
                self->waitTimer_->start();
            }
            else
            {
                self->say(result.error, true);
                if (result.cooldownSeconds > 0)
                {
                    self->waitTimer_->start();
                }
            }
        });
}

void GifPopup::showWait()
{
    const auto until = gifWaits().value(this->channelId_);
    const auto left =
        until.isValid() ? QDateTime::currentDateTimeUtc().secsTo(until) : 0;
    if (left <= 0)
    {
        if (this->waitTimer_->isActive())
        {
            this->waitTimer_->stop();
            this->say(QStringLiteral("Das nächste GIF kann raus."));
        }
        return;
    }
    if (left > 45)
    {
        // Still waiting for Twitch's answer
        return;
    }
    this->waitTimer_->start();
    this->say(QStringLiteral("Das nächste GIF in %1 s.").arg(left));
}

}  // namespace chatterino
