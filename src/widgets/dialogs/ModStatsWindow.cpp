// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/ModStatsWindow.hpp"

#include "util/Clipboard.hpp"
#include "widgets/dialogs/ModLogWindow.hpp"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMap>
#include <QPointer>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <array>

namespace chatterino {

namespace {

/// As far back as the mod log window reaches
constexpr int MAX_PAGES = 60;

struct Range {
    const char *name;
    int hours;
};
constexpr Range RANGES[] = {
    {"24 Std.", 24},
    {"7 Tage", 24 * 7},
    {"30 Tage", 24 * 30},
};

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

}  // namespace

ModStatsWindow::ModStatsWindow(const QString &channelLogin,
                               const QString &channelId, int hours,
                               QWidget *parent)
    : ModToolWindow(QStringLiteral("modStats"), channelLogin,
                    QStringLiteral("Mod-Statistik"), QSize(560, 460), parent)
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
    box->addLayout(rangeRow);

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
    this->table_->setToolTip(
        QStringLiteral("Doppelklick öffnet das Mod-Log mit dieser Person"));
    box->addWidget(this->table_, 1);

    auto *bottom = new QHBoxLayout;
    bottom->addStretch(1);
    auto *copy = this->quietButton(QStringLiteral("Kopieren"));
    copy->setToolTip(QStringLiteral("Die Tabelle als Text"));
    bottom->addWidget(copy);
    box->addLayout(bottom);

    QObject::connect(this->range_, &QButtonGroup::idClicked, this,
                     [this](int hours) {
                         this->hours_ = hours;
                         this->load();
                     });
    QObject::connect(
        this->table_, &QTreeWidget::itemDoubleClicked, this,
        [this](QTreeWidgetItem *item) {
            auto *window =
                new ModLogWindow(this->channelLogin_, this->channelId_,
                                 this->hours_, this->parentWidget(),
                                 item->text(Name));
            window->showNear(this);
        });
    QObject::connect(copy, &QPushButton::clicked, this, [this] {
        crossPlatformCopy(this->asText());
        this->say(QStringLiteral("Kopiert."));
    });

    this->load();
}

void ModStatsWindow::load()
{
    this->actions_.clear();
    this->refresh();
    this->say(QStringLiteral("Lädt …"));
    this->loadPage({}, ++this->generation_, 0);
}

void ModStatsWindow::loadPage(const QString &cursor, int generation, int page)
{
    const auto since = QDateTime::currentDateTimeUtc().addSecs(
        -qint64(this->hours_) * 3600);
    QPointer<ModStatsWindow> self(this);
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
                self->say(QStringLiteral("Lädt … %1 Aktionen bisher")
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

void ModStatsWindow::refresh()
{
    struct Row {
        QString name;
        std::array<int, ColumnCount> counts{};
        /// For the entries without a name: what a few of them say
        QStringList examples;
    };
    // Keyed in lower case so "Name" and "name" count once; the name shown
    // is the first spelling met
    QMap<QString, Row> rows;
    for (const auto &action : this->actions_)
    {
        const auto name = action.moderator.isEmpty()
                              ? QStringLiteral("(unbekannt)")
                              : action.moderator;
        auto &row = rows[name.toLower()];
        if (row.name.isEmpty())
        {
            row.name = name;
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
    for (const auto &row : rows)
    {
        auto *item = new QTreeWidgetItem;
        item->setText(Name, row.name);
        if (!row.examples.isEmpty())
        {
            item->setToolTip(Name, QStringLiteral("Twitch nennt hier keinen "
                                                  "Mod. Zum Beispiel:\n") +
                                       row.examples.join('\n'));
        }
        for (int column = Total; column < ColumnCount; ++column)
        {
            // As a number, so the column sorts by it
            item->setData(column, Qt::DisplayRole, row.counts[column]);
            item->setTextAlignment(column, Qt::AlignRight | Qt::AlignVCenter);
        }
        this->table_->addTopLevelItem(item);
    }
    this->table_->setSortingEnabled(true);
}

QString ModStatsWindow::asText() const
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

}  // namespace chatterino
