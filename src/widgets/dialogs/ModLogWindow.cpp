// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/ModLogWindow.hpp"

#include "util/Clipboard.hpp"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMap>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>

namespace chatterino {

namespace {

/// Enough to reach back a month in a busy channel - a page holds about 100
constexpr int MAX_PAGES = 60;

struct Range {
    const char *name;
    int hours;
};
constexpr Range RANGES[] = {
    {"1 Std.", 1},
    {"24 Std.", 24},
    {"7 Tage", 24 * 7},
    {"30 Tage", 24 * 30},
};

struct Kind {
    const char *name;
    /// The kinds it lets through, empty for all
    std::vector<QString> kinds;
};
const std::vector<Kind> &kinds()
{
    static const std::vector<Kind> all{
        {"Alle", {}},
        {"Bans", {"ban", "unban"}},
        {"Timeouts", {"timeout", "untimeout"}},
        {"Gelöscht", {"delete"}},
        {"Sonstiges", {"other"}},
    };
    return all;
}

QString kindName(const QString &kind)
{
    if (kind == "ban")
    {
        return QStringLiteral("Bans");
    }
    if (kind == "unban")
    {
        return QStringLiteral("Entbannt");
    }
    if (kind == "timeout")
    {
        return QStringLiteral("Timeouts");
    }
    if (kind == "untimeout")
    {
        return QStringLiteral("Timeout aufgehoben");
    }
    if (kind == "delete")
    {
        return QStringLiteral("Gelöscht");
    }
    return QStringLiteral("Sonstiges");
}

QString when(const QDateTime &time)
{
    return QLocale(QLocale::German)
        .toString(time.toLocalTime(), QStringLiteral("dd.MM. HH:mm"));
}

}  // namespace

int ModLogWindow::hoursOf(const QString &range)
{
    static const QRegularExpression pattern(
        QStringLiteral("^(\\d+)\\s*([mhdw]?)$"),
        QRegularExpression::CaseInsensitiveOption);
    const auto match = pattern.match(range.trimmed());
    if (!match.hasMatch())
    {
        return 0;
    }
    const auto amount = match.captured(1).toInt();
    const auto unit = match.captured(2).toLower();
    if (unit == "m")
    {
        return std::max(1, (amount + 59) / 60);
    }
    if (unit == "d")
    {
        return amount * 24;
    }
    if (unit == "w")
    {
        return amount * 24 * 7;
    }
    return amount;
}

ModLogWindow::ModLogWindow(const QString &channelLogin,
                           const QString &channelId, int hours,
                           QWidget *parent, const QString &search)
    : ModToolWindow(QStringLiteral("modLog"), channelLogin,
                    QStringLiteral("Mod-Log"), QSize(560, 600), parent)
    , channelId_(channelId)
    , hours_(std::clamp(hours, 1, 24 * 30))
{
    auto *box = this->body();

    auto *rangeRow = new QHBoxLayout;
    rangeRow->setSpacing(4);
    this->range_ = new QButtonGroup(this);
    this->range_->setExclusive(true);
    for (const auto &range : RANGES)
    {
        auto *button = this->quietButton(QString::fromUtf8(range.name));
        button->setCheckable(true);
        button->setChecked(range.hours == this->hours_);
        this->range_->addButton(button, range.hours);
        rangeRow->addWidget(button);
    }
    rangeRow->addStretch(1);
    this->search_ = new QLineEdit;
    this->search_->setPlaceholderText(QStringLiteral("Suchen …"));
    this->search_->setClearButtonEnabled(true);
    this->search_->setText(search);
    rangeRow->addWidget(this->search_, 1);
    box->addLayout(rangeRow);

    auto *kindRow = new QHBoxLayout;
    kindRow->setSpacing(4);
    this->kind_ = new QButtonGroup(this);
    this->kind_->setExclusive(true);
    for (int i = 0; i < int(kinds().size()); ++i)
    {
        auto *button = this->quietButton(QString::fromUtf8(kinds()[i].name));
        button->setCheckable(true);
        this->kind_->addButton(button, i);
        kindRow->addWidget(button);
    }
    this->kind_->button(0)->setChecked(true);
    kindRow->addStretch(1);
    box->addLayout(kindRow);

    this->summary_ = this->mutedLabel();
    this->summary_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    box->addWidget(this->summary_);

    this->list_ = new QListWidget;
    this->list_->setWordWrap(true);
    box->addWidget(this->list_, 1);

    auto *bottom = new QHBoxLayout;
    bottom->addStretch(1);
    auto *copy = this->quietButton(QStringLiteral("Kopieren"));
    copy->setToolTip(QStringLiteral("Was gerade gezeigt wird, als Text"));
    auto *save = this->quietButton(QStringLiteral("Speichern …"));
    save->setToolTip(QStringLiteral("Als Text oder JSON"));
    bottom->addWidget(copy);
    bottom->addWidget(save);
    box->addLayout(bottom);

    QObject::connect(this->range_, &QButtonGroup::idClicked, this,
                     [this](int hours) {
                         this->hours_ = hours;
                         this->load();
                     });
    QObject::connect(this->kind_, &QButtonGroup::idClicked, this, [this] {
        this->refresh();
    });
    QObject::connect(this->search_, &QLineEdit::textChanged, this, [this] {
        this->refresh();
    });
    QObject::connect(copy, &QPushButton::clicked, this, [this] {
        crossPlatformCopy(this->asText());
        this->say(QStringLiteral("Kopiert."));
    });
    QObject::connect(save, &QPushButton::clicked, this, [this] {
        this->save();
    });

    this->load();
}

void ModLogWindow::load()
{
    this->actions_.clear();
    this->refresh();
    this->say(QStringLiteral("Lädt …"));
    this->loadPage({}, ++this->generation_, 0);
}

void ModLogWindow::loadPage(const QString &cursor, int generation, int page)
{
    const auto since = QDateTime::currentDateTimeUtc().addSecs(
        -qint64(this->hours_) * 3600);
    QPointer<ModLogWindow> self(this);
    modgql::modActions(
        this->channelId_, cursor,
        [self, generation, page, since](std::vector<modgql::ModAction> found,
                                        const QString &next) {
            if (!self || generation != self->generation_)
            {
                return;
            }
            bool reachedEnd = false;
            for (auto &action : found)
            {
                if (action.time.isValid() && action.time < since)
                {
                    reachedEnd = true;
                    break;
                }
                self->actions_.push_back(std::move(action));
            }
            self->refresh();
            if (!reachedEnd && !next.isEmpty() && page + 1 < MAX_PAGES)
            {
                self->say(QStringLiteral("Lädt … %1 bisher")
                              .arg(self->actions_.size()));
                self->loadPage(next, generation, page + 1);
                return;
            }
            self->say(QStringLiteral("%1 Aktionen.").arg(self->actions_.size()));
        },
        [self, generation](const QString &error) {
            if (self && generation == self->generation_)
            {
                self->say(error, true);
            }
        });
}

std::vector<const modgql::ModAction *> ModLogWindow::shown() const
{
    const auto &wanted = kinds()[std::max(0, this->kind_->checkedId())].kinds;
    const auto search = this->search_->text().trimmed();
    std::vector<const modgql::ModAction *> result;
    for (const auto &action : this->actions_)
    {
        if (!wanted.empty() &&
            std::ranges::find(wanted, action.kind) == wanted.end())
        {
            continue;
        }
        if (!search.isEmpty() &&
            !action.text.contains(search, Qt::CaseInsensitive) &&
            !action.moderator.contains(search, Qt::CaseInsensitive) &&
            !action.target.contains(search, Qt::CaseInsensitive))
        {
            continue;
        }
        result.push_back(&action);
    }
    return result;
}

void ModLogWindow::refresh()
{
    // Counted over everything loaded, so the filters do not change the sums
    QMap<QString, int> byKind;
    QMap<QString, int> byModerator;
    for (const auto &action : this->actions_)
    {
        byKind[kindName(action.kind)]++;
        if (!action.moderator.isEmpty())
        {
            byModerator[action.moderator]++;
        }
    }
    QStringList kindParts;
    for (auto it = byKind.begin(); it != byKind.end(); ++it)
    {
        kindParts.push_back(QStringLiteral("%1 %2").arg(it.key()).arg(*it));
    }
    std::vector<std::pair<QString, int>> moderators;
    for (auto it = byModerator.begin(); it != byModerator.end(); ++it)
    {
        moderators.emplace_back(it.key(), *it);
    }
    std::ranges::sort(moderators, [](const auto &a, const auto &b) {
        return a.second > b.second;
    });
    QStringList moderatorParts;
    for (const auto &[name, count] : moderators)
    {
        if (moderatorParts.size() == 8)
        {
            moderatorParts.push_back(QStringLiteral("…"));
            break;
        }
        moderatorParts.push_back(QStringLiteral("%1 %2").arg(name).arg(count));
    }
    this->summary_->setText(
        this->actions_.empty()
            ? QString()
            : kindParts.join(QStringLiteral(" · ")) +
                  (moderatorParts.isEmpty()
                       ? QString()
                       : QStringLiteral("\nWer: ") +
                             moderatorParts.join(QStringLiteral(", "))));

    this->list_->clear();
    for (const auto *action : this->shown())
    {
        this->list_->addItem(
            QStringLiteral("%1 · %2").arg(when(action->time), action->text));
    }
}

QString ModLogWindow::asText() const
{
    QStringList lines;
    for (const auto *action : this->shown())
    {
        lines.push_back(QStringLiteral("%1\t%2\t%3")
                            .arg(action->time.toLocalTime().toString(
                                     Qt::ISODate),
                                 kindName(action->kind), action->text));
    }
    return lines.join('\n');
}

void ModLogWindow::save()
{
    const auto file = QFileDialog::getSaveFileName(
        this, QStringLiteral("Mod-Log speichern"),
        QDir::home().filePath(QStringLiteral("modlog-%1.txt")
                                  .arg(this->channelLogin_)),
        QStringLiteral("Text (*.txt);;JSON (*.json)"));
    if (file.isEmpty())
    {
        return;
    }
    QByteArray bytes;
    if (file.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive))
    {
        QJsonArray all;
        for (const auto *action : this->shown())
        {
            all.append(QJsonObject{
                {"time", action->time.toString(Qt::ISODateWithMs)},
                {"kind", action->kind},
                {"moderator", action->moderator},
                {"target", action->target},
                {"text", action->text},
            });
        }
        bytes = QJsonDocument(all).toJson();
    }
    else
    {
        bytes = this->asText().toUtf8();
    }
    QFile out(file);
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) < 0)
    {
        this->say(QStringLiteral("Konnte die Datei nicht schreiben."), true);
        return;
    }
    this->say(QStringLiteral("Gespeichert."));
}

}  // namespace chatterino
