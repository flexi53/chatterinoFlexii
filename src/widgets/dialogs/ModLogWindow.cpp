// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/ModLogWindow.hpp"

#include "util/Clipboard.hpp"

#include <QAbstractButton>
#include <QHeaderView>
#include <QSplitter>
#include <QTreeWidget>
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

#include <array>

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
        {"Bans", {"ban"}},
        {"Timeouts", {"timeout"}},
        {"Gelöscht", {"delete"}},
        {"Aufgehoben", {"unban", "untimeout"}},
        {"Sonstiges", {"other"}},
    };
    return all;
}

enum Column {
    Name,
    Total,
    Bans,
    Timeouts,
    Deleted,
    Lifted,
    Other,
    ColumnCount,
};

const char *const HEADERS[ColumnCount] = {
    "Mod", "Gesamt", "Bans", "Timeouts", "Gelöscht", "Aufgehoben", "Sonstiges",
};

Column columnOf(const QString &kind)
{
    if (kind == "ban")
    {
        return Bans;
    }
    if (kind == "timeout")
    {
        return Timeouts;
    }
    if (kind == "delete")
    {
        return Deleted;
    }
    if (kind == "unban" || kind == "untimeout")
    {
        return Lifted;
    }
    return Other;
}

/// Which of the kind buttons a column of the table stands for - they are in
/// the same order, after "Alle"
int kindOfColumn(int column)
{
    return column <= Total ? 0 : column - Total;
}

/// Who a row of the table is for: the moderator in lower case, so "Name"
/// and "name" count once
QString moderatorKey(const modgql::ModAction &action)
{
    return action.moderator.toLower();
}

const QString UNKNOWN = QStringLiteral("(unbekannt)");

