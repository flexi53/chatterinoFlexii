// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "providers/seventv/paints/Paint.hpp"

namespace chatterino {

/// ChattiFlexii: the supporters' gold - gold-yellow with a bright shine
/// running across the name and a soft glow around it, drawn like an
/// animated 7TV paint
class GoldPaint : public Paint
{
public:
    explicit GoldPaint(QString id);

    QBrush asBrush(QColor userColor, QRectF drawingRect) const override;
    const std::vector<PaintDropShadow> &getDropShadows() const override;
    bool animated() const override;
    QString frameKey() const override;

private:
    std::vector<PaintDropShadow> glow_;
};

}  // namespace chatterino
