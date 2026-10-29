// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QSet>
#include <QString>

#include <functional>
#include <optional>
#include <vector>

class QObject;

/// HallOfBadges (hallofbadges.de, fx_flexii's own site) knows every Twitch
/// badge there is to get: when it can be had, how, and who is still missing
/// it. What there is, is the same for everyone and comes through the
/// chatti-badges server, which asks the site only every five minutes. What
/// one is missing, their level and XP come only with an account connected
/// once in the browser - its access is kept in the system's keychain, never
/// in the settings, an export, a backup or the code.
namespace chatterino::hallofbadges {

struct Badge {
    QString id;
    QString setId;
    QString title;
    /// Its page on hallofbadges.de
    QString url;
    QString image;
    /// Whether it costs something - a sub, a purchase. Unknown when the site
    /// does not say.
    std::optional<bool> paid;
    /// Invalid while not known
    QDateTime start;
    QDateTime end;
    /// How many have it, -1 while not known
    int holders = -1;
    /// How to get it, in German
    QString how;
};

/// One badge as the site sends it
Badge normalize(const QJsonObject &object);

/// What can be had now and what comes soon. @a failed gets what went wrong,
/// in words.
void badges(QObject *caller,
            std::function<void(std::vector<Badge> claimable,
                               std::vector<Badge> upcoming)>
                done,
            std::function<void(const QString &)> failed);

/// What a connected account adds
struct Me {
    QString login;
    QString name;
    /// Their profile on hallofbadges.de
    QString profile;
    int points = 0;
    int level = 0;
    /// The ids of the badges to be had now that they lack
    QSet<QString> missing;
};

/// Whether an account can be connected here - only where the system has a
/// keychain
bool canStore();
/// Hands the kept access to @a done - an empty one when there is none
void loadToken(QObject *receiver, std::function<void(const QString &)> done);
/// Keeps @a token - for moving it between the keychain and the file beside
/// the settings
void storeToken(const QString &token);

/// Opens hallofbadges.de in the browser to connect an account and waits up
/// to ten minutes for it to be confirmed there. @a done gets the login it
/// was connected as, @a failed what went wrong.
void connect(QObject *caller, std::function<void(const QString &)> done,
             std::function<void(const QString &)> failed);
/// Forgets the access here and on the site
void disconnect();

/// The connected account's level, XP and what it lacks. @a failed gets what
/// went wrong; an access the site no longer takes is forgotten.
void me(const QString &token, QObject *caller, std::function<void(Me)> done,
        std::function<void(const QString &)> failed);

}  // namespace chatterino::hallofbadges
