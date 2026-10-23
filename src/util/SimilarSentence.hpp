// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QString>
#include <QStringList>

#include <optional>

/// ChattiFlexii: finding a sentence also when it is put otherwise - for the
/// automatic answers and the word alerts. A sentence comes down to its words
/// that matter, fillers like "du" or "noch" left out and each cut to its
/// stem ("streamst" to "stream"); a message holds it when most of them are
/// in it, in any order.
namespace chatterino::similarsentence {

struct Similar {
    /// The stems, in the order they stand in the sentence
    QStringList words;
    /// How many of them a message needs - all of two, three of four
    int needed = 0;
};

/// What @a sentence looks for. With @a variants digits and signs count as
/// the letters they stand for (w4nn).
Similar of(const QString &sentence, bool variants);

/// The words of @a message that hold @a similar, as they are written there
/// - none when it does not hold it
std::optional<QStringList> find(const Similar &similar, const QString &message,
                                bool variants);

}  // namespace chatterino::similarsentence
