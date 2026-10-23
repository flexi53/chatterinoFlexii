// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "controllers/automessages/AutoMessages.hpp"

#include "Application.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "providers/twitch/TwitchIrcServer.hpp"
#include "singletons/Settings.hpp"
#include "util/SpellingVariants.hpp"
#include "util/Advanced.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>

#include <algorithm>
#include <cmath>

namespace {

using namespace chatterino;

/// However the rules are set, one channel never gets two answers closer
/// together than this - so a gift train cannot turn into a wall of text
constexpr int MIN_GAP_MS = 2000;

const QStringList KIND_KEYS{"chat", "sub", "resub", "gift", "raid"};

QString keyOf(AutoMessages::Kind kind)
{
    return KIND_KEYS.at(static_cast<int>(kind));
}

AutoMessages::Kind kindOf(const QString &key)
{
    const auto index = KIND_KEYS.indexOf(key);
    return index < 0 ? AutoMessages::Kind::Chat
                     : static_cast<AutoMessages::Kind>(index);
}

/// Compiled once per pattern - chat goes by fast
const QRegularExpression &compiled(const QString &pattern)
{
    static QHash<QString, QRegularExpression> cache;
    auto it = cache.find(pattern);
    if (it == cache.end())
    {
        if (cache.size() > 200)
        {
            cache.clear();
        }
        it = cache.insert(
            pattern,
            QRegularExpression(pattern,
                               QRegularExpression::CaseInsensitiveOption |
                                   QRegularExpression::UseUnicodePropertiesOption));
    }
    return it.value();
}

QString ownLogin()
{
    return getApp()->getAccounts()->twitch.getCurrent()->getUserName().toLower();
}

}  // namespace

