// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "util/ProfileSync.hpp"

#include "Application.hpp"
#include "common/QLogging.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"
#include "singletons/WindowManager.hpp"
#include "util/AutoBackup.hpp"
#include "util/PostToThread.hpp"
#include "util/ProfileSetup.hpp"
#include "widgets/Window.hpp"

#include <pajlada/signals/signalholder.hpp>
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QSet>
#include <QStringList>
#include <QSysInfo>
#include <QTimer>

#include <array>
#include <atomic>
#include <chrono>
#include <future>
#include <optional>
#include <thread>
#include <vector>

namespace chatterino::profilesync {

namespace {

constexpr auto FIRST_CHECK = std::chrono::seconds(20);
constexpr auto CHECK_EVERY = std::chrono::minutes(30);
/// How long quitting waits for the last write; what does not make it goes
/// along at the next look instead
constexpr auto MOST_WAIT_ON_EXIT = std::chrono::milliseconds(2500);

const QString SHARED_NAME = QStringLiteral("ChattiFlexii-Abgleich");
/// What a new shared setup is called until it is complete and takes the old
/// one's place
const QString FRESH_PREFIX = QStringLiteral("ChattiFlexii-Abgleich (neu)");
/// Written into the shared setup, next to the export's own marker
const QString SHARED_MARKER = QStringLiteral("chattiflexii-abgleich.json");
/// How fingerprint() works - a setup from a version that worked it out
/// otherwise cannot be checked against it
constexpr int FORMAT = 7;

/// Setup offers already answered with "Später" since the app started
QSet<QString> &putOff()
{
    static QSet<QString> offers;
    return offers;
}

QJsonObject readJson(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        return {};
    }
    return QJsonDocument::fromJson(file.readAll()).object();
}

bool writeJson(const QString &path, const QJsonObject &object)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) &&
           file.write(QJsonDocument(object).toJson()) > 0;
}

/// Removes the value at @a path, nested objects and all, if it is there
void removePath(QJsonObject &object, QStringList path)
{
    if (path.isEmpty())
    {
        return;
    }
    const auto key = path.takeFirst();
    if (path.isEmpty())
    {
        object.remove(key);
        return;
    }
    if (!object.value(key).isObject())
    {
        return;
    }
    auto inner = object.value(key).toObject();
    removePath(inner, path);
    // An object left empty counts as none, so it is the same whether a
    // computer ever had the value or not
    if (inner.isEmpty())
    {
        object.remove(key);
    }
    else
    {
        object.insert(key, inner);
    }
}

/// The value at @a path, or an undefined one
QJsonValue valueAt(const QJsonObject &object, QStringList path)
{
    QJsonValue value = object;
    for (const auto &key : path)
    {
        if (!value.isObject())
        {
            return QJsonValue::Undefined;
        }
        value = value.toObject().value(key);
    }
    return value;
}

/// Sets the value at @a path, making the objects on the way as needed - or
/// removes it, for an undefined @a value
void setAt(QJsonObject &object, QStringList path, const QJsonValue &value)
{
    if (path.isEmpty())
    {
        return;
    }
    const auto key = path.takeFirst();
    if (path.isEmpty())
    {
        if (value.isUndefined())
        {
            object.remove(key);
        }
        else
        {
            object.insert(key, value);
        }
        return;
    }
    if (value.isUndefined() && !object.contains(key))
    {
        return;
    }
    auto inner = object.value(key).toObject();
    setAt(inner, path, value);
    if (inner.isEmpty())
    {
        object.remove(key);
    }
    else
    {
        object.insert(key, inner);
    }
}

/// What says where a window sits, how big it is and whether it shows only
/// the chats, in window-layout.json
const std::array<QLatin1String, 7> WINDOW_PLACE{
    QLatin1String("x"),     QLatin1String("y"),
    QLatin1String("width"), QLatin1String("height"),
    QLatin1String("state"), QLatin1String("emotePopup"),
    QLatin1String("focus"),
};

