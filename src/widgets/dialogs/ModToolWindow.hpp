// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "widgets/BasePopup.hpp"

#include <QPoint>
#include <QSize>
#include <QString>

#include <vector>

class QLabel;
class QPushButton;
class QVBoxLayout;

namespace chatterino {

class Label;

/// ChattiFlexii: the frame the moderator windows share - crossban, unban
/// requests, the mod log. Laid out like the points and GIF windows: the
/// channel on top, what the window is for below, a line saying how things
/// went at the bottom with a grip to make it bigger. Where it was moved
/// and how big it was made is kept, by @a placeName.
class ModToolWindow : public BasePopup
{
public:
    ModToolWindow(const QString &placeName, const QString &channelLogin,
                  const QString &subtitle, QSize size, QWidget *parent);

    /// Opens it where it was last, or in the middle of @a over
    void showNear(const QWidget *over);

protected:
    /// Where the window's own content goes
    QVBoxLayout *body() const
    {
        return this->body_;
    }

    /// Says how something went in the line at the bottom
    void say(const QString &text, bool error = false);

    /// A button in the quiet look the windows use, or the coloured one for
    /// what the window is mainly for
    QPushButton *quietButton(const QString &text);
    QPushButton *accentButton(const QString &text);
    /// Writing in the muted colour
    QLabel *mutedLabel(const QString &text = {});

    void themeChangedEvent() override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

    const QString channelLogin_;

private:
    void applyStyles();

    QString placeName_;
    QVBoxLayout *body_{};
    QLabel *status_{};
    QLabel *details_{};
    std::vector<QPushButton *> quietButtons_;
    std::vector<QPushButton *> accentButtons_;
    std::vector<QLabel *> mutedLabels_;

    QSize shownSize_;
    QPoint shownPos_;
};

}  // namespace chatterino
