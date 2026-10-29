// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "widgets/splits/SplitBanner.hpp"

#include <pajlada/signals/signal.hpp>
#include <pajlada/signals/signalholder.hpp>
#include <QDateTime>
#include <QSet>
#include <QString>

class QLabel;
class QPushButton;
class QShortcut;

namespace chatterino {

class TwitchChannel;

/// ChattiFlexii: what AutoMod holds back in a channel you moderate, one
/// message at a time - who wrote it, why it was held and their last
/// messages in the chat - with Erlauben, Ablehnen, Ablehnen and a timeout,
/// or Ablehnen and a ban. The card goes away by itself after 30
/// seconds and comes back with the next message held back. A filter in its header narrows which it shows;
/// the keys for each button are in their tooltips.
class AutoModBannerWidget : public SplitBanner
{
    Q_OBJECT

public:
    explicit AutoModBannerWidget(QWidget *parent = nullptr);

    void setChannel(TwitchChannel *channel);
    /// The keys for the buttons work wherever in @a host the focus is -
    /// the split, so they work while typing
    void attachShortcuts(QWidget *host);

    /// Emitted whenever this widget becomes shown or hidden
    pajlada::Signals::NoArgSignal visibilityChanged;

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void scaleChangedEvent(float newScale) override;
    /// Puts the card away after its 30 seconds, with the bar under it
    /// running out, and lets held messages run out after a few minutes
    void tickCountdown() override;

private:
    void refresh();
    /// The message shown now, by id - the oldest the filter lets through
    /// that was not skipped
    QString current() const;
    /// @a punish: 0 none, else seconds of timeout, -1 a ban
    void decide(bool allow, int punish);
    void skip();
    void showFilterMenu();

    TwitchChannel *channel_ = nullptr;
    QLabel *messageLabel_ = nullptr;
    QLabel *reasonLabel_ = nullptr;
    QLabel *contextLabel_ = nullptr;
    QPushButton *allowButton_ = nullptr;
    QPushButton *denyButton_ = nullptr;
    QPushButton *timeoutButton_ = nullptr;
    QPushButton *banButton_ = nullptr;
    QPushButton *skipButton_ = nullptr;
    QPushButton *filterButton_ = nullptr;
    QString note_;
    bool noteIsError_ = false;
    QSet<QString> skipped_;
    /// The message on the card and since when, for its 30 seconds
    QString shownId_;
    QDateTime shownSince_;
    /// The latest held back message the banner knew of - a newer one
    /// brings it back after it went away
    QString newestSeen_;

    pajlada::Signals::SignalHolder signalHolder_;
    pajlada::Signals::SignalHolder connections_;
};

}  // namespace chatterino