/// The same for the alert windows and popups, in settings.json
const std::vector<QStringList> SETTINGS_PLACES{
    {"moderation", "alerts", "x"},
    {"moderation", "alerts", "y"},
    {"moderation", "alerts", "width"},
    {"moderation", "alerts", "height"},
    {"moderation", "alerts", "positionSaved"},
    {"appearance", "lastPopup"},
    // Left from when the focus view was one switch for every window
    {"appearance", "focusMode"},
    // Which view is loaded - each computer switches on its own
    {"snapshots", "current"},
    // Silencing the alerts is a thing of the moment, here
    {"moderation", "alert", "mutedChannels"},
};

QString rootDirectory()
{
    return getApp()->getPaths().rootAppDataDirectory;
}

/// How leaving this computer's setup in the folder went
struct WriteResult {
    bool ok = false;
    QString error;
    /// Which one it is, and what it looks like - for the settings
    QString written;
    QString print;
};

/// The part of a write that touches the folder. Asks nothing of the app, so
/// it may run off the GUI thread: the folder lies in iCloud Drive, and
/// macOS lets a read or write there wait until iCloud has the file - long
/// enough to freeze the app.
WriteResult writeFiles(const QString &root, const QString &parent,
                       const QString &computer, const QString &computerName)
{
    WriteResult result;
    QString &error = result.error;
    if (!QDir().mkpath(parent))
    {
        error = QStringLiteral("Der Ordner %1 konnte nicht angelegt werden.")
                    .arg(QDir::toNativeSeparators(parent));
        return result;
    }
    const QDir dir(parent);

    // Leftovers of a write that did not finish
    for (const auto &entry : dir.entryInfoList(
             {FRESH_PREFIX + u'*'}, QDir::Dirs | QDir::NoDotAndDotDot))
    {
        QDir(entry.absoluteFilePath()).removeRecursively();
    }

    const auto fresh =
        exportProfileTo(root, parent, false, error, FRESH_PREFIX);
    if (fresh.isEmpty())
    {
        return result;
    }

    const auto written =
        QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    const auto print = fingerprint(fresh);

    // The setup carries which one it is, so a computer that takes it knows
    // it has - and does not offer it again, or write it straight back
    const auto settingsFile =
        QDir(fresh).absoluteFilePath(QStringLiteral("Settings/settings.json"));
    auto values = readJson(settingsFile);
    auto sync = values.value(QStringLiteral("sync")).toObject();
    sync.insert(QStringLiteral("base"), written);
    sync.insert(QStringLiteral("written"), print);
    values.insert(QStringLiteral("sync"), sync);

    if (!writeJson(settingsFile, values) ||
        !writeJson(QDir(fresh).absoluteFilePath(SHARED_MARKER),
                   {
                       {QStringLiteral("computer"), computer},
                       {QStringLiteral("computerName"), computerName},
                       {QStringLiteral("written"), written},
                       {QStringLiteral("fingerprint"), print},
                       {QStringLiteral("format"), FORMAT},
                   }))
    {
        QDir(fresh).removeRecursively();
        error = QStringLiteral("Der Abgleich konnte nicht geschrieben werden.");
        return result;
    }

    // Complete before it takes the old one's place, so the other computer
    // never finds half a setup under the real name
    const auto kept = dir.absoluteFilePath(SHARED_NAME);
    if (QFileInfo::exists(kept) && !QDir(kept).removeRecursively())
    {
        QDir(fresh).removeRecursively();
        error = QStringLiteral("Der vorige Abgleich ließ sich nicht ersetzen.");
        return result;
    }
    if (!QDir().rename(fresh, kept))
    {
        QDir(fresh).removeRecursively();
        error = QStringLiteral("Der Abgleich ließ sich nicht umbenennen.");
        return result;
    }

    result.ok = true;
    result.written = written;
    result.print = print;
    return result;
}

/// Leaves this computer's setup in the folder, replacing what is there.
/// @a saveFirst puts the settings and windows on disk before - not on the
/// way out, where the main window already saved them and closed them all.
bool write(QString &error, bool saveFirst = true)
{
    if (saveFirst)
    {
        getSettings()->requestSave();
        getApp()->getWindows()->save();
    }

    const auto result = writeFiles(rootDirectory(), autobackup::folder(),
                                   thisComputer(), thisComputerName());
    if (!result.ok)
    {
        error = result.error;
        return false;
    }
    getSettings()->profileSyncBase.setValue(result.written);
    getSettings()->profileSyncWritten.setValue(result.print);
    return true;
}

