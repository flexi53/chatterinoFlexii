// SPDX-FileCopyrightText: 2016 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "common/Aliases.hpp"
#include "common/Channel.hpp"
#include "widgets/BaseWidget.hpp"
#include "widgets/splits/SplitCommon.hpp"

#include <boost/signals2.hpp>
#include <pajlada/signals/signalholder.hpp>
#include <QFont>
#include <QPointer>
#include <QShortcut>
#include <QVBoxLayout>
#include <QWidget>

namespace chatterino {

class ChannelView;
class SplitHeader;
class SplitInput;
class SplitContainer;
class SplitOverlay;
class PinnedMessageWidget;
class VoteBannerWidget;
class HypeTrainBannerWidget;
class RaidBannerWidget;
class AutoModBannerWidget;
class AdBannerWidget;
class GoalBannerWidget;
class SelectChannelDialog;
class OverlayWindow;

// Each ChatWidget consists of three sub-elements that handle their own part of
// the chat widget: ChatWidgetHeader
//   - Responsible for rendering which channel the ChatWidget is in, and the
//   menu in the top-left of
//     the chat widget
// ChatWidgetView
//   - Responsible for rendering all chat messages, and the scrollbar
// ChatWidgetInput
//   - Responsible for rendering and handling user text input
//
// Each sub-element has a reference to the parent Chat Widget
class Split : public BaseWidget
{
    friend class SplitInput;

    Q_OBJECT

public:
    explicit Split(QWidget *parent);

    ~Split() override;

    pajlada::Signals::NoArgSignal channelChanged;
    pajlada::Signals::NoArgSignal focused;
    pajlada::Signals::NoArgSignal focusLost;

    ChannelView &getChannelView();
    SplitInput &getInput();
    [[nodiscard]] PinnedMessageWidget *getPinnedBanner() const;
    /// ChattiFlexii: the poll or prediction banner under the header
    [[nodiscard]] VoteBannerWidget *getVoteBanner() const;
    /// ChattiFlexii: the hype train banner under the header
    [[nodiscard]] HypeTrainBannerWidget *getHypeBanner() const;
    [[nodiscard]] GoalBannerWidget *getGoalBanner() const;

    IndirectChannel getIndirectChannel();
    ChannelPtr getChannel() const;
    void setChannel(IndirectChannel newChannel);

    void setFilters(const QList<QUuid> ids);
    QList<QUuid> getFilters() const;

    void setModerationMode(bool value);
    bool getModerationMode() const;

    /// ChattiFlexii: whether this split draws the activity curve in its
    /// header. Off where it has nothing to say - the mentions tab counts
    /// what happens in a dozen channels at once.
    void setShowActivity(bool value);
    bool getShowActivity() const;

    /// ChattiFlexii: a split only to read - no input bar, and the bin for
    /// emptying it stands in the header instead. For the mentions and
    /// the like, where nothing is ever written.
    void setDisplayOnly(bool value);
    bool getDisplayOnly() const;

    std::optional<bool> checkSpellingOverride() const;
    void setCheckSpellingOverride(std::optional<bool> override);

    void insertTextToInput(const QString &text);

    void showChangeChannelPopup(const char *dialogTitle, bool empty,
                                std::function<void(bool)> callback);
    void updateGifEmotes();
    void updateLastReadMessage();
    void setIsTopRightSplit(bool value);

    void drag();

    bool isInContainer() const;

    void setContainer(SplitContainer *container);

    void setInputReply(const MessagePtr &reply);

    // This is called on window focus lost
    void unpause();

    OverlayWindow *overlayWindow();

    static pajlada::Signals::Signal<Qt::KeyboardModifiers>
        modifierStatusChanged;
    static Qt::KeyboardModifiers modifierStatus;

    enum class Action {
        RefreshTab,
        ResetMouseStatus,
        AppendNewSplit,
        Delete,

        SelectSplitLeft,
        SelectSplitRight,
        SelectSplitAbove,
        SelectSplitBelow,
    };

    pajlada::Signals::Signal<Action> actionRequested;
    pajlada::Signals::Signal<ChannelPtr> openSplitRequested;

