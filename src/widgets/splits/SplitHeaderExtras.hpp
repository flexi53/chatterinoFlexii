// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "controllers/activity/ActivityMarks.hpp"
#include "widgets/BaseWidget.hpp"
#include "widgets/Label.hpp"
#include "widgets/splits/HeaderParts.hpp"

#include <pajlada/signals/signalholder.hpp>
#include <QDateTime>
#include <QPixmap>
#include <QPoint>
#include <QSize>
#include <QString>
#include <QTimer>
#include <QTextLayout>

#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

class QMouseEvent;

namespace chatterino {

class Channel;
using ChannelPtr = std::shared_ptr<Channel>;

/// A small picture in the split header - see Look -> Splits: the channel's
/// own, round, or the cover of what it streams, as Twitch shows it
class HeaderPicture : public BaseWidget
{
public:
    enum class Shape {
        Round,
        Cover,
    };

    /// @a gap is the room after it, in unscaled pixels - only there while
    /// it shows
    HeaderPicture(Shape shape, int gap, QWidget *parent);

    /// Shows @a picture; a null one hides it
    void setPicture(const QPixmap &picture);

    /// Titelleiste: how many pixels wider than usual it is drawn
    void setExtraWidth(int pixels);
    /// ChattiFlexii: how tall it is drawn, in unscaled pixels - 0 for the
    /// size it has beside a title bar of one line
    void setTallness(int pixels);

protected:
    void paintEvent(QPaintEvent *event) override;
    void scaleChangedEvent(float scale) override;

private:
    /// Where the picture goes, without the gap after it
    QRectF pictureRect() const;

    Shape shape_;
    int gap_;
    int extra_{};
    int tall_{};
    QPixmap picture_;
};

/// The title in the split header. It is one line of text, but the parts it
/// is made of - uptime, viewers, follows and the rest - can each carry a
/// colour of their own, see Titelleiste.
class HeaderTitle : public Label
{
public:
    using Label::Label;

    /// Which stretches of the text are drawn in a colour of their own
    void setRuns(std::vector<headerparts::Run> runs);

    /// ChattiFlexii: the stretch of the text a click opens somewhere - the
    /// category, which goes to its page on Steam. A length of 0 for none.
    void setLink(int from, int length);
    /// Whether @a pos, in the title's own coordinates, lies over that
    /// stretch as it is drawn
    bool linkAt(QPoint pos) const;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    /// Lays the text out in one line the way it is drawn, and says where
    /// that line starts - nothing when there is no line to lay out
    std::optional<QPointF> layOut(QTextLayout &layout) const;

    std::vector<headerparts::Run> runs_;
    int linkFrom_{};
    int linkLength_{};
};

/// How lively the chat was, as a small curve in the split header - see
/// Look -> Splits. It follows the stream from the moment it went live,
/// with
/// a line of time under it and an upright line wherever the channel
/// changed what it streams. What happened before the channel was open here
/// nobody can know, so that stretch stays empty.
class ActivityGraph : public BaseWidget
{
public:
    /// How long one column of the count stands for
    static constexpr int SPAN_SECONDS = 30;
    /// As far back as the counts are ever kept - a day of half minutes
    static constexpr size_t MOST_SPANS = 2880;
    /// What the curve covers while it does not follow a stream
    static constexpr int WINDOW_SECONDS = 900;
    /// The shortest stretch the curve is drawn over, so a stream that just
    /// started does not give it a jumping scale
    static constexpr int SHORTEST_SECONDS = 300;
    /// How wide it would like to be and how tall it is, in unscaled pixels -
    /// the header is 28 high, and the curve gets as much of it as it can
    static constexpr int WIDE = 190;
    /// How high it is in the Classic look - see uistyle::headerHeight
    static constexpr int HEIGHT = 28;
    /// Room under the line of time for "10 min", "1h" and the like
    static constexpr int LABEL_ROOM = 9;
    /// Room before the curve, between it and the title
    static constexpr int LEFT_ROOM = 2;
    /// Room after it, before the chat mode
    static constexpr int RIGHT_ROOM = 6;
    /// How narrow the curve itself gets in a small split
    static constexpr int NARROWEST = 36;
    /// How much room a stretch needs before its name is written over the
    /// curve - below that only the tooltip says what ran
    static constexpr int LABEL_NEEDS = 55;

    /// How a mark on the line of time is labelled: "10 min", "1h", "1h30"
    static QString timeLabel(qint64 seconds);

    /// How long something lasted, said the way the header says it:
    /// "42 Min.", "1 Std. 42 Min."
    static QString lengthLabel(qint64 seconds);

    /// A stretch of the stream spent on one thing
    struct Stretch {
        QDateTime from;
        QDateTime to;
        QString what;
    };

    explicit ActivityGraph(QWidget *parent);

    /// Counts the messages of @a channel from now on
    void setChannel(const ChannelPtr &channel);

