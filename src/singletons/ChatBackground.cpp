// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "singletons/ChatBackground.hpp"

#include "Application.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"

#include <QDateTime>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QImageReader>
#include <QMovie>
#include <QUrl>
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

#ifdef CHATTERINO_HAVE_MULTIMEDIA
#    include <QMediaPlayer>
#    include <QVideoFrame>
#    include <QVideoSink>
#endif

#include <algorithm>
#include <map>
#include <memory>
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
    // Asked on every repaint of every chat - read anew only when it changed
    static QString lastValue;
    static QJsonObject lastParsed;
    const auto value = getSettings()->chatBackgroundPerChannel.getValue();
    if (value != lastValue)
    {
        lastValue = value;
        lastParsed = value.isEmpty()
                         ? QJsonObject()
                         : QJsonDocument::fromJson(value.toUtf8()).object();
    }
    return lastParsed;
}

/// The endings of the videos this build can play
const QStringList &videoSuffixes()
{
#ifdef CHATTERINO_HAVE_MULTIMEDIA
    static const QStringList suffixes{u"mp4"_s, u"mov"_s, u"m4v"_s,
                                      u"webm"_s, u"mkv"_s};
#else
    static const QStringList suffixes;
#endif
    return suffixes;
}

bool isVideo(const QString &file)
{
    return videoSuffixes().contains(QFileInfo(file).suffix().toLower());
}

/// ChattiFlexii: a picture that moves - its frames as they come, from a
/// QMovie for animated pictures or a media player for videos, looping
class Motion : public QObject
{
public:
    explicit Motion(const QString &file)
        : file_(file)
    {
        if (isVideo(file))
        {
#ifdef CHATTERINO_HAVE_MULTIMEDIA
            this->player_ = new QMediaPlayer(this);
            this->sink_ = new QVideoSink(this);
            this->player_->setVideoSink(this->sink_);
            this->player_->setLoops(QMediaPlayer::Infinite);
            this->player_->setSource(QUrl::fromLocalFile(file));
            QObject::connect(this->sink_, &QVideoSink::videoFrameChanged, this,
                             [this](const QVideoFrame &frame) {
                                 if (!this->due())
                                 {
                                     return;
                                 }
                                 this->frame_ = frame.toImage();
                                 this->shown();
                             });
#endif
        }
        else
        {
            this->movie_ = new QMovie(file, {}, this);
            this->movie_->setCacheMode(QMovie::CacheAll);
            QObject::connect(this->movie_, &QMovie::frameChanged, this,
                             [this] {
                                 if (!this->due())
                                 {
                                     return;
                                 }
                                 this->frame_ = this->movie_->currentImage();
                                 this->shown();
                             });
        }
        this->setRunning(true);
    }

    const QImage &frame() const
    {
        return this->frame_;
    }

    /// Counts up with every frame shown, so what was fitted to the last
    /// one is known to be old
    quint64 serial() const
    {
        return this->serial_;
    }

    void setRunning(bool running)
    {
        if (this->movie_ != nullptr)
        {
            if (running && this->movie_->state() == QMovie::NotRunning)
            {
                this->movie_->start();
            }
            else
            {
                this->movie_->setPaused(!running);
            }
        }
#ifdef CHATTERINO_HAVE_MULTIMEDIA
        if (this->player_ != nullptr)
        {
            if (running)
            {
                this->player_->play();
            }
            else
            {
                this->player_->pause();
            }
        }
#endif
    }

    /// What was fitted to a size, for the last frame it was fitted to
    struct Fitted {
        quint64 serial = 0;
        QPixmap picture;
    };
    std::vector<std::pair<std::pair<QSize, int>, Fitted>> fitted;

private:
    /// Whether enough time passed since the last frame - more than 20 a
    /// second costs more than anyone sees
    bool due()
    {
        constexpr qint64 MIN_GAP_MS = 50;
        if (this->clock_.isValid() && this->clock_.elapsed() < MIN_GAP_MS)
        {
            return false;
        }
        this->clock_.restart();
        return true;
    }

    void shown()
    {
        this->serial_++;
        frameChanged().invoke();
    }

    QString file_;
    QMovie *movie_ = nullptr;
#ifdef CHATTERINO_HAVE_MULTIMEDIA
    QMediaPlayer *player_ = nullptr;
    QVideoSink *sink_ = nullptr;
#endif
    QImage frame_;
    quint64 serial_ = 0;
    QElapsedTimer clock_;
};

/// The moving pictures playing now, by file
std::map<QString, std::unique_ptr<Motion>> &motions()
{
    static std::map<QString, std::unique_ptr<Motion>> all;
    return all;
}

