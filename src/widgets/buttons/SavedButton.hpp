// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "widgets/buttons/Button.hpp"

#include <QPointer>

namespace chatterino {

class SavedPopup;

/// Eingabefeld: the messages kept with "Merken" (Notizen -> Gemerkte
/// Nachrichten) at a click, in a window next to the button - the same list
/// as the tab "Gemerkt", without having to go there. Drawn as a bookmark.
class SavedButton : public Button
{
public:
    explicit SavedButton(BaseWidget *parent = nullptr);

protected:
    void paintContent(QPainter &painter) override;

private:
    void togglePopup();

    QPointer<SavedPopup> popup_;
};

}  // namespace chatterino
