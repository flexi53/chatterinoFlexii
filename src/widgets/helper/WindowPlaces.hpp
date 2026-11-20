// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QString>

class QWidget;

namespace chatterino::windowplaces {

/// ChattiFlexii: @a window comes back as big and where it was last dragged
/// to by hand, kept under @a name beside the mod windows' places. Call it
/// once the window has its own starting size; a window never changed by
/// hand keeps opening where and as big as it always did.
void remember(QWidget *window, const QString &name);

}  // namespace chatterino::windowplaces
