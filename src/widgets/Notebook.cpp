// SPDX-FileCopyrightText: 2016 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/Notebook.hpp"

#include "Application.hpp"
#include "common/Args.hpp"
#include "common/QLogging.hpp"
#include "controllers/hotkeys/HotkeyCategory.hpp"
#include "controllers/hotkeys/HotkeyController.hpp"
#include "singletons/ChatBackground.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Resources.hpp"
#include "singletons/Settings.hpp"
#include "singletons/StreamerMode.hpp"
#include "singletons/Theme.hpp"
#include "singletons/WindowManager.hpp"
#include "util/SettingsSnapshots.hpp"
#include "util/UiStyle.hpp"
#include "widgets/buttons/DrawnButton.hpp"
#include "widgets/buttons/PixmapButton.hpp"
#include "widgets/buttons/SupporterButton.hpp"
#include "widgets/buttons/SvgButton.hpp"
#include "widgets/dialogs/SettingsDialog.hpp"
#include "widgets/helper/ChannelView.hpp"
#include "widgets/helper/NotebookTab.hpp"
#include "widgets/helper/NotebookTabGroupHeader.hpp"
#include "widgets/splits/Split.hpp"
#include "widgets/splits/SplitContainer.hpp"
#include "widgets/Window.hpp"

#include <boost/foreach.hpp>
#include <QActionGroup>
#include <QColorDialog>
#include <QDebug>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QInputDialog>
#include <QLabel>
#include <QLayout>
#include <QLinearGradient>
#include <QList>
#include <QListWidget>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QUuid>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <map>
#include <ranges>
#include <utility>