QString describe(const Shared &shared)
{
    const auto when =
        QDateTime::fromString(shared.written, Qt::ISODateWithMs).toLocalTime();
    return QStringLiteral("„%1“ (%2)")
        .arg(shared.computerName,
             QLocale(QLocale::German)
                 .toString(when, QStringLiteral("d. MMMM, HH:mm")));
}

/// Takes the shared setup: it replaces this one at a restart, this one is
/// backed up first
void take(const Shared &shared)
{
    QString error;
    // Only checked when it was worked out the same way - one from another
    // version is taken as it is
    if (shared.format == FORMAT &&
        fingerprint(sharedFolder()) != shared.fingerprint)
    {
        QMessageBox::information(
            &getApp()->getWindows()->getMainWindow(),
            QStringLiteral("Abgleich"),
            QStringLiteral("Die Einstellungen vom anderen Computer sind noch "
                           "nicht ganz angekommen - iCloud lädt sie noch. "
                           "ChattiFlexii fragt gleich noch einmal."));
        return;
    }
    if (!stageProfileImport(getApp()->getPaths(), sharedFolder(), error))
    {
        QMessageBox::warning(&getApp()->getWindows()->getMainWindow(),
                             QStringLiteral("Abgleich"), error);
        return;
    }
    // The windows stay where they are on this computer's screens
    getSettings()->requestSave();
    getApp()->getWindows()->save();
    keepWindowPlaces(rootDirectory(), pendingImportFolder(rootDirectory()));
    if (!relaunchAfterExit())
    {
        QMessageBox::information(
            &getApp()->getWindows()->getMainWindow(),
            QStringLiteral("Abgleich"),
            QStringLiteral("Die Einstellungen sind vorbereitet. ChattiFlexii "
                           "beendet sich jetzt - starte es danach bitte selbst "
                           "wieder."));
    }
    QApplication::quit();
}

void offer(const Shared &shared)
{
    static QPointer<QMessageBox> open;
    if (open)
    {
        return;
    }

    auto *box = new QMessageBox(&getApp()->getWindows()->getMainWindow());
    open = box;
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setIcon(QMessageBox::Question);
    box->setWindowTitle(QStringLiteral("Abgleich"));
    box->setText(QStringLiteral("Auf %1 gibt es neuere Einstellungen.")
                     .arg(describe(shared)));
    box->setInformativeText(QStringLiteral(
        "Übernehmen: ChattiFlexii startet neu und ist danach eingerichtet wie "
        "dort. Deine jetzigen Einstellungen werden vorher gesichert, der "
        "Twitch-Login bleibt.\n\nMeine behalten: Deine Einstellungen hier "
        "ersetzen die vom anderen Computer."));
    auto *takeButton =
        box->addButton(QStringLiteral("Übernehmen"), QMessageBox::AcceptRole);
    auto *keep = box->addButton(QStringLiteral("Meine behalten"),
                                QMessageBox::DestructiveRole);
    box->addButton(QStringLiteral("Später"), QMessageBox::RejectRole);
    box->setDefaultButton(takeButton);

    QObject::connect(
        box, &QMessageBox::buttonClicked, box,
        [takeButton, keep, shared](QAbstractButton *clicked) {
            if (clicked == takeButton)
            {
                // After the box is gone, as taking quits the app
                QTimer::singleShot(0, [shared] {
                    take(shared);
                });
            }
            else if (clicked == keep)
            {
                getSettings()->profileSyncBase.setValue(shared.written);
                QString error;
                if (!write(error))
                {
                    qCWarning(chatterinoApp) << "Sync write failed:" << error;
                }
            }
            else
            {
                putOff().insert(shared.written);
            }
        });
    box->open();
}

}  // namespace

Step decide(const std::optional<Shared> &shared, const QString &computer,
            const QString &base, const QString &fingerprintNow,
            const QString &fingerprintWritten)
{
    if (shared && shared->computer != computer && shared->written != base)
    {
        return shared->fingerprint == fingerprintNow ? Step::Settle
                                                     : Step::Offer;
    }
    return fingerprintNow != fingerprintWritten ? Step::Write : Step::Nothing;
}

