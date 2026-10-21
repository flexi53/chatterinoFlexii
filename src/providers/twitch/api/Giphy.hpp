// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QString>
#include <QStringList>

#include <functional>
#include <vector>

class QObject;

namespace chatterino::giphy {

/// ChattiFlexii: one GIF from GIPHY, as Twitch's GIF picker offers it
struct Gif {
    QString id;
    QString title;
    /// The original - what goes to Twitch when it is sent
    QString url;
    /// A small still picture and a small moving one, for the picker
    QString still;
    QString moving;
    /// Width by height; 1 where GIPHY did not say
    double aspect = 1;
};

/// How many come in one go
constexpr int PAGE_SIZE = 24;
/// The most a search may be long, and the most favourites kept
constexpr int MAX_SEARCH = 50;
constexpr int MAX_FAVORITES = 100;

/// Whether @a gif may go to Twitch: Twitch takes only GIPHY's own originals
bool sendable(const Gif &gif);

/// One page of GIFs - trending ones for an empty @a search, else what was
/// searched for. With @a ids, those GIFs in that order instead (for the
/// favourites). @a apiKey and @a rating are what Twitch's picker gave.
void page(const QString &apiKey, const QString &rating, const QString &search,
          const QStringList &ids, int offset, const QObject *caller,
          std::function<void(std::vector<Gif>, bool more)> onPage,
          std::function<void(QString)> onError);

/// The favourites as kept in the settings, newest first
QStringList favorites();
bool isFavorite(const QString &id);
/// Adds or removes @a id; false when there is no room for another one
bool toggleFavorite(const QString &id);

}  // namespace chatterino::giphy
