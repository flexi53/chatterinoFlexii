#include "providers/seventv/paints/Paint.hpp"

#include "Application.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"

#include <private/qpixmapfilter_p.h>
#include <QHash>
#include <QLabel>
#include <QPainter>

namespace chatterino {

using namespace Qt::Literals;

namespace {

/// ChattiFlexii: names already drawn with their paint. Drawing one - the
/// text, the gradient and above all the glow - took a good part of the
/// time the chat spent painting, again for every frame. A handful of
/// names in a few looks each, so the oldest simply go when it is full.
constexpr qsizetype MOST_KEPT = 600;

QHash<QString, QPixmap> &keptPixmaps()
{
    static QHash<QString, QPixmap> kept;
    return kept;
}

}  // namespace

QPixmap Paint::getPixmap(const QString &text, const QFont &font,
                         QColor userColor, QSizeF size, float scale,
                         float dpr) const
{
    const auto frame = this->animated() ? this->frameKey() : u"still"_s;
    if (frame.isEmpty() || !this->ready())
    {
        return this->renderPixmap(text, font, userColor, size, scale, dpr);
    }

    // Everything the picture depends on: which paint, which name, how it
    // is set, the colon's colour in the theme and whether there is a glow
    const auto key =
        u"%1|%2|%3|%4|%5x%6|%7|%8|%9|%10"_s
            .arg(this->id + u'@' + QString::number(quintptr(this), 16), text,
                 font.key(), userColor.name(QColor::HexArgb))
            .arg(size.width())
            .arg(size.height())
            .arg(double(scale))
            .arg(double(dpr))
            .arg(getApp()->getThemes()->messages.textColors.regular.name() +
                 (getSettings()->displaySevenTVPaintShadows ? u"+"_s
                                                            : u"-"_s))
            .arg(frame);

    auto &kept = keptPixmaps();
    if (auto it = kept.constFind(key); it != kept.constEnd())
    {
        return it.value();
    }
    if (kept.size() >= MOST_KEPT)
    {
        kept.clear();
    }
    auto pixmap = this->renderPixmap(text, font, userColor, size, scale, dpr);
    kept.insert(key, pixmap);
    return pixmap;
}

QPixmap Paint::renderPixmap(const QString &text, const QFont &font,
                            QColor userColor, QSizeF size, float scale,
                            float dpr) const
{
    QPixmap pixmap((size * dpr).toSize());
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);

    QPainter pixmapPainter(&pixmap);
    pixmapPainter.setRenderHint(QPainter::SmoothPixmapTransform);
    pixmapPainter.setFont(font);

    // NOTE: draw colon separately from the nametag
    // otherwise the paint would extend onto the colon
    bool drawColon = false;
    QRectF nametagBoundingRect{QPointF{}, size};
    QString nametagText = text;
    if (nametagText.endsWith(':'))
    {
        drawColon = true;
        nametagText = nametagText.chopped(1);
        nametagBoundingRect = pixmapPainter.boundingRect(
            QRectF(0, 0, 10000, 10000), nametagText,
            QTextOption(Qt::AlignLeft | Qt::AlignTop));
    }

    QPen pen;
    const QBrush brush = this->asBrush(userColor, nametagBoundingRect);
    pen.setBrush(brush);
    pixmapPainter.setPen(pen);

    pixmapPainter.drawText(nametagBoundingRect, nametagText,
                           QTextOption(Qt::AlignLeft | Qt::AlignTop));
    pixmapPainter.end();

    if (!this->getDropShadows().empty() &&
        getSettings()->displaySevenTVPaintShadows)
    {
        QPixmap outMap((size * dpr).toSize());
        outMap.setDevicePixelRatio(dpr);
        for (const auto &shadow : this->getDropShadows())
        {
            if (!shadow.isValid())
            {
                continue;
            }
            outMap.fill(Qt::transparent);

            {
                QPainter outPainter(&outMap);
                auto scaled = shadow.scaled(
                    scale / static_cast<float>(outMap.devicePixelRatio()));

                QPixmapDropShadowFilter filter;
                scaled.apply(filter);
                filter.draw(&outPainter, {0, 0}, pixmap);
            }
            outMap.swap(pixmap);
        }
    }

    if (drawColon)
    {
        auto colonColor = getApp()->getThemes()->messages.textColors.regular;

        pixmapPainter.begin(&pixmap);

        pixmapPainter.setPen(QPen(colonColor));
        pixmapPainter.setFont(font);

        QRectF colonBoundingRect(nametagBoundingRect.right(), 0, 10000, 10000);
        pixmapPainter.drawText(colonBoundingRect, u":"_s,
                               QTextOption(Qt::AlignLeft | Qt::AlignTop));
        pixmapPainter.end();
    }

    return pixmap;
}

QColor Paint::overlayColors(QColor background, QColor foreground)
{
    auto alpha = foreground.alphaF();

    auto r = ((1 - alpha) * static_cast<float>(background.red())) +
             (alpha * static_cast<float>(foreground.red()));
    auto g = ((1 - alpha) * static_cast<float>(background.green())) +
             (alpha * static_cast<float>(foreground.green()));
    auto b = ((1 - alpha) * static_cast<float>(background.blue())) +
             (alpha * static_cast<float>(foreground.blue()));

    return {static_cast<int>(r), static_cast<int>(g), static_cast<int>(b)};
}

qreal Paint::offsetRepeatingStopPosition(const qreal position,
                                         const QGradientStops &stops)
{
    const qreal gradientStart = stops.first().first;
    const qreal gradientEnd = stops.last().first;
    const qreal gradientLength = gradientEnd - gradientStart;
    const qreal offsetPosition = (position - gradientStart) / gradientLength;

    return offsetPosition;
}

}  // namespace chatterino
