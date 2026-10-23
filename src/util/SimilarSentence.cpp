// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "util/SimilarSentence.hpp"

#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace chatterino::similarsentence {

namespace {

/// Words that carry nothing of what is asked - left out of a sentence, so
/// "wie lange streamst du heute" and "wie lange heute noch" come down to
/// the same few words
const QSet<QString> &fillers()
{
    static const QSet<QString> words{
        // German
        "du", "ich", "er", "sie", "es", "wir", "ihr", "man", "dich", "dir",
        "mich", "mir", "uns", "euch", "ist", "bist", "bin", "sind", "seid",
        "war", "warst", "hast", "hat", "habe", "haben", "wird", "wirst",
        "kannst", "kann", "noch", "schon", "mal", "denn", "doch", "ja",
        "nein", "und", "oder", "aber", "am", "an", "im", "in", "auf", "zu",
        "zum", "zur", "vom", "von", "mit", "der", "die", "das", "den", "dem",
        "des", "ein", "eine", "einen", "einem", "einer", "so", "auch", "nur",
        "sag", "sagst", "sage", "sagt", "eigentlich", "gerade", "grad",
        "digga", "bro", "hey", "hi", "yo", "bitte", "da", "hier", "jetzt",
        "sch", "eig", "eigtl", "wer", "wen", "wem",
        // English
        "the", "a", "an", "is", "are", "you", "your", "to", "do", "does",
        "i", "it", "of", "and", "or", "be", "will", "can", "today", "pls",
        "please",
    };
    return words;
}

QString plain(QString word, bool variants);

/// The fillers as the words of a message are compared: plain, see plain()
bool isFiller(const QString &plainWord)
{
    static const QSet<QString> plainFillers = [] {
        QSet<QString> all;
        for (const auto &word : fillers())
        {
            all.insert(plain(word, false));
        }
        return all;
    }();
    return plainFillers.contains(plainWord);
}

/// One word made comparable: lower case, umlauts plain, a letter repeated
/// counted once - and with @a variants digits and signs read as the
/// letters they stand for
QString plain(QString word, bool variants)
{
    word = word.toLower();
    word.replace(u'ä', u'a').replace(u'ö', u'o').replace(u'ü', u'u');
    word.replace(QStringLiteral("ß"), QStringLiteral("ss"));
    if (variants)
    {
        static const std::pair<QChar, QChar> leet[] = {
            {u'0', u'o'}, {u'1', u'i'}, {u'3', u'e'}, {u'4', u'a'},
            {u'5', u's'}, {u'7', u't'}, {u'@', u'a'}, {u'$', u's'},
        };
        for (const auto &[from, to] : leet)
        {
            word.replace(from, to);
        }
    }
    QString once;
    for (const auto c : word)
    {
        if (once.isEmpty() || once.back() != c)
        {
            once += c;
        }
    }
    return once;
}

QStringList wordsIn(const QString &text, bool variants)
{
    static const QRegularExpression notWord(
        QStringLiteral(R"([^\p{L}\p{N}@$]+)"),
        QRegularExpression::UseUnicodePropertiesOption);
    QStringList words;
    for (const auto &word : text.split(notWord, Qt::SkipEmptyParts))
    {
        words.append(plain(word, variants));
    }
    return words;
}

/// The stem of a word: what is left once a German or English ending is
/// cut off - streamst, streamen and streams all come to stream
QString stemOf(const QString &word)
{
    static const QStringList endings{"ern", "est", "ing", "en", "er", "es",
                                     "em", "st", "ed", "e",  "t",  "n",
                                     "s"};
    if (word.size() < 5)
    {
        return word;
    }
    for (const auto &ending : endings)
    {
        if (word.endsWith(ending) && word.size() - ending.size() >= 4)
        {
            return word.left(word.size() - ending.size());
        }
    }
    return word;
}

/// The words of @a text as written, beside what wordsIn() makes of them
QStringList rawWordsIn(const QString &text)
{
    static const QRegularExpression notWord(
        QStringLiteral(R"([^\p{L}\p{N}@$]+)"),
        QRegularExpression::UseUnicodePropertiesOption);
    return text.split(notWord, Qt::SkipEmptyParts);
}

}  // namespace

Similar of(const QString &sentence, bool variants)
{
    Similar similar;
    for (const auto &word : wordsIn(sentence, variants))
    {
        if (isFiller(word))
        {
            continue;
        }
        const auto stem = stemOf(word);
        if (!similar.words.contains(stem))
        {
            similar.words.append(stem);
        }
    }
    // Two words or fewer: all of them. More: most of them - three of four,
    // four of five - so one left out or put otherwise still counts
    const auto count = static_cast<int>(similar.words.size());
    similar.needed =
        count <= 2 ? count
                   : std::min(count, std::max(2, static_cast<int>(
                                                     std::ceil(count * 0.7))));
    return similar;
}

std::optional<QStringList> find(const Similar &similar, const QString &message,
                                bool variants)
{
    if (similar.words.isEmpty())
    {
        return std::nullopt;
    }
    const auto raw = rawWordsIn(message);
    const auto words = wordsIn(message, variants);
    QStringList found;
    int count = 0;
    for (const auto &stem : similar.words)
    {
        // A short word whole, a longer one by its stem
        for (qsizetype i = 0; i < words.size(); ++i)
        {
            const auto &word = words.at(i);
            if (stem.size() < 4 ? word == stem : word.startsWith(stem))
            {
                count++;
                found.append(raw.value(i));
                break;
            }
        }
    }
    if (count < similar.needed)
    {
        return std::nullopt;
    }
    return found;
}

}  // namespace chatterino::similarsentence
