// SPDX-FileCopyrightText: 2017 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <pajlada/signals/scoped-connection.hpp>

#include <optional>

#include "messages/Message.hpp"
#include "providers/twitch/api/ModGql.hpp"
#include "widgets/BaseWidget.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPaintEvent>
#include <QPointer>
#include <QPropertyAnimation>
#include <QStringList>
#include <QTextEdit>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <chrono>
#include <optional>
#include <utility>
#include <vector>

#include <memory>

namespace chatterino {

class Split;
class EmotePopup;
class TwitchActionsPopup;
class GifPopup;
class InputCompletionPopup;
class InputHighlighter;
class MessageView;
class LabelButton;
class FocusButton;
class FollowBrowserButton;
class SavedButton;
class ClearChatButton;
class ResizingTextEdit;
class ChannelView;
class SvgButton;
class SpellCheckHighlighter;
enum class CompletionKind;

class AlertMuteButton;
class AutoMessageButton;
class TwitchActionsButton;
class BadgeButton;
class SubBadgeButton;
class WatchStreakButton;
class SendWaitBar;

class SplitInput : public BaseWidget
{
    Q_OBJECT

public:
    /// ChattiFlexii: where the box with the suggestions goes. It stands
    /// over the input at @a input, is @a popup big, and has to stay on the
    /// screen covering @a screen - where there is no room above it goes
    /// under the input instead. Full screen is where this showed: the box
    /// went past the top edge and ended up at the very top of the screen,
    /// which there is the top of the window.
    static QPoint completionPlace(QRect input, QSize popup, QRect screen);

    SplitInput(Split *_chatWidget, bool enableInlineReplying = true);
    SplitInput(QWidget *parent, Split *_chatWidget, ChannelView *_channelView,
               bool enableInlineReplying = true);

    bool hasSelection() const;
    void clearSelection() const;

    bool isEditFirstWord() const;
    QString getInputText() const;
    void insertText(const QString &text);

    void setReply(MessagePtr target);
    void setPlaceholderText(const QString &text);

    /// The focus button shows whether its window shows only the chats
    void refreshFocusButton();

    /**
     * @brief Hide the widget
     *
     * This is a no-op if the SplitInput is already hidden
     **/
    void hide();

    /**
     * @brief Show the widget
     *
     * This is a no-op if the SplitInput is already shown
     **/
    void show();

    /**
     * @brief Returns the hidden or shown state of the SplitInput
     *
     * Hidden in this context means "has 0 height", meaning it won't be visible
     * but Qt still treats the widget as "technically visible" so we receive events
     * as if the widget is visible
     **/
    bool isHidden() const;

    /**
     * @brief Sets the text of this input
     *
     * This method should only be used in tests
     */
    void setInputText(const QString &newInputText);

    /**
     * @brief Sets a formatted time to sendWaitStatus
     *
     * This method is used to update the text of the timeout and slow mode timer
     */
    void setSendWaitStatus(const QString &text) const;

    /// ChattiFlexii: lets the bar under the input run out over @a remaining
    /// of a wait that was @a total long; nothing hides it
    void setSendWait(
        std::optional<std::pair<std::chrono::milliseconds,
                                std::chrono::milliseconds>> wait) const;

    void triggerSelfMessageReceived();

    std::optional<bool> checkSpellingOverride() const;
    void setCheckSpellingOverride(std::optional<bool> override);

    pajlada::Signals::Signal<const QString &> textChanged;
    pajlada::Signals::NoArgSignal selectionChanged;

protected:
    void scaleChangedEvent(float scale_) override;
    void themeChangedEvent() override;

    void paintEvent(QPaintEvent * /*event*/) override;
    void resizeEvent(QResizeEvent * /*event*/) override;

    void mousePressEvent(QMouseEvent *event) override;

    virtual void giveFocus(Qt::FocusReason reason);

    QString handleSendMessage(const std::vector<QString> &arguments);
    void postMessageSend(const QString &message,
                         const std::vector<QString> &arguments);

    /// Clears the input box, clears reply target if inline replies are enabled
    void clearInput();

    void addShortcuts() override;
    void initLayout();
    bool eventFilter(QObject *obj, QEvent *event) override;
    void installTextEditEvents();
    void onCursorPositionChanged();
    void onTextChanged();
    void updateEmoteButton();
    void updateCompletionPopup();
    /// @a takesEnter says whether Enter may pick what is selected - false
    /// for the box that opens on a plain word. Even where it is true,
    /// "Eingabetaste sendet immer" leaves Enter to the message.
    void showCompletionPopup(const QString &text, CompletionKind kind,
                             bool takesEnter = true);
    void hideCompletionPopup();
    void insertCompletionText(const QString &input_) const;
    void openEmotePopup();
    /// The window behind the points beside the input, for this split's
    /// channel
    void openTwitchActions();
    /// Twitch's GIF picker for this split's channel
    void openGifs();
    /// Shows the moderation assistant button only where the user moderates
    /// ChattiFlexii: which buttons the input bar shows - see the Buttons
    /// page in the settings
    void updateInputButtons();
    /// ChattiFlexii: whether you may make clips in this split's channel -
    /// the button goes where the channel allows only subs or followers of
    /// some time and you are not one
    void checkClipAccess();
    void showClipAccess(bool allowed, const QString &why);
    QString clipCheckedFor_;
    QString clipBlockedWhy_;
    bool clipAllowed_ = true;
    /// ... and GIFs: only for Tier 2 and 3 subs, with the Twitch app login,
    /// where the channel takes them
    void checkGifAccess();
    /// Whether the channel gives drops, and whether one of yours is done
    void checkDrops();
    void showDrops();
    QString dropsCheckedFor_;
    QString dropsLogin_;
    QStringList dropCampaigns_;
    std::vector<modgql::Drop> dropOffered_;
    bool dropReady_ = false;
    QTimer dropsTimer_;
    QString gifCheckedFor_;
    bool gifAllowed_ = false;
    /// Asked again once it is known whether you are a mod or a sub there
    pajlada::Signals::SignalHolder clipConnections_;
    /// ChattiFlexii: puts the buttons in the row in the saved order
    void arrangeButtons();
    void updateModAssistButton();
    void clearReplyTarget();