QString fingerprint(const QString &rootDirectory)
{
    const QDir settings(QDir(rootDirectory).absoluteFilePath("Settings"));

    auto values = readJson(settings.absoluteFilePath("settings.json"));
    // The login stays on each computer, and these change by themselves
    values.remove(QStringLiteral("accounts"));
    values.remove(QStringLiteral("sync"));
    values.remove(QStringLiteral("update"));
    removePath(values, {"backup", "last"});
    removePath(values, {"misc", "lastSeenChanges"});
    // Where windows sit stays with each computer - see keepWindowPlaces
    for (const auto &place : SETTINGS_PLACES)
    {
        removePath(values, place);
    }

    auto layout = readJson(settings.absoluteFilePath("window-layout.json"));
    QJsonArray windows;
    for (const auto &value : layout.value(QStringLiteral("windows")).toArray())
    {
        auto window = value.toObject();
        for (const auto &key : WINDOW_PLACE)
        {
            window.remove(key);
        }
        windows.append(window);
    }
    layout.insert(QStringLiteral("windows"), windows);

    QCryptographicHash hash(QCryptographicHash::Sha1);
    hash.addData(QJsonDocument(values).toJson(QJsonDocument::Compact));
    hash.addData(QJsonDocument(layout).toJson(QJsonDocument::Compact));
    return QString::fromLatin1(hash.result().toHex());
}

QString thisComputer()
{
    // Lets the sync be tried out with two copies on one computer
    if (const auto forced = qEnvironmentVariable("CHATTIFLEXII_SYNC_COMPUTER");
        !forced.isEmpty())
    {
        return forced;
    }
    const auto id = QSysInfo::machineUniqueId();
    return id.isEmpty() ? QSysInfo::machineHostName() : QString::fromLatin1(id);
}

QString thisComputerName()
{
    if (const auto forced = qEnvironmentVariable("CHATTIFLEXII_SYNC_COMPUTER");
        !forced.isEmpty())
    {
        return forced;
    }
#ifdef Q_OS_MACOS
    // "Mac mini von Felix" rather than the host name, which is often just
    // "Mac"
    static const QString computerName = [] {
        QProcess scutil;
        scutil.start(QStringLiteral("/usr/sbin/scutil"),
                     {QStringLiteral("--get"), QStringLiteral("ComputerName")});
        if (scutil.waitForFinished(2000) && scutil.exitCode() == 0)
        {
            return QString::fromUtf8(scutil.readAllStandardOutput()).trimmed();
        }
        return QString();
    }();
    if (!computerName.isEmpty())
    {
        return computerName;
    }
#endif
    auto name = QSysInfo::machineHostName();
    if (name.endsWith(QStringLiteral(".local")))
    {
        name.chop(6);
    }
    return name.isEmpty() ? QStringLiteral("einem anderen Computer") : name;
}

QString sharedFolder()
{
    return QDir(autobackup::folder()).absoluteFilePath(SHARED_NAME);
}

std::optional<Shared> readShared(const QString &folder)
{
    const auto marker = readJson(QDir(folder).absoluteFilePath(SHARED_MARKER));
    const auto written = marker.value(QStringLiteral("written")).toString();
    if (written.isEmpty() || !isProfileExport(folder))
    {
        return std::nullopt;
    }
    return Shared{
        .computer = marker.value(QStringLiteral("computer")).toString(),
        .computerName = marker.value(QStringLiteral("computerName")).toString(),
        .written = written,
        .fingerprint = marker.value(QStringLiteral("fingerprint")).toString(),
        .format = marker.value(QStringLiteral("format")).toInt(1),
    };
}

