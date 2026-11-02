// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/seventv/paints/GoldPaint.hpp"

#include <QDateTime>
#include <QLinearGradient>

namespace chatterino {

namespace {

/// How long the shine takes to cross the name once
constexpr qint64 SHINE_MS = 2400;
/// The shine moves in this many steps - 20 a second, smooth to the eye,
/// and few enough that each drawn name can be kept
constexpr qint64 SHINE_STEPS = 48;

/// Where the shine stands now, as one of its steps
qint64 shineStep()
{
    return (QDateTime::currentMSecsSinceEpoch() % SHINE_MS) * SHINE_STEPS /
           SHINE_MS;
}

}  // namespace

GoldPaint::GoldPaint(QString id)
    : Paint(std::move(id))
    // A soft glow in gold, all round
    , glow_{PaintDropShadow(0, 0, 3.5F, QColor(0xf5, 0xc5, 0x42, 190))}
{
}

QBrush GoldPaint::asBrush(QColor /*userColor*/, QRectF drawingRect) const
{
    // The gold lies still; a bright band runs across it, then rests a
    // moment before it comes again
    const auto phase = double(shineStep()) / SHINE_STEPS;
    const auto width = std::max(1.0, drawingRect.width());
    const auto shine = drawingRect.left() - width * 0.5 + phase * width * 2.0;

    QLinearGradient gradient(QPointF(drawingRect.left(), drawingRect.top()),
                             QPointF(drawingRect.right(), drawingRect.top()));
    const QColor deep(0xd9, 0x9a, 0x16);
    const QColor gold(0xf5, 0xc5, 0x42);
    const QColor light(0xff, 0xf4, 0xb8);

    const auto at = [&](double x) {
        return std::clamp((x - drawingRect.left()) / width, 0.0, 1.0);
    };
    gradient.setColorAt(0.0, deep);
    gradient.setColorAt(1.0, deep);
    const auto band = width * 0.18;
    // The gold body, brighter towards the middle
    gradient.setColorAt(0.5, gold);
    // The shine: gold, bright, gold - where it stands right now
    if (shine - band > drawingRect.left() - band &&
        shine + band < drawingRect.right() + band)
    {
        gradient.setColorAt(at(shine - band), gold);
        gradient.setColorAt(at(shine), light);
        gradient.setColorAt(at(shine + band), gold);
    }
    return {gradient};
}

const std::vector<PaintDropShadow> &GoldPaint::getDropShadows() const
{
    return this->glow_;
}

bool GoldPaint::animated() const
{
    return true;
}

QString GoldPaint::frameKey() const
{
    return QString::number(shineStep());
}

}  // namespace chatterino
