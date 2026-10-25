// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/HistoryLine.hpp"

#include "common/Literals.hpp"
#include "messages/Message.hpp"
#include "messages/MessageBuilder.hpp"
#include "messages/MessageElement.hpp"

#include <QColor>

namespace chatterino {

using namespace literals;

MessagePtr historyLine(const QDateTime &time, const QString &displayName,
                       const QString &color, const QString &text,
                       bool deleted, const QString &deletedBy)
{
    const auto local = time.toLocalTime();
    MessageBuilder builder;
    builder.emplace<TimestampElement>(local.time());
    // The list reaches back over days, so a day that is not today says so
    if (local.date() != QDate::currentDate())
    {
        builder.emplace<TextElement>(local.toString(u"dd.MM."_s),
                                     MessageElementFlag::Text,
                                     MessageColor::System);
    }
    QColor nameColor(color);
    builder.emplace<TextElement>(
        displayName + ":", MessageElementFlag::Username,
        MessageColor(nameColor.isValid() ? nameColor : QColor(255, 127, 80)),
        FontStyle::ChatMediumBold);
    builder.appendOrEmplaceText(text, MessageColor::Text);
    if (deleted)
    {
        // Greyed out, as a deleted message is in the chat
        builder->flags.set(MessageFlag::Disabled);
        builder.emplace<TextElement>(
            deletedBy.isEmpty() ? u"(gelöscht)"_s
                                : u"(gelöscht von %1)"_s.arg(deletedBy),
            MessageElementFlag::Text, MessageColor::System);
    }
    builder->loginName = displayName.toLower();
    builder->displayName = displayName;
    builder->messageText = text;
    builder->searchText = displayName + ": " + text;
    builder->serverReceivedTime = time;
    return builder.release();
}

}  // namespace chatterino
