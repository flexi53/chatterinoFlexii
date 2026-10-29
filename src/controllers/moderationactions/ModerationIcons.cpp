// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "controllers/moderationactions/ModerationIcons.hpp"

#include "Application.hpp"
#include "controllers/moderationactions/ModerationAction.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace chatterino::moderationicons {

namespace {

QString ourDirectory()
{
    return QDir(getApp()->getPaths().rootAppDataDirectory)
        .filePath(QStringLiteral("ModButtons"));
}

bool isOurs(const QString &file)
{
    return QFileInfo(file).absolutePath() ==
           QFileInfo(ourDirectory() + QStringLiteral("/x")).absolutePath();
}

}  // namespace

QUrl keep(const QUrl &url)
{
    if (!url.isLocalFile())
    {
        return url;
    }
    const auto file = url.toLocalFile();
    if (isOurs(file))
    {
        return url;
    }

    // Reading it is also what brings a file OneDrive only keeps online back
    // to the disk, as long as it can
    QFile in(file);
    if (!in.open(QIODevice::ReadOnly))
    {
        return url;
    }
    const auto bytes = in.readAll();
    if (bytes.isEmpty())
    {
        return url;
    }

    QDir where(ourDirectory());
    if (!where.mkpath(QStringLiteral(".")))
    {
        return url;
    }
    // Its own name, which the list of buttons shows, and a part of what is
    // in it, so the same picture on two buttons is kept once and another
    // one called the same is not overwritten
    const QFileInfo what(file);
    const auto suffix = what.suffix().toLower();
    const auto to = where.filePath(
        QStringLiteral("%1-%2.%3")
            .arg(what.completeBaseName(),
                 QString::fromLatin1(
                     QCryptographicHash::hash(bytes, QCryptographicHash::Sha1)
                         .toHex()
                         .left(8)),
                 suffix.isEmpty() ? QStringLiteral("png") : suffix));
    if (!QFileInfo::exists(to))
    {
        QFile out(to);
        if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size())
        {
            out.remove();
            return url;
        }
    }
    return QUrl::fromLocalFile(to);
}

void keepAll()
{
    auto &actions = getSettings()->moderationActions;
    const auto all = actions.raw();
    for (int i = 0; i < int(all.size()); ++i)
    {
        const auto &action = all[i];
        if (!action.iconPath().isValid())
        {
            continue;
        }
        const auto kept = keep(action.iconPath());
        if (kept == action.iconPath())
        {
            continue;
        }
        actions.removeAt(i);
        actions.insert(ModerationAction(action.getAction(), kept), i);
    }
}

}  // namespace chatterino::moderationicons
