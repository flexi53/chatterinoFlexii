// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/twitch/api/Giphy.hpp"

#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "singletons/Settings.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>

namespace chatterino::giphy {

namespace {

constexpr int TIMEOUT_MS = 15000;

/// GIPHY ids are letters and digits only - anything else did not come from
/// GIPHY and has no place in a URL
bool validId(const QString &id)
{
    return !id.isEmpty() && id.size() <= 64 &&
           std::ranges::all_of(id, [](QChar c) {
               return c.isLetterOrNumber() && c.unicode() < 128;
           });
}

/// Whether @a url lies on GIPHY's own servers
bool onGiphy(const QString &url)
{
    const QUrl parsed(url);
    const auto host = parsed.host();
    return parsed.isValid() && parsed.scheme() == "https" &&
           (host == "media.giphy.com" ||
            (host.startsWith("media") && host.endsWith(".giphy.com") &&
             host.size() == QStringLiteral("media0.giphy.com").size()));
}

QString urlOf(const QJsonObject &images, const char *which)
{
    return images.value(which).toObject().value("url").toString();
}

std::vector<Gif> parse(const QJsonArray &data)
{
    std::vector<Gif> gifs;
    for (const auto &value : data)
    {
        const auto entry = value.toObject();
        const auto images = entry.value("images").toObject();
        const auto original = images.value("original").toObject();

        Gif gif{
            .id = entry.value("id").toString(),
            .title = entry.value("title").toString().trimmed(),
            .url = original.value("url").toString(),
            .still = urlOf(images, "fixed_height_small_still"),
            .moving = urlOf(images, "fixed_height_small"),
        };
        const auto width = original.value("width").toVariant().toInt();
        const auto height = original.value("height").toVariant().toInt();
        if (width > 0 && height > 0)
        {
            gif.aspect = std::clamp(double(width) / height, 0.25, 4.0);
        }
        if (gif.title.isEmpty())
        {
            gif.title = QStringLiteral("GIF");
        }
        if (!onGiphy(gif.still))
        {
            gif.still.clear();
        }
        if (!onGiphy(gif.moving))
        {
            gif.moving.clear();
        }

        const bool twice = std::ranges::any_of(gifs, [&](const Gif &other) {
            return other.id == gif.id;
        });
        if (sendable(gif) && !twice)
        {
            gifs.push_back(std::move(gif));
        }
    }
    return gifs;
}

void store(const QStringList &ids)
{
    getSettings()->favoriteGifs.setValue(ids.join(','));
}

}  // namespace

bool sendable(const Gif &gif)
{
    return validId(gif.id) && gif.url.size() <= 4096 && onGiphy(gif.url) &&
           QUrl(gif.url).path().endsWith("/" + gif.id + "/giphy.gif");
}

void page(const QString &apiKey, const QString &rating, const QString &search,
          const QStringList &ids, int offset, const QObject *caller,
          std::function<void(std::vector<Gif>, bool more)> onPage,
          std::function<void(QString)> onError)
{
    const auto wanted = ids.mid(offset, PAGE_SIZE);
    if (!ids.isEmpty() && wanted.isEmpty())
    {
        onPage({}, false);
        return;
    }

    QUrl url(!ids.isEmpty()        ? "https://api.giphy.com/v1/gifs"
             : search.isEmpty() ? "https://api.giphy.com/v1/gifs/trending"
                                : "https://api.giphy.com/v1/gifs/search");
    QUrlQuery query;
    query.addQueryItem("api_key", apiKey);
    query.addQueryItem("rating", rating);
    if (ids.isEmpty())
    {
        query.addQueryItem("limit", QString::number(PAGE_SIZE));
        query.addQueryItem("offset",
                           QString::number(std::clamp(offset, 0, 4999)));
    }
    else
    {
        query.addQueryItem("ids", wanted.join(','));
    }
    if (!search.isEmpty() && ids.isEmpty())
    {
        query.addQueryItem("q", search.left(MAX_SEARCH));
    }
    url.setQuery(query);

    NetworkRequest(url)
        .timeout(TIMEOUT_MS)
        .caller(caller)
        .onSuccess([onPage, onError, ids, wanted, offset,
                    total = ids.size()](const NetworkResult &result) {
            const auto root = result.parseJson();
            if (!root.value("data").isArray())
            {
                onError("GIPHY hat nichts Brauchbares geschickt. Versuch es "
                        "noch einmal.");
                return;
            }
            auto gifs = parse(root.value("data").toArray());

            if (!ids.isEmpty())
            {
                // GIPHY answers in its own order - the favourites keep theirs
                std::vector<Gif> ordered;
                for (const auto &id : wanted)
                {
                    auto it = std::ranges::find(gifs, id, &Gif::id);
                    if (it != gifs.end())
                    {
                        ordered.push_back(*it);
                    }
                }
                onPage(std::move(ordered), offset + PAGE_SIZE < total);
                return;
            }

            const auto pagination = root.value("pagination").toObject();
            const auto count = pagination.value("count").toInt();
            const auto all = pagination.value("total_count").toInt();
            const bool more = count > 0 && offset + count < std::min(all, 5000);
            onPage(std::move(gifs), more);
        })
        .onError([onError](const NetworkResult &result) {
            onError("GIPHY ist gerade nicht zu erreichen: " +
                    result.formatError());
        })
        .execute();
}

QStringList favorites()
{
    QStringList ids;
    for (const auto &id :
         getSettings()->favoriteGifs.getValue().split(',', Qt::SkipEmptyParts))
    {
        if (validId(id) && !ids.contains(id))
        {
            ids.push_back(id);
        }
    }
    return ids;
}

bool isFavorite(const QString &id)
{
    return favorites().contains(id);
}

bool toggleFavorite(const QString &id)
{
    auto ids = favorites();
    if (ids.removeAll(id) > 0)
    {
        store(ids);
        return true;
    }
    if (!validId(id) || ids.size() >= MAX_FAVORITES)
    {
        return false;
    }
    ids.prepend(id);
    store(ids);
    return true;
}

}  // namespace chatterino::giphy