void keepWindowPlaces(const QString &localRoot, const QString &stagedRoot)
{
    const QDir local(QDir(localRoot).absoluteFilePath("Settings"));
    const QDir staged(QDir(stagedRoot).absoluteFilePath("Settings"));

    // The main window takes the main window's place here, and popups the
    // places of the popups here in turn. A window with no counterpart here
    // keeps the place it came with.
    const auto layoutFile = staged.absoluteFilePath("window-layout.json");
    auto layout = readJson(layoutFile);
    const auto here = readJson(local.absoluteFilePath("window-layout.json"))
                          .value(QStringLiteral("windows"))
                          .toArray();
    QJsonArray windows;
    QHash<QString, int> seen;
    for (const auto &value : layout.value(QStringLiteral("windows")).toArray())
    {
        auto window = value.toObject();
        const auto type = window.value(QStringLiteral("type")).toString();
        const auto nth = seen[type]++;
        int count = 0;
        for (const auto &hereValue : here)
        {
            const auto hereWindow = hereValue.toObject();
            if (hereWindow.value(QStringLiteral("type")).toString() != type ||
                count++ != nth)
            {
                continue;
            }
            for (const auto &key : WINDOW_PLACE)
            {
                if (hereWindow.contains(key))
                {
                    window.insert(key, hereWindow.value(key));
                }
                else
                {
                    window.remove(key);
                }
            }
            break;
        }
        windows.append(window);
    }
    if (!layout.isEmpty())
    {
        layout.insert(QStringLiteral("windows"), windows);
        writeJson(layoutFile, layout);
    }

    const auto settingsFile = staged.absoluteFilePath("settings.json");
    auto values = readJson(settingsFile);
    const auto hereValues = readJson(local.absoluteFilePath("settings.json"));
    for (const auto &place : SETTINGS_PLACES)
    {
        setAt(values, place, valueAt(hereValues, place));
    }
    writeJson(settingsFile, values);
}

QString syncNow(bool fromUser)
{
    if (!getSettings()->profileSyncEnabled.getValue())
    {
        return QStringLiteral("Der Abgleich ist aus.");
    }

    // What is on disk is what gets compared and written
    getSettings()->requestSave();
    getApp()->getWindows()->save();

    const auto shared = readShared(sharedFolder());
    auto &s = *getSettings();
    switch (decide(shared, thisComputer(), s.profileSyncBase.getValue(),
                   fingerprint(rootDirectory()),
                   s.profileSyncWritten.getValue()))
    {
        case Step::Offer:
            if (fromUser || !putOff().contains(shared->written))
            {
                offer(*shared);
            }
            return QStringLiteral("Neuere Einstellungen von %1 warten.")
                .arg(describe(*shared));

        case Step::Settle:
            s.profileSyncBase.setValue(shared->written);
            s.profileSyncWritten.setValue(shared->fingerprint);
            return QStringLiteral("Alles gleich wie auf %1.")
                .arg(describe(*shared));

        case Step::Write: {
            QString error;
            if (!write(error))
            {
                qCWarning(chatterinoApp) << "Sync write failed:" << error;
                return error;
            }
            return QStringLiteral(
                "Deine Einstellungen liegen jetzt im Ordner.");
        }

        case Step::Nothing:
        default:
            return QStringLiteral("Alles abgeglichen.");
    }
}

namespace {

/// Looks without holding the app up: what lies in the iCloud folder is read
/// and written on a thread of its own, and only the answer comes back
void syncInBackground()
{
    if (!getSettings()->profileSyncEnabled.getValue())
    {
        return;
    }
    // One look at a time - a slow iCloud must not pile them up
    static bool running = false;
    if (running)
    {
        return;
    }
    running = true;

    // What is on disk is what gets compared and written
    getSettings()->requestSave();
    getApp()->getWindows()->save();

    // Everything the thread needs, asked here
    const auto folder = sharedFolder();
    const auto root = rootDirectory();
    const auto parent = autobackup::folder();
    const auto computer = thisComputer();
    const auto computerName = thisComputerName();
    const auto base = getSettings()->profileSyncBase.getValue();
    const auto writtenPrint = getSettings()->profileSyncWritten.getValue();

    std::thread([=] {
        const auto shared = readShared(folder);
        const auto step =
            decide(shared, computer, base, fingerprint(root), writtenPrint);
        std::optional<WriteResult> wrote;
        if (step == Step::Write)
        {
            wrote = writeFiles(root, parent, computer, computerName);
        }

        postToThread([shared, step, wrote] {
            running = false;
            if (isAppAboutToQuit())
            {
                return;
            }
            auto &s = *getSettings();
            switch (step)
            {
                case Step::Offer:
                    if (!putOff().contains(shared->written))
                    {
                        offer(*shared);
                    }
                    break;
                case Step::Settle:
                    s.profileSyncBase.setValue(shared->written);
                    s.profileSyncWritten.setValue(shared->fingerprint);
                    break;
                case Step::Write:
                    if (wrote && wrote->ok)
                    {
                        s.profileSyncBase.setValue(wrote->written);
                        s.profileSyncWritten.setValue(wrote->print);
                    }
                    else if (wrote)
                    {
                        qCWarning(chatterinoApp)
                            << "Sync write failed:" << wrote->error;
                    }
                    break;
                case Step::Nothing:
                default:
                    break;
            }
        });
    }).detach();
}

}  // namespace

