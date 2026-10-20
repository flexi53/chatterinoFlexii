// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "singletons/ChatBackground.hpp"

#include "Application.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPixmap>
#include <QSet>
#include <QStringList>
#include <QWidget>

#include <algorithm>
#include <vector>

using namespace Qt::Literals;

namespace chatterino::chatbackground {

namespace {

/// A picture as it was fitted to one size. Fitting it anew for every chat
/// and every repaint would cost more than the chat itself.
struct Fitted {
    QString from;
    int fit = -1;
    QSize over;
    qreal ratio = 1;
    QPixmap picture;
};

/// The pictures as read from disk, and as fitted lately. Chats of different
/// sizes, the tab strip and the room between them each ask for their own
/// size, and with only one kept they took it from each other on every
/// repaint - so a few are kept, the one asked for last in front. The chat
/// only ever paints in the GUI thread, so no lock is needed.
struct Kept {
    QHash<QString, QPixmap> read;
    std::vector<Fitted> fitted;
};

constexpr size_t KEEP_FITTED = 8;

/// Only ever asked for while something paints - a QPixmap may not exist
/// before Qt itself does, so this one comes into being on first use
Kept &kept()
{
    static Kept it;
    return it;
}

/// Where the pictures taken into the profile lie
QString ourDirectory()
{
    return QDir(getApp()->getPaths().rootAppDataDirectory)
        .filePath(u"Backgrounds"_s);
}

/// Which places the picture was switched off in
QSet<QString> switchedOff()
{
    const auto value = getSettings()->chatBackgroundOffChannels.getValue();
    QSet<QString> places;
    for (const auto &place : value.split(',', Qt::SkipEmptyParts))
    {
        places.insert(place);
    }
    return places;
}

/// What each place picked for itself, by key
QJsonObject ownPictures()
{
    const auto value = getSettings()->chatBackgroundPerChannel.getValue();
    if (value.isEmpty())
    {
        return {};
    }
    return QJsonDocument::fromJson(value.toUtf8()).object();
}

QPixmap source(const QString &file)
{
    auto &read = kept().read;
    auto it = read.find(file);
    if (it == read.end())
    {
        it = read.insert(file, QPixmap(file));
    }
    return *it;
}

QPixmap fitted(const QString &file, Fit fit, QSize over, qreal ratio)
{
    const auto picture = source(file);
    if (picture.isNull() || over.isEmpty())
    {
        return {};
    }

    // Fitted to the screen's own pixels, so it stays sharp on a Retina
    // display instead of being blown up from half the size
    const QSize pixels = over * ratio;
    QPixmap result;
    switch (fit)
    {
        case Fit::Fill:
            result = picture.scaled(pixels, Qt::KeepAspectRatioByExpanding,
                                    Qt::SmoothTransformation);
            break;
        case Fit::Whole:
            result = picture.scaled(pixels, Qt::KeepAspectRatio,
                                    Qt::SmoothTransformation);
            break;
        case Fit::Tile:
        case Fit::Middle:
            return picture;
    }
    result.setDevicePixelRatio(ratio);
    return result;
}

/// The picture fitted as asked, from what is kept where it was fitted so
/// before
const QPixmap &fittedFor(const QString &file, int wanted, QSize over,
                         qreal ratio)
{
    auto &all = kept().fitted;
    auto it = std::find_if(all.begin(), all.end(), [&](const Fitted &one) {
        return one.from == file && one.fit == wanted && one.over == over &&
               qFuzzyCompare(one.ratio, ratio);
    });

    if (it == all.end())
    {
        if (all.size() >= KEEP_FITTED)
        {
            all.pop_back();
        }
        all.insert(all.begin(),
                   {file, wanted, over, ratio,
                    fitted(file, static_cast<Fit>(wanted), over, ratio)});
    }
    else if (it != all.begin())
    {
        std::rotate(all.begin(), it, it + 1);
    }
    return all.front().picture;
}

}  // namespace

bool isSet()
{
    return !getSettings()->chatBackground.getValue().isEmpty() ||
           !ownPictures().isEmpty();
}

bool shownIn(const QString &key)
{
    if (key.isEmpty())
    {
        return true;
    }
    return !switchedOff().contains(key.toLower());
}

void setShownIn(const QString &key, bool shown)
{
    if (key.isEmpty())
    {
        return;
    }

    auto places = switchedOff();
    if (shown)
    {
        places.remove(key.toLower());
    }
    else
    {
        places.insert(key.toLower());
    }

    auto names = QStringList(places.begin(), places.end());
    names.sort();
    getSettings()->chatBackgroundOffChannels.setValue(names.join(','));
}

QString fileFor(const QString &key)
{
    if (!shownIn(key))
    {
        return {};
    }

    const auto own = ownPictures().value(key.toLower()).toString();
    if (!own.isEmpty())
    {
        return own;
    }
    return getSettings()->chatBackground.getValue();
}

void setFileFor(const QString &key, const QString &file)
{
    if (key.isEmpty())
    {
        return;
    }

    auto own = ownPictures();
    if (file.isEmpty())
    {
        own.remove(key.toLower());
    }
    else
    {
        own[key.toLower()] = file;
    }

    getSettings()->chatBackgroundPerChannel.setValue(
        own.isEmpty() ? QString()
                      : QString::fromUtf8(
                            QJsonDocument(own).toJson(QJsonDocument::Compact)));
    tidy();
}

Place placeOf(const QWidget *widget, QPoint inside)
{
    if (widget == nullptr)
    {
        return {};
    }

    // ChattiFlexii: one picture over the whole window means every chat
    // shows its own cut-out of it, and the room between them carries the
    // piece that belongs there - the window reads as one picture with the
    // chats laid on it
    if (getSettings()->chatBackgroundSpan)
    {
        const auto *window = widget->window();
        if (window != nullptr)
        {
            return {window->size(), widget->mapTo(window, inside)};
        }
    }
    return {widget->size(), inside};
}

void paint(QPainter &painter, const QRect &area, const Place &place,
           const QColor &veilColor, const QString &file)
{
    if (file.isEmpty() || area.isEmpty() || place.whole.isEmpty())
    {
        return;
    }

    const int wanted =
        std::clamp(getSettings()->chatBackgroundFit.getValue(), 0, 3);
    const auto fit = static_cast<Fit>(wanted);

    const auto &picture = fittedFor(file, wanted, place.whole,
                                    painter.device()->devicePixelRatioF());
    if (picture.isNull())
    {
        return;
    }

    painter.save();
    painter.setClipRect(area);

    // What shows here is the piece of the picture this spot stands on
    const QRect over(area.topLeft() - place.at, place.whole);

    if (fit == Fit::Tile)
    {
        painter.drawTiledPixmap(over, picture);
    }
    else
    {
        // Filled, the picture is bigger than the room - it is the middle of
        // it that shows
        QRectF where(QPointF(), picture.deviceIndependentSize());
        where.moveCenter(QRectF(over).center());
        painter.drawPixmap(where, picture, QRectF(picture.rect()));
    }

    // ChattiFlexii: the chat's own colour laid over it, as far as asked for.
    // A picture at full strength leaves the writing unreadable, so this is
    // what makes it a background instead of a wall.
    const int veil =
        std::clamp(getSettings()->chatBackgroundVeil.getValue(), 0, 100);
    if (veil > 0)
    {
        QColor veiled = veilColor;
        veiled.setAlpha(std::clamp(veil * 255 / 100, 0, 255));
        painter.fillRect(area, veiled);
    }

    painter.restore();
}

void forget()
{
    kept() = {};
}

QString adopt(const QString &file)
{
    if (QPixmap(file).isNull())
    {
        return {};
    }

    QDir where(ourDirectory());
    if (!where.mkpath(u"."_s))
    {
        return {};
    }

    const QFileInfo what(file);
    const QString suffix =
        what.suffix().isEmpty() ? u"png"_s : what.suffix().toLower();
    // The name carries the moment, so a picture chosen anew counts as a new
    // one even where the file it came from was called the same
    const QString to = where.filePath(
        u"chat-%1.%2"_s.arg(QDateTime::currentMSecsSinceEpoch()).arg(suffix));

    if (!QFile::copy(file, to))
    {
        return {};
    }
    return to;
}

void tidy()
{
    QSet<QString> inUse;
    const auto general = getSettings()->chatBackground.getValue();
    if (!general.isEmpty())
    {
        inUse.insert(QFileInfo(general).fileName());
    }
    const auto own = ownPictures();
    for (auto it = own.begin(); it != own.end(); ++it)
    {
        inUse.insert(QFileInfo(it.value().toString()).fileName());
    }

    QDir where(ourDirectory());
    for (const auto &there : where.entryList({u"chat-*"_s}, QDir::Files))
    {
        if (!inUse.contains(there))
        {
            where.remove(there);
        }
    }
}

}  // namespace chatterino::chatbackground
