// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QUrl>

namespace chatterino::moderationicons {

/// ChattiFlexii: a copy of the picture at @a url in ChattiFlexii's own
/// folder, so a moderation button keeps it when the original is moved,
/// deleted or put back in the cloud by OneDrive or iCloud. Hands back
/// @a url itself for what is not a file, is already ours or cannot be read.
QUrl keep(const QUrl &url);

/// Moves the pictures of the buttons there are into ChattiFlexii's folder -
/// at the start, for those chosen before it kept its own copies
void keepAll();

}  // namespace chatterino::moderationicons