/// Whether moving pictures run now: not while another program is in front,
/// where Settings -> General lets the emotes rest then too
bool shouldRun()
{
    return !getSettings()->animationsWhenFocused ||
           QGuiApplication::applicationState() == Qt::ApplicationActive;
}

Motion &motionFor(const QString &file)
{
    static bool watching = false;
    if (!watching)
    {
        watching = true;
        QObject::connect(qApp, &QGuiApplication::applicationStateChanged, qApp,
                         [] {
                             const auto run = shouldRun();
                             for (auto &[file, motion] : motions())
                             {
                                 motion->setRunning(run);
                             }
                         });
    }
    auto &slot = motions()[file];
    if (!slot)
    {
        slot = std::make_unique<Motion>(file);
        slot->setRunning(shouldRun());
    }
    return *slot;
}

/// The current frame of a moving picture fitted to @a over, from what was
/// fitted to the same frame before
QPixmap movingFrame(const QString &file, Fit fit, QSize over, qreal ratio)
{
    auto &motion = motionFor(file);
    const auto &frame = motion.frame();
    if (frame.isNull() || over.isEmpty())
    {
        return {};
    }
    const std::pair key{over * ratio, int(fit)};
    auto it = std::ranges::find(motion.fitted, key,
                                &decltype(motion.fitted)::value_type::first);
    if (it == motion.fitted.end())
    {
        // A few sizes at most: the chats, the strip and the gaps
        if (motion.fitted.size() >= 8)
        {
            motion.fitted.erase(motion.fitted.begin());
        }
        motion.fitted.push_back({key, {}});
        it = std::prev(motion.fitted.end());
    }
    auto &fitted = it->second;
    if (fitted.serial != motion.serial() || fitted.picture.isNull())
    {
        const QSize pixels = over * ratio;
        QImage scaled;
        switch (fit)
        {
            case Fit::Fill:
                scaled = frame.scaled(pixels, Qt::KeepAspectRatioByExpanding,
                                      Qt::SmoothTransformation);
                break;
            case Fit::Whole:
                scaled = frame.scaled(pixels, Qt::KeepAspectRatio,
                                      Qt::SmoothTransformation);
                break;
            case Fit::Tile:
            case Fit::Middle:
                scaled = frame;
                break;
        }
        fitted.picture = QPixmap::fromImage(scaled);
        if (fit == Fit::Fill || fit == Fit::Whole)
        {
            fitted.picture.setDevicePixelRatio(ratio);
        }
        fitted.serial = motion.serial();
    }
    return fitted.picture;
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

    const auto ratio = painter.device()->devicePixelRatioF();
    const auto picture = moves(file)
                             ? movingFrame(file, fit, place.whole, ratio)
                             : fittedFor(file, wanted, place.whole, ratio);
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
    // What moves and is no longer chosen anywhere stops
    QSet<QString> inUse{getSettings()->chatBackground.getValue()};
    const auto own = ownPictures();
    for (auto it = own.begin(); it != own.end(); ++it)
    {
        inUse.insert(it.value().toString());
    }
    std::erase_if(motions(), [&inUse](const auto &entry) {
        return !inUse.contains(entry.first);
    });
}

bool moves(const QString &file)
{
    if (file.isEmpty())
    {
        return false;
    }
    if (isVideo(file))
    {
        return true;
    }
    // Asked on every repaint - what a file is does not change, as a file
    // chosen anew gets a new name
    static QHash<QString, bool> known;
    const auto it = known.find(file);
    if (it != known.end())
    {
        return *it;
    }
    QImageReader reader(file);
    const bool animated = reader.supportsAnimation() && reader.imageCount() > 1;
    known.insert(file, animated);
    return animated;
}

pajlada::Signals::NoArgSignal &frameChanged()
{
    static pajlada::Signals::NoArgSignal signal;
    return signal;
}

QString fileFilter()
{
    QString endings = u"*.png *.jpg *.jpeg *.webp *.bmp *.gif"_s;
    for (const auto &suffix : videoSuffixes())
    {
        endings += u" *."_s + suffix;
    }
    return videoSuffixes().isEmpty() ? u"Bilder (%1)"_s.arg(endings)
                                     : u"Bilder und Videos (%1)"_s.arg(endings);
}

QString adopt(const QString &file)
{
    // A video cannot be read as a picture; that it can be read at all is
    // what is asked of it
    if (isVideo(file) ? !QFileInfo(file).isReadable() : QPixmap(file).isNull())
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
