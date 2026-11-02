// SPDX-FileCopyrightText: 2017 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "widgets/BaseWidget.hpp"
#include "widgets/splits/HeaderParts.hpp"
#include "widgets/TooltipWidget.hpp"

#include <boost/signals2.hpp>
#include <pajlada/settings/setting.hpp>
#include <pajlada/signals/connection.hpp>
#include <pajlada/signals/signalholder.hpp>
#include <QElapsedTimer>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QMenu>
#include <QPoint>

#include <memory>
#include <vector>

namespace chatterino {

class SvgButton;
class ClearChatButton;
class DrawnButton;
class HeaderPicture;
class ActivityGraph;
class HeaderTitle;
class LabelButton;
class Label;
class Split;

class SplitHeader final : public BaseWidget
{
    Q_OBJECT

public:
    explicit SplitHeader(Split *split);

    void setAddButtonVisible(bool value);

    void updateChannelText();
    /// ChattiFlexii: the numbers the title bar shows beside the stream's
    /// own - only those switched on, and only where they can be had
    headerparts::Extras channelNumbers(TwitchChannel *channel) const;
    /// Titelleiste: how wide each part is drawn and how much
    /// room stands between them
    void applyPartWidths(int button, int addButton, float scale);
    void updateIcons();
    void updatePinButton();
    /// ChattiFlexii: the poll button, shown while a vote is running
    void updateVoteButton();
    /// ChattiFlexii: the hype train button, shown while one runs
    void updateHypeButton();
    void updateGoalButton();
    // Invoked when SplitHeader should update anything refering to a TwitchChannel's mode
    // has changed (e.g. sub mode toggled)
    void updateRoomModes();

protected:
    void scaleChangedEvent(float scale) override;
    void themeChangedEvent() override;

    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    void enterEvent(QEnterEvent *event) override;
#else
    void enterEvent(QEvent *event) override;
#endif
    void leaveEvent(QEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void initializeLayout();
    /// Hands the curve its share of the room beside the title - by default
    /// half of what the title does not need, so a short title does not
    /// float in a wide gap
    void fitActivity();
    /// Titelleiste: puts the parts in the order asked for
    void arrangeParts();
    /// The widget standing for @a part, for the ones that are a single
    /// button - nullptr for the rest
    QWidget *buttonFor(headerparts::Part part) const;
    /// ChattiFlexii: whether @a pos, in the bar's own coordinates, lies
    /// over the block the title stands in - the pictures belong to it. The
    /// preview of the stream shows there and nowhere else.
    bool overTitleArea(QPoint pos) const;
    void showChannelTooltip();
    void hideChannelTooltip();
    /// ChattiFlexii: puts the buttons that are shown into the two rows,
    /// leaving out the ones that are not - a pin button that is away must
    /// not keep a place in the grid
    void fillButtonGrid();
    /// ChattiFlexii: how tall the bar and the parts that stand over both
    /// of its lines are - see Aussehen -> Chat -> „Titelleiste in zwei
    /// Zeilen“
    void applyHeights(float scale);
    std::unique_ptr<QMenu> createMainMenu();
    std::unique_ptr<QMenu> createChatModeMenu();

    /**
     * @brief   Reset the thumbnail data and timer so a new
     *          thumbnail can be fetched
     **/
    void resetThumbnail();

    void handleChannelChanged();
    /// Look -> Splits: the channel's picture, the cover of what it streams
    /// and
    /// the activity curve, as far as they are switched on
    void updatePictures();

    Split *const split_{};
    QString tooltipText_{};
    TooltipWidget *const tooltipWidget_{};
    bool isLive_{false};
    QString thumbnail_;
    QElapsedTimer lastThumbnail_;
    std::chrono::steady_clock::time_point lastReloadedChannelEmotes_;
    std::chrono::steady_clock::time_point lastReloadedSubEmotes_;

    // ui
    DrawnButton *dropdownButton_{};
    HeaderTitle *titleLabel_{};
    /// ChattiFlexii: the second line, where the numbers stand
    HeaderTitle *statsLabel_{};
    /// Both lines together, which is what stands in the bar as the title
    QWidget *titleBox_{};
    /// Whether this channel's bar has a second line at all - only the ones
    /// that have numbers to show do
    bool twoRows_{false};

    LabelButton *modeButton_{};
    QAction *modeActionSetEmote{};
    QAction *modeActionSetSub{};
    QAction *modeActionSetSlow{};
    QAction *modeActionSetR9k{};
    QAction *modeActionSetFollowers{};

    SvgButton *pinButton_{};
    SvgButton *voteButton_{};
    SvgButton *hypeButton_{};
    /// ChattiFlexii: brings back the channel's goals, while it has some
    SvgButton *goalButton_{};

    SvgButton *moderationButton_{};
    SvgButton *chattersButton_{};
    SvgButton *trackerButton_{};
    /// ChattiFlexii: unban requests, mod log, title and category - a menu
    SvgButton *modToolsButton_{};
    /// ChattiFlexii: the bin of the input bar, here where the split is only
    /// to read and has no input bar - see Split::setDisplayOnly
    ClearChatButton *clearButton_{};
    DrawnButton *addButton_{};
    /// Whether this split is the one the plus belongs to
    bool addButtonWanted_{false};
    /// The bit of room after the title, which goes wherever it goes
    BaseWidget *titleSpace_{};
    QHBoxLayout *partsLayout_{};
    /// ChattiFlexii: the small buttons in two rows, where the bar has two
    /// lines - see Titelleiste
    QWidget *buttonGrid_{};
    QGridLayout *buttonGridLayout_{};

    HeaderPicture *channelPicture_{};
    HeaderPicture *coverPicture_{};
    /// ChattiFlexii: asks Twitch where the picture of @a gameId lies and
    /// puts it beside the channel's own
    void fetchCover(const QString &gameId);
    /// ChattiFlexii: the window that asks whom a shoutout or a raid is for
    void openTargetWindow(bool raid);
    void loadCover(const QString &gameId, const QString &url);
    /// Lets the next look around try again after a try came to nothing
    void forgetCover(const QString &gameId);
    ActivityGraph *activity_{};
    /// Whose picture and which cover are shown, or being loaded
    QString pictureLogin_;
    QString coverGameId_;
    /// ChattiFlexii: which game a click on the cover, or on the category
    /// in the title, opens on Steam
    QString coverGame_;
    QString titleGame_;

    // states
    QPoint dragStart_{};
    bool dragging_{false};
    /// ChattiFlexii: where a click on the channel's picture began
    QPoint pictureClickStart_;
    /// ChattiFlexii: where a click on the category began
    QPoint gameClickStart_;
    bool doubleClicked_{false};
    bool menuVisible_{false};

    // managedConnections_ contains connections for signals that are not managed by us
    // and don't change when the parent Split changes its underlying channel
    pajlada::Signals::SignalHolder managedConnections_;
    pajlada::Signals::SignalHolder channelConnections_;
    std::vector<boost::signals2::scoped_connection> bSignals_;

public Q_SLOTS:
    void reloadChannelEmotes();
    void reloadSubscriberEmotes();
    void reconnect();
};

}  // namespace chatterino
