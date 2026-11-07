// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "util/SimilarSentence.hpp"

#include <QDateTime>
#include <QHash>
#include <QString>
#include <QStringList>

#include <deque>
#include <optional>
#include <vector>

namespace chatterino {

/// Automatik -> Autonachrichten: your own account answers by itself when
/// something happens in a channel - a chat message matching a pattern, a
/// sub, a resub, a gift of so many subs, a raid. Each rule has its answers
/// (one is picked at random), a delay drawn anew each time between a least
/// and a most, and a cooldown. Only live messages count, never what is
/// loaded from history, and never your own.
class AutoMessages
{
public:
    enum class Kind {
        Chat,
        Sub,
        Resub,
        Gift,
        Raid,
        /// ChattiFlexii: an ad break starts in the channel
        Ad,
    };

    struct Rule {
        bool enabled = true;
        Kind kind = Kind::Gift;
        /// Login of the channel, empty for every channel
        QString channel;
        /// Kind::Chat: a regular expression the message has to match
        QString pattern;
        /// Kind::Chat: the plain words the pattern is built from - empty
        /// where the pattern was written as a regular expression
        QString text;
        /// ... and whether those words are found however they are written,
        /// as highlights find them: w4nn, waaann, wаnn with a Cyrillic а
        bool variants = false;
        /// ... and whether a sentence among them also finds the same
        /// question put otherwise: its words that matter, cut to their
        /// stem, most of them anywhere in the message. "wie lange streamst
        /// du heute" finds "wie lange heute noch" too.
        bool similar = true;
        /// Kind::Chat: keeps to what was said lately - see ChatMemory
        bool remember = true;
        /// Kind::Gift and Kind::Raid: from how many subs or viewers on.
        /// Of several matching rules the one with the highest wins.
        int minCount = 1;
        /// One per line in the settings, one picked at random
        QStringList replies;
        /// Seconds; the wait is drawn between the two each time
        double delayMin = 0.5;
        double delayMax = 3.0;
        /// Seconds before the same rule answers again in the same channel
        int cooldown = 10;
        /// How often the answer goes out in a row, 1 for once - and the
        /// seconds between one and the next
        int repeat = 1;
        double repeatGap = 3.0;
    };

    struct Event {
        Kind kind = Kind::Chat;
        QString channel;
        QString login;
        QString displayName;
        /// Kind::Chat: what was written
        QString text;
        /// Kind::Chat: whom the message replies to, by Twitch's reply
        QString replyTo;
        /// Gifted subs, raiders
        int count = 0;
        /// Resub: months in total
        int months = 0;
    };

    /// What was said lately, so an answer fits the talk around it: not to
    /// someone who has had this answer, or has been answered by someone else
    /// while it waited, and not to a message meant for another person. Kept
    /// while the program runs. Free of the program around it, for the tests.
    class ChatMemory
    {
    public:
        void heard(const QString &channel, const QString &login,
                   const QString &text, const QDateTime &now);
        void answered(const QString &ruleKey, const QString &login,
                      const QDateTime &now);
        /// Whether this rule answered @a login in the last while
        bool answeredLately(const QString &ruleKey, const QString &login,
                            const QDateTime &now) const;
        /// Whether since @a since someone else named @a login, or said what
        /// one of @a replies says
        bool answeredSince(const QString &channel, const QString &login,
                           const QDateTime &since,
                           const QStringList &replies) const;
        /// One of @a replies, not the one last given by this rule if there
        /// are others
        QString pickReply(const QString &ruleKey, const QStringList &replies,
                          int random);

    private:
        struct Said {
            QDateTime at;
            QString login;
            QString text;
        };
        QHash<QString, std::deque<Said>> said_;
        QHash<QString, QDateTime> answered_;
        QHash<QString, QString> lastReply_;
    };

    /// Whether @a text, or the Twitch reply it is, talks to someone other
    /// than the channel or yourself
    static bool meantForSomeoneElse(const QString &text, const QString &replyTo,
                                    const QString &channel,
                                    const QString &ownLogin);

    static AutoMessages &instance();

    /// Whether they are switched on in @a channel
    static bool isOn(const QString &channel);
    static void setOn(const QString &channel, bool on);
    /// Where they are switched on
    static QStringList onChannels();

    /// From a live chat message; leaves out your own
    void onChat(const QString &channel, const QString &login,
                const QString &displayName, const QString &text,
                const QString &replyTo = {});
    /// From a live sub, resub, gift or raid
    void onEvent(const Event &event);

    // The parts below are free of the program around them, for the page and
    // the tests

    static std::vector<Rule> read(const QString &json);
    static QString write(const std::vector<Rule> &rules);

    /// The rule that answers @a event, if any: the right kind and channel,
    /// for chat the pattern, for gifts and raids the highest threshold
    /// reached. Rules still cooling down (@a lastFired by index, per
    /// channel) are passed over.
    static std::optional<size_t> pick(
        const std::vector<Rule> &rules, const Event &event,
        const QHash<QString, QDateTime> &lastFired, const QDateTime &now);

    /// The answer with {user}, {anzahl}, {monate} and {kanal} filled in;
    /// {username} and the bare word username are {user} too
    static QString fill(const QString &reply, const Event &event);

    /// A pattern from plain text: "was baust du" matches those words in a
    /// row, whatever case, spaces or punctuation between them - punctuation
    /// typed in the text counts for nothing, so "wann stream?" also finds
    /// "wann stream" - but not inside other words. Commas part several
    /// phrases, any one counts; "wann & stream" wants both in any order;
    /// "bau*" also finds baust and baut. With @a variants the words are
    /// found however they are written. Empty when there is nothing to match.
    static QString patternFromText(const QString &text, bool variants = false);

    /// Whether @a message is one @a rule answers - by its words, the
    /// sentences among them also when put otherwise, or by its regex
    static bool matches(const Rule &rule, const QString &message);

    /// What a sentence looks for when similar ones count: its words that
    /// matter, cut to their stem ("lang…"), and how many must be there
    using Similar = similarsentence::Similar;
    static Similar similarOf(const QString &sentence, bool variants);

    /// Why @a pattern is no valid regular expression, empty when it is
    static QString problemWith(const QString &pattern);

    /// What the kinds are called on the page
    static QString nameOf(Kind kind);

    /// Key for lastFired
    static QString cooldownKey(size_t rule, const QString &channel);

private:
    AutoMessages() = default;

    ChatMemory memory_;
    QHash<QString, QDateTime> lastFired_;
    /// No two answers in one channel closer than this, whatever the rules
    QHash<QString, QDateTime> lastSent_;
};

}  // namespace chatterino