void start()
{
    static bool started = false;
    if (started)
    {
        return;
    }
    started = true;

    auto *context = new QObject(QCoreApplication::instance());
    // On a thread of their own, so a slow iCloud does not freeze the app
    QTimer::singleShot(FIRST_CHECK, context, [] {
        syncInBackground();
    });
    auto *timer = new QTimer(context);
    timer->setInterval(CHECK_EVERY);
    QObject::connect(timer, &QTimer::timeout, context, [] {
        syncInBackground();
    });
    timer->start();

    // The last changes go along on the way out - unless another computer's
    // setup is waiting, which is then still offered at the next start
    QObject::connect(
        QCoreApplication::instance(), &QCoreApplication::aboutToQuit, context,
        [] {
            if (!getSettings()->profileSyncEnabled.getValue())
            {
                return;
            }
            getSettings()->requestSave();

            // On a thread of its own, and only waited for a moment: iCloud
            // lets a read of a file it has not brought down yet wait for
            // as long as that takes - with the app hanging on the way out,
            // until macOS called it not responding. The windows were saved
            // and closed before the app began to quit, so nothing in here
            // reaches into them.
            const auto folder = sharedFolder();
            const auto root = rootDirectory();
            const auto parent = autobackup::folder();
            const auto computer = thisComputer();
            const auto computerName = thisComputerName();
            const auto base = getSettings()->profileSyncBase.getValue();
            const auto writtenPrint =
                getSettings()->profileSyncWritten.getValue();

            // Set once quitting stopped waiting: a read that comes back after
            // that writes nothing into an app being torn down
            auto late = std::make_shared<std::atomic<bool>>(false);
            std::packaged_task<std::optional<WriteResult>()> task([=] {
                const auto shared = readShared(folder);
                if (late->load() ||
                    decide(shared, computer, base, fingerprint(root),
                           writtenPrint) != Step::Write)
                {
                    return std::optional<WriteResult>{};
                }
                return std::optional<WriteResult>{
                    writeFiles(root, parent, computer, computerName)};
            });
            auto done = task.get_future();
            std::thread(std::move(task)).detach();

            if (done.wait_for(MOST_WAIT_ON_EXIT) != std::future_status::ready)
            {
                late->store(true);
                // A write cut off here never stands under the real name -
                // the next one clears what is left of it
                qCWarning(chatterinoApp)
                    << "Sync on exit took too long, left for the next start";
                return;
            }
            const auto wrote = done.get();
            if (wrote && wrote->ok)
            {
                getSettings()->profileSyncBase.setValue(wrote->written);
                getSettings()->profileSyncWritten.setValue(wrote->print);
            }
            else if (wrote)
            {
                qCWarning(chatterinoApp)
                    << "Sync write on exit failed:" << wrote->error;
            }
        });

    // Switching it on looks in a moment, not half an hour later. Never
    // destroyed, so nothing is torn down after the settings at exit.
    auto *connections = new pajlada::Signals::SignalHolder;
    getSettings()->profileSyncEnabled.connect(
        [context](const bool &on, auto) {
            if (on)
            {
                QTimer::singleShot(std::chrono::seconds(3), context, [] {
                    syncInBackground();
                });
            }
        },
        *connections, false);
}

}  // namespace chatterino::profilesync