namespace chatterino {

Notebook::Notebook(QWidget *parent)
    : BaseWidget(parent)
    , addButton_(new DrawnButton(DrawnButton::Symbol::Plus,
                                 {
                                     .padding = 7,
                                     .thickness = 1,
                                 },
                                 this))
{
    this->addButton_->setHidden(true);
    this->addButton_->enableDrops({"chatterino/split"});

    QObject::connect(
        this->addButton_, &Button::dropEvent, this, [this](QDropEvent *event) {
            auto *draggedSplit = dynamic_cast<Split *>(event->source());
            if (!draggedSplit)
            {
                qCDebug(chatterinoWidget) << "Dropped something that wasn't a "
                                             "split onto a notebook button";
                return;
            }

            event->acceptProposedAction();

            auto *page = new SplitContainer(this);
            auto *tab = this->addPage(page);
            page->setTab(tab);

            draggedSplit->setParent(page);
            page->insertSplit(draggedSplit);
        });

    // ChattiFlexii: a moving picture behind the tabs moves there too
    this->signalHolder_.managedConnect(chatbackground::frameChanged(), [this] {
        if (getSettings()->chatBackgroundBehindTabs && this->isVisible() &&
            chatbackground::moves(getSettings()->chatBackground.getValue()))
        {
            this->update();
        }
    });

    // Repaint the tab bar when its colours are changed on the Look page
    for (auto *setting : {&getSettings()->tabBarBackgroundColor,
                          &getSettings()->tabBarGradientTopColor,
                          &getSettings()->tabBarGradientBottomColor})
    {
        setting->connect(
            [this](const auto &, const auto &) {
                this->update();
            },
            this->signalHolder_, false);
    }
    getSettings()->tabBarGradient.connect(
        [this](const auto &, const auto &) {
            this->update();
        },
        this->signalHolder_, false);
    // Look -> Style: Compact makes the bar lower
    getSettings()->uiStyle.connect(
        [this](const auto &, const auto &) {
            this->resizeAddButton();
            this->refresh();
            this->update();
        },
        this->signalHolder_, false);

    this->lockNotebookLayoutAction_ = new QAction("Lock Tab Layout", this);

    // Load lock notebook layout state from settings
    this->setLockNotebookLayout(getSettings()->lockNotebookLayout.getValue());

    this->lockNotebookLayoutAction_->setCheckable(true);
    this->lockNotebookLayoutAction_->setChecked(this->lockNotebookLayout_);

    // Update lockNotebookLayout_ value anytime the user changes the checkbox state
    QObject::connect(this->lockNotebookLayoutAction_, &QAction::triggered,
                     [this](bool value) {
                         this->setLockNotebookLayout(value);
                     });

    this->tabGroupsOnOwnRowAction_ =
        new QAction("Tab Groups on Their Own Row", this);
    this->tabGroupsOnOwnRowAction_->setCheckable(true);
    this->tabGroupsOnOwnRowAction_->setChecked(
        getSettings()->tabGroupsOnOwnRow.getValue());
    QObject::connect(this->tabGroupsOnOwnRowAction_, &QAction::triggered,
                     [this](bool value) {
                         getSettings()->tabGroupsOnOwnRow.setValue(value);
                         this->performLayout(true);
                     });

    this->toggleTopMostAction_ = new QAction("Top most window", this);
    this->toggleTopMostAction_->setCheckable(true);
    auto *window = dynamic_cast<BaseWindow *>(this->window());
    if (window)
    {
        auto updateTopMost = [this, window] {
            this->toggleTopMostAction_->setChecked(window->isTopMost());
        };
        updateTopMost();
        QObject::connect(this->toggleTopMostAction_, &QAction::triggered,
                         window, [window] {
                             window->setTopMost(!window->isTopMost());
                         });
        QObject::connect(window, &BaseWindow::topMostChanged, this,
                         updateTopMost);
    }
    else
    {
        qCWarning(chatterinoApp)
            << "Notebook must be created within a BaseWindow";
    }

    // Manually resize the add button so the initial paint uses the correct
    // width when computing the maximum width occupied per column in vertical
    // tab rendering.
    this->resizeAddButton();
}

NotebookTab *Notebook::addPage(QWidget *page, QString title, bool select)
{
    return this->addPageAt(page, -1, std::move(title), select);
}

NotebookTab *Notebook::addPageAt(QWidget *page, int position, QString title,
                                 bool select)
{
    // Queue up save because: Tab added
    getApp()->getWindows()->queueSave();

    auto *tab = new NotebookTab(this);
    tab->page = page;

    tab->setCustomTitle(title);
    tab->setTabLocation(this->tabLocation_);

    Item item;
    item.page = page;
    item.tab = tab;

    if (position == -1)
    {
        this->items_.push_back(item);
    }
    else
    {
        this->items_.insert(position, item);
    }

    page->hide();
    page->setParent(this);

    // Inserting in the middle of a group would split it apart
    this->keepTabGroupsContiguous();

    if (select || this->items_.count() == 1)
    {
        this->select(page);
    }

    this->performLayout();
    tab->setVisible(this->shouldShowTab(tab));
    return tab;
}

void Notebook::removePage(QWidget *page)
{
    // Queue up save because: Tab removed
    getApp()->getWindows()->queueSave();

    int removingIndex = this->indexOf(page);
    assert(removingIndex != -1);

    if (this->selectedPage_ == page)
    {
        // The page that we are removing is currently selected. We need to determine
        // the best tab to select before we remove this one. We follow a strategy used
        // by many web browsers: select the next tab. If there is no next tab, select
        // the previous tab.
        int countVisible = this->getVisibleTabCount();
        int visibleIndex = this->visibleIndexOf(page);
        assert(visibleIndex != -1);  // A selected page should always be visible

        if (this->items_.count() == 1)
        {
            // Deleting only tab, select nothing
            this->select(nullptr);
        }
        else if (countVisible == 1)
        {
            // Closing the only visible tab, try to select any tab (even if not visible)
            int nextIndex = (removingIndex + 1) % this->items_.count();
            this->select(this->items_[nextIndex].page);
        }
        else if (visibleIndex == countVisible - 1)
        {
            // Closing last visible tab, select the previous visible tab
            this->selectPreviousTab();
        }
        else
        {
            // Otherwise, select the next visible tab
            this->selectNextTab();
        }
    }

    // Remove page and delete resources
    this->items_[removingIndex].page->deleteLater();
    this->items_[removingIndex].tab->deleteLater();
    this->items_.removeAt(removingIndex);

    // The removed tab may have been the last member of its group
    this->syncTabGroups();

    this->performLayout(true);
}

void Notebook::duplicatePage(QWidget *page)
{
    auto *item = this->findItem(page);
    assert(item != nullptr);
    if (item == nullptr)
    {
        return;
    }

    auto *container = dynamic_cast<SplitContainer *>(item->page);
    if (!container)
    {
        return;
    }

    auto *newContainer = new SplitContainer(this);
    if (!container->getSplits().empty())
    {
        auto descriptor = container->buildDescriptor();
        newContainer->applyFromDescriptor(descriptor);
    }

    const auto tabPosition = this->indexOf(page);
    auto newTabPosition = -1;
    if (tabPosition != -1)
    {
        newTabPosition = tabPosition + 1;
    }

    QString newTabTitle = "";
    if (item->tab->hasCustomTitle())
    {
        newTabTitle = item->tab->getCustomTitle();
    }

    auto *tab =
        this->addPageAt(newContainer, newTabPosition, newTabTitle, false);
    tab->copyHighlightStateAndSourcesFrom(item->tab);

    newContainer->setTab(tab);
}

void Notebook::removeCurrentPage()
{
    if (this->selectedPage_ != nullptr)
    {
        this->removePage(this->selectedPage_);
    }
}

int Notebook::indexOf(QWidget *page) const
{
    for (int i = 0; i < this->items_.count(); i++)
    {
        if (this->items_[i].page == page)
        {
            return i;
        }
    }

    return -1;
}

int Notebook::visibleIndexOf(QWidget *page) const
{
    if (!this->tabVisibilityFilter_)
    {
        return this->indexOf(page);
    }

    int i = 0;
    for (const auto &item : this->items_)
    {
        if (item.page == page)
        {
            return i;
        }
        if (this->isNavigable(item.tab))
        {
            ++i;
        }
    }

    return -1;
}

int Notebook::getVisibleTabCount() const
{
    if (!this->tabVisibilityFilter_)
    {
        return this->items_.count();
    }

    int i = 0;
    for (const auto &item : this->items_)
    {
        if (this->isNavigable(item.tab))
        {
            ++i;
        }
    }
    return i;
}

void Notebook::select(QWidget *page, bool focusPage)
{
    if (page == this->selectedPage_)
    {
        // Nothing has changed
        return;
    }

    if (page)
    {
        // A new page has been selected, mark it as selected & focus one of its splits
        auto *item = this->findItem(page);
        if (!item)
        {
            return;
        }

        page->show();

        item->tab->setSelected(true);
        item->tab->raise();

        if (focusPage)
        {
            if (item->selectedWidget == nullptr)
            {
                item->page->setFocus();
            }
            else
            {
                if (containsChild(page, item->selectedWidget))
                {
                    item->selectedWidget->setFocus(Qt::MouseFocusReason);
                }
                else
                {
                    qCDebug(chatterinoWidget) << "Notebook: selected child of "
                                                 "page doesn't exist anymore";
                }
            }
        }
    }

    if (this->selectedPage_)
    {
        // Hide the previously selected page
        this->selectedPage_->hide();

        auto *item = this->findItem(this->selectedPage_);
        if (!item)
        {
            return;
        }
        item->tab->setSelected(false);
        item->selectedWidget = this->selectedPage_->focusWidget();
    }

    this->selectedPage_ = page;

    this->performLayout();
    this->updateTabVisibility();
}

bool Notebook::containsPage(QWidget *page)
{
    return std::any_of(this->items_.begin(), this->items_.end(),
                       [page](const auto &item) {
                           return item.page == page;
                       });
}

Notebook::Item *Notebook::findItem(QWidget *page)
{
    auto it = std::find_if(this->items_.begin(), this->items_.end(),
                           [page](const auto &item) {
                               return page == item.page;
                           });
    if (it != this->items_.end())
    {
        return &(*it);
    }
    return nullptr;
}

bool Notebook::containsChild(const QObject *obj, const QObject *child)
{
    return std::any_of(obj->children().begin(), obj->children().end(),
                       [child](const QObject *o) {
                           if (o == child)
                           {
                               return true;
                           }

                           return containsChild(o, child);
                       });
}

void Notebook::selectIndex(int index, bool focusPage)
{
    if (index < 0 || this->items_.count() <= index)
    {
        return;
    }

    this->select(this->items_[index].page, focusPage);
}

void Notebook::selectVisibleIndex(int index, bool focusPage)
{
    if (!this->tabVisibilityFilter_)
    {
        this->selectIndex(index, focusPage);
        return;
    }

    int i = 0;
    for (auto &item : this->items_)
    {
        if (this->isNavigable(item.tab))
        {
            if (i == index)
            {
                // found the index'th visible page
                this->select(item.page, focusPage);
                return;
            }
            ++i;
        }
    }
}

void Notebook::selectNextTab(bool focusPage)
{
    const int size = this->items_.size();

    if (!this->tabVisibilityFilter_)
    {
        if (size <= 1)
        {
            return;
        }

        auto index = (this->indexOf(this->selectedPage_) + 1) % size;
        this->select(this->items_[index].page, focusPage);
        return;
    }

    // find next tab that is permitted by filter
    const int startIndex = this->indexOf(this->selectedPage_);

    auto index = (startIndex + 1) % size;
    while (index != startIndex)
    {
        if (this->isNavigable(this->items_[index].tab))
        {
            this->select(this->items_[index].page, focusPage);
            return;
        }
        index = (index + 1) % size;
    }
}

void Notebook::selectPreviousTab(bool focusPage)
{
    const int size = this->items_.size();

    if (!this->tabVisibilityFilter_)
    {
        if (size <= 1)
        {
            return;
        }

        int index = this->indexOf(this->selectedPage_) - 1;
        if (index < 0)
        {
            index += size;
        }

        this->select(this->items_[index].page, focusPage);
        return;
    }

    // find next previous tab that is permitted by filter
    const int startIndex = this->indexOf(this->selectedPage_);

    auto index = startIndex == 0 ? size - 1 : startIndex - 1;
    while (index != startIndex)
    {
        if (this->isNavigable(this->items_[index].tab))
        {
            this->select(this->items_[index].page, focusPage);
            return;
        }

        index = index == 0 ? size - 1 : index - 1;
    }
}

void Notebook::selectLastTab(bool focusPage)
{
    if (!this->tabVisibilityFilter_)
    {
        const auto size = this->items_.size();
        if (size <= 1)
        {
            return;
        }

        this->select(this->items_[size - 1].page, focusPage);
        return;
    }

    // find first tab permitted by filter starting from the end
    for (auto it = this->items_.rbegin(); it != this->items_.rend(); ++it)
    {
        if (this->isNavigable(it->tab))
        {
            this->select(it->page, focusPage);
            return;
        }
    }
}

int Notebook::getPageCount() const
{
    return this->items_.count();
}

QWidget *Notebook::getPageAt(int index) const
{
    return this->items_[index].page;
}

int Notebook::getSelectedIndex() const
{
    return this->indexOf(this->selectedPage_);
}

QWidget *Notebook::getSelectedPage() const
{
    return this->selectedPage_;
}

QWidget *Notebook::tabAt(QPoint point, int &index, int maxWidth)
{
    auto i = 0;

    for (auto &item : this->items_)
    {
        if (!item.tab->isVisible())
        {
            i++;
            continue;
        }

        auto rect = item.tab->getDesiredRect();
        rect.setHeight(int(this->scale() * 24));

        rect.setWidth(std::min(maxWidth, rect.width()));

        if (rect.contains(point))
        {
            index = i;
            return item.page;
        }

        i++;
    }

    index = -1;
    return nullptr;
}

void Notebook::rearrangePage(QWidget *page, int index)
{
    if (this->isNotebookLayoutLocked())
    {
        return;
    }

    // Queue up save because: Tab rearranged
    getApp()->getWindows()->queueSave();

    this->items_.move(this->indexOf(page), index);

    // A tab dragged into a group joins it, one dragged out of it leaves.
    this->updateTabGroupFromNeighbours(index);
    this->keepTabGroupsContiguous();

    this->performLayout(true);
}

bool Notebook::getAllowUserTabManagement() const
{
    return this->allowUserTabManagement_;
}

void Notebook::setAllowUserTabManagement(bool value)
{
    this->allowUserTabManagement_ = value;
}

bool Notebook::getShowTabs() const
{
    return this->showTabs_;
}

void Notebook::setShowTabs(bool value)
{
    this->setShowTabsQuietly(value);

    // show a popup upon hiding tabs
    if (!value && getSettings()->informOnTabVisibilityToggle.getValue())
    {
        this->showTabVisibilityInfoPopup();
    }
}

void Notebook::setShowTabsQuietly(bool value)
{
    this->showTabs_ = value;

    this->setShowAddButton(value);
    this->performLayout();

    this->updateTabVisibility();
}

void Notebook::setCustomButtonsHidden(bool hidden, const Button *except)
{
    if (hidden)
    {
        for (auto *button : this->customButtons_)
        {
            if (button != except && !button->isHidden())
            {
                button->hide();
                this->hiddenCustomButtons_.push_back(button);
            }
        }
    }
    else
    {
        for (auto *button : this->hiddenCustomButtons_)
        {
            button->show();
        }
        this->hiddenCustomButtons_.clear();
    }
    this->performLayout();
}

void Notebook::setHideUnpinnedTabs(bool hide)
{
    this->hideUnpinnedTabs_ = hide;
    this->setShowAddButton(this->showTabs_ && !hide);
    this->performLayout();
    this->updateTabVisibility();
}

void Notebook::showTabVisibilityInfoPopup()
{
    auto unhideSeq = getApp()->getHotkeys()->getDisplaySequence(
        HotkeyCategory::Window, "setTabVisibility", {std::vector<QString>()});
    if (unhideSeq.isEmpty())
    {
        unhideSeq = getApp()->getHotkeys()->getDisplaySequence(
            HotkeyCategory::Window, "setTabVisibility", {{"toggle"}});
    }
    if (unhideSeq.isEmpty())
    {
        unhideSeq = getApp()->getHotkeys()->getDisplaySequence(
            HotkeyCategory::Window, "setTabVisibility", {{"on"}});
    }
    QString hotkeyInfo = "(currently unbound)";
    if (!unhideSeq.isEmpty())
    {
        hotkeyInfo =
            "(" + unhideSeq.toString(QKeySequence::SequenceFormat::NativeText) +
            ")";
    }
    QMessageBox msgBox(this->window());
    msgBox.window()->setWindowTitle("Chatterino - hidden tabs");
    msgBox.setText("You've just hidden your tabs.");
    msgBox.setInformativeText(
        "You can toggle tabs by using the keyboard shortcut " + hotkeyInfo +
        " or right-clicking the tab area and selecting \"Toggle "
        "visibility of tabs\".");
    msgBox.addButton(QMessageBox::Ok);
    auto *dsaButton =
        msgBox.addButton("Don't show again", QMessageBox::YesRole);

    msgBox.setDefaultButton(QMessageBox::Ok);

    msgBox.exec();

    if (msgBox.clickedButton() == dsaButton)
    {
        getSettings()->informOnTabVisibilityToggle.setValue(false);
    }
}

void Notebook::refresh()
{
    if (this->refreshPaused_)
    {
        this->refreshRequested_ = true;
        return;
    }

    this->performLayout();
    this->updateTabVisibility();
}

void Notebook::updateTabVisibility()
{
    for (auto &item : this->items_)
    {
        item.tab->setVisible(this->shouldShowTab(item.tab));
    }

    for (auto &group : this->tabGroups_)
    {
        if (group.header != nullptr)
        {
            group.header->setVisible(this->shouldShowTabGroupHeader(group));
        }
    }
}

bool Notebook::getShowAddButton() const
{
    return this->showAddButton_;
}

void Notebook::setShowAddButton(bool value)
{
    this->showAddButton_ = value;

    this->addButton_->setHidden(!value);

    this->refresh();
}

void Notebook::resizeAddButton()
{
    int h = static_cast<int>((uistyle::tabHeight() - 1) * this->scale());
    this->addButton_->setFixedSize(h, h);
}

void Notebook::scaleChangedEvent(float /*scale*/)
{
    this->resizeAddButton();
    this->refreshPaused_ = true;
    this->refreshRequested_ = false;
    for (auto &i : this->items_)
    {
        i.tab->updateSize();
    }
    this->refreshPaused_ = false;
    if (this->refreshRequested_)
    {
        this->refresh();
    }
}

void Notebook::resizeEvent(QResizeEvent *)
{
    this->performLayout();
}

void Notebook::performLayout(bool animated)
{
    std::vector<Item> filteredItems;
    filteredItems.reserve(this->items_.size() + this->tabGroups_.size());

    // Decide which headers belong on screen and hide the rest right here. A
    // header that is left visible without being laid out keeps its old
    // position and ends up drawn over whatever moved into its place.
    QSet<QString> visibleHeaders;
    for (auto &group : this->tabGroups_)
    {
        const bool visible = this->shouldShowTabGroupHeader(group);
        if (visible)
        {
            visibleHeaders.insert(group.name);
        }

        if (group.header != nullptr)
        {
            group.header->setVisible(visible);
        }
    }

    // Walk the unfiltered list so that a group's header is emitted even when
    // every one of its tabs is hidden - that is exactly the collapsed case.
    QSet<QString> emittedHeaders;
    for (const auto &item : this->items_)
    {
        const auto &groupName = item.tab->getGroupName();
        if (!groupName.isEmpty() && !emittedHeaders.contains(groupName))
        {
            emittedHeaders.insert(groupName);

            auto *group = this->findTabGroup(groupName);
            if (group != nullptr && group->header != nullptr &&
                visibleHeaders.contains(groupName))
            {
                filteredItems.push_back(Item{.tab = group->header});
            }
        }

        if (this->isTabHiddenByGroup(item.tab))
        {
            continue;
        }

        if (this->tabVisibilityFilter_ &&
            !this->isTabPinnedByGroup(item.tab) &&
            !this->tabVisibilityFilter_(item.tab))
        {
            continue;
        }

        if (this->hideUnpinnedTabs_ && !this->isTabPinnedByGroup(item.tab))
        {
            continue;
        }

        filteredItems.push_back(item);
    }

    // Mark where rows have to break so each group sits on a row of its own:
    // in front of every header, and in front of whatever follows a group.
    if (getSettings()->tabGroupsOnOwnRow)
    {
        bool previousWasGrouped = false;
        for (auto &item : filteredItems)
        {
            const bool isHeader = item.page == nullptr;
            const bool isGrouped = isHeader || item.tab->isInGroup();

            if (isHeader || (previousWasGrouped && !isGrouped))
            {
                item.startsNewRow = true;
            }

            previousWasGrouped = isGrouped;
        }
    }

    const auto scale = this->scale();
    const auto tabHeight = int(uistyle::tabHeight() * scale);
    const LayoutContext ctx{
        .left = static_cast<int>(2 * this->scale()),
        .right = this->width(),
        .bottom = this->height(),
        .scale = scale,
        .tabHeight = tabHeight,
        .minimumTabAreaSpace = static_cast<int>(tabHeight * 0.5),
        .addButtonWidth = this->showAddButton_ ? tabHeight : 0,
        .lineThickness = static_cast<int>(2 * scale),
        .tabSpacer = std::max(1, static_cast<int>(scale)),
        .rowSpacer = std::max(3, static_cast<int>(3 * scale)),
        .buttonWidth = tabHeight,
        .buttonHeight = tabHeight - 1,
        .items = filteredItems,
    };

    if (this->tabLocation_ == NotebookTabLocation::Top ||
        this->tabLocation_ == NotebookTabLocation::Bottom)
    {
        this->performHorizontalLayout(ctx, animated);
    }
    else
    {
        this->performVerticalLayout(ctx, animated);
    }

    if (this->showTabs_)
    {
        // raise elements
        for (auto &i : this->items_)
        {
            i.tab->raise();
        }

        if (this->showAddButton_)
        {
            this->addButton_->raise();
        }
    }
}

void Notebook::performHorizontalLayout(const LayoutContext &ctx, bool animated)
{
    const auto isBottom = this->tabLocation_ == NotebookTabLocation::Bottom;
    const auto reverse = isBottom ? -1 : 1;

    auto x = ctx.left;
    auto y = isBottom ? ctx.bottom - ctx.tabHeight - ctx.tabSpacer : 0;
    auto consumedButtonHeights = 0;

    // set size of custom buttons (settings, user, ...)
    for (auto *btn : this->customButtons_)
    {
        // We use isHidden here since the layout can happen when the button has
        // been added but before it's shown
        if (btn->isHidden())
        {
            continue;
        }

        btn->setFixedSize(ctx.buttonWidth, ctx.buttonHeight);
        btn->move(x, y);
        x += ctx.buttonWidth;

        consumedButtonHeights = ctx.tabHeight;
    }

    if (this->showTabs_)
    {
        // layout tabs
        /// Notebook tabs need to know if they are in the last row.
        auto *firstInBottomRow =
            ctx.items.empty() ? nullptr : &ctx.items.front();

        for (auto &item : ctx.items)
        {
            /// Break line if element doesn't fit.
            auto isFirst = &item == &ctx.items.front();
            auto isLast = &item == &ctx.items.back();

            auto fitsInLine = ((isLast ? ctx.addButtonWidth : 0) + x +
                               item.tab->width()) <= this->width();

            if (!isFirst && (!fitsInLine || item.startsNewRow))
            {
                y += (item.tab->height() + ctx.rowSpacer) * reverse;
                x = ctx.left;
                firstInBottomRow = &item;
            }

            /// Layout tab
            item.tab->growWidth(0);
            item.tab->moveAnimated(QPoint(x, y), animated);
            x += item.tab->width() + ctx.tabSpacer;
        }

        /// Update which tabs are in the last row
        auto inLastRow = false;
        for (const auto &item : ctx.items)
        {
            if (&item == firstInBottomRow)
            {
                inLastRow = true;
            }
            item.tab->setInLastRow(inLastRow);
        }

        // move misc buttons
        if (this->showAddButton_)
        {
            this->addButton_->move(x, y);
        }

        if (!isBottom)
        {
            y += ctx.tabHeight;
        }
    }

    if (isBottom)
    {
        int consumedBottomSpace = std::max(
            {ctx.bottom - y, consumedButtonHeights, ctx.minimumTabAreaSpace});
        int tabsStart = ctx.bottom - consumedBottomSpace - ctx.lineThickness;

        if (this->lineOffset_ != tabsStart)
        {
            this->lineOffset_ = tabsStart;
            this->update();
        }

        // set page bounds
        if (this->selectedPage_ != nullptr)
        {
            this->selectedPage_->move(0, 0);
            this->selectedPage_->resize(this->width(), tabsStart);
            this->selectedPage_->raise();
        }
    }
    else
    {
        y = std::max({y, consumedButtonHeights, ctx.minimumTabAreaSpace});

        if (this->lineOffset_ != y)
        {
            this->lineOffset_ = y;
            this->update();
        }

        /// Increment for the line at the bottom
        y += int(2 * ctx.scale);

        // set page bounds
        if (this->selectedPage_ != nullptr)
        {
            this->selectedPage_->move(0, y);
            this->selectedPage_->resize(this->width(), this->height() - y);
            this->selectedPage_->raise();
        }
    }
}

void Notebook::performVerticalLayout(const LayoutContext &ctx, bool animated)
{
    int x = 0;
    int y = 0;
    int consumedButtonWidths = 0;

    const bool isRight = this->tabLocation_ == NotebookTabLocation::Right;

    if (isRight)
    {
        x = ctx.right;

        // set size of custom buttons (settings, user, ...)
        for (auto btnIt = this->customButtons_.rbegin();
             btnIt != this->customButtons_.rend(); ++btnIt)
        {
            auto *btn = *btnIt;
            if (btn->isHidden())
            {
                continue;
            }

            x -= ctx.buttonWidth;
            btn->setFixedSize(ctx.buttonWidth, ctx.buttonHeight);
            btn->move(x, y);
        }

        consumedButtonWidths = ctx.right - x;
        x = ctx.right;
    }
    else
    {
        x = ctx.left;

        // set size of custom buttons (settings, user, ...)
        for (auto *btn : this->customButtons_)
        {
            if (btn->isHidden())
            {
                continue;
            }

            btn->setFixedSize(ctx.buttonWidth, ctx.buttonHeight);
            btn->move(x, y);
            x += ctx.buttonWidth;
        }

        consumedButtonWidths = x;
        x = ctx.left;
    }

    if (this->visibleButtonCount() > 0)
    {
        y = ctx.tabHeight + ctx.lineThickness;  // account for divider line
    }

    const int top = y + ctx.tabSpacer;  // add margin

    y = top;

    // zneix: if we were to remove buttons when tabs are hidden
    // stuff below to "set page bounds" part should be in conditional statement
    int tabsPerColumn =
        (this->height() - top) / (ctx.tabHeight + ctx.tabSpacer);
    if (tabsPerColumn == 0)  // window hasn't properly rendered yet
    {
        return;
    }
    int count = ctx.items.size() + (this->showAddButton_ ? 1 : 0);
    int columnCount = ceil((float)count / tabsPerColumn);

    // only add width of all the tabs if they are not hidden
    if (this->showTabs_)
    {
        for (int col = 0; col < columnCount; col++)
        {
            bool isLastColumn = col == columnCount - 1;
            auto largestWidth = 0;
            int tabStart = col * tabsPerColumn;
            int tabEnd =
                std::min(static_cast<size_t>((col + 1) * tabsPerColumn),
                         ctx.items.size());

            for (int i = tabStart; i < tabEnd; i++)
            {
                largestWidth =
                    std::max(ctx.items[i].tab->normalTabWidth(), largestWidth);
            }

            if (isLastColumn && this->showAddButton_)
            {
                largestWidth =
                    std::max(largestWidth, this->addButton_->width());
            }

            if (isLastColumn)
            {
                if (isRight)
                {
                    int distanceFromRight = this->width() - x;
                    largestWidth = std::max(
                        largestWidth, consumedButtonWidths - distanceFromRight);
                }
                else
                {
                    largestWidth =
                        std::max(largestWidth, consumedButtonWidths - x);
                }
            }

            if (isRight)
            {
                x -= largestWidth + ctx.lineThickness;
            }

            for (int i = tabStart; i < tabEnd; i++)
            {
                auto item = ctx.items[i];

                /// Layout tab
                item.tab->growWidth(largestWidth);
                item.tab->moveAnimated(QPoint(x, y), animated);
                item.tab->setInLastRow(isLastColumn);
                y += ctx.tabHeight + ctx.tabSpacer;
            }

            if (isLastColumn && this->showAddButton_)
            {
                this->addButton_->move(x, y);
            }

            if (!isRight)
            {
                x += largestWidth + ctx.lineThickness;
            }

            y = top;
        }
    }

    if (isRight)
    {
        // subtract another lineThickness to account for vertical divider
        x -= ctx.lineThickness;
        int consumedRightSpace = std::max(
            {ctx.right - x, consumedButtonWidths, ctx.minimumTabAreaSpace});
        int tabsStart = ctx.right - consumedRightSpace;

        if (this->lineOffset_ != tabsStart)
        {
            this->lineOffset_ = tabsStart;
            this->update();
        }

        // set page bounds
        if (this->selectedPage_ != nullptr)
        {
            this->selectedPage_->move(0, 0);
            this->selectedPage_->resize(tabsStart, this->height());
            this->selectedPage_->raise();
        }
    }
    else
    {
        x = std::max({x, consumedButtonWidths, ctx.minimumTabAreaSpace});

        if (this->lineOffset_ != x - ctx.lineThickness)
        {
            this->lineOffset_ = x - ctx.lineThickness;
            this->update();
        }

        // set page bounds
        if (this->selectedPage_ != nullptr)
        {
            this->selectedPage_->move(x, 0);
            this->selectedPage_->resize(this->width() - x, this->height());
            this->selectedPage_->raise();
        }
    }
}

void Notebook::mousePressEvent(QMouseEvent *event)
{
    this->update();

    switch (event->button())
    {
        case Qt::RightButton: {
            event->accept();

            if (!this->menu_)
            {
                this->menu_ = new QMenu(this);
                this->addNotebookActionsToMenu(this->menu_);
            }
            this->menu_->popup(event->globalPosition().toPoint() +
                               QPoint(0, 8));
        }
        break;
        default:;
    }
}

void Notebook::setTabLocation(NotebookTabLocation location)
{
    if (location != this->tabLocation_)
    {
        this->tabLocation_ = location;

        // Update all tabs
        for (const auto &item : this->items_)
        {
            item.tab->setTabLocation(location);
        }

        this->performLayout();
    }
}

void Notebook::paintEvent(QPaintEvent *event)
{
    auto scale = this->scale();

    QPainter painter(this);

    // The empty space around the tabs. Nothing is painted here unless a
    // colour was picked, so otherwise the window's own background shows
    // through as it always has.
    {
        const auto *barSettings = getSettings();
        const auto line = int(2 * scale);

        QRect strip;
        switch (this->tabLocation_)
        {
            case NotebookTabLocation::Top:
                strip = QRect(0, 0, this->width(), this->lineOffset_);
                break;
            case NotebookTabLocation::Bottom:
                strip = QRect(0, this->lineOffset_ + line, this->width(),
                              this->height() - this->lineOffset_ - line);
                break;
            case NotebookTabLocation::Left:
                strip = QRect(0, 0, this->lineOffset_, this->height());
                break;
            case NotebookTabLocation::Right:
                strip = QRect(this->lineOffset_ + line, 0,
                              this->width() - this->lineOffset_ - line,
                              this->height());
                break;
        }

        const QColor picked(barSettings->tabBarBackgroundColor.getValue());
        const QColor top(barSettings->tabBarGradientTopColor.getValue());
        const QColor bottom(barSettings->tabBarGradientBottomColor.getValue());

        if (barSettings->tabBarGradient && top.isValid() && bottom.isValid())
        {
            QLinearGradient gradient(strip.topLeft(), strip.bottomLeft());
            gradient.setColorAt(0.0, top);
            gradient.setColorAt(1.0, bottom);
            painter.fillRect(strip, gradient);
        }
        else if (picked.isValid())
        {
            painter.fillRect(strip, picked);
        }

        // ChattiFlexii: and the picture over it, where the strip is meant
        // to carry it too - Aussehen -> Chat
        if (barSettings->chatBackgroundBehindTabs)
        {
            chatbackground::paint(
                painter, strip, chatbackground::placeOf(this, strip.topLeft()),
                this->theme->splits.background,
                barSettings->chatBackground.getValue());
        }
    }
    if (this->tabLocation_ == NotebookTabLocation::Top ||
        this->tabLocation_ == NotebookTabLocation::Bottom)
    {
        /// horizontal line
        painter.fillRect(0, this->lineOffset_, this->width(), int(2 * scale),
                         this->theme->tabs.dividerLine);
    }
    else if (this->tabLocation_ == NotebookTabLocation::Left ||
             this->tabLocation_ == NotebookTabLocation::Right)
    {
        if (this->visibleButtonCount() > 0)
        {
            if (this->tabLocation_ == NotebookTabLocation::Left)
            {
                painter.fillRect(0, int(uistyle::tabHeight() * scale),
                                 this->lineOffset_, int(2 * scale),
                                 this->theme->tabs.dividerLine);
            }
            else
            {
                painter.fillRect(this->lineOffset_,
                                 int(uistyle::tabHeight() * scale),
                                 this->width() - this->lineOffset_,
                                 int(2 * scale), this->theme->tabs.dividerLine);
            }
        }

        /// vertical line
        painter.fillRect(this->lineOffset_, 0, int(2 * scale), this->height(),
                         this->theme->tabs.dividerLine);
    }
}

bool Notebook::isNotebookLayoutLocked() const
{
    return this->lockNotebookLayout_;
}

void Notebook::setLockNotebookLayout(bool value)
{
    this->lockNotebookLayout_ = value;
    this->lockNotebookLayoutAction_->setChecked(value);
    getSettings()->lockNotebookLayout.setValue(value);
}

void Notebook::addNotebookActionsToMenu(QMenu *menu)
{
    menu->addAction(this->lockNotebookLayoutAction_);

    this->tabGroupsOnOwnRowAction_->setChecked(
        getSettings()->tabGroupsOnOwnRow.getValue());
    menu->addAction(this->tabGroupsOnOwnRowAction_);

    menu->addAction("Manage Tab Groups...", this, [this] {
        this->showTabGroupsDialog();
    });

    menu->addAction(this->toggleTopMostAction_);
}

NotebookTab *Notebook::getTabFromPage(QWidget *page)
{
    for (auto &it : this->items_)
    {
        if (it.page == page)
        {
            return it.tab;
        }
    }

    return nullptr;
}

size_t Notebook::visibleButtonCount() const
{
    size_t i = 0;
    for (auto *btn : this->customButtons_)
    {
        if (!btn->isHidden())
        {
            ++i;
        }
    }
    return i;
}

void Notebook::setTabVisibilityFilter(TabVisibilityFilter filter)
{
    if (filter)
    {
        // Wrap tab filter to always accept selected tabs. This prevents confusion
        // when jumping to hidden tabs with the quick switcher, for example.
        filter = [originalFilter = std::move(filter)](const NotebookTab *tab) {
            return tab->isSelected() || originalFilter(tab);
        };
    }

    this->tabVisibilityFilter_ = std::move(filter);
    this->performLayout();
    this->updateTabVisibility();
}

bool Notebook::shouldShowTab(const NotebookTab *tab) const
{
    if (!this->showTabs_)
    {
        return false;
    }

    if (this->isTabHiddenByGroup(tab))
    {
        return false;
    }

    if (this->hideUnpinnedTabs_ && !this->isTabPinnedByGroup(tab))
    {
        return false;
    }

    if (this->tabVisibilityFilter_ && !this->isTabPinnedByGroup(tab))
    {
        return this->tabVisibilityFilter_(tab);
    }

    return true;
}

bool Notebook::isNavigable(const NotebookTab *tab) const
{
    return !this->tabVisibilityFilter_ || this->tabVisibilityFilter_(tab) ||
           this->isTabPinnedByGroup(tab);
}

bool Notebook::shouldShowTabGroupHeader(const TabGroup &group) const
{
    if (!this->showTabs_)
    {
        return false;
    }

    if (this->hideUnpinnedTabs_ && !group.alwaysVisible)
    {
        return false;
    }

    if (!this->tabVisibilityFilter_ || group.alwaysVisible)
    {
        return true;
    }

    for (const auto &item : this->items_)
    {
        if (item.tab->getGroupName() == group.name &&
            this->tabVisibilityFilter_(item.tab))
        {
            return true;
        }
    }

    return false;
}

bool Notebook::isTabPinnedByGroup(const NotebookTab *tab) const
{
    const auto &groupName = tab->getGroupName();
    if (groupName.isEmpty())
    {
        return false;
    }

    const auto *group = this->findTabGroup(groupName);

    return group != nullptr && group->alwaysVisible;
}

Notebook::TabGroup *Notebook::findTabGroup(const QString &name)
{
    for (auto &group : this->tabGroups_)
    {
        if (group.name == name)
        {
            return &group;
        }
    }

    return nullptr;
}

const Notebook::TabGroup *Notebook::findTabGroup(const QString &name) const
{
    for (const auto &group : this->tabGroups_)
    {
        if (group.name == name)
        {
            return &group;
        }
    }

    return nullptr;
}

bool Notebook::isTabHiddenByGroup(const NotebookTab *tab) const
{
    // The selected tab always stays visible, matching the behaviour of the
    // tab visibility filter - see Notebook::setTabVisibilityFilter.
    if (tab->isSelected() || !tab->isInGroup())
    {
        return false;
    }

    const auto *group = this->findTabGroup(tab->getGroupName());

    return group != nullptr && group->collapsed;
}

void Notebook::addTabToGroup(NotebookTab *tab, const QString &groupName)
{
    if (tab == nullptr)
    {
        return;
    }

    if (groupName.isEmpty())
    {
        this->removeTabFromGroup(tab);
        return;
    }

    if (this->findTabGroup(groupName) == nullptr)
    {
        TabGroup group;
        group.name = groupName;
        group.header = new NotebookTabGroupHeader(this, groupName);
        group.header->show();

        this->tabGroups_.push_back(group);
    }

    tab->setGroupName(groupName);
    this->keepTab(tab);

    // A tab joining a marked group takes on its colour
    if (auto *group = this->findTabGroup(groupName);
        group != nullptr && group->color.isValid())
    {
        tab->setCustomColor(group->color);
    }

    this->syncTabGroups();
}

void Notebook::removeTabFromGroup(NotebookTab *tab)
{
    if (tab == nullptr || !tab->isInGroup())
    {
        return;
    }

    tab->setGroupName(QString());
    tab->setCustomColor(QColor());

    this->syncTabGroups();
    getApp()->getWindows()->queueSave();
}

void Notebook::keepTab(NotebookTab *tab)
{
    for (const auto &item : this->items_)
    {
        if (item.tab != tab)
        {
            continue;
        }
        if (auto *container = dynamic_cast<SplitContainer *>(item.page))
        {
            container->setTemporary(false);
        }
        break;
    }
    getApp()->getWindows()->queueSave();
}

QStringList Notebook::tabGroupNames() const
{
    // In the order the groups appear in the notebook, not the order they
    // happened to be created in.
    QStringList names;
    names.reserve(static_cast<qsizetype>(this->tabGroups_.size()));

    for (const auto &item : this->items_)
    {
        const auto &groupName = item.tab->getGroupName();
        if (!groupName.isEmpty() && !names.contains(groupName))
        {
            names.append(groupName);
        }
    }

    return names;
}

void Notebook::setTabGroupOrder(const QStringList &order)
{
    if (this->tabGroups_.empty())
    {
        return;
    }

    // Walk the notebook once, collecting each group's tabs and remembering
    // where in the sequence its block sits. Ungrouped tabs keep their place.
    struct Entry {
        bool isGroup = false;
        QString group;
        Item item;
    };

    std::vector<Entry> sequence;
    std::map<QString, QList<Item>> members;

    for (const auto &item : this->items_)
    {
        const auto groupName = item.tab->getGroupName();
        if (groupName.isEmpty())
        {
            sequence.push_back(Entry{.item = item});
            continue;
        }

        if (!members.contains(groupName))
        {
            sequence.push_back(Entry{.isGroup = true, .group = groupName});
        }
        members[groupName].append(item);
    }

    // The requested order, restricted to groups that actually exist, with any
    // group the caller left out appended in its current position's order.
    QStringList wanted;
    for (const auto &name : order)
    {
        if (members.contains(name) && !wanted.contains(name))
        {
            wanted.append(name);
        }
    }
    for (const auto &entry : sequence)
    {
        if (entry.isGroup && !wanted.contains(entry.group))
        {
            wanted.append(entry.group);
        }
    }

    // Drop the groups back into the slots their blocks occupied
    QList<Item> reordered;
    reordered.reserve(this->items_.size());
    qsizetype slot = 0;

    for (const auto &entry : sequence)
    {
        if (!entry.isGroup)
        {
            reordered.append(entry.item);
            continue;
        }

        if (slot < wanted.size())
        {
            for (const auto &member : members[wanted[slot]])
            {
                reordered.append(member);
            }
            slot++;
        }
    }

    this->items_ = std::move(reordered);

    // Queue up save because: Tab group order changed
    getApp()->getWindows()->queueSave();

    this->performLayout(true);
}

void Notebook::renameTabGroup(const QString &oldName, const QString &newName)
{
    if (newName.isEmpty() || oldName == newName)
    {
        return;
    }

    auto *group = this->findTabGroup(oldName);
    if (group == nullptr)
    {
        return;
    }

    // Renaming onto an existing group merges the two - the old group loses all
    // its tabs and is dropped by syncTabGroups.
    const bool mergesIntoExisting = this->findTabGroup(newName) != nullptr;

    for (auto &item : this->items_)
    {
        if (item.tab->getGroupName() == oldName)
        {
            item.tab->setGroupName(newName);
        }
    }

    if (!mergesIntoExisting)
    {
        group->name = newName;
        if (group->header != nullptr)
        {
            group->header->setGroupName(newName);
        }
    }

    this->syncTabGroups();

    // Members that were merged into an existing group take on its colour
    this->setTabGroupColor(newName, this->tabGroupColor(newName));
}

void Notebook::dissolveTabGroup(const QString &name)
{
    for (auto &item : this->items_)
    {
        if (item.tab->getGroupName() == name)
        {
            item.tab->setGroupName(QString());
            item.tab->setCustomColor(QColor());
        }
    }

    this->syncTabGroups();
}

bool Notebook::isTabGroupCollapsed(const QString &name) const
{
    const auto *group = this->findTabGroup(name);

    return group != nullptr && group->collapsed;
}

void Notebook::showTabGroupsDialog()
{
    if (this->tabGroups_.empty())
    {
        QMessageBox::information(
            this, "Tab Groups",
            "There are no tab groups yet.\n\nRight click a tab and pick "
            "\"Tab Group\" to create one.");
        return;
    }

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle("Tab Groups");
    dialog->setMinimumSize(360, 320);

    auto *layout = new QVBoxLayout(dialog);
    layout->addWidget(
        new QLabel("Drag a group or use the arrows to change its position."));

    auto *list = new QListWidget(dialog);
    list->setDragDropMode(QAbstractItemView::InternalMove);
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(list, 1);

    // Fills the list from the notebook's current state
    auto refresh = [this, list] {
        const auto selected =
            list->currentItem() != nullptr
                ? list->currentItem()->data(Qt::UserRole).toString()
                : QString();
        QSignalBlocker blocker(list->model());
        list->clear();

        for (const auto &name : this->tabGroupNames())
        {
            int memberCount = 0;
            for (const auto &item : this->items_)
            {
                if (item.tab->getGroupName() == name)
                {
                    memberCount++;
                }
            }

            auto *row = new QListWidgetItem(
                QStringLiteral("%1  (%2)")
                    .arg(name, QString::number(memberCount)));
            row->setData(Qt::UserRole, name);

            const auto color = this->tabGroupColor(name);
            if (color.isValid())
            {
                QPixmap pixmap(12, 12);
                pixmap.fill(color);
                row->setIcon(QIcon(pixmap));
            }

            if (this->isTabGroupCollapsed(name))
            {
                row->setText(row->text() + "  - collapsed");
            }

            if (this->isTabGroupAlwaysVisible(name))
            {
                row->setText(row->text() + "  - always shown");
            }

            list->addItem(row);
            if (name == selected)
            {
                list->setCurrentItem(row);
            }
        }
    };

    // Writes the list's order back to the notebook
    auto applyOrder = [this, list] {
        QStringList order;
        for (int i = 0; i < list->count(); i++)
        {
            order.append(list->item(i)->data(Qt::UserRole).toString());
        }
        this->setTabGroupOrder(order);
    };

    auto selectedGroup = [list]() -> QString {
        auto *current = list->currentItem();
        return current != nullptr ? current->data(Qt::UserRole).toString()
                                  : QString();
    };

    auto moveBy = [list, applyOrder](int delta) {
        const auto row = list->currentRow();
        const auto target = row + delta;
        if (row < 0 || target < 0 || target >= list->count())
        {
            return;
        }

        list->insertItem(target, list->takeItem(row));
        list->setCurrentRow(target);
        applyOrder();
    };

    auto *buttons = new QHBoxLayout;

    auto *up = new QPushButton("Move Up", dialog);
    QObject::connect(up, &QPushButton::clicked, dialog, [moveBy] {
        moveBy(-1);
    });
    buttons->addWidget(up);

    auto *down = new QPushButton("Move Down", dialog);
    QObject::connect(down, &QPushButton::clicked, dialog, [moveBy] {
        moveBy(1);
    });
    buttons->addWidget(down);

    buttons->addStretch(1);
    layout->addLayout(buttons);

    auto *actions = new QHBoxLayout;

    auto *rename = new QPushButton("Rename...", dialog);
    QObject::connect(rename, &QPushButton::clicked, dialog,
                     [this, dialog, selectedGroup, refresh] {
                         const auto name = selectedGroup();
                         if (name.isEmpty())
                         {
                             return;
                         }

                         bool accepted = false;
                         auto newName = QInputDialog::getText(
                                            dialog, "Rename Group",
                                            "Group name:", QLineEdit::Normal,
                                            name, &accepted)
                                            .trimmed();

                         if (accepted && !newName.isEmpty())
                         {
                             this->renameTabGroup(name, newName);
                             refresh();
                         }
                     });
    actions->addWidget(rename);

    auto *color = new QPushButton("Color...", dialog);
    QObject::connect(color, &QPushButton::clicked, dialog,
                     [this, dialog, selectedGroup, refresh] {
                         const auto name = selectedGroup();
                         if (name.isEmpty())
                         {
                             return;
                         }

                         const auto current = this->tabGroupColor(name);
                         auto picked = QColorDialog::getColor(
                             current.isValid() ? current : QColor("#0091ff"),
                             dialog, "Group Color");

                         if (picked.isValid())
                         {
                             this->setTabGroupColor(name, picked);
                             refresh();
                         }
                     });
    actions->addWidget(color);

    auto *collapse = new QPushButton("Collapse/Expand", dialog);
    QObject::connect(collapse, &QPushButton::clicked, dialog,
                     [this, selectedGroup, refresh] {
                         const auto name = selectedGroup();
                         if (!name.isEmpty())
                         {
                             this->toggleTabGroupCollapsed(name);
                             refresh();
                         }
                     });
    actions->addWidget(collapse);

    auto *alwaysShow = new QPushButton("Always Show", dialog);
    alwaysShow->setToolTip(
        "Keep this group's tabs on screen even when \"Only show live tabs\" "
        "is on and the channels are offline.");
    QObject::connect(alwaysShow, &QPushButton::clicked, dialog,
                     [this, selectedGroup, refresh] {
                         const auto name = selectedGroup();
                         if (!name.isEmpty())
                         {
                             this->toggleTabGroupAlwaysVisible(name);
                             refresh();
                         }
                     });
    actions->addWidget(alwaysShow);

    auto *ungroup = new QPushButton("Ungroup", dialog);
    QObject::connect(ungroup, &QPushButton::clicked, dialog,
                     [this, selectedGroup, refresh] {
                         const auto name = selectedGroup();
                         if (!name.isEmpty())
                         {
                             this->dissolveTabGroup(name);
                             refresh();
                         }
                     });
    actions->addWidget(ungroup);

    layout->addLayout(actions);

    auto *closeBox = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    QObject::connect(closeBox, &QDialogButtonBox::rejected, dialog,
                     &QDialog::close);
    layout->addWidget(closeBox);

    // Dragging a row in the list reorders the groups straight away
    QObject::connect(list->model(), &QAbstractItemModel::rowsMoved, dialog,
                     [applyOrder] {
                         applyOrder();
                     });

    refresh();
    dialog->show();
}

void Notebook::setTabGroupCollapsed(const QString &name, bool collapsed)
{
    auto *group = this->findTabGroup(name);
    if (group == nullptr || group->collapsed == collapsed)
    {
        return;
    }

    group->collapsed = collapsed;
    if (group->header != nullptr)
    {
        group->header->setCollapsed(collapsed);
    }

    this->performLayout();
    this->updateTabVisibility();

    // Queue up save because: Tab group collapsed state changed
    getApp()->getWindows()->queueSave();
}

void Notebook::toggleTabGroupCollapsed(const QString &name)
{
    this->setTabGroupCollapsed(name, !this->isTabGroupCollapsed(name));
}

bool Notebook::isTabGroupAlwaysVisible(const QString &name) const
{
    const auto *group = this->findTabGroup(name);

    return group != nullptr && group->alwaysVisible;
}

void Notebook::setTabGroupAlwaysVisible(const QString &name,
                                        bool alwaysVisible)
{
    auto *group = this->findTabGroup(name);
    if (group == nullptr || group->alwaysVisible == alwaysVisible)
    {
        return;
    }

    group->alwaysVisible = alwaysVisible;

    this->performLayout();
    this->updateTabVisibility();

    // Queue up save because: Tab group visibility changed
    getApp()->getWindows()->queueSave();
}

void Notebook::toggleTabGroupAlwaysVisible(const QString &name)
{
    this->setTabGroupAlwaysVisible(name, !this->isTabGroupAlwaysVisible(name));
}

void Notebook::syncTabGroups()
{
    for (auto it = this->tabGroups_.begin(); it != this->tabGroups_.end();)
    {
        int memberCount = 0;
        for (const auto &item : this->items_)
        {
            if (item.tab->getGroupName() == it->name)
            {
                memberCount++;
            }
        }

        if (memberCount == 0)
        {
            if (it->header != nullptr)
            {
                it->header->hide();
                it->header->deleteLater();
            }

            it = this->tabGroups_.erase(it);
            continue;
        }

        if (it->header != nullptr)
        {
            it->header->setMemberCount(memberCount);
        }

        ++it;
    }

    this->reorderGroupedTabs();

    this->performLayout();
    this->updateTabVisibility();

    // Queue up save because: Tab grouping changed
    getApp()->getWindows()->queueSave();
}

int Notebook::tabGroupIndex(const QString &groupName) const
{
    for (int i = 0; i < this->items_.size(); i++)
    {
        if (this->items_[i].tab->getGroupName() == groupName)
        {
            return i;
        }
    }

    return -1;
}

void Notebook::moveTabGroup(const QString &groupName, int index)
{
    if (this->isNotebookLayoutLocked() || groupName.isEmpty())
    {
        return;
    }

    if (index < 0 || index >= this->items_.size())
    {
        return;
    }

    const auto currentIndex = this->tabGroupIndex(groupName);
    if (currentIndex == -1 || currentIndex == index)
    {
        return;
    }

    // Dropping onto the group itself changes nothing
    auto *anchor = this->items_[index].page;
    if (this->items_[index].tab->getGroupName() == groupName)
    {
        return;
    }

    // Take the group out, then put it back around the tab it was dropped on
    QList<Item> members;
    QList<Item> rest;
    for (const auto &item : this->items_)
    {
        if (item.tab->getGroupName() == groupName)
        {
            members.append(item);
        }
        else
        {
            rest.append(item);
        }
    }

    if (members.isEmpty())
    {
        return;
    }

    int position = -1;
    for (int i = 0; i < rest.size(); i++)
    {
        if (rest[i].page == anchor)
        {
            position = i;
            break;
        }
    }

    if (position == -1)
    {
        position = rest.size();
    }
    else if (index > currentIndex)
    {
        // Moving to the right: the group lands behind the tab it was dropped
        // on, otherwise it would not appear to move at all.
        position++;
    }

    for (int i = 0; i < members.size(); i++)
    {
        rest.insert(position + i, members[i]);
    }

    this->items_ = std::move(rest);

    // Queue up save because: Tab group moved
    getApp()->getWindows()->queueSave();

    this->performLayout(true);
}

void Notebook::keepTabGroupsContiguous()
{
    if (this->tabGroups_.empty())
    {
        return;
    }

    this->reorderGroupedTabs();
}

void Notebook::updateTabGroupFromNeighbours(int index)
{
    if (this->tabGroups_.empty() || index < 0 || index >= this->items_.size())
    {
        return;
    }

    auto *tab = this->items_[index].tab;

    const auto before =
        index > 0 ? this->items_[index - 1].tab->getGroupName() : QString();
    const auto after = index + 1 < this->items_.size()
                           ? this->items_[index + 1].tab->getGroupName()
                           : QString();

    // Only a tab sitting between two members of the same group counts as
    // being inside that group.
    const auto target =
        (!before.isEmpty() && before == after) ? before : QString();

    if (tab->getGroupName() == target)
    {
        return;
    }

    if (target.isEmpty())
    {
        this->removeTabFromGroup(tab);
    }
    else
    {
        this->addTabToGroup(tab, target);
    }
}

QColor Notebook::tabGroupColor(const QString &name) const
{
    const auto *group = this->findTabGroup(name);

    return group != nullptr ? group->color : QColor();
}

void Notebook::setTabGroupColor(const QString &name, const QColor &color)
{
    auto *group = this->findTabGroup(name);
    if (group == nullptr)
    {
        return;
    }

    group->color = color;

    if (group->header != nullptr)
    {
        group->header->setCustomColor(color);
    }

    for (auto &item : this->items_)
    {
        if (item.tab->getGroupName() == name)
        {
            item.tab->setCustomColor(color);
        }
    }

    this->performLayout();
}

void Notebook::reorderGroupedTabs()
{
    QList<Item> reordered;
    reordered.reserve(this->items_.size());

    QSet<QString> placedGroups;
    for (const auto &item : this->items_)
    {
        const auto &groupName = item.tab->getGroupName();

        if (groupName.isEmpty())
        {
            reordered.append(item);
            continue;
        }

        if (placedGroups.contains(groupName))
        {
            continue;
        }
        placedGroups.insert(groupName);

        // Pull every member of the group to the position of its first tab so
        // that the group stays contiguous behind its header.
        for (const auto &member : this->items_)
        {
            if (member.tab->getGroupName() == groupName)
            {
                reordered.append(member);
            }
        }
    }

    this->items_ = std::move(reordered);
}

void Notebook::sortTabsAlphabetically()
{
    assert(!this->isNotebookLayoutLocked() &&
           "sortTabsAlphabetically called while notebook layout is locked");
    std::ranges::sort(this->items_, [](const Item &a, const Item &b) {
        const QString &lhs = a.tab->getTitle();
        const QString &rhs = b.tab->getTitle();
        return lhs.compare(rhs, Qt::CaseInsensitive) < 0;
    });

    // Sorting ignores grouping, so pull the groups back together afterwards
    this->keepTabGroupsContiguous();

    getApp()->getWindows()->queueSave();
    this->performLayout(true);
}

SplitNotebook::SplitNotebook(Window *parent)
    : Notebook(parent)
{
    QObject::connect(this->addButton_, &Button::leftClicked, [this]() {
        QTimer::singleShot(80, this, [this] {
            this->addPage(true);
        });
    });

    // add custom buttons if they are not in the parent window frame
    if (!parent->hasCustomWindowFrame())
    {
        this->addCustomButtons();
    }

    auto *tabVisibilityActionGroup = new QActionGroup(this);
    tabVisibilityActionGroup->setExclusionPolicy(
        QActionGroup::ExclusionPolicy::Exclusive);

    this->showAllTabsAction = new QAction("Show all tabs", this);
    this->showAllTabsAction->setCheckable(true);
    this->showAllTabsAction->setShortcut(
        getApp()->getHotkeys()->getDisplaySequence(
            HotkeyCategory::Window, "setTabVisibility", {{"on"}}));
    QObject::connect(this->showAllTabsAction, &QAction::triggered, this,
                     [this] {
                         this->setShowTabs(true);
                         getSettings()->tabVisibility.setValue(
                             NotebookTabVisibility::AllTabs);
                         this->showAllTabsAction->setChecked(true);
                     });
    tabVisibilityActionGroup->addAction(this->showAllTabsAction);

    this->onlyShowLiveTabsAction = new QAction("Only show live tabs", this);
    this->onlyShowLiveTabsAction->setCheckable(true);
    this->onlyShowLiveTabsAction->setShortcut(
        getApp()->getHotkeys()->getDisplaySequence(
            HotkeyCategory::Window, "setTabVisibility", {{"liveOnly"}}));
    QObject::connect(this->onlyShowLiveTabsAction, &QAction::triggered, this,
                     [this] {
                         this->setShowTabs(true);
                         getSettings()->tabVisibility.setValue(
                             NotebookTabVisibility::LiveOnly);
                         this->onlyShowLiveTabsAction->setChecked(true);
                     });
    tabVisibilityActionGroup->addAction(this->onlyShowLiveTabsAction);

    this->hideAllTabsAction = new QAction("Hide all tabs", this);
    this->hideAllTabsAction->setCheckable(true);
    this->hideAllTabsAction->setShortcut(
        getApp()->getHotkeys()->getDisplaySequence(
            HotkeyCategory::Window, "setTabVisibility", {{"off"}}));
    QObject::connect(this->hideAllTabsAction, &QAction::triggered, this,
                     [this] {
                         this->setShowTabs(false);
                         getSettings()->tabVisibility.setValue(
                             NotebookTabVisibility::AllTabs);
                         this->hideAllTabsAction->setChecked(true);
                     });
    tabVisibilityActionGroup->addAction(this->hideAllTabsAction);

    this->sortTabsAlphabeticallyAction_ =
        new QAction("Sort Tabs Alphabetically", this);
    if (this->isNotebookLayoutLocked())
    {
        this->sortTabsAlphabeticallyAction_->setEnabled(false);
    }
    QObject::connect(this->sortTabsAlphabeticallyAction_, &QAction::triggered,
                     [this] {
                         this->sortTabsAlphabetically();
                     });

    switch (getSettings()->tabVisibility.getEnum())
    {
        case NotebookTabVisibility::AllTabs: {
            this->showAllTabsAction->setChecked(true);
        }
        break;

        case NotebookTabVisibility::LiveOnly: {
            this->onlyShowLiveTabsAction->setChecked(true);
        }
        break;
    }

    getSettings()->tabVisibility.connect(
        [this](int val, auto) {
            auto visibility = NotebookTabVisibility(val);
            // Set the correct TabVisibilityFilter for the given visibility setting.
            // Note that selected tabs are always shown regardless of what the tab
            // filter returns, so no need to include `tab->isSelected()` in the
            // predicate. See Notebook::setTabVisibilityFilter.
            switch (visibility)
            {
                case NotebookTabVisibility::LiveOnly:
                    this->setTabVisibilityFilter([](const NotebookTab *tab) {
                        return tab->isLive();
                    });
                    break;
                case NotebookTabVisibility::AllTabs:
                default:
                    this->setTabVisibilityFilter(nullptr);
                    break;
            }
        },
        this->signalHolder_, true);

    this->signalHolder_.managedConnect(
        getApp()->getWindows()->selectSplit, [this](Split *split) {
            for (auto &&item : this->items())
            {
                if (auto *sc = dynamic_cast<SplitContainer *>(item.page))
                {
                    auto &&splits = sc->getSplits();
                    if (std::find(splits.begin(), splits.end(), split) !=
                        splits.end())
                    {
                        this->select(item.page);
                        split->setFocus();
                        break;
                    }
                }
            }
        });

    this->signalHolder_.managedConnect(
        getApp()->getWindows()->selectSplitContainer,
        [this](SplitContainer *sc) {
            this->select(sc);
        });

    this->signalHolder_.managedConnect(
        getApp()->getWindows()->scrollToMessageSignal,
        [this](const MessagePtr &message) {
            for (auto &&item : this->items())
            {
                if (auto *sc = dynamic_cast<SplitContainer *>(item.page))
                {
                    for (auto *split : sc->getSplits())
                    {
                        auto type = split->getChannel()->getType();
                        if (type != Channel::Type::TwitchMentions &&
                            type != Channel::Type::TwitchAutomod)
                        {
                            if (split->getChannelView().scrollToMessage(
                                    message))
                            {
                                return;
                            }
                        }
                    }
                }
            }
        });

}

void SplitNotebook::addNotebookActionsToMenu(QMenu *menu)
{
    Notebook::addNotebookActionsToMenu(menu);

    menu->addAction(this->sortTabsAlphabeticallyAction_);
    menu->addAction("Fokus-Ansicht ein/aus", [this] {
        this->toggleFocusMode();
    });

    // Views of the settings - see Export & Import -> Ansichten
    auto *views = menu->addMenu("Ansicht wechseln");
    QObject::connect(views, &QMenu::aboutToShow, views, [this, views] {
        views->clear();
        const auto current = getSettings()->currentSnapshot.getValue();
        const auto saved =
            snapshots::list(getApp()->getPaths().settingsDirectory);
        if (saved.empty())
        {
            views->addAction("Noch keine - unter Export & Import speichern")
                ->setEnabled(false);
            return;
        }
        for (const auto &view : saved)
        {
            auto *action = views->addAction(view.name, [this, name = view.name] {
                snapshots::switchTo(name, this);
            });
            action->setCheckable(true);
            action->setChecked(view.name == current);
        }
    });

    auto *submenu = menu->addMenu("Tab visibility");
    submenu->addAction(this->showAllTabsAction);
    submenu->addAction(this->onlyShowLiveTabsAction);
    submenu->addAction(this->hideAllTabsAction);
}

void SplitNotebook::toggleTabVisibility()
{
    if (this->getShowTabs())
    {
        this->hideAllTabsAction->trigger();
    }
    else
    {
        this->showAllTabsAction->trigger();
    }
}

void SplitNotebook::setFocusMode(bool on)
{
    if (on == this->focusMode_)
    {
        return;
    }
    this->focusMode_ = on;

    this->setCustomButtonsHidden(on);
    this->setHideUnpinnedTabs(on);
    // Their headers, and the focus buttons in their input bars
    this->forEachSplit([](Split *split) {
        split->refreshFocusView();
    });
    getApp()->getWindows()->queueSave();
}

void SplitNotebook::toggleFocusMode()
{
    this->setFocusMode(!this->focusMode_);
}

bool SplitNotebook::isFocusMode() const
{
    return this->focusMode_;
}

void SplitNotebook::showEvent(QShowEvent * /*event*/)
{
    if (auto *page = this->getSelectedPage())
    {
        auto *split = page->getSelectedSplit();
        if (!split)
        {
            split = page->findChild<Split *>();
        }

        if (split)
        {
            split->setFocus(Qt::OtherFocusReason);
        }
    }
}

void SplitNotebook::addCustomButtons()
{
    // settings
    auto *settingsBtn = this->addCustomButton<SvgButton>(SvgButton::Src{
        .dark = ":/buttons/settings-darkMode.svg",
        .light = ":/buttons/settings-lightMode.svg",
    });

    settingsBtn->setPadding({0, 0});

    // This is to ensure you can't lock yourself out of the settings
    if (getApp()->getArgs().safeMode)
    {
        settingsBtn->setVisible(true);
    }
    else
    {
        settingsBtn->setVisible(
            !getSettings()->hidePreferencesButton.getValue());

        getSettings()->hidePreferencesButton.connect(
            [this, settingsBtn](bool hide) {
                auto oldVisibility = settingsBtn->isVisible();
                auto newVisibility = !hide;
                settingsBtn->setVisible(newVisibility);
                if (oldVisibility != newVisibility)
                {
                    this->performLayout();
                }
            },
            this->signalHolder_, false);
    }

    QObject::connect(settingsBtn, &Button::leftClicked, [this] {
        getApp()->getWindows()->showSettingsDialog(this);
    });

    // account
    auto *userBtn = this->addCustomButton<SvgButton>(SvgButton::Src{
        .dark = ":/buttons/account-darkMode.svg",
        .light = ":/buttons/account-lightMode.svg",
    });

    userBtn->setPadding({0, 0});

    userBtn->setVisible(!getSettings()->hideUserButton.getValue());
    getSettings()->hideUserButton.connect(
        [this, userBtn](bool hide) {
            auto oldVisibility = userBtn->isVisible();
            auto newVisibility = !hide;
            userBtn->setVisible(newVisibility);
            if (oldVisibility != newVisibility)
            {
                this->performLayout();
            }
        },
        this->signalHolder_, false);

    QObject::connect(userBtn, &Button::leftClicked, [this, userBtn] {
        getApp()->getWindows()->showAccountSelectPopup(
            this->mapToGlobal(userBtn->rect().bottomRight()));
    });

    // ChattiFlexii: where Chatterino's update button stood, the golden
    // arrow to become a supporter - ChattiFlexii looks for its own updates,
    // see util/UpdateCheck
    auto *supportBtn = this->addCustomButton<PixmapButton>();
    initSupporterButton(
        *supportBtn,
        [this] {
            this->performLayout(false);
        },
        this->signalHolder_);

    // streamer mode
    this->streamerModeIcon_ = this->addCustomButton<PixmapButton>();
    QObject::connect(this->streamerModeIcon_, &Button::leftClicked, [this] {
        getApp()->getWindows()->showSettingsDialog(
            this, SettingsDialogPreference::StreamerMode);
    });
    QObject::connect(getApp()->getStreamerMode(), &IStreamerMode::changed, this,
                     &SplitNotebook::updateStreamerModeIcon);
    this->updateStreamerModeIcon();

    this->performLayout(false);
}

void SplitNotebook::updateStreamerModeIcon()
{
    if (this->streamerModeIcon_ == nullptr)
    {
        return;
    }
    // A duplicate of this code is in Window class
    // That copy handles the TitleBar icon in Window (main window on Windows)
    // This one is the one near splits (on linux and mac or non-main windows on Windows)
    if (getTheme()->isLightTheme())
    {
        this->streamerModeIcon_->setPixmap(
            getResources().buttons.streamerModeEnabledLight);
    }
    else
    {
        this->streamerModeIcon_->setPixmap(
            getResources().buttons.streamerModeEnabledDark);
    }

    auto oldVisibility = this->streamerModeIcon_->isVisible();
    auto newVisibility = getApp()->getStreamerMode()->isEnabled();

    this->streamerModeIcon_->setVisible(newVisibility);

    if (oldVisibility != newVisibility)
    {
        this->performLayout();
    }
}

void SplitNotebook::themeChangedEvent()
{
    this->updateStreamerModeIcon();
}

SplitContainer *SplitNotebook::addPage(bool select)
{
    auto *container = new SplitContainer(this);
    auto *tab = Notebook::addPage(container, QString(), select);
    container->setTab(tab);
    tab->setParent(this);
    return container;
}

SplitContainer *SplitNotebook::getOrAddSelectedPage()
{
    auto *selectedPage = this->getSelectedPage();

    if (selectedPage)
    {
        return dynamic_cast<SplitContainer *>(selectedPage);
    }

    return this->addPage();
}

SplitContainer *SplitNotebook::getSelectedPage()
{
    return dynamic_cast<SplitContainer *>(Notebook::getSelectedPage());
}

void SplitNotebook::select(QWidget *page, bool focusPage)
{
    // If there's a previously selected page, go through its splits and
    // update their "last read message" indicator
    if (auto *selectedPage = this->getSelectedPage())
    {
        if (auto *splitContainer = dynamic_cast<SplitContainer *>(selectedPage))
        {
            for (auto *split : splitContainer->getSplits())
            {
                split->updateLastReadMessage();
            }
        }
    }

    this->Notebook::select(page, focusPage);
}

void SplitNotebook::forEachSplit(const std::function<void(Split *)> &cb)
{
    for (const auto &item : this->items())
    {
        auto *page = dynamic_cast<SplitContainer *>(item.page);
        if (!page)
        {
            continue;
        }
        for (auto *split : page->getSplits())
        {
            cb(split);
        }
    }
}

void SplitNotebook::setLockNotebookLayout(bool value)
{
    Notebook::setLockNotebookLayout(value);
    this->sortTabsAlphabeticallyAction_->setEnabled(!value);
}

}  // namespace chatterino
