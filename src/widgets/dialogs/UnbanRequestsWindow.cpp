// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/UnbanRequestsWindow.hpp"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>

namespace chatterino {

namespace {

/// The statuses to switch between, as Twitch names them
const std::vector<std::pair<QString, QString>> &statuses()
{
    static const std::vector<std::pair<QString, QString>> all{
        {QStringLiteral("pending"), QStringLiteral("Offen")},
        {QStringLiteral("approved"), QStringLiteral("Angenommen")},
        {QStringLiteral("denied"), QStringLiteral("Abgelehnt")},
    };
    return all;
}

QString when(const QDateTime &time)
{
    return QLocale(QLocale::German)
        .toString(time.toLocalTime(), QStringLiteral("dd.MM.yyyy, HH:mm"));
}

}  // namespace

UnbanRequestsWindow::UnbanRequestsWindow(const QString &channelLogin,
                                         const QString &channelId,
                                         QWidget *parent)
    : ModToolWindow(QStringLiteral("unbanRequests"), channelLogin,
                    QStringLiteral("Entbannungsanträge"), QSize(460, 560),
                    parent)
    , channelId_(channelId)
{
    auto *box = this->body();

    auto *row = new QHBoxLayout;
    row->setSpacing(4);
    this->which_ = new QButtonGroup(this);
    this->which_->setExclusive(true);
    for (int i = 0; i < int(statuses().size()); ++i)
    {
        auto *button = this->quietButton(statuses()[i].second);
        button->setCheckable(true);
        this->which_->addButton(button, i);
        row->addWidget(button);
    }
    this->which_->button(0)->setChecked(true);
    row->addStretch(1);
    auto *reload = this->quietButton(QStringLiteral("Neu laden"));
    row->addWidget(reload);
    box->addLayout(row);

    this->list_ = new QListWidget;
    box->addWidget(this->list_, 1);

    // What the picked one wrote, and what to do with it
    this->details_ = new QWidget;
    auto *details = new QVBoxLayout(this->details_);
    details->setContentsMargins(0, 4, 0, 0);
    this->who_ = new QLabel;
    auto font = this->who_->font();
    font.setBold(true);
    this->who_->setFont(font);
    this->who_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    details->addWidget(this->who_);
    this->text_ = new QLabel;
    this->text_->setWordWrap(true);
    this->text_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    details->addWidget(this->text_);
    this->outcome_ = this->mutedLabel();
    details->addWidget(this->outcome_);
    this->actions_ = new QWidget;
    auto *actions = new QHBoxLayout(this->actions_);
    actions->setContentsMargins(0, 4, 0, 0);
    this->note_ = new QLineEdit;
    this->note_->setPlaceholderText(
        QStringLiteral("Antwort an die Person (optional)"));
    this->note_->setMaxLength(500);
    actions->addWidget(this->note_, 1);
    this->deny_ = this->quietButton(QStringLiteral("Ablehnen"));
    actions->addWidget(this->deny_);
    this->approve_ = this->accentButton(QStringLiteral("Entbannen"));
    actions->addWidget(this->approve_);
    details->addWidget(this->actions_);
    this->details_->hide();
    box->addWidget(this->details_);

    QObject::connect(this->which_, &QButtonGroup::idClicked, this, [this] {
        this->load();
    });
    QObject::connect(reload, &QPushButton::clicked, this, [this] {
        this->load();
    });
    QObject::connect(this->list_, &QListWidget::currentRowChanged, this,
                     [this] {
                         this->showPicked();
                     });
    QObject::connect(this->approve_, &QPushButton::clicked, this, [this] {
        this->resolve(true);
    });
    QObject::connect(this->deny_, &QPushButton::clicked, this, [this] {
        this->resolve(false);
    });

    this->load();
}

void UnbanRequestsWindow::load()
{
    const auto index = std::max(0, this->which_->checkedId());
    const auto status = statuses()[index].first;
    this->list_->clear();
    this->requests_.clear();
    this->details_->hide();
    this->say(QStringLiteral("Lädt …"));

    QPointer<UnbanRequestsWindow> self(this);
    modhelix::unbanRequests(
        this->channelId_, status, this,
        [self, index](std::vector<modhelix::UnbanRequest> found) {
            if (!self || index != self->which_->checkedId())
            {
                return;
            }
            self->requests_ = std::move(found);
            for (const auto &request : self->requests_)
            {
                const auto name = request.userName.isEmpty() ? request.userLogin
                                                             : request.userName;
                auto preview = request.text.simplified();
                if (preview.size() > 70)
                {
                    preview = preview.left(70) + QStringLiteral(" …");
                }
                self->list_->addItem(QStringLiteral("%1 · %2\n%3")
                                         .arg(name, when(request.createdAt),
                                              preview));
            }
            self->say(self->requests_.empty()
                          ? QStringLiteral("Keine Anträge.")
                          : QStringLiteral("%1 Anträge.")
                                .arg(self->requests_.size()));
            if (!self->requests_.empty())
            {
                self->list_->setCurrentRow(0);
            }
        },
        [self](const QString &error) {
            if (self)
            {
                self->say(error, true);
            }
        });
}

void UnbanRequestsWindow::showPicked()
{
    const auto row = this->list_->currentRow();
    if (row < 0 || row >= int(this->requests_.size()))
    {
        this->details_->hide();
        return;
    }
    const auto &request = this->requests_[row];
    this->who_->setText(QStringLiteral("%1 (%2)").arg(
        request.userName.isEmpty() ? request.userLogin : request.userName,
        request.userLogin));
    this->text_->setText(request.text.isEmpty()
                             ? QStringLiteral("(ohne Text)")
                             : request.text);
    const bool open = request.status == QStringLiteral("pending");
    this->actions_->setVisible(open);
    if (open)
    {
        this->outcome_->setText(
            QStringLiteral("Gestellt am %1.").arg(when(request.createdAt)));
    }
    else
    {
        auto line = QStringLiteral("%1 von %2 am %3.")
                        .arg(request.status == QStringLiteral("approved")
                                 ? QStringLiteral("Angenommen")
                                 : QStringLiteral("Abgelehnt"),
                             request.moderatorName.isEmpty()
                                 ? QStringLiteral("?")
                                 : request.moderatorName,
                             when(request.resolvedAt));
        if (!request.resolutionText.isEmpty())
        {
            line += QStringLiteral(" Antwort: „%1“").arg(request.resolutionText);
        }
        this->outcome_->setText(line);
    }
    this->note_->clear();
    this->details_->show();
}

void UnbanRequestsWindow::resolve(bool approve)
{
    const auto row = this->list_->currentRow();
    if (row < 0 || row >= int(this->requests_.size()))
    {
        return;
    }
    const auto request = this->requests_[row];
    this->approve_->setEnabled(false);
    this->deny_->setEnabled(false);

    QPointer<UnbanRequestsWindow> self(this);
    modhelix::resolveUnbanRequest(
        this->channelId_, request.id, approve, this->note_->text(), this,
        [self, approve, request] {
            if (!self)
            {
                return;
            }
            self->approve_->setEnabled(true);
            self->deny_->setEnabled(true);
            // Gone from the open ones - the next one comes up
            const auto at = std::ranges::find(self->requests_, request.id,
                                              &modhelix::UnbanRequest::id);
            if (at != self->requests_.end())
            {
                const auto index = int(at - self->requests_.begin());
                self->requests_.erase(at);
                delete self->list_->takeItem(index);
            }
            self->say(approve ? QStringLiteral("%1 ist entbannt.")
                                    .arg(request.userLogin)
                              : QStringLiteral("Antrag von %1 abgelehnt.")
                                    .arg(request.userLogin));
            self->showPicked();
        },
        [self](const QString &error) {
            if (!self)
            {
                return;
            }
            self->approve_->setEnabled(true);
            self->deny_->setEnabled(true);
            self->say(error, true);
        });
}

}  // namespace chatterino