    /// Adds the spans that have passed since the last look, empty. The
    /// curve does this by itself every half minute.
    void catchUp();

    /// Notes that the channel now streams @a category. Where that differs
    /// from what it streamed before, the curve gets an upright line.
    void noteCategory(const QString &category);

    /// Asks the channel what it streams and how long it has been live -
    /// a stream of its own starts the counting over
    void checkStream();

    /// Draws the curve over the stream @a id, which began at @a start. A
    /// stream other than the one it was following starts it over.
    void followStream(const QString &id, const QDateTime &start);

    /// Stops following a stream - the curve covers the last quarter of an
    /// hour again, as it does for a channel that is not live
    void unfollowStream();

    /// What the tooltip says: how lively the chat was, over what stretch,
    /// and where the channel changed what it streams. @a at is where the
    /// mouse stands - the stretch under it is named first, in full.
    QString description(std::optional<int> at = {}) const;

    /// How many messages came in over the last minute - what the header
    /// shows as "42/min"
    int messagesPerMinute() const;

    /// How the last minute stands against the half hour before it, as a
    /// share of it - 0.18 for a fifth livelier. Empty while too little has
    /// been counted to say anything.
    std::optional<double> rateTrend() const;

    /// How far back the trend looks, and how much has to be counted before
    /// it says anything, in seconds
    static constexpr int TREND_OVER = 30 * 60;
    static constexpr int TREND_NEEDS = 10 * 60;
    /// The last minutes are left out of what it is compared with - they are
    /// the ones being asked about
    static constexpr int TREND_LEAVES_OUT = 2 * 60;

    /// What the channel streamed over the stretch the curve covers, in
    /// order. The first one begins where the curve does, whatever was
    /// running then.
    std::vector<Stretch> stretches() const;

    /// Where the curve gets the time from. Tests hand it their own, so a
    /// stream of hours can pass in a moment.
    void setClock(std::function<QDateTime()> clock);

    /// How wide the header wants it, in pixels - 0 for its own width
    void setWantedWidth(int pixels);
    /// ChattiFlexii: how tall the header wants it, in unscaled pixels - 0
    /// for the height of a title bar of one line. With two lines the curve
    /// stands over both.
    void setTallness(int pixels);
    /// How wide it is when nobody asks for more or less
    int ownWidth() const;

    /// A made-up quarter hour of chat, for the preview in the settings
    void showSample();

    /// What to do when a place in the curve is clicked - the header sends
    /// the chat to that moment
    void whenClicked(std::function<void(const QDateTime &)> jump);

    /// As wide as it would like to be
    QSize sizeHint() const override;
    /// As narrow as it may get when the split is small
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void scaleChangedEvent(float scale) override;
    /// Titelleiste: a click sends the chat to that moment
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    /// The text is built when it is about to be shown, so it is never a
    /// half minute out of date
    bool event(QEvent *event) override;

private:
    QDateTime now() const;
    void updateTooltip(std::optional<int> at = {});
    /// The marks of the stretch shown, as far as they are switched on
    std::vector<activitymarks::Mark> marksToShow(const QDateTime &from,
                                                 const QDateTime &to) const;

    /// Where the curve itself is drawn, without the room for the line of
    /// time under it - the same rectangle the painting uses
    QRectF curveArea() const;

    /// The span the messages of this moment are counted in, adding the
    /// spans that have passed since the last one
    size_t currentSpan();

    /// From when to when the curve is drawn
    std::pair<QDateTime, QDateTime> window() const;

    /// How far apart the ticks under the curve stand, in seconds, for a
    /// curve covering @a seconds
    static int tickSeconds(qint64 seconds);

    /// Messages per half minute, the first one starting at spansStart_
    std::vector<int> spans_;
    QDateTime spansStart_;

    /// What the channel changed to, and when - a change gets an upright
    /// line, and the first category of a stream is not one
    std::vector<std::pair<QDateTime, QString>> changes_;
    /// What the channel streamed when it was first looked at, and when that
    /// was. No line is drawn for it, but the stretch has to be named.
    QString firstCategory_;
    QDateTime firstCategoryAt_;
    /// What it streams now, to notice a change
    QString category_;
    /// When the stream went live, invalid while the channel is not live
    QDateTime streamStart_;
    /// Which stream that is, so a new one starts the counting over
    QString streamId_;

    /// Which moment of the curve stands at @a x, or an invalid one where
    /// the curve does not reach
    QDateTime timeAt(int x) const;

    std::function<void(const QDateTime &)> jump_;
    QPoint pressedAt_;

    /// How tall it is drawn, unscaled - 0 for one line of title bar
    int tallness() const;

    std::function<QDateTime()> clock_;
    int wantedWidth_{};
    int tallness_{};
    ChannelPtr channel_;
    pajlada::Signals::SignalHolder connections_;
    QTimer timer_;
};

}  // namespace chatterino