namespace chatterino {

AutoMessages &AutoMessages::instance()
{
    static AutoMessages self;
    return self;
}

void AutoMessages::onChat(const QString &channel, const QString &login,
                          const QString &displayName, const QString &text)
{
    if (login.compare(ownLogin(), Qt::CaseInsensitive) == 0)
    {
        return;  // never answer yourself, or one rule could feed itself
    }
    this->onEvent({
        .kind = Kind::Chat,
        .channel = channel,
        .login = login,
        .displayName = displayName,
        .text = text,
    });
}

void AutoMessages::onEvent(const Event &event)
{
    auto &s = *getSettings();
    if (!advanced::unlocked() || !isOn(event.channel))
    {
        return;
    }

    // Your own gift or sub is not something to thank yourself for
    if (!event.login.isEmpty() &&
        event.login.compare(ownLogin(), Qt::CaseInsensitive) == 0)
    {
        return;
    }

    const auto now = QDateTime::currentDateTimeUtc();
    const auto channel = event.channel.toLower();
    if (auto last = this->lastSent_.find(channel);
        last != this->lastSent_.end() &&
        last.value().msecsTo(now) < MIN_GAP_MS)
    {
        return;
    }

    const auto rules = read(s.autoMessagesRules.getValue());
    const auto index = pick(rules, event, this->lastFired_, now);
    if (!index)
    {
        return;
    }
    const auto &rule = rules[*index];
    const auto reply = fill(
        rule.replies.at(QRandomGenerator::global()->bounded(
            static_cast<int>(rule.replies.size()))),
        event);
    if (reply.trimmed().isEmpty())
    {
        return;
    }

    // Counted from now, so the waiting time cannot let a second one through
    this->lastFired_[cooldownKey(*index, channel)] = now;
    this->lastSent_[channel] = now;

    const auto low = std::max(0.0, std::min(rule.delayMin, rule.delayMax));
    const auto high = std::max(low, std::max(rule.delayMin, rule.delayMax));
    const auto delayMs = static_cast<int>(
        (low + QRandomGenerator::global()->generateDouble() * (high - low)) *
        1000);

    QTimer::singleShot(delayMs, [channel, reply] {
        // Switched off or logged out in the meantime: say nothing
        if (!advanced::unlocked() || !isOn(channel))
        {
            return;
        }
        auto target = getApp()->getTwitch()->getChannelOrEmpty(channel);
        if (auto *twitch = dynamic_cast<TwitchChannel *>(target.get()))
        {
            twitch->sendMessage(reply);
        }
    });
}

QStringList AutoMessages::onChannels()
{
    return getSettings()->autoMessagesChannels.getValue().split(
        u';', Qt::SkipEmptyParts);
}

bool AutoMessages::isOn(const QString &channel)
{
    return !channel.isEmpty() && onChannels().contains(channel.toLower());
}

void AutoMessages::setOn(const QString &channel, bool on)
{
    if (channel.isEmpty())
    {
        return;
    }
    auto channels = onChannels();
    channels.removeAll(channel.toLower());
    if (on)
    {
        channels.append(channel.toLower());
    }
    channels.sort();
    getSettings()->autoMessagesChannels = channels.join(u';');
}

namespace {

/// The words a pattern of the first way of building was made from: phrases
/// as "(?<!\w)(?:a[\s,.!?]+b|c)(?!\w)", each word escaped - empty for any
/// other pattern, which stays as it was written
QString wordsOfOldPattern(const QString &pattern)
{
    static const QString head = QStringLiteral(R"((?<!\w)(?:)");
    static const QString tail = QStringLiteral(R"()(?!\w))");
    static const QString gap = QStringLiteral(R"([\s,.!?]+)");
    if (!pattern.startsWith(head) || !pattern.endsWith(tail))
    {
        return {};
    }
    const auto inner = pattern.mid(head.size(),
                                   pattern.size() - head.size() - tail.size());

    QStringList phrases;
    QString phrase;
    QString word;
    QStringList words;
    const auto endWord = [&] {
        if (!word.isEmpty())
        {
            words.append(word);
            word.clear();
        }
    };
    for (qsizetype i = 0; i < inner.size(); ++i)
    {
        const auto c = inner.at(i);
        if (c == u'\\' && i + 1 < inner.size())
        {
            word += inner.at(++i);  // escaped - plain text
        }
        else if (inner.mid(i, gap.size()) == gap)
        {
            endWord();
            i += gap.size() - 1;
        }
        else if (c == u'|')
        {
            endWord();
            phrases.append(words.join(u' '));
            words.clear();
        }
        else if (c.isLetterOrNumber() || c == u'_')
        {
            word += c;
        }
        else
        {
            return {};  // something the builder never wrote
        }
    }
    endWord();
    phrases.append(words.join(u' '));
    phrases.removeAll(QString());
    return phrases.join(QStringLiteral(", "));
}

}  // namespace

std::vector<AutoMessages::Rule> AutoMessages::read(const QString &json)
{
    std::vector<Rule> rules;
    const auto doc = QJsonDocument::fromJson(json.toUtf8());
    for (const auto &value : doc.array())
    {
        const auto o = value.toObject();
        Rule rule;
        rule.enabled = o.value("enabled").toBool(true);
        rule.kind = kindOf(o.value("kind").toString());
        rule.channel = o.value("channel").toString().trimmed().toLower();
        rule.pattern = o.value("pattern").toString();
        rule.text = o.value("text").toString();
        rule.variants = o.value("variants").toBool(false);
        rule.similar = o.value("similar").toBool(true);
        // ChattiFlexii: a pattern the first way of building made from words
        // is turned back into them, so it is found the new way - a question
        // mark typed then no longer has to be in the message
        if (rule.text.trimmed().isEmpty())
        {
            rule.text = wordsOfOldPattern(rule.pattern);
        }
        // Built anew from the words, so a better way of building reaches
        // the rules written before it
        if (!rule.text.trimmed().isEmpty())
        {
            rule.pattern = patternFromText(rule.text, rule.variants);
        }
        rule.minCount = std::max(1, o.value("minCount").toInt(1));
        for (const auto &reply : o.value("replies").toArray())
        {
            if (!reply.toString().trimmed().isEmpty())
            {
                rule.replies.append(reply.toString());
            }
        }
        rule.delayMin = std::max(0.0, o.value("delayMin").toDouble(0.5));
        rule.delayMax = std::max(0.0, o.value("delayMax").toDouble(3.0));
        rule.cooldown = std::max(0, o.value("cooldown").toInt(10));
        rules.push_back(rule);
    }
    return rules;
}

QString AutoMessages::write(const std::vector<Rule> &rules)
{
    QJsonArray array;
    for (const auto &rule : rules)
    {
        QJsonArray replies;
        for (const auto &reply : rule.replies)
        {
            replies.append(reply);
        }
        QJsonObject object{
            {"enabled", rule.enabled},
            {"kind", keyOf(rule.kind)},
            {"channel", rule.channel.trimmed().toLower()},
            {"pattern", rule.pattern},
            {"minCount", rule.minCount},
            {"replies", replies},
            {"delayMin", rule.delayMin},
            {"delayMax", rule.delayMax},
            {"cooldown", rule.cooldown},
        };
        if (!rule.text.trimmed().isEmpty())
        {
            object.insert("text", rule.text);
            object.insert("variants", rule.variants);
            object.insert("similar", rule.similar);
        }
        array.append(object);
    }
    return QString::fromUtf8(
        QJsonDocument(array).toJson(QJsonDocument::Compact));
}

std::optional<size_t> AutoMessages::pick(
    const std::vector<Rule> &rules, const Event &event,
    const QHash<QString, QDateTime> &lastFired, const QDateTime &now)
{
    const auto channel = event.channel.toLower();
    std::optional<size_t> best;
    for (size_t i = 0; i < rules.size(); i++)
    {
        const auto &rule = rules[i];
        if (!rule.enabled || rule.kind != event.kind || rule.replies.isEmpty())
        {
            continue;
        }
        if (!rule.channel.isEmpty() && rule.channel != channel)
        {
            continue;
        }
        if (rule.kind == Kind::Chat && !matches(rule, event.text))
        {
            continue;
        }
        if ((rule.kind == Kind::Gift || rule.kind == Kind::Raid) &&
            event.count < rule.minCount)
        {
            continue;
        }

        // Gifts and raids: the highest threshold reached is the one that
        // speaks, so 10 subs do not get the answer meant for 1. Everything
        // else: the first one in the list.
        const bool better =
            !best || ((rule.kind == Kind::Gift || rule.kind == Kind::Raid) &&
                      rule.minCount > rules[*best].minCount);
        if (better)
        {
            best = i;
        }
    }
    if (!best)
    {
        return std::nullopt;
    }

    // The winner cooling down keeps the others quiet too - a smaller gift
    // rule stepping in for it would answer the same gift twice over
    const auto &rule = rules[*best];
    if (auto last = lastFired.find(cooldownKey(*best, channel));
        last != lastFired.end() && rule.cooldown > 0 &&
        last.value().secsTo(now) < rule.cooldown)
    {
        return std::nullopt;
    }
    return best;
}

QString AutoMessages::fill(const QString &reply, const Event &event)
{
    static const QRegularExpression bareUsername(
        R"((?<![\w{])username(?![\w}]))",
        QRegularExpression::CaseInsensitiveOption |
            QRegularExpression::UseUnicodePropertiesOption);
    const auto user =
        event.displayName.isEmpty() ? event.login : event.displayName;
    auto out = reply;
    out.replace("{username}", user, Qt::CaseInsensitive);
    out.replace("{user}", user, Qt::CaseInsensitive);
    out.replace(bareUsername, user);
    out.replace("{anzahl}", QString::number(event.count), Qt::CaseInsensitive);
    out.replace("{monate}", QString::number(event.months),
                Qt::CaseInsensitive);
    out.replace("{kanal}", event.channel, Qt::CaseInsensitive);
    return out;
}

QString AutoMessages::patternFromText(const QString &text, bool variants)
{
    // Letters and digits make the words; everything else - spaces,
    // punctuation, signs - only parts them, so it matters neither in the
    // text nor in the message
    static const QRegularExpression notWord(QStringLiteral(R"([^\p{L}\p{N}*]+)"),
                                            QRegularExpression::UseUnicodePropertiesOption);
    static const QString between = QStringLiteral(R"([^\p{L}\p{N}]+)");
    static const QString inWord = QStringLiteral(R"([\p{L}\p{N}]*)");
    static const QString before = QStringLiteral(R"((?<![\p{L}\p{N}]))");
    static const QString after = QStringLiteral(R"((?![\p{L}\p{N}]))");

    spelling::Options options;
    options.separated = false;  // w a n n would find too much in chat

    const auto word = [&](const QString &raw) {
        // bau* - the star stands for whatever letters follow
        QStringList pieces;
        for (const auto &piece : raw.split(u'*'))
        {
            pieces.append(piece.isEmpty() ? QString()
                          : variants ? spelling::wordOnly(piece, options)
                                     : QRegularExpression::escape(piece));
        }
        return pieces.join(inWord);
    };
    const auto phrase = [&](const QString &raw) -> QString {
        QStringList words;
        for (const auto &part : raw.split(notWord, Qt::SkipEmptyParts))
        {
            if (!part.contains(QRegularExpression(QStringLiteral(R"([^*])"))))
            {
                continue;  // a star alone is no word
            }
            words.append(word(part));
        }
        if (words.isEmpty())
        {
            return {};
        }
        return before + words.join(between) + after;
    };

    QStringList alternatives;
    for (const auto &alternative : text.split(u','))
    {
        // wann & stream - each part somewhere in the message, in any order
        QStringList parts;
        for (const auto &part : alternative.split(u'&'))
        {
            const auto built = phrase(part);
            if (!built.isEmpty())
            {
                parts.append(built);
            }
        }
        if (parts.size() == 1)
        {
            alternatives.append(parts.first());
        }
        else if (parts.size() > 1)
        {
            QString all = QStringLiteral("^");
            for (const auto &part : parts)
            {
                all += QStringLiteral(R"((?=[\s\S]*?%1))").arg(part);
            }
            alternatives.append(all);
        }
    }
    if (alternatives.isEmpty())
    {
        return {};
    }
    return QStringLiteral("(?:%1)").arg(alternatives.join(u'|'));
}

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
        "sch", "eig", "eigtl",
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

}  // namespace

