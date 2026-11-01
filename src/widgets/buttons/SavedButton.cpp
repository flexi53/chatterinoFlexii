// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/buttons/SavedButton.hpp"

#include "controllers/saved/SavedMessages.hpp"
#include "singletons/Theme.hpp"
#include "widgets/buttons/BadgeButton.hpp"
#include "widgets/helper/ChannelView.hpp"

#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScreen>
#include <QVBoxLayout>

#include <algorithm>

namespace chatterino {

namespace {

constexpr int WIDTH = 420;
constexpr int HEIGHT = 460;

}  // namespace

/// The window the button opens: the kept messages as the tab shows them,
/// on a card like the badge picker's. A click outside closes it.
class SavedPopup : public QWidget
{
public:
    explicit SavedPopup(QWidget *anchor)
        : QWidget(anchor, Qt::Popup | Qt::FramelessWindowHint)
        , anchor_(anchor)
    {
        this->setAttribute(Qt::WA_DeleteOnClose);
        this->setAttribute(Qt::WA_TranslucentBackground);
        this->setFixedSize(WIDTH, HEIGHT);

        const bool light = getTheme()->isLightTheme();
        const QColor text = light ? QColor("#0e0e10") : QColor("#efeff1");

        auto *outer = new QVBoxLayout(this);
        outer->setContentsMargins(12, 10, 12, 12);
        outer->setSpacing(8);

        auto *top = new QHBoxLayout;
        auto *title = new QLabel(QStringLiteral("Gemerkte Nachrichten"));
        auto font = title->font();
        font.setBold(true);
        font.setPointSizeF(font.pointSizeF() + 1);
        title->setFont(font);
        title->setStyleSheet(QStringLiteral("color: %1").arg(text.name()));
        top->addWidget(title, 1);

        // Where they stand for good, with room for more
        auto *asTab = new QPushButton(QStringLiteral("Als Tab öffnen"));
        asTab->setToolTip(
            QStringLiteral("Öffnet den Tab „Gemerkt“ im Hauptfenster"));
        QObject::connect(asTab, &QPushButton::clicked, this, [this] {
            this->close();
            SavedMessages::openTab();
        });
        top->addWidget(asTab);
        outer->addLayout(top);

        auto *view = new ChannelView(this);
        view->setChannel(SavedMessages::instance().channel());
        outer->addWidget(view, 1);

        if (anchor != nullptr)
        {
            auto *screen = QGuiApplication::screenAt(
                anchor->mapToGlobal(anchor->rect().center()));
            if (screen == nullptr)
            {
                screen = anchor->screen();
            }
            if (screen != nullptr)
            {
                this->setScreen(screen);
            }
        }
        this->follow();
    }

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        const bool light = getTheme()->isLightTheme();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(
            QPen(light ? QColor("#dedee3") : QColor("#2f2f35"), 1));
        painter.setBrush(light ? QColor("#ffffff") : QColor("#18181b"));
        painter.drawRoundedRect(
            QRectF(this->rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
    }

private:
    /// Next to the button, on its screen, as the badge picker opens
    void follow()
    {
        if (this->anchor_.isNull())
        {
            return;
        }
        const QRect button(this->anchor_->mapToGlobal(QPoint(0, 0)),
                           this->anchor_->size());
        auto *screen = QGuiApplication::screenAt(button.center());
        if (screen == nullptr)
        {
            screen = this->anchor_->screen();
        }
        const auto area =
            screen != nullptr ? screen->availableGeometry() : button;
        this->move(BadgeButton::placeMenu(button, this->size(), area));
    }

    QPointer<QWidget> anchor_;
};

SavedButton::SavedButton(BaseWidget *parent)
    : Button(parent)
{
    this->setToolTip(QStringLiteral("Gemerkte Nachrichten"));
    QObject::connect(this, &Button::leftClicked, this, [this] {
        this->togglePopup();
    });
}

void SavedButton::togglePopup()
{
    if (!this->popup_.isNull())
    {
        this->popup_->close();
        return;
    }
    auto *popup = new SavedPopup(this);
    this->popup_ = popup;
    popup->show();
}

void SavedButton::paintContent(QPainter &painter)
{
    // The colour and weight of the icons next to it
    QColor color =
        getTheme()->isLightTheme() ? QColor("#333333") : QColor("#e6e6e6");
    if (!this->mouseOver())
    {
        color.setAlpha(200);
    }

    QPen pen(color);
    pen.setWidthF(1.4 * this->scale());
    pen.setJoinStyle(Qt::RoundJoin);
    painter.setPen(pen);
    painter.setRenderHint(QPainter::Antialiasing);

    // A bookmark, as big as the icons next to it
    const qreal side = std::min(this->width() - (12 * this->scale()),
                                this->height() - (6 * this->scale()));
    QRectF box(0, 0, side * 0.72, side);
    box.moveCenter(QRectF(this->rect()).center());

    QPainterPath path;
    path.moveTo(box.topLeft());
    path.lineTo(box.topRight());
    path.lineTo(box.bottomRight());
    path.lineTo(box.center().x(), box.bottom() - (box.height() * 0.3));
    path.lineTo(box.bottomLeft());
    path.closeSubpath();
    painter.drawPath(path);
}

}  // namespace chatterino