    void updateCancelReplyButton();

    // scaledMaxHeight returns the height in pixels that this widget can grow to
    // This does not take hidden into account, so callers must take hidden into account themselves
    int scaledMaxHeight() const;

    // Returns true if the channel this input is connected to is a Twitch channel,
    // the user's setting is set to Prevent, and the given text goes beyond the Twitch message length limit
    bool shouldPreventInput(const QString &text) const;

    int marginForTheme() const;

    void applyOuterMargin();

    int replyMessageWidth() const;

    Split *const split_;
    ChannelView *const channelView_;
    QPointer<EmotePopup> emotePopup_;
    QPointer<TwitchActionsPopup> twitchActionsPopup_;
    QPointer<GifPopup> gifPopup_;
    /// Follows the moderator status of the current channel
    std::optional<pajlada::Signals::ScopedConnection> modStateConnection_;
    QPointer<InputCompletionPopup> inputCompletionPopup_;
    /// ChattiFlexii: whether the box showing now wants the Enter key
    bool completionTakesEnter_ = true;

    struct {
        // vbox for all components
        QVBoxLayout *vbox;

        // reply widgets
        QWidget *replyWrapper;
        QVBoxLayout *replyVbox;
        QHBoxLayout *replyHbox;
        MessageView *replyMessage;
        QLabel *replyLabel;
        SvgButton *cancelReplyButton;

        // input widgets
        QWidget *inputWrapper;
        QHBoxLayout *inputHbox;
        ResizingTextEdit *textEdit;
        QLabel *textEditLength;
        LabelButton *sendButton;
        QLabel *sendWaitStatus;
        /// ChattiFlexii: the bar running out under the input
        SendWaitBar *sendWaitBar;
        SvgButton *emoteButton;
        SvgButton *modAssistButton;
        /// ChattiFlexii: silences the alert windows
        AlertMuteButton *alertMuteButton;
        /// ChattiFlexii: Autonachrichten on or off in this channel
        AutoMessageButton *autoMessageButton;
        TwitchActionsButton *twitchActionsButton;
        SvgButton *gifButton;
        BadgeButton *badgeButton;
        SubBadgeButton *subBadgeButton;
        WatchStreakButton *watchStreakButton;
        /// ChattiFlexii: clips the stream from the chat window
        SvgButton *clipButton;
        SvgButton *dropsButton;
        FocusButton *focusButton;
        /// ChattiFlexii: switches "dem Browser folgen" for everything
        FollowBrowserButton *followButton;
        SavedButton *savedButton;
        ClearChatButton *clearButton;
        /// ChattiFlexii: the row they stand in, rearranged when their order
        /// changes
        QHBoxLayout *buttonRow = nullptr;
    } ui_;

    MessagePtr replyTarget_ = nullptr;
    bool enableInlineReplying_;

    pajlada::Signals::SignalHolder managedConnections_;
    QStringList prevMsg_;
    QString currMsg_;
    int prevIndex_ = 0;

    // Hidden denotes whether this split input should be hidden or not
    // This is used instead of the regular QWidget::hide/show because
    // focus events don't work as expected, so instead we use this bool and
    // set the height of the split input to 0 if we're supposed to be hidden instead
    bool hidden{false};

    /// Updates the text edit palette using the current theme
    /// and current "backgroundColor" property
    void updateTextEditPalette();

    // the background color defines the current background color of this split input
    // instead of reading straight from the theme, we store a property here
    // to be used by a property to be able to pulse a highlight color on demand
    Q_PROPERTY(
        QColor backgroundColor READ backgroundColor WRITE setBackgroundColor);

    QColor backgroundColor_{"#000000"};
    QColor backgroundColor() const;
    void setBackgroundColor(QColor newColor);

    QPropertyAnimation backgroundColorAnimation;

    std::optional<bool> checkSpellingOverride_;
    bool shouldCheckSpelling() const;
    void checkSpellingChanged();

    InputHighlighter *inputHighlighter = nullptr;

    void updateFonts();

private Q_SLOTS:
    void editTextChanged();

    friend class Split;
    friend class ReplyThreadPopup;
};

}  // namespace chatterino