/// Kept in the table's rows, as the name shown may be spelled otherwise
constexpr int KEY_ROLE = Qt::UserRole + 1;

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
                    QStringLiteral("Mod-Log"), QSize(620, 700), parent)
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

    this->table_ = new QTreeWidget;
    this->table_->setColumnCount(ColumnCount);
    QStringList headers;
    for (const auto *header : HEADERS)
    {
        headers.push_back(QString::fromUtf8(header));
    }
    this->table_->setHeaderLabels(headers);
    this->table_->setRootIsDecorated(false);
    this->table_->setSortingEnabled(true);
    this->table_->sortByColumn(Total, Qt::DescendingOrder);
    this->table_->header()->setStretchLastSection(false);
    this->table_->header()->setSectionResizeMode(Name, QHeaderView::Stretch);
    for (int column = Total; column < ColumnCount; ++column)
    {
        this->table_->header()->setSectionResizeMode(
            column, QHeaderView::ResizeToContents);
    }
    this->table_->setToolTip(QStringLiteral(
        "Klick auf einen Mod zeigt unten nur seine Aktionen, Klick auf eine "
        "Zahl nur diese Art"));

    auto *lower = new QWidget;
    auto *lowerBox = new QVBoxLayout(lower);
    lowerBox->setContentsMargins(0, 0, 0, 0);
    auto *summaryRow = new QHBoxLayout;
    this->summary_ = this->mutedLabel();
    this->summary_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    summaryRow->addWidget(this->summary_, 1);
    this->allModerators_ = this->quietButton(QStringLiteral("Alle Mods"));
    this->allModerators_->setToolTip(
        QStringLiteral("Wieder die Aktionen aller Mods zeigen"));
    this->allModerators_->hide();
    summaryRow->addWidget(this->allModerators_);
    lowerBox->addLayout(summaryRow);
    this->list_ = new QListWidget;
    this->list_->setWordWrap(true);
    lowerBox->addWidget(this->list_, 1);

    // The table above the list, the line between them to be moved
    auto *splitter = new QSplitter(Qt::Vertical);
    splitter->setChildrenCollapsible(false);
    splitter->addWidget(this->table_);
    splitter->addWidget(lower);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 2);
    box->addWidget(splitter, 1);

    auto *bottom = new QHBoxLayout;
    bottom->addStretch(1);
    auto *copyTable = this->quietButton(QStringLiteral("Tabelle kopieren"));
    copyTable->setToolTip(QStringLiteral("Die Zahlen je Mod als Text"));
    auto *copy = this->quietButton(QStringLiteral("Kopieren"));
    copy->setToolTip(QStringLiteral("Was unten gerade gezeigt wird, als Text"));
    auto *save = this->quietButton(QStringLiteral("Speichern …"));
    save->setToolTip(QStringLiteral("Als Text oder JSON"));
    bottom->addWidget(copyTable);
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
    QObject::connect(this->table_, &QTreeWidget::itemClicked, this,
                     [this](QTreeWidgetItem *item, int column) {
                         this->moderator_ =
                             item->data(Name, KEY_ROLE).toString();
                         this->kind_->button(kindOfColumn(column))
                             ->setChecked(true);
                         this->refresh();
                     });
    QObject::connect(this->allModerators_, &QPushButton::clicked, this,
                     [this] {
                         this->moderator_.clear();
                         this->table_->clearSelection();
                         this->refresh();
                     });
    QObject::connect(copyTable, &QPushButton::clicked, this, [this] {
        crossPlatformCopy(this->tableAsText());
        this->say(QStringLiteral("Tabelle kopiert."));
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
    this->rebuildTable();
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
            self->rebuildTable();
            self->refresh();
            if (!reachedEnd && !next.isEmpty() && page + 1 < MAX_PAGES)
            {
                self->say(QStringLiteral("Lädt … %1 bisher")
                              .arg(self->actions_.size()));
                self->loadPage(next, generation, page + 1);
                return;
            }
            self->say(
                QStringLiteral("%1 Aktionen von %2 Mods.")
                    .arg(self->actions_.size())
                    .arg(self->table_->topLevelItemCount()) +
                (reachedEnd || next.isEmpty()
                     ? QString()
                     : QStringLiteral(" Weiter zurück liest es nicht.")));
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
        if (!this->moderator_.isEmpty() &&
            moderatorKey(action) !=
                (this->moderator_ == UNKNOWN ? QString() : this->moderator_))
        {
            continue;
        }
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

void ModLogWindow::rebuildTable()
{
    struct Row {
        QString name;
        std::array<int, ColumnCount> counts{};
        /// For the entries without a name: what a few of them say
        QStringList examples;
    };
    QMap<QString, Row> rows;
    for (const auto &action : this->actions_)
    {
        const auto key =
            action.moderator.isEmpty() ? UNKNOWN : moderatorKey(action);
        auto &row = rows[key];
        if (row.name.isEmpty())
        {
            row.name = action.moderator.isEmpty() ? UNKNOWN : action.moderator;
        }
        row.counts[columnOf(action.kind)]++;
        row.counts[Total]++;
        if (action.moderator.isEmpty() && row.examples.size() < 12 &&
            !row.examples.contains(action.text))
        {
            row.examples.push_back(action.text);
        }
    }

    this->table_->setSortingEnabled(false);
    this->table_->clear();
    for (auto it = rows.begin(); it != rows.end(); ++it)
    {
        auto *item = new QTreeWidgetItem;
        item->setText(Name, it->name);
        item->setData(Name, KEY_ROLE, it.key());
        if (!it->examples.isEmpty())
        {
            item->setToolTip(Name, QStringLiteral("Twitch nennt hier keinen "
                                                  "Mod. Zum Beispiel:\n") +
                                       it->examples.join('\n'));
        }
        for (int column = Total; column < ColumnCount; ++column)
        {
            // As a number, so the column sorts by it
            item->setData(column, Qt::DisplayRole, it->counts[column]);
            item->setTextAlignment(column, Qt::AlignRight | Qt::AlignVCenter);
        }
        this->table_->addTopLevelItem(item);
        if (it.key() == this->moderator_)
        {
            item->setSelected(true);
        }
    }
    this->table_->setSortingEnabled(true);
}

void ModLogWindow::refresh()
{
    const auto actions = this->shown();
    QString text = QStringLiteral("%1 Einträge").arg(actions.size());
    for (int i = 0; i < this->table_->topLevelItemCount(); ++i)
    {
        const auto *item = this->table_->topLevelItem(i);
        if (item->data(Name, KEY_ROLE).toString() == this->moderator_)
        {
            text += QStringLiteral(" von ") + item->text(Name);
            break;
        }
    }
    this->summary_->setText(text);
    this->allModerators_->setVisible(!this->moderator_.isEmpty());

    this->list_->clear();
    for (const auto *action : actions)
    {
        this->list_->addItem(
            QStringLiteral("%1 · %2").arg(when(action->time), action->text));
    }
}

QString ModLogWindow::tableAsText() const
{
    QStringList lines;
    QStringList header;
    for (const auto *name : HEADERS)
    {
        header.push_back(QString::fromUtf8(name));
    }
    lines.push_back(header.join('\t'));
    for (int i = 0; i < this->table_->topLevelItemCount(); ++i)
    {
        const auto *item = this->table_->topLevelItem(i);
        QStringList cells;
        for (int column = 0; column < ColumnCount; ++column)
        {
            cells.push_back(item->text(column));
        }
        lines.push_back(cells.join('\t'));
    }
    return lines.join('\n');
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
