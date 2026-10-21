// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "providers/twitch/api/Giphy.hpp"
#include "widgets/BasePopup.hpp"

#include <pajlada/signals/signal.hpp>
#include <pajlada/signals/signalholder.hpp>
#include <QPoint>
#include <QSize>
#include <QString>

#include <memory>
#include <vector>

class QGridLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QTimer;
class QVBoxLayout;
class QWidget;

namespace chatterino {

class Label;
class TwitchChannel;

/// ChattiFlexii: Twitch's GIF picker, behind the GIF button beside the
/// input - laid out like the points window: the channel on top, GIPHY's
/// GIFs as tiles below with a search and favourites. A click sends one
/// through the Twitch app login under Twitch-Extras; Twitch lets Tier 2 and
/// 3 subs send one every 30 seconds.
class GifPopup : public BasePopup
{
    Q_OBJECT

public:
    GifPopup(const std::shared_ptr<TwitchChannel> &channel, QWidget *parent);

    const QString &channelLogin() const
    {
        return this->channelLogin_;
    }

    /// Puts the window just above @a anchor, its right edge with the
    /// anchor's, the way the emote window comes up by its button
    void placeAbove(const QWidget *anchor);

    /// /gif in a channel, by its login - the split it was typed in opens
    /// this window
    static pajlada::Signals::Signal<QString> &requested();

protected:
    void themeChangedEvent() override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void buildHead(QVBoxLayout *layout);
    QWidget *buildLoginPage();
    QWidget *buildGifPage();
    void applyStyles();

    /// The login page until there is a login, the GIFs after
    void showState();
    /// Asks Twitch whether and how GIFs go in this channel, once
    void loadPicker();
    /// The first page of what is asked for now, or the next one
    void loadGifs(bool more);
    void sendGif(const giphy::Gif &gif);
    /// How long until the next GIF may go out, in the line at the bottom
    void showWait();
    /// Says how something went in the line at the bottom
    void say(const QString &text, bool error = false);

    std::weak_ptr<TwitchChannel> channel_;
    QString channelLogin_;
    QString channelId_;
    bool loggedIn_ = false;

    QLabel *avatar_{};
    Label *name_{};
    QLabel *details_{};
    QStackedWidget *pages_{};
    QLabel *status_{};
    std::vector<QPushButton *> quietButtons_;
    std::vector<QPushButton *> accentButtons_;

    QLineEdit *search_{};
    QPushButton *trending_{};
    QPushButton *favorites_{};
    QGridLayout *grid_{};
    QLabel *empty_{};
    QPushButton *more_{};
    QTimer *delay_{};
    QTimer *waitTimer_{};
    QString key_;
    QString rating_;
    bool pickerLoading_ = false;
    int count_ = 0;
    int offset_ = 0;
    /// Counts up with every new request, so a late answer to an old one is
    /// thrown away
    int request_ = 0;

    /// The size and place it came up with
    QSize shownSize_;
    QPoint shownPos_;

    pajlada::Signals::SignalHolder connections_;
};

}  // namespace chatterino
