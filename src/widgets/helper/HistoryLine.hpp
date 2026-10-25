// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QDateTime>
#include <QString>

#include <memory>

namespace chatterino {

struct Message;
using MessagePtr = std::shared_ptr<const Message>;

/// ChattiFlexii: one line of the Twitch history or of a moderator's note,
/// laid out as the chat has it - the user card and the unban requests show
/// them. A deleted one is greyed out and says who deleted it.
MessagePtr historyLine(const QDateTime &time, const QString &displayName,
                       const QString &color, const QString &text,
                       bool deleted, const QString &deletedBy);

}  // namespace chatterino
