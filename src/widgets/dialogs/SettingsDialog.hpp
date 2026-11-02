// SPDX-FileCopyrightText: 2017 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <boost/signals2.hpp>

#include <memory>

#include "widgets/BaseWindow.hpp"

#include <pajlada/settings/setting.hpp>
#include <QFrame>
#include <QHash>
#include <QPoint>
#include <QPushButton>
#include <QStackedLayout>
#include <QStringList>
#include <QVBoxLayout>
#include <QWidget>

#include <functional>

class QLabel;
class QLineEdit;

namespace chatterino {

class SettingsPage;
class SettingsDialogTab;
class ModerationPage;
enum class SettingsTabId;

class PageHeader : public QFrame
{
    Q_OBJECT
};

enum class SettingsDialogPreference {
    NoPreference,
    StreamerMode,
    Accounts,
    ModerationActions,
    About,
    /// ChattiFlexii: the Twitch app login, polls, predictions, points
    TwitchExtras,
};

class SettingsDialog : public BaseWindow
{
    SettingsDialog(QWidget *parent);

public:
    static void showDialog(QWidget *parent,
                           SettingsDialogPreference preferredTab =
                               SettingsDialogPreference::NoPreference);

protected:
    void scaleChangedEvent(float newDpi) override;
    void themeChangedEvent() override;
    void showEvent(QShowEvent *) override;

private:
    std::unique_ptr<boost::signals2::scoped_connection> accountChange_;
    void refresh();
    /// ChattiFlexii: shows or hides "Automatik", depending on who is logged
    /// in - see util/Advanced.hpp
    void refreshAdvanced();

    void initUi();
    SettingsDialogTab *tab(SettingsTabId id);
    void addTabs();
    /// ChattiFlexii: a quiet heading over a block of pages, so it is clear
    /// which are ours and which are Chatterino's
    /// A block's heading in the tab column - @a divided draws a line over
    /// it, setting it off from the block above, and @a color is its own
    QWidget *addSectionLabel(const QString &text, bool divided,
                             const QString &color);
    /// Hides a heading whose pages are all filtered away
    void refreshHeadings();
    /// ChattiFlexii: puts the icons of the look that is on now on the tabs
    void refreshIcons();
    void addTab(std::function<SettingsPage *()> page, const QString &name,
                const QString &iconPath, SettingsTabId id = {},
                Qt::Alignment alignment = Qt::AlignTop);
    void selectTab(SettingsDialogTab *tab, const bool byUser = true);
    void selectTab(SettingsTabId id);
    void filterElements(const QString &query);
    void setElementFilter(const QString &query);
    bool eventFilter(QObject *object, QEvent *event) override;

    void onOkClicked();
    void onCancelClicked();
    void addShortcuts() override;
    void setSearchPlaceholderText();

    struct {
        QWidget *tabContainerContainer{};
        QVBoxLayout *tabContainer{};
        QStackedLayout *pageStack{};
        QPushButton *okButton{};
        QPushButton *cancelButton{};
        QLineEdit *search{};
    } ui_;
    std::vector<SettingsDialogTab *> tabs_;
    /// ChattiFlexii: what each tab shows in either look
    struct TabIcons {
        SettingsDialogTab *tab{};
        QString classic;
        QString modern;
    };
    std::vector<TabIcons> tabIcons_;
    /// ChattiFlexii: each tab by the name it was added with - the one
    /// shown may be translated
    QHash<SettingsDialogTab *, QString> tabKeys_;
    /// ChattiFlexii: how many of them are ours - they come first
    int ownTabs_ = 0;
    QWidget *ownHeading_{};
    QWidget *chatterinoHeading_{};
    SettingsDialogTab *selectedTab_{};
    SettingsDialogTab *lastSelectedByUser_{};
    float dpi_ = 1.0F;

    friend class SettingsDialogTab;
};

}  // namespace chatterino
