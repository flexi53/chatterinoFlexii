#pragma once

#include "providers/seventv/paints/PaintDropShadow.hpp"

#include <QBrush>
#include <QFont>

#include <vector>

namespace chatterino {

class Paint
{
public:
    virtual QBrush asBrush(QColor userColor, QRectF drawingRect) const = 0;
    virtual const std::vector<PaintDropShadow> &getDropShadows() const = 0;
    virtual bool animated() const = 0;
    /// ChattiFlexii: for an animated paint whose look repeats, which of its
    /// few looks it shows now - the drawn name is kept for each of them.
    /// Empty where it cannot be told, and the name is drawn anew each time.
    virtual QString frameKey() const
    {
        return {};
    }
    /// ChattiFlexii: whether everything the paint draws with is there. A
    /// picture paint whose picture is still loading draws the plain colour,
    /// and that must not be kept as its look.
    virtual bool ready() const
    {
        return true;
    }
    /// ChattiFlexii: what the paint is called, as 7TV names it - for the
    /// usercard. Empty where it has no name.
    virtual QString name() const
    {
        return {};
    }

    QPixmap getPixmap(const QString &text, const QFont &font, QColor userColor,
                      QSizeF size, float scale, float dpr) const;

    Paint(QString id)
        : id(std::move(id)) {};
    virtual ~Paint() = default;

    Paint(const Paint &) = default;
    Paint(Paint &&) = delete;
    Paint &operator=(const Paint &) = default;
    Paint &operator=(Paint &&) = delete;

    QString id;

protected:
    /// Draws the name, without looking at what is kept
    QPixmap renderPixmap(const QString &text, const QFont &font,
                         QColor userColor, QSizeF size, float scale,
                         float dpr) const;

    static QColor overlayColors(QColor background, QColor foreground);
    static qreal offsetRepeatingStopPosition(qreal position,
                                             const QGradientStops &stops);
};

}  // namespace chatterino