AutoMessages::Similar AutoMessages::similarOf(const QString &sentence,
                                              bool variants)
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

bool AutoMessages::matches(const Rule &rule, const QString &message)
{
    if (rule.text.trimmed().isEmpty() || !rule.similar)
    {
        return !rule.pattern.isEmpty() && compiled(rule.pattern).isValid() &&
               compiled(rule.pattern).match(message).hasMatch();
    }

    const auto words = wordsIn(message, rule.variants);
    for (const auto &alternative : rule.text.split(u','))
    {
        if (alternative.trimmed().isEmpty())
        {
            continue;
        }
        // Written with & or * it says exactly what it wants - kept as it is
        if (alternative.contains(u'&') || alternative.contains(u'*'))
        {
            const auto pattern = patternFromText(alternative, rule.variants);
            if (!pattern.isEmpty() && compiled(pattern).match(message).hasMatch())
            {
                return true;
            }
            continue;
        }
        const auto similar = similarOf(alternative, rule.variants);
        if (similar.words.isEmpty())
        {
            continue;
        }
        int found = 0;
        for (const auto &stem : similar.words)
        {
            // A short word whole, a longer one by its stem
            const bool there = std::ranges::any_of(words, [&](const QString &w) {
                return stem.size() < 4 ? w == stem : w.startsWith(stem);
            });
            if (there)
            {
                found++;
            }
        }
        if (found >= similar.needed)
        {
            return true;
        }
    }
    return false;
}

QString AutoMessages::problemWith(const QString &pattern)
{
    if (pattern.trimmed().isEmpty())
    {
        return QStringLiteral("Ohne Muster antwortet die Regel nie.");
    }
    const QRegularExpression regex(pattern);
    return regex.isValid() ? QString() : regex.errorString();
}

QString AutoMessages::nameOf(Kind kind)
{
    switch (kind)
    {
        case Kind::Chat:
            return QStringLiteral("Chat-Nachricht (Regex)");
        case Kind::Sub:
            return QStringLiteral("Sub");
        case Kind::Resub:
            return QStringLiteral("Resub");
        case Kind::Gift:
            return QStringLiteral("Sub-Gifts");
        case Kind::Raid:
            return QStringLiteral("Raid");
    }
    return {};
}

QString AutoMessages::cooldownKey(size_t rule, const QString &channel)
{
    return QString::number(rule) + '/' + channel.toLower();
}

}  // namespace chatterino
