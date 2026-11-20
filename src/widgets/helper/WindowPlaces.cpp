// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/WindowPlaces.hpp"

#include "singletons/Settings.hpp"
#include "util/WidgetHelpers.hpp"

#include <QEvent>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRect>
#include <QScreen>
#include <QTimer>
#include <QWidget>

namespace chatterino::windowplaces {

namespace {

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

/// Whether a window at @a at would still be seen - a screen unplugged
/// since leaves it where it was opened instead
bool onSomeScreen(QPoint at)
{
    const auto screens = QGuiApplication::screens();
    return std::ranges::any_of(screens, [at](const QScreen *screen) {
        return screen->availableGeometry().contains(at + QPoint(40, 20));
    });
}

class Keeper : public QObject
{
public:
    Keeper(QWidget *window, QString name)
        : QObject(window)
        , window_(window)
        , name_(std::move(name))
    {
        window->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (object != this->window_)
        {
            return false;
        }
        if (event->type() == QEvent::Show)
        {
            this->place();
            // Some openers move a window only after showing it - Windows does
            // it that way round - so once more after they are done
            QPointer<QWidget> window(this->window_);
            QTimer::singleShot(0, this, [this, window] {
                if (window)
                {
                    this->place();
                    this->shownSize_ = window->size();
                    this->shownPos_ = window->pos();
                }
            });
        }
        else if (event->type() == QEvent::Hide)
        {
            this->keep();
        }
        return false;
    }

private:
    void place()
    {
        const auto kept = places().value(this->name_).toObject();
        if (kept.contains("x"))
        {
            const QPoint at(kept.value("x").toInt(), kept.value("y").toInt());
            if (onSomeScreen(at) && this->window_->pos() != at)
            {
                widgets::moveWindowTo(this->window_, at,
                                      widgets::BoundsChecking::DesiredPosition);
            }
        }
    }

    /// Only what was changed by hand, as the mod windows do
    void keep()
    {
        if (!this->shownSize_.isValid())
        {
            return;
        }
        const auto size = this->window_->size();
        const auto pos = this->window_->pos();
        if (size == this->shownSize_ && pos == this->shownPos_)
        {
            return;
        }
        auto all = places();
        auto mine = all.value(this->name_).toObject();
        if (size != this->shownSize_)
        {
            mine["w"] = size.width();
            mine["h"] = size.height();
        }
        if (pos != this->shownPos_)
        {
            mine["x"] = pos.x();
            mine["y"] = pos.y();
        }
        all[this->name_] = mine;
        keepPlaces(all);
        this->shownSize_ = size;
        this->shownPos_ = pos;
    }

    QWidget *window_;
    QString name_;
    QSize shownSize_;
    QPoint shownPos_;
};

}  // namespace

void remember(QWidget *window, const QString &name)
{
    const auto kept = places().value(name).toObject();
    const QSize size(kept.value("w").toInt(), kept.value("h").toInt());
    if (size.isValid() && !size.isEmpty())
    {
        window->resize(size.expandedTo(window->minimumSize())
                           .boundedTo(window->maximumSize()));
    }
    new Keeper(window, name);
}

}  // namespace chatterino::windowplaces