    pajlada::Signals::Signal<SplitDirection, Split *> insertSplitRequested;

protected:
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void enterEvent(QEnterEvent * /*event*/) override;
    void leaveEvent(QEvent *event) override;

    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void channelNameUpdated(const QString &newChannelName);
    void handleModifiers(Qt::KeyboardModifiers modifiers);
    void updateInputPlaceholder();
    void addShortcuts() override;

    /**
     * @brief Opens a Twitch channel's stream in your default browser's player (opens a formatted link)
     */
    void openChannelInBrowserPlayer(ChannelPtr channel);
    /**
     * @brief Opens a Twitch channel's stream in streamlink (if the stream's live, and streamlink's installed)
     */
    void openChannelInStreamlink(const QString channelName);
    /**
     * @brief Opens a Twitch channel's stream in your custom player (if the stream's live, and the custom player protocol's set)
     */
    void openChannelInCustomPlayer(QString channelName);
    /**
     * @brief Opens a Twitch channel's chat in a new tab
     */
    void joinChannelInNewTab(const ChannelPtr &channel);

    /**
     * @brief Refresh moderation mode layouts/buttons
     *
     * Should be called after after the moderation mode is changed or
     * moderation actions have been changed
     **/
    void refreshModerationMode();

    IndirectChannel channel_;

    bool moderationMode_{};
    /// ChattiFlexii: see setShowActivity - on, as the curve was
    bool showActivity_{true};
    /// ChattiFlexii: see setDisplayOnly
    bool displayOnly_{};
    bool isTopRightSplit_{};

    bool isMouseOver_{};
    bool isDragging_{};

    QVBoxLayout *const vbox_;
    SplitHeader *const header_;
    PinnedMessageWidget *const pinnedBanner_;
    VoteBannerWidget *const voteBanner_;
    HypeTrainBannerWidget *const hypeBanner_;
    RaidBannerWidget *const raidBanner_;
    AutoModBannerWidget *const autoModBanner_;
    AdBannerWidget *const adBanner_;
    GoalBannerWidget *const goalBanner_;
    ChannelView *const view_;
    SplitInput *const input_;
    SplitOverlay *const overlay_;
    /// Look -> Splits: the border around the split being typed in
    QWidget *activeFrame_{};
    bool inputFocused_{};
    void refreshActiveFrame();
    bool eventFilter(QObject *watched, QEvent *event) override;
    /// ChattiFlexii: how much room the banners lying on the chat leave at
    /// the sides - the chat is seen there, and the scrollbar stays clear
    void layoutBanners();

    QPointer<OverlayWindow> overlayWindow_;

    QPointer<SelectChannelDialog> selectChannelDialog_;

    pajlada::Signals::Connection channelIDChangedConnection_;
    pajlada::Signals::Connection usermodeChangedConnection_;
    pajlada::Signals::Connection roomModeChangedConnection_;

    pajlada::Signals::Connection indirectChannelChangedConnection_;

    // This signal-holder is cleared whenever this split changes the underlying channel
    pajlada::Signals::SignalHolder channelSignalHolder_;

    pajlada::Signals::SignalHolder signalHolder_;
    /// ChattiFlexii: holds the banners at the top of the chat view
    QVBoxLayout *bannerBox_{};
    std::vector<boost::signals2::scoped_connection> bSignals_;

public Q_SLOTS:
    void addSibling();
    void deleteFromContainer();
    void changeChannel();
    void explainMoving();
    void explainSplitting();
    void popup();
    void showOverlayWindow();
    void clear();

    /// Hides the header while the window shows only the chats, and brings
    /// the focus button in the input bar up to date - see
    /// SplitNotebook::setFocusMode
    void refreshFocusView();
    void openInBrowser();
    /// Titelleiste: the channel on twitchtracker.com. Twitch only -
    /// the site knows nothing of Kick.
    void openTrackerInBrowser();
    void openModViewInBrowser();
    void openWhispersInBrowser();
    void openBrowserPlayer();
    void openInStreamlink();
    void openWithCustomScheme();
    void setFiltersDialog();
    void showSearch(bool singleChannel);
    void openChatterList();
    void openSubPage();
    void reconnect();
    void togglePinnedBanner();
};

}  // namespace chatterino

QDebug operator<<(QDebug dbg, const chatterino::Split &split);
QDebug operator<<(QDebug dbg, const chatterino::Split *split);
