// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/ModToolWindow.hpp"

#include "providers/twitch/ProfilePictures.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "util/RoundPixmap.hpp"
#include "util/UiStyle.hpp"
#include "widgets/Label.hpp"

#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QShowEvent>
#include <QSizeGrip>
#include <QVBoxLayout>

namespace chatterino {

namespace {

constexpr int AVATAR_SIZE = 44;

QJsonObject places()
{
    return QJsonDocument::fromJson(
               getSettings()->modWindowPlaces.getValue().toUtf8())
        .object();
}

void keepPlaces(const QJsonObject &all)
{
    getSettings()->modWindowPlaces.setValue(
        QString::fromUtf8(QJsonDocument(all).toJson(QJsonDocument::Compact)));
}

}  // namespace

ModToolWindow::ModToolWindow(const QString &placeName,
                             const QString &channelLogin,
                             const QString &subtitle, QSize size,
                             QWidget *parent)
    : BasePopup(
          {
              BaseWindow::EnableCustomFrame,
              BaseWindow::DisableLayoutSave,
              BaseWindow::BoundsCheckOnShow,
          },
          parent)
    , channelLogin_(channelLogin.toLower())
    , placeName_(placeName)
{
    this->setAttribute(Qt::WA_DeleteOnClose);

    auto *layout = new QVBoxLayout(this->getLayoutContainer());
    // Look -> Style: Compact keeps less room, as the alert windows do
    const auto margin = uistyle::alertMargin();
    layout->setContentsMargins(margin, margin, margin, margin);
    layout->setSpacing(uistyle::compact() ? 5 : 8);

    // The channel, laid out like the top of the points window
    auto *head = new QHBoxLayout;
    head->setSpacing(12);
    auto *avatar = new QLabel;
    avatar->setFixedSize(AVATAR_SIZE, AVATAR_SIZE);
    head->addWidget(avatar, 0, Qt::AlignTop);
    if (!this->channelLogin_.isEmpty())
    {
        const auto ratio = this->devicePixelRatioF();
        const auto side = qRound(AVATAR_SIZE * ratio);
        QPointer<QLabel> guard(avatar);
        profilepictures::pixmap(this->channelLogin_, side, this,
                                [guard, side, ratio](const QPixmap &picture) {
                                    if (!guard)
                                    {
                                        return;
                                    }
                                    auto round = roundPixmap(picture, side);
                                    round.setDevicePixelRatio(ratio);
                                    guard->setPixmap(round);
                                });
    }
    else
    {
        avatar->hide();
    }
    auto *who = new QVBoxLayout;
    who->setSpacing(2);
    auto *name = new Label(
        this->channelLogin_.isEmpty()
            ? subtitle
            : profilepictures::displayName(this->channelLogin_));
    name->setFontStyle(FontStyle::UiMediumBold);
    name->setPadding(QMargins(0, 0, 0, 0));
    who->addWidget(name);
    this->details_ = new QLabel(
        this->channelLogin_.isEmpty()
            ? QString()
            : QStringLiteral("#%1 · %2").arg(this->channelLogin_, subtitle));
    this->details_->setWordWrap(true);
    who->addWidget(this->details_);
    who->addStretch(1);
    head->addLayout(who, 1);
    layout->addLayout(head);

    this->body_ = new QVBoxLayout;
    this->body_->setSpacing(6);
    layout->addLayout(this->body_, 1);

    auto *bottom = new QHBoxLayout;
    this->status_ = new QLabel;
    this->status_->setWordWrap(true);
    bottom->addWidget(this->status_, 1);
    // Something to grab, since the window's size is meant to be changed
    bottom->addWidget(new QSizeGrip(this), 0, Qt::AlignBottom | Qt::AlignRight);
    layout->addLayout(bottom);

    this->setWindowTitle(this->channelLogin_.isEmpty()
                             ? subtitle
                             : QStringLiteral("%1 – #%2").arg(
                                   subtitle, this->channelLogin_));

    // The size a moderator last dragged it to
    const auto kept = places().value(placeName).toObject();
    const QSize keptSize(kept.value("w").toInt(), kept.value("h").toInt());
    this->resize(keptSize.isValid() && !keptSize.isEmpty() ? keptSize : size);

    this->applyStyles();
}

void ModToolWindow::showNear(const QWidget *over)
{
    const auto kept = places().value(this->placeName_).toObject();
    if (kept.contains("x"))
    {
        this->moveTo(QPoint(kept.value("x").toInt(), kept.value("y").toInt()),
                     widgets::BoundsChecking::DesiredPosition);
    }
    else if (over != nullptr)
    {
        const auto *window = over->window();
        const auto middle = window->mapToGlobal(window->rect().center());
        this->moveTo(middle - QPoint(this->width() / 2, this->height() / 2),
                     widgets::BoundsChecking::DesiredPosition);
    }
    this->show();
    this->raise();
    this->activateWindow();
}

void ModToolWindow::say(const QString &text, bool error)
{
    this->status_->setStyleSheet(
        error ? QStringLiteral("color: #ff6b6b;")
              : QStringLiteral("color: %1;")
                    .arg(getTheme()->messages.textColors.system.name()));
    this->status_->setText(text);
}

QPushButton *ModToolWindow::quietButton(const QString &text)
{
    auto *button = new QPushButton(text);
    button->setCursor(Qt::PointingHandCursor);
    button->setStyleSheet(uistyle::quietButtonStyle());
    this->quietButtons_.push_back(button);
    // Some are built again, like the recent categories: gone is gone here too
    QObject::connect(button, &QObject::destroyed, this, [this, button] {
        std::erase(this->quietButtons_, button);
    });
    return button;
}

QPushButton *ModToolWindow::accentButton(const QString &text)
{
    auto *button = new QPushButton(text);
    button->setCursor(Qt::PointingHandCursor);
    this->accentButtons_.push_back(button);
    this->applyStyles();
    return button;
}

QLabel *ModToolWindow::mutedLabel(const QString &text)
{
    auto *label = new QLabel(text);
    label->setWordWrap(true);
    this->mutedLabels_.push_back(label);
    label->setStyleSheet(
        QStringLiteral("color: %1;")
            .arg(getTheme()->messages.textColors.system.name()));
    return label;
}

void ModToolWindow::applyStyles()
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
    const auto muted = QStringLiteral("color: %1;")
                           .arg(theme->messages.textColors.system.name());
    if (this->details_ != nullptr)
    {
        this->details_->setStyleSheet(muted);
    }
    for (auto *label : this->mutedLabels_)
    {
        label->setStyleSheet(muted);
    }
}

void ModToolWindow::themeChangedEvent()
{
    BasePopup::themeChangedEvent();
    this->applyStyles();
}

void ModToolWindow::showEvent(QShowEvent *event)
{
    BasePopup::showEvent(event);
    // What it came up with, so a size or place given to it by hand can be
    // told apart - the first time only
    if (!this->shownSize_.isValid())
    {
        this->shownSize_ = this->size();
        this->shownPos_ = this->pos();
    }
}

void ModToolWindow::hideEvent(QHideEvent *event)
{
    // Kept only where it was changed by hand, as the alert windows do
    if (this->shownSize_.isValid() &&
        (this->size() != this->shownSize_ || this->pos() != this->shownPos_))
    {
        auto all = places();
        auto mine = all.value(this->placeName_).toObject();
        if (this->size() != this->shownSize_)
        {
            mine["w"] = this->width();
            mine["h"] = this->height();
        }
        if (this->pos() != this->shownPos_)
        {
            mine["x"] = this->x();
            mine["y"] = this->y();
        }
        all[this->placeName_] = mine;
        keepPlaces(all);
    }
    BasePopup::hideEvent(event);
}

}  // namespace chatterino
