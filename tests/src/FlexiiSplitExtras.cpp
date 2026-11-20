// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

// Tests for the two small things around a split: the activity curve in its
// header - how far back it reaches and where it marks a change of what the
// channel streams - and the bar under the input that runs out while the
// channel makes you wait. Kept apart from Flexii.cpp as a widget needs an
// application with a theme.

#include "common/Channel.hpp"
#include "common/SecretBox.hpp"
#include "common/WindowDescriptors.hpp"
#include "controllers/activity/ActivityMarks.hpp"
#include "controllers/automessages/AutoMessages.hpp"
#include "controllers/badgealerts/BadgeAlerts.hpp"
#include "controllers/banners/BannerChannels.hpp"
#include "controllers/completion/strategies/ModAwareCommandStrategy.hpp"
#include "controllers/moderation/AlertMute.hpp"
#include "controllers/moderation/HiddenUsers.hpp"
#include "controllers/moderation/ModChanges.hpp"
#include "controllers/moderation/ModerationAssistant.hpp"
#include "controllers/moderation/ModHighlights.hpp"
#include "controllers/moderation/SharedChatActions.hpp"
#include "controllers/people/WatchedPeople.hpp"
#include "controllers/saved/SavedMessages.hpp"
#include "controllers/twitch/ChannelNumbers.hpp"
#include "controllers/userdata/UserNotes.hpp"
#include "messages/BadgeOrder.hpp"
#include "messages/Message.hpp"
#include "messages/MessageBuilder.hpp"
#include "mocks/BaseApplication.hpp"
#include "providers/hallofbadges/HallOfBadges.hpp"
#include "providers/twitch/TitleHistory.hpp"
#include "providers/twitch/TwitchWebBadges.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "singletons/WindowManager.hpp"
#include "Test.hpp"
#include "util/Advanced.hpp"
#include "util/AppIcon.hpp"
#include "util/Helpers.hpp"
#include "util/MentionFlash.hpp"
#include "util/ProfileSetup.hpp"
#include "util/QMagicEnumTagged.hpp"
#include "util/SavedOrder.hpp"
#include "util/UiStyle.hpp"
#include "widgets/buttons/BadgeButton.hpp"
#include "widgets/dialogs/WarnDialog.hpp"
#include "widgets/helper/ActiveBorder.hpp"
#include "widgets/helper/NotebookTab.hpp"
#include "widgets/listview/GenericListModel.hpp"
#include "widgets/listview/GenericListView.hpp"
#include "widgets/splits/HeaderParts.hpp"
#include "widgets/splits/InputButtons.hpp"
#include "widgets/splits/SendWaitBar.hpp"
#include "widgets/splits/SplitBanner.hpp"
#include "widgets/splits/SplitContainer.hpp"
#include "widgets/splits/SplitHeaderExtras.hpp"
#include "widgets/splits/SplitInput.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

using namespace chatterino;

namespace {

class MockApplication : public mock::BaseApplication
{
public:
    MockApplication()
        : windowManager(this->args, this->paths_, this->settings, this->theme,
                        this->fonts)
    {
    }

    WindowManager *getWindows() override
    {
        return &this->windowManager;
    }

    WindowManager windowManager;
};

class FlexiiActivityGraphFixture : public ::testing::Test
{
protected:
    FlexiiActivityGraphFixture()
        : channel(std::make_shared<Channel>("test", Channel::Type::Twitch))
    {
        // A clock the test moves on itself, so a stream of hours passes in
        // a moment
        this->graph.setClock([this] {
            return this->clock;
        });
        this->graph.setChannel(this->channel);
    }

    /// One message from a chatter, as the curve counts them. Not logged -
    /// there is no chat logger in a mock application.
    void chat(MessageFlags flags = {})
    {
        MessageBuilder builder;
        builder.message().messageText = "hey";
        builder.message().flags = flags;
        builder.message().flags.set(MessageFlag::DoNotLog);
        this->channel->addMessage(builder.release(), MessageContext::Original);
    }

    /// Lets @a seconds pass
    void pass(int seconds)
    {
        this->clock = this->clock.addSecs(seconds);
        this->graph.catchUp();
    }

    MockApplication app;
    QDateTime clock{QDateTime::currentDateTimeUtc()};
    ChannelPtr channel;
    ActivityGraph graph{nullptr};
};

}  // namespace

TEST_F(FlexiiActivityGraphFixture, WithoutAStreamItCoversTheLastQuarterHour)
{
    EXPECT_TRUE(this->graph.description().contains("letzten 15 Minuten"))
        << this->graph.description().toStdString();
}

TEST_F(FlexiiActivityGraphFixture, WhatPeopleWriteIsCounted)
{
    this->chat();
    this->chat();
    EXPECT_TRUE(this->graph.description().contains("2 Nachrichten"));

    // A message the app itself writes is not chat
    this->chat(MessageFlags{MessageFlag::System});
    EXPECT_TRUE(this->graph.description().contains("2 Nachrichten"));
}

TEST_F(FlexiiActivityGraphFixture, ItFollowsTheStreamFromWhenItWentLive)
{
    this->graph.followStream("42", this->clock.addSecs(-3 * 3600));

    const auto text = this->graph.description();
    EXPECT_TRUE(text.contains("seit Streamstart")) << text.toStdString();
    EXPECT_TRUE(text.contains("3 Std.")) << text.toStdString();
    // Three hours get a tick every half hour
    EXPECT_TRUE(text.contains("je 30 Min.")) << text.toStdString();
}

TEST_F(FlexiiActivityGraphFixture, WhatHappenedBeforeTheChannelWasOpenIsSaid)
{
    this->graph.followStream("42", this->clock.addSecs(-2 * 3600));
    EXPECT_TRUE(this->graph.description().contains("Vor dem Öffnen des Kanals"))
        << this->graph.description().toStdString();
}

TEST_F(FlexiiActivityGraphFixture, ANewStreamLetsGoOfWhatCameBefore)
{
    this->graph.followStream("42", this->clock.addSecs(-3600));
    this->chat();
    this->chat();
    this->pass(300);
    ASSERT_TRUE(this->graph.description().contains("2 Nachrichten"));

    // A stream of its own: what belonged to the last one is let go of
    this->graph.followStream("43", this->clock);
    EXPECT_TRUE(this->graph.description().contains("0 Nachrichten"))
        << this->graph.description().toStdString();
}

TEST_F(FlexiiActivityGraphFixture, ATabThatWasOpenBeforeKeepsWhatItCounted)
{
    // The tab was already open, so the chat before the stream is counted
    // too - but it belongs to no stream
    this->chat();
    this->pass(600);
    const auto wentLive = this->clock;

    // Five minutes into the stream it is noticed
    this->pass(300);
    this->chat();
    this->chat();
    this->graph.followStream("42", wentLive);

    const auto text = this->graph.description();
    // The two since it went live, not the one from before
    EXPECT_TRUE(text.contains("2 Nachrichten")) << text.toStdString();
    // Nothing is missing, so nothing is said about it
    EXPECT_FALSE(text.contains("Vor dem Öffnen des Kanals"))
        << text.toStdString();
}

TEST_F(FlexiiActivityGraphFixture, AStreamEndingBringsBackTheQuarterHour)
{
    this->graph.followStream("42", this->clock.addSecs(-3600));
    ASSERT_TRUE(this->graph.description().contains("seit Streamstart"));

    this->graph.unfollowStream();
    EXPECT_TRUE(this->graph.description().contains("letzten 15 Minuten"));
}

TEST_F(FlexiiActivityGraphFixture, TheFirstCategoryIsNotAChange)
{
    // A stream starting is not a change from something else - it gets no
    // upright line, and the curve holds one stretch, not two
    this->graph.noteCategory("Just Chatting");
    const auto stretches = this->graph.stretches();
    ASSERT_EQ(stretches.size(), 1u);
    EXPECT_EQ(stretches.at(0).what, "Just Chatting");
    // but it is said what is running, once
    EXPECT_EQ(this->graph.description().count("Just Chatting"), 1);
}

TEST_F(FlexiiActivityGraphFixture, EveryChangeOfCategoryIsKeptWithItsTime)
{
    this->graph.followStream("42", this->clock.addSecs(-4 * 3600));

    this->graph.noteCategory("Just Chatting");
    this->pass(3600);
    this->graph.noteCategory("Valorant");
    const auto valorantAt = this->clock.toLocalTime().toString("HH:mm");
    this->pass(3600);
    this->graph.noteCategory("Fortnite");
    const auto fortniteAt = this->clock.toLocalTime().toString("HH:mm");
    this->pass(600);

    const auto text = this->graph.description();
    EXPECT_TRUE(text.contains(valorantAt + " - " + fortniteAt +
                              " Uhr: Valorant (1 Std. 0 Min.)"))
        << text.toStdString();
    EXPECT_TRUE(text.contains(fortniteAt + " - ")) << text.toStdString();
    EXPECT_TRUE(text.contains("Uhr: Fortnite")) << text.toStdString();

    // Three stretches, in the order they ran
    const auto stretches = this->graph.stretches();
    ASSERT_EQ(stretches.size(), 3u);
    EXPECT_EQ(stretches.at(0).what, "Just Chatting");
    EXPECT_EQ(stretches.at(1).what, "Valorant");
    EXPECT_EQ(stretches.at(2).what, "Fortnite");
    EXPECT_EQ(stretches.at(1).from.secsTo(stretches.at(1).to), 3600);

    // The same category again is no change
    this->graph.noteCategory("Fortnite");
    EXPECT_EQ(text.count("Fortnite"), 1);
}

TEST_F(FlexiiActivityGraphFixture, AChangeBeforeTheCurveStartsIsNotListed)
{
    this->graph.noteCategory("Just Chatting");
    this->graph.noteCategory("Valorant");
    ASSERT_TRUE(this->graph.description().contains("Valorant"));

    // Without a stream the curve only covers the last quarter hour. What
    // ran before it began is gone; Valorant ran the whole way and is
    // named once, as one stretch - the change itself is not shown.
    this->pass(20 * 60);
    const auto text = this->graph.description();
    EXPECT_FALSE(text.contains("Just Chatting")) << text.toStdString();
    const auto stretches = this->graph.stretches();
    ASSERT_EQ(stretches.size(), 1u);
    EXPECT_EQ(stretches.at(0).what, "Valorant");
}

TEST_F(FlexiiActivityGraphFixture, ALongStreamDoesNotKeepEverything)
{
    this->graph.followStream("42", this->clock);
    this->chat();

    // More than a day later the oldest counts have been let go of, and
    // nothing falls over
    this->pass(26 * 3600);
    this->chat();
    EXPECT_TRUE(this->graph.description().contains("1 Nachrichten"))
        << this->graph.description().toStdString();
}

TEST_F(FlexiiActivityGraphFixture, ATickEveryFewMinutesAtMost)
{
    // A stream that just started is still drawn over five minutes, so the
    // scale does not jump about
    this->graph.followStream("42", this->clock.addSecs(-30));
    EXPECT_TRUE(this->graph.description().contains("je 1 Min."))
        << this->graph.description().toStdString();

    // Half a day gets hours
    this->graph.followStream("43", this->clock.addSecs(-12 * 3600));
    EXPECT_TRUE(this->graph.description().contains("Std."))
        << this->graph.description().toStdString();
}

TEST_F(FlexiiActivityGraphFixture, TheHeaderCanAskForAnotherWidth)
{
    const auto own = this->graph.sizeHint().width();
    EXPECT_EQ(this->graph.ownWidth(), own);

    this->graph.setWantedWidth(own + 80);
    EXPECT_EQ(this->graph.sizeHint().width(), own + 80);
    EXPECT_EQ(this->graph.ownWidth(), own);

    // Nothing asked for is its own width again
    this->graph.setWantedWidth(0);
    EXPECT_EQ(this->graph.sizeHint().width(), own);
    this->graph.setWantedWidth(-40);
    EXPECT_EQ(this->graph.sizeHint().width(), own);
}

namespace {

class FlexiiSendWaitBarFixture : public ::testing::Test
{
protected:
    FlexiiSendWaitBarFixture()
    {
        getSettings()->slowModeBar.setValue(true);
    }

    ~FlexiiSendWaitBarFixture() override
    {
        getSettings()->slowModeBar.setValue(
            getSettings()->slowModeBar.getDefaultValue());
    }

    MockApplication app;
    SendWaitBar bar{nullptr};
};

}  // namespace

TEST(FlexiiSendWaitBar, TheBarStartsOffAsChatterinoHasNoSuchThing)
{
    MockApplication app;
    EXPECT_FALSE(getSettings()->slowModeBar.getDefaultValue());
}

TEST_F(FlexiiSendWaitBarFixture, AWaitShowsTheBarAndTheEndHidesIt)
{
    using namespace std::chrono_literals;

    this->bar.run(10s, 10s);
    EXPECT_FALSE(this->bar.isHidden());

    this->bar.stop();
    EXPECT_TRUE(this->bar.isHidden());
}

TEST_F(FlexiiSendWaitBarFixture, AWaitThatIsOverIsNotShown)
{
    using namespace std::chrono_literals;

    this->bar.run(0s, 10s);
    EXPECT_TRUE(this->bar.isHidden());

    // Nor one that never was
    this->bar.run(5s, 0s);
    EXPECT_TRUE(this->bar.isHidden());
}

TEST_F(FlexiiSendWaitBarFixture, WithTheSwitchOffNothingShows)
{
    using namespace std::chrono_literals;

    getSettings()->slowModeBar.setValue(false);
    this->bar.run(10s, 10s);
    EXPECT_TRUE(this->bar.isHidden());
}

TEST_F(FlexiiSendWaitBarFixture, SwitchingItOffWhileItRunsTakesItAway)
{
    using namespace std::chrono_literals;

    this->bar.run(10s, 10s);
    ASSERT_FALSE(this->bar.isHidden());

    getSettings()->slowModeBar.setValue(false);
    EXPECT_TRUE(this->bar.isHidden());
}

namespace {

class FlexiiActiveBorderFixture : public ::testing::Test
{
protected:
    ~FlexiiActiveBorderFixture() override
    {
        auto *s = getSettings();
        s->activeSplitBorderColor.setValue(
            s->activeSplitBorderColor.getDefaultValue());
        s->activeTabBorderColor.setValue(
            s->activeTabBorderColor.getDefaultValue());
    }

    MockApplication app;
};

}  // namespace

TEST_F(FlexiiActiveBorderFixture, BothBordersStartOutTheSameRed)
{
    EXPECT_EQ(activeborder::forSplit(), activeborder::fallback());
    EXPECT_EQ(activeborder::forTab(), activeborder::fallback());
}

TEST_F(FlexiiActiveBorderFixture, TheTabFollowsTheSplitUntilItIsGivenItsOwn)
{
    getSettings()->activeSplitBorderColor.setValue("#1060ff");
    EXPECT_EQ(activeborder::forSplit(), QColor("#1060ff"));
    EXPECT_EQ(activeborder::forTab(), QColor("#1060ff"));

    getSettings()->activeTabBorderColor.setValue("#32e01b");
    EXPECT_EQ(activeborder::forTab(), QColor("#32e01b"));
    // The split keeps its own
    EXPECT_EQ(activeborder::forSplit(), QColor("#1060ff"));
}

TEST_F(FlexiiActiveBorderFixture, AColourThatMakesNoSenseFallsBack)
{
    getSettings()->activeSplitBorderColor.setValue("not a colour");
    EXPECT_EQ(activeborder::forSplit(), activeborder::fallback());
    EXPECT_EQ(activeborder::forTab(), activeborder::fallback());
}

TEST_F(FlexiiActiveBorderFixture, TheBorderAroundTheTabStartsOff)
{
    EXPECT_FALSE(getSettings()->activeTabBorder.getDefaultValue());
}

TEST(FlexiiButtons, EveryButtonStartsWhereItWas)
{
    MockApplication app;
    const auto *s = getSettings();

    // Switching them off is the new part; nothing moves for someone who
    // never opens the page
    EXPECT_TRUE(s->showEmoteButton.getDefaultValue());
    EXPECT_TRUE(s->showClearChatButton.getDefaultValue());
    EXPECT_TRUE(s->showFocusButton.getDefaultValue());
    EXPECT_TRUE(s->showModAssistButton.getDefaultValue());
    EXPECT_TRUE(s->showAlertMuteButton.getDefaultValue());

    // Choosing a badge needs the browser login, so it waits to be asked for
    EXPECT_FALSE(s->showBadgeButton.getDefaultValue());
    // Its window opens small, both parts folded
    EXPECT_FALSE(s->badgePickerChannelOpen.getDefaultValue());
    EXPECT_FALSE(s->badgePickerGlobalOpen.getDefaultValue());

    // Chatterino's own send button stays off, as it always was
    EXPECT_FALSE(s->showSendButton.getDefaultValue());
}

namespace {

class FlexiiAlertMuteFixture : public ::testing::Test
{
protected:
    ~FlexiiAlertMuteFixture() override
    {
        getSettings()->modAlertMutedChannels.setValue(
            getSettings()->modAlertMutedChannels.getDefaultValue());
    }

    MockApplication app;
};

}  // namespace

TEST_F(FlexiiAlertMuteFixture, NothingIsSilencedToBeginWith)
{
    EXPECT_FALSE(alertmute::isMuted("trymacs"));
    // A split without a channel switches nothing
    EXPECT_FALSE(alertmute::isMuted(""));
}

TEST_F(FlexiiAlertMuteFixture, OneChannelAtATime)
{
    alertmute::setMuted("trymacs", true);
    EXPECT_TRUE(alertmute::isMuted("trymacs"));
    // The others go on as they were
    EXPECT_FALSE(alertmute::isMuted("zarbex"));

    alertmute::setMuted("zarbex", true);
    EXPECT_TRUE(alertmute::isMuted("trymacs"));
    EXPECT_TRUE(alertmute::isMuted("zarbex"));

    alertmute::setMuted("trymacs", false);
    EXPECT_FALSE(alertmute::isMuted("trymacs"));
    EXPECT_TRUE(alertmute::isMuted("zarbex"));
}

TEST_F(FlexiiAlertMuteFixture, TheNameIsTakenAsItComes)
{
    alertmute::setMuted("TryMacs", true);
    EXPECT_TRUE(alertmute::isMuted("trymacs"));
    EXPECT_TRUE(alertmute::isMuted("TRYMACS"));
}

namespace {

class FlexiiAssistantRejectionFixture : public ::testing::Test
{
protected:
    /// A channel of its own for every run: the cases live in a profile the
    /// tests share, and the assistant keeps what it read in memory
    FlexiiAssistantRejectionFixture()
        : channel(QStringLiteral("rejectiontest%1")
                      .arg(QDateTime::currentMSecsSinceEpoch()))
    {
    }

    ~FlexiiAssistantRejectionFixture() override
    {
        QFile::remove(
            QDir(getApp()->getPaths().miscDirectory)
                .absoluteFilePath("moderation-assistant/" + channel + ".json"));
    }

    MockApplication app;
    QString channel;
};

}  // namespace

TEST_F(FlexiiAssistantRejectionFixture,
       WhatAModeratorTurnsDownIsNotSuggestedAgain)
{
    auto &assistant = ModerationAssistant::instance();
    const QString text = "gratis follower bei www.example.net";

    EXPECT_FALSE(assistant.wasRejected(channel, text));

    assistant.reject(channel, text);
    EXPECT_TRUE(assistant.wasRejected(channel, text));

    // Near enough counts as the same - that is how suggestions match too
    EXPECT_TRUE(
        assistant.wasRejected(channel, "gratis follower bei www.example.com"));

    // Something else does not
    EXPECT_FALSE(assistant.wasRejected(channel, "guten morgen zusammen leute"));

    // And it holds for that channel alone
    EXPECT_FALSE(assistant.wasRejected(channel + "other", text));
}

TEST(FlexiiActivityGraphLabels, MarksReadTheWayOneSaysThem)
{
    EXPECT_EQ(ActivityGraph::timeLabel(600), "10 min");
    EXPECT_EQ(ActivityGraph::timeLabel(1800), "30 min");
    EXPECT_EQ(ActivityGraph::timeLabel(3600), "1h");
    EXPECT_EQ(ActivityGraph::timeLabel(7200), "2h");
    EXPECT_EQ(ActivityGraph::timeLabel(5400), "1h30");
    EXPECT_EQ(ActivityGraph::timeLabel(3900), "1h05");
}

namespace {

class FlexiiHeaderPartsFixture : public ::testing::Test
{
protected:
    ~FlexiiHeaderPartsFixture() override
    {
        headerparts::reset();
    }

    MockApplication app;
};

using headerparts::Part;

}  // namespace

TEST(FlexiiHeaderParts, NothingChangedIsChatterinosOrder)
{
    const auto order = headerparts::parseOrder({});
    ASSERT_EQ(order.size(), headerparts::all().size());
    for (size_t i = 0; i < order.size(); i++)
    {
        EXPECT_EQ(order.at(i), headerparts::all().at(i).part);
    }
    EXPECT_TRUE(headerparts::writeOrder(order).isEmpty());
}

TEST(FlexiiHeaderParts, AnOrderIsKeptAsWritten)
{
    // Written before there was a TwitchTracker button: it joins where it
    // belongs, everything else stays where it was put
    const auto order = headerparts::parseOrder(
        "picture,cover,activity,title,mode,moderation,chatters,menu,add");
    EXPECT_EQ(order.at(2), Part::Activity);
    EXPECT_EQ(order.at(3), Part::Title);
    EXPECT_EQ(headerparts::writeOrder(order),
              "picture,cover,activity,title,mode,pin,vote,hype,goal,"
              "moderation,chatters,modTools,tracker,clear,menu,add");
}

TEST(FlexiiHeaderParts, WhatIsMissingGoesWhereItBelongs)
{
    // Saved before there was a curve: it goes behind the title, as it does
    // by default. What is unknown or there twice is left out.
    const auto order = headerparts::parseOrder(
        "menu, nonsense, title, picture, cover, mode, moderation, chatters, "
        "add, menu");
    const std::vector<Part> expected{
        Part::Menu,     Part::Title,      Part::Activity, Part::Picture,
        Part::Cover,    Part::Mode,       Part::Pin,      Part::Vote,
        Part::Hype,     Part::Goal,       Part::Moderation, Part::Chatters,
        Part::ModTools, Part::Tracker,    Part::Clear,      Part::Add,
    };
    EXPECT_EQ(order, expected);
}

TEST(FlexiiHeaderParts, WithoutASharePlainHalfOfWhatIsFree)
{
    // 600 shared, the title needs 100, the curve's own 200: 300 are free,
    // the curve takes half of them
    EXPECT_EQ(headerparts::curveWidth(600, 100, 200, 0, 100), 350);

    // A title that needs everything leaves the curve its own width
    EXPECT_EQ(headerparts::curveWidth(600, 500, 200, 0, 100), 200);
}

TEST(FlexiiHeaderParts, ADraggedShareIsKeptButTheTitleStaysReadable)
{
    EXPECT_EQ(headerparts::curveWidth(600, 100, 200, 50, 100), 300);

    // At 90 per cent the title would get 60 - it keeps 100
    EXPECT_EQ(headerparts::curveWidth(600, 300, 200, 90, 100), 500);

    // A short title keeps only what it needs
    EXPECT_EQ(headerparts::curveWidth(600, 40, 200, 90, 100), 540);

    // Out of range is brought back in
    EXPECT_EQ(headerparts::curveWidth(600, 40, 200, 150, 100), 540);
    EXPECT_EQ(headerparts::curveWidth(600, 40, 200, 3, 100), 60);
}

TEST_F(FlexiiHeaderPartsFixture, TitleAndMenuCanNotBeSwitchedOff)
{
    headerparts::setShown(Part::Title, false);
    headerparts::setShown(Part::Menu, false);
    EXPECT_TRUE(headerparts::isShown(Part::Title));
    EXPECT_TRUE(headerparts::isShown(Part::Menu));
}

TEST_F(FlexiiHeaderPartsFixture, ChatterinosButtonsStartOnTheExtrasOff)
{
    EXPECT_TRUE(headerparts::isShown(Part::Mode));
    EXPECT_TRUE(headerparts::isShown(Part::Moderation));
    EXPECT_TRUE(headerparts::isShown(Part::Chatters));
    EXPECT_TRUE(headerparts::isShown(Part::Add));
    EXPECT_FALSE(headerparts::isShown(Part::Picture));
    EXPECT_FALSE(headerparts::isShown(Part::Cover));
    EXPECT_FALSE(headerparts::isShown(Part::Activity));
    EXPECT_EQ(getSettings()->splitHeaderActivityShare.getValue(), 0);
}

TEST_F(FlexiiHeaderPartsFixture, OnePictureCanComeOnWithoutTheOther)
{
    headerparts::setShown(Part::Cover, true);
    EXPECT_TRUE(headerparts::isShown(Part::Cover));
    EXPECT_FALSE(headerparts::isShown(Part::Picture));
    EXPECT_TRUE(getSettings()->splitHeaderPictures.getValue());

    headerparts::setShown(Part::Picture, true);
    EXPECT_TRUE(headerparts::isShown(Part::Picture));

    // Both off again is what Look calls off - nothing left behind
    headerparts::setShown(Part::Picture, false);
    headerparts::setShown(Part::Cover, false);
    EXPECT_FALSE(getSettings()->splitHeaderPictures.getValue());
    EXPECT_TRUE(getSettings()->splitHeaderHidden.getValue().isEmpty());
}

TEST_F(FlexiiHeaderPartsFixture, AButtonSwitchedOffStaysOff)
{
    headerparts::setShown(Part::Chatters, false);
    EXPECT_FALSE(headerparts::isShown(Part::Chatters));
    EXPECT_TRUE(headerparts::isShown(Part::Moderation));

    headerparts::setShown(Part::Chatters, true);
    EXPECT_TRUE(headerparts::isShown(Part::Chatters));
    EXPECT_TRUE(getSettings()->splitHeaderHidden.getValue().isEmpty());
}

TEST_F(FlexiiHeaderPartsFixture, StandardPutsEverythingBack)
{
    headerparts::setOrder({Part::Menu, Part::Title});
    headerparts::setShown(Part::Add, false);
    headerparts::setShown(Part::Activity, true);
    getSettings()->splitHeaderActivityShare.setValue(70);

    headerparts::reset();
    EXPECT_TRUE(getSettings()->splitHeaderOrder.getValue().isEmpty());
    EXPECT_TRUE(headerparts::isShown(Part::Add));
    EXPECT_FALSE(headerparts::isShown(Part::Activity));
    EXPECT_EQ(getSettings()->splitHeaderActivityShare.getValue(), 0);
}

namespace {

TwitchChannel::StreamStatus liveStream()
{
    TwitchChannel::StreamStatus status;
    status.live = true;
    status.streamType = "live";
    status.uptime = "2h 13m";
    status.viewerCount = 42;
    status.game = "Just Chatting";
    status.title = "Hallo  Chat";
    return status;
}

}  // namespace

TEST_F(FlexiiHeaderPartsFixture, TheTitleSaysLiveAndNothingMoreAtFirst)
{
    EXPECT_EQ(headerparts::titleAfterName(liveStream()), " (live)");
}

TEST_F(FlexiiHeaderPartsFixture, EachPartOfTheTitleComesOnByItself)
{
    auto *s = getSettings();
    s->headerUptime.setValue(true);
    EXPECT_EQ(headerparts::titleAfterName(liveStream()), " (live) - 2h 13m");

    s->headerUptime.setValue(false);
    s->headerViewerCount.setValue(true);
    s->headerStreamTitle.setValue(true);
    EXPECT_EQ(headerparts::titleAfterName(liveStream()),
              " (live) - 42 - Hallo Chat");

    s->headerGame.setValue(true);
    EXPECT_EQ(headerparts::titleAfterName(liveStream()),
              " (live) - 42 - Just Chatting - Hallo Chat");
}

// The title bar in two lines: above the channel and what it streams, below
// the numbers. Nothing is lost on the way - the same pieces, split in two.
TEST_F(FlexiiHeaderPartsFixture, EveryPieceOfTheTitleKnowsItsLine)
{
    using headerparts::Item;
    using headerparts::Row;

    EXPECT_EQ(headerparts::rowOf(Item::Name), Row::First);
    EXPECT_EQ(headerparts::rowOf(Item::Live), Row::First);
    EXPECT_EQ(headerparts::rowOf(Item::Game), Row::First);
    EXPECT_EQ(headerparts::rowOf(Item::StreamTitle), Row::First);

    EXPECT_EQ(headerparts::rowOf(Item::Uptime), Row::Second);
    EXPECT_EQ(headerparts::rowOf(Item::Viewers), Row::Second);
    EXPECT_EQ(headerparts::rowOf(Item::Trend), Row::Second);
    EXPECT_EQ(headerparts::rowOf(Item::Followers), Row::Second);
    EXPECT_EQ(headerparts::rowOf(Item::Chatters), Row::Second);
    EXPECT_EQ(headerparts::rowOf(Item::Rate), Row::Second);
}

TEST_F(FlexiiHeaderPartsFixture, TwoLinesSplitTheTitleWithoutLosingAnything)
{
    auto *s = getSettings();
    s->headerUptime.setValue(true);
    s->headerViewerCount.setValue(true);
    s->headerGame.setValue(true);
    s->headerStreamTitle.setValue(true);

    // One line, as Chatterino has it
    EXPECT_EQ(headerparts::titleAfterName(liveStream()),
              " (live) - 2h 13m - 42 - Just Chatting - Hallo Chat");

    // The upper line keeps the channel and what it streams
    EXPECT_EQ(headerparts::titleAfterName(liveStream(), {}, nullptr,
                                          headerparts::Row::First),
              " (live) - Just Chatting - Hallo Chat");

    // The lower one takes the numbers, and a line of its own needs no
    // separator in front of it
    EXPECT_EQ(headerparts::titleSecondLine(liveStream(), true, {}, nullptr),
              "2h 13m - 42");
}

TEST_F(FlexiiHeaderPartsFixture, ALineOfItsOwnKeepsTheColoursOnTheRightWords)
{
    auto *s = getSettings();
    s->headerUptime.setValue(true);
    s->headerViewerCount.setValue(true);
    headerparts::setColorOf(headerparts::Item::Viewers, QColor("#ff0000"));

    std::vector<headerparts::Run> runs;
    const auto line =
        headerparts::titleSecondLine(liveStream(), true, {}, &runs);

    ASSERT_EQ(line, "2h 13m - 42");
    ASSERT_EQ(runs.size(), 1);
    // Not "2h" or " - 4": the colour sits on the number it belongs to
    EXPECT_EQ(line.mid(runs.at(0).from, runs.at(0).length), "42");

    headerparts::setColorOf(headerparts::Item::Viewers, QColor());
}

TEST_F(FlexiiHeaderPartsFixture, AChannelThatIsNotLiveStillHasALowerLine)
{
    auto *s = getSettings();
    s->headerChatters.setValue(true);
    s->headerMessageRate.setValue(true);

    // A small number, so the test does not depend on where the computer
    // puts the thousands separator
    const headerparts::Extras extras{
        .chatters = 173,
        .messagesPerMinute = 42,
    };
    EXPECT_EQ(headerparts::titleSecondLine({}, false, extras, nullptr),
              "173 im Chat - 42/min");
}

// With two lines of title bar the small buttons stand in two rows, which
// halves what they take away from the title. They go down first, then
// right, so their order reads the same as in one row.
TEST(FlexiiHeaderParts, TheSmallButtonsKnowTheyAreButtons)
{
    using headerparts::Part;

    EXPECT_TRUE(headerparts::isButton(Part::Pin));
    EXPECT_TRUE(headerparts::isButton(Part::Vote));
    EXPECT_TRUE(headerparts::isButton(Part::Hype));
    EXPECT_TRUE(headerparts::isButton(Part::Moderation));
    EXPECT_TRUE(headerparts::isButton(Part::Chatters));
    EXPECT_TRUE(headerparts::isButton(Part::Tracker));
    EXPECT_TRUE(headerparts::isButton(Part::Menu));
    EXPECT_TRUE(headerparts::isButton(Part::Add));

    // The title, the pictures, the curve and the chat mode are none
    EXPECT_FALSE(headerparts::isButton(Part::Title));
    EXPECT_FALSE(headerparts::isButton(Part::Picture));
    EXPECT_FALSE(headerparts::isButton(Part::Cover));
    EXPECT_FALSE(headerparts::isButton(Part::Activity));
    EXPECT_FALSE(headerparts::isButton(Part::Mode));
}

TEST(FlexiiHeaderParts, ButtonsFillTheTwoRowsColumnByColumn)
{
    EXPECT_EQ(headerparts::buttonPlace(0), std::make_pair(0, 0));
    EXPECT_EQ(headerparts::buttonPlace(1), std::make_pair(1, 0));
    EXPECT_EQ(headerparts::buttonPlace(2), std::make_pair(0, 1));
    EXPECT_EQ(headerparts::buttonPlace(3), std::make_pair(1, 1));
    EXPECT_EQ(headerparts::buttonPlace(7), std::make_pair(1, 3));

    // Nothing sensible asked for, nothing silly given back
    EXPECT_EQ(headerparts::buttonPlace(-5), std::make_pair(0, 0));

    // Eight buttons take four columns, seven take four as well
    EXPECT_EQ(headerparts::buttonColumns(8), 4);
    EXPECT_EQ(headerparts::buttonColumns(7), 4);
    EXPECT_EQ(headerparts::buttonColumns(1), 1);
    EXPECT_EQ(headerparts::buttonColumns(0), 0);
}

TEST_F(FlexiiHeaderPartsFixture, LiveCanBeLeftOut)
{
    auto *s = getSettings();
    s->headerLiveMarker.setValue(false);
    EXPECT_TRUE(headerparts::titleAfterName(liveStream()).isEmpty());

    s->headerUptime.setValue(true);
    EXPECT_EQ(headerparts::titleAfterName(liveStream()), " - 2h 13m");

    // Standard brings it back, with the rest off again
    headerparts::reset();
    EXPECT_EQ(headerparts::titleAfterName(liveStream()), " (live)");
}

TEST_F(FlexiiHeaderPartsFixture, TheNameStaysUnlessItIsSwitchedOff)
{
    EXPECT_EQ(headerparts::composeTitle("trymacs", " (live) - 2h 13m", true),
              "trymacs (live) - 2h 13m");
}

TEST_F(FlexiiHeaderPartsFixture, WithoutTheNameTheRestMovesToTheFront)
{
    getSettings()->headerChannelName.setValue(false);
    EXPECT_EQ(headerparts::composeTitle("trymacs", " (live) - 2h 13m", true),
              "(live) - 2h 13m");

    // Without "(live)" the dash it was joined on goes as well
    EXPECT_EQ(headerparts::composeTitle("trymacs", " - 2h 13m - 42", true),
              "2h 13m - 42");

    // Offline there is nothing left - the picture says whose chat it is
    EXPECT_TRUE(headerparts::composeTitle("trymacs", "", true).isEmpty());
}

TEST_F(FlexiiHeaderPartsFixture, WithoutAPictureTheNameStays)
{
    getSettings()->headerChannelName.setValue(false);
    EXPECT_EQ(headerparts::composeTitle("trymacs", " (live)", false),
              "trymacs (live)");
}

namespace {

class FlexiiUiStyleFixture : public ::testing::Test
{
protected:
    ~FlexiiUiStyleFixture() override
    {
        getSettings()->uiStyle.setValue(QStringLiteral("classic"));
    }

    MockApplication app;
};

}  // namespace

TEST_F(FlexiiUiStyleFixture, ClassicIsChatterinoAsItWas)
{
    EXPECT_EQ(getSettings()->uiStyle.getEnum(), UiStyle::Classic);
    EXPECT_EQ(uistyle::tabHeight(), NOTEBOOK_TAB_HEIGHT);
    EXPECT_EQ(uistyle::headerHeight(), ActivityGraph::HEIGHT);
    EXPECT_EQ(uistyle::scrollbarWidth(), 16);
    EXPECT_EQ(uistyle::inputButton(), QSize(24, 18));
    EXPECT_FALSE(uistyle::drawnIcons());
    EXPECT_FALSE(uistyle::compact());
    EXPECT_FALSE(uistyle::flat());
}

TEST_F(FlexiiUiStyleFixture, CompactSavesRoomEverywhere)
{
    getSettings()->uiStyle.setValue(QStringLiteral("compact"));
    EXPECT_TRUE(uistyle::compact());
    EXPECT_LT(uistyle::tabHeight(), NOTEBOOK_TAB_HEIGHT);
    EXPECT_LT(uistyle::headerHeight(), ActivityGraph::HEIGHT);
    EXPECT_LT(uistyle::scrollbarWidth(), 16);
    EXPECT_LT(uistyle::inputButton().height(), 18);
    EXPECT_LT(uistyle::alertMargin(), 12);
    // Classic's shapes and icons
    EXPECT_FALSE(uistyle::drawnIcons());
}

TEST_F(FlexiiUiStyleFixture, FlatKeepsTheSizesAndDrawsItsIcons)
{
    getSettings()->uiStyle.setValue(QStringLiteral("flat"));
    EXPECT_TRUE(uistyle::flat());
    EXPECT_FALSE(uistyle::modern());
    EXPECT_TRUE(uistyle::drawnIcons());
    EXPECT_EQ(uistyle::tabHeight(), NOTEBOOK_TAB_HEIGHT);
    EXPECT_EQ(uistyle::scrollbarWidth(), 16);
}

TEST_F(FlexiiUiStyleFixture, WhatWasSavedBeforeStillReadsTheSame)
{
    // Saved by their English names, shown by German ones where they differ
    EXPECT_EQ(qmagicenum::enumNameString(UiStyle::Modern), "Modern");
    EXPECT_EQ(qmagicenum::enumNameString(UiStyle::Compact), "Compact");
    EXPECT_EQ(qmagicenum::enumDisplayNameString(UiStyle::Classic), "Classic");
    EXPECT_EQ(qmagicenum::enumDisplayNameString(UiStyle::Compact), "Kompakt");
    EXPECT_EQ(qmagicenum::enumDisplayNameString(UiStyle::Flat), "Flach");

    getSettings()->uiStyle.setValue(QStringLiteral("modern"));
    EXPECT_TRUE(uistyle::modern());
    EXPECT_TRUE(uistyle::drawnIcons());

    // Something unknown falls back to Classic
    getSettings()->uiStyle.setValue(QStringLiteral("glas"));
    EXPECT_EQ(getSettings()->uiStyle.getEnum(), UiStyle::Classic);
}

TEST(FlexiiWebBadges, WhatIsPastedIsCleanedUp)
{
    const QString token = "abcdefghijklmnopqrstuvwxyz1234";
    EXPECT_EQ(webbadges::normalize("  " + token + "\n"), token);
    EXPECT_EQ(webbadges::normalize("OAuth " + token), token);
    EXPECT_EQ(webbadges::normalize("\"" + token + "\""), token);
    EXPECT_EQ(webbadges::normalize("auth-token=" + token), token);
}

TEST(FlexiiWebBadges, OnlyWhatLooksLikeALoginIsKept)
{
    EXPECT_TRUE(webbadges::looksLikeToken("abcdefghijklmnopqrstuvwxyz1234"));
    EXPECT_FALSE(webbadges::looksLikeToken(""));
    EXPECT_FALSE(webbadges::looksLikeToken("abc"));
    EXPECT_FALSE(webbadges::looksLikeToken("abcdefghij klmnopqrstuvwxyz1234"));
    EXPECT_FALSE(webbadges::looksLikeToken("abcdefghijklmnopqrstuvwxyz12;4"));
    // Nothing is kept that does not look like one
    EXPECT_FALSE(webbadges::store("abc"));
}

namespace {

QJsonObject badgeJson(const QString &set, const QString &version,
                      const QString &title)
{
    return {
        {"setID", set},
        {"version", version},
        {"title", title},
        {"imageURL", "https://static-cdn.jtvnw.net/badges/" + set},
    };
}

}  // namespace

TEST(FlexiiWebBadges, TheAnswerIsReadIntoWhatCanBeChosen)
{
    const QJsonObject answer{
        {"data",
         QJsonObject{
             {"currentUser",
              QJsonObject{
                  {"selectedBadge", badgeJson("premium", "1", "Prime Gaming")},
                  {"availableBadges",
                   QJsonArray{badgeJson("premium", "1", "Prime Gaming"),
                              badgeJson("glhf-pledge", "1", "GLHF Pledge")}},
              }},
             {"user",
              QJsonObject{
                  {"self",
                   QJsonObject{
                       {"selectedBadge", QJsonValue()},
                       {"availableBadges",
                        QJsonArray{badgeJson("subscriber", "12", "1-Year Sub"),
                                   badgeJson("moderator", "1", "Moderator"),
                                   // One of those for everywhere, offered
                                   // to wear only here as well
                                   badgeJson("premium", "1", "Prime Gaming")}},
                   }},
              }},
         }},
    };

    const auto choices = webbadges::parseChoices(answer);
    EXPECT_TRUE(choices.problem.isEmpty());
    ASSERT_EQ(choices.channel.size(), 3);
    EXPECT_EQ(choices.channel.at(0).title, "1-Year Sub");
    EXPECT_EQ(choices.channel.at(1).setID, "moderator");
    EXPECT_EQ(choices.channel.at(2).setID, "premium");
    ASSERT_EQ(choices.global.size(), 2);
    EXPECT_FALSE(choices.channelWorn.has_value());
    ASSERT_TRUE(choices.globalWorn.has_value());

    // Nothing of the channel's worn: the global one is what is seen
    ASSERT_TRUE(choices.shown().has_value());
    EXPECT_EQ(choices.shown()->setID, "premium");
}

TEST(FlexiiWebBadges, ALoginTwitchDoesNotTakeIsSaid)
{
    const QJsonObject answer{
        {"data", QJsonObject{{"currentUser", QJsonValue()}}},
        {"errors",
         QJsonArray{QJsonObject{{"message", "unauthenticated"}}}},
    };
    const auto choices = webbadges::parseChoices(answer);
    EXPECT_TRUE(choices.problem.contains("unauthenticated"));
    EXPECT_TRUE(choices.channel.empty());
    EXPECT_FALSE(choices.shown().has_value());
}

TEST(FlexiiWebBadges, TheMenuStaysOnTheScreenOfItsButton)
{
    // Two screens, the second one above the first
    const QRect lower(0, 1080, 1920, 1080);
    const QSize menu(220, 300);

    // Room above the button: it opens upwards
    const QRect low(900, 2000, 24, 18);
    EXPECT_EQ(BadgeButton::placeMenu(low, menu, lower), QPoint(900, 1700));

    // Near the top of its screen it would reach onto the one above - it
    // opens downwards instead
    const QRect high(900, 1200, 24, 18);
    const auto at = BadgeButton::placeMenu(high, menu, lower);
    EXPECT_EQ(at, QPoint(900, 1218));
    EXPECT_TRUE(lower.contains(QRect(at, menu)));

    // At the right edge it moves in rather than onto the next screen
    const QRect right(1910, 2000, 24, 18);
    EXPECT_EQ(BadgeButton::placeMenu(right, menu, lower).x(), 1920 - 220);
}

TEST(FlexiiWebBadges, AChoiceJustMadeCountsUntilTwitchCatchesUp)
{
    const auto now = QDateTime::currentDateTimeUtc();
    const webbadges::Badge sub{.setID = "subscriber",
                               .version = "12",
                               .title = "1-Year Sub",
                               .image = {}};
    const webbadges::Badge prime{
        .setID = "premium", .version = "1", .title = "Prime", .image = {}};

    // Twitch still says nothing is worn in the channel
    webbadges::Choices choices;
    webbadges::remember("flexii-test-channel", sub, false, now);
    webbadges::applyRecent(choices, "flexii-test-channel", now.addSecs(20));
    ASSERT_TRUE(choices.channelWorn.has_value());
    EXPECT_EQ(choices.channelWorn->title, "1-Year Sub");

    // Only for that channel
    webbadges::Choices elsewhere;
    webbadges::applyRecent(elsewhere, "flexii-other-channel", now);
    EXPECT_FALSE(elsewhere.channelWorn.has_value());

    // Long after, what Twitch says counts again
    webbadges::Choices later;
    webbadges::applyRecent(later, "flexii-test-channel", now.addSecs(600));
    EXPECT_FALSE(later.channelWorn.has_value());

    // One worn everywhere counts in every channel
    webbadges::remember({}, prime, true, now);
    webbadges::Choices anywhere;
    webbadges::applyRecent(anywhere, "flexii-other-channel", now);
    ASSERT_TRUE(anywhere.globalWorn.has_value());
    EXPECT_EQ(anywhere.globalWorn->setID, "premium");
}

TEST(FlexiiWebBadges, WhereNothingIsOwnTheGlobalOnesCanBeWornHere)
{
    // A channel you neither moderate nor are subscribed to: Twitch offers
    // only those you have everywhere - they are still a choice here
    const QJsonObject answer{
        {"data",
         QJsonObject{
             {"currentUser",
              QJsonObject{
                  {"selectedBadge", QJsonValue()},
                  {"availableBadges",
                   QJsonArray{badgeJson("premium", "1", "Prime Gaming")}},
              }},
             {"user",
              QJsonObject{
                  {"self",
                   QJsonObject{
                       {"selectedBadge", QJsonValue()},
                       {"availableBadges",
                        QJsonArray{badgeJson("premium", "1", "Prime Gaming")}},
                   }},
              }},
         }},
    };
    const auto choices = webbadges::parseChoices(answer);
    ASSERT_EQ(choices.channel.size(), 1);
    EXPECT_EQ(choices.channel.at(0).setID, "premium");
    EXPECT_EQ(choices.global.size(), 1);
}

TEST(FlexiiWarn, TheReasonGivenLastComesFirst)
{
    const auto offered = WarnDialog::choices(
        "Bitte kein Spam\n\n  Keine Beleidigungen  \nBitte kein Spam",
        "Keine Beleidigungen");
    const QStringList expected{"Keine Beleidigungen", "Bitte kein Spam"};
    EXPECT_EQ(offered, expected);

    // Nothing given yet: only the list, each once
    EXPECT_EQ(WarnDialog::choices("A\nB\nA", {}), QStringList({"A", "B"}));
}

TEST(FlexiiWarn, WhatTheAlertIsAboutIsOfferedFirst)
{
    const auto offered = WarnDialog::choices("Bitte kein Spam\nKeine "
                                             "Beleidigungen",
                                             "Keine Beleidigungen",
                                             "Bitte flute den Chat nicht");
    ASSERT_GE(offered.size(), 3);
    EXPECT_EQ(offered.at(0), "Bitte flute den Chat nicht");
    EXPECT_EQ(offered.at(1), "Keine Beleidigungen");
    EXPECT_EQ(offered.at(2), "Bitte kein Spam");
}

TEST(FlexiiWarn, TheButtonIsThereWithReasonsToPick)
{
    MockApplication app;
    const auto *s = getSettings();
    EXPECT_TRUE(s->showWarnButton.getDefaultValue());
    EXPECT_TRUE(s->modAlertWarnButton.getDefaultValue());
    EXPECT_GE(WarnDialog::choices(s->warnReasons.getDefaultValue(), {}).size(),
              3);
}

TEST(FlexiiHallOfBadges, WhatItSendsIsRead)
{
    const QJsonObject live{
        {"id", "28448425"},
        {"set_id", "true-damage-fan"},
        {"title", "True Damage Fan"},
        {"url", "https://hallofbadges.de/badge/true-damage-fan?ref=chattiflexii"},
        {"image", "https://example.invalid/fan.png"},
        {"start", "2026-10-27T16:08:00Z"},
        {"end", "2026-11-07T15:59:00Z"},
        {"price", "free"},
        {"holders", 2600},
        {"how", "30 Min. schauen"},
    };
    const auto badge = hallofbadges::normalize(live);
    EXPECT_EQ(badge.id, "28448425");
    EXPECT_EQ(badge.setId, "true-damage-fan");
    EXPECT_EQ(badge.image, "https://example.invalid/fan.png");
    EXPECT_EQ(badge.end,
              QDateTime::fromString("2026-11-07T15:59:00Z", Qt::ISODate));
    EXPECT_EQ(badge.holders, 2600);
    EXPECT_EQ(badge.paid, false);
    EXPECT_EQ(badge.how, "30 Min. schauen");

    // What it does not know stays unknown
    const QJsonObject sparse{
        {"id", "7"},
        {"title", "Paid one"},
        {"start", QJsonValue()},
        {"end", QJsonValue()},
        {"price", "paid"},
        {"holders", QJsonValue()},
    };
    const auto other = hallofbadges::normalize(sparse);
    EXPECT_FALSE(other.start.isValid());
    EXPECT_FALSE(other.end.isValid());
    EXPECT_EQ(other.holders, -1);
    EXPECT_EQ(other.paid, true);
}

namespace {

hallofbadges::Badge bbBadge(const QString &id, const QDateTime &end = {})
{
    hallofbadges::Badge badge;
    badge.id = id;
    badge.title = "Badge " + id;
    badge.end = end;
    return badge;
}

}  // namespace

TEST(FlexiiBadgeAlerts, WhatIsMissingIsSaidOnce)
{
    const auto now = QDateTime::currentDateTimeUtc();
    const std::vector<hallofbadges::Badge> claimable{
        bbBadge("1", now.addDays(5)), bbBadge("2", now.addDays(5))};
    const std::vector<hallofbadges::Badge> upcoming{bbBadge("3")};
    const QSet<QString> missing{"1"};
    const BadgeAlerts::Options options;

    auto found =
        BadgeAlerts::events(claimable, upcoming, missing, {}, now, options);
    ASSERT_EQ(found.size(), 2);
    EXPECT_EQ(found.at(0).kind, BadgeAlerts::Kind::Available);
    EXPECT_EQ(found.at(0).badge.id, "1");
    EXPECT_EQ(found.at(1).kind, BadgeAlerts::Kind::Upcoming);

    // Said before: nothing again
    QSet<QString> reported;
    for (const auto &event : found)
    {
        reported.insert(event.key());
    }
    EXPECT_TRUE(BadgeAlerts::events(claimable, upcoming, missing, reported,
                                    now, options)
                    .empty());
}

TEST(FlexiiBadgeAlerts, WithoutKnowingWhatIsMissingEverythingCounts)
{
    const auto now = QDateTime::currentDateTimeUtc();
    const std::vector<hallofbadges::Badge> claimable{bbBadge("1"), bbBadge("2")};
    BadgeAlerts::Options options;
    EXPECT_EQ(
        BadgeAlerts::events(claimable, {}, std::nullopt, {}, now, options)
            .size(),
        2);

    // And switched off, what they have comes too
    options.onlyMissing = false;
    EXPECT_EQ(BadgeAlerts::events(claimable, {}, QSet<QString>{"1"}, {}, now,
                                  options)
                  .size(),
              2);
}

TEST(FlexiiBadgeAlerts, ADayBeforeTheEndItIsSaidToEndSoon)
{
    const auto now = QDateTime::currentDateTimeUtc();
    BadgeAlerts::Options options;
    options.available = false;

    const std::vector<hallofbadges::Badge> soon{bbBadge("1", now.addSecs(3600))};
    auto found =
        BadgeAlerts::events(soon, {}, QSet<QString>{"1"}, {}, now, options);
    ASSERT_EQ(found.size(), 1);
    EXPECT_EQ(found.at(0).kind, BadgeAlerts::Kind::Ending);

    // Days away, or over already: not yet, or no more
    const std::vector<hallofbadges::Badge> later{bbBadge("1", now.addDays(3)),
                                              bbBadge("2", now.addSecs(-60))};
    EXPECT_TRUE(BadgeAlerts::events(later, {}, QSet<QString>{"1", "2"}, {},
                                    now, options)
                    .empty());
}

TEST(FlexiiBadgeAlerts, TheMessageSaysWhatAndUntilWhen)
{
    MockApplication app;
    auto badge = bbBadge(
        "1", QDateTime::fromString("2026-09-30T21:59:00Z", Qt::ISODate));
    badge.title = "Borderlands 4 - Ripper";
    badge.url = "https://hallofbadges.de/badge/1";
    const auto message = BadgeAlerts::messageFor(
        {BadgeAlerts::Kind::Available, badge}, {}, false);
    // Not known whether it costs anything: nothing is said about it
    EXPECT_TRUE(message->messageText.startsWith(
        "Jetzt verfügbar: Borderlands 4 - Ripper"))
        << message->messageText.toStdString();
    EXPECT_TRUE(message->messageText.contains("bis "));
    EXPECT_FALSE(message->messageText.contains("ostenlos"));

    badge.paid = false;
    EXPECT_TRUE(BadgeAlerts::messageFor({BadgeAlerts::Kind::Available, badge},
                                        {}, false)
                    ->messageText.startsWith(
                        "Jetzt verfügbar: Kostenlos Borderlands 4"));
    badge.paid = true;
    EXPECT_TRUE(BadgeAlerts::messageFor({BadgeAlerts::Kind::Available, badge},
                                        {}, false)
                    ->messageText.startsWith(
                        "Jetzt verfügbar: Kostenpflichtig Borderlands 4"));
    EXPECT_TRUE(message->flags.has(MessageFlag::DoNotLog));
}

TEST(FlexiiBadgeAlerts, NothingIsAskedUntilItIsSwitchedOn)
{
    MockApplication app;
    const auto *s = getSettings();
    EXPECT_FALSE(s->badgeAlertsEnabled.getDefaultValue());
    EXPECT_TRUE(s->badgeAlertsOnlyMissing.getDefaultValue());
    EXPECT_FALSE(s->badgeAlertsSound.getDefaultValue());
}

TEST(FlexiiSavedOrder, TheOrderDraggedToIsKept)
{
    const QStringList standard{"Aussehen", "Buttons", "Mod-Assistent",
                               "Badges"};
    EXPECT_EQ(orderAsSaved(standard, {}), standard);
    EXPECT_EQ(orderAsSaved(standard,
                           {"Badges", "Aussehen", "Buttons", "Mod-Assistent"}),
              QStringList({"Badges", "Aussehen", "Buttons", "Mod-Assistent"}));
}

TEST(FlexiiSavedOrder, ANewPageGoesWhereItBelongs)
{
    // Saved before "Badges" was there: it goes behind the one it follows
    const QStringList standard{"Aussehen", "Buttons", "Mod-Assistent",
                               "Badges", "Sichern"};
    const auto order = orderAsSaved(
        standard, {"Mod-Assistent", "Aussehen", "Buttons", "Sichern", "Alt"});
    EXPECT_EQ(order, QStringList({"Mod-Assistent", "Badges", "Aussehen",
                                  "Buttons", "Sichern"}));
}

TEST(FlexiiModChanges, WhoCameAndWhoWent)
{
    const auto [came, went] = ModHighlights::difference(
        {"sonkertd", "fossabot", "xfaaaiith"},
        {"sonkertd", "XfaaaiitH", "zarbex"});
    EXPECT_EQ(came, QStringList({"zarbex"}));
    EXPECT_EQ(went, QStringList({"fossabot"}));

    const auto [none, nobody] =
        ModHighlights::difference({"a", "b"}, {"b", "a"});
    EXPECT_TRUE(none.isEmpty());
    EXPECT_TRUE(nobody.isEmpty());
}

TEST(FlexiiModChanges, AChangeIsKeptAsItWas)
{
    const ModChanges::Change change{
        .when = QDateTime::fromString("2026-09-22T18:30:00Z", Qt::ISODate),
        .channel = "zarbex",
        .login = "sonkertd",
        .added = false,
    };
    const auto back = ModChanges::Change::fromJson(change.toJson());
    EXPECT_EQ(back.when, change.when);
    EXPECT_EQ(back.channel, "zarbex");
    EXPECT_EQ(back.login, "sonkertd");
    EXPECT_FALSE(back.added);
}

TEST(FlexiiModChanges, TheMessageSaysWhoAndWhere)
{
    MockApplication app;
    const ModChanges::Change came{QDateTime::currentDateTimeUtc(), "zarbex",
                                  "sonkertd", true};
    EXPECT_EQ(ModChanges::messageFor(came)->messageText,
              "sonkertd ist jetzt Mod in #zarbex");

    auto went = came;
    went.added = false;
    const auto message = ModChanges::messageFor(went, QColor(255, 0, 0, 90));
    EXPECT_EQ(message->messageText, "sonkertd ist kein Mod mehr in #zarbex");
    EXPECT_TRUE(message->flags.has(MessageFlag::Highlighted));
    EXPECT_TRUE(message->flags.has(MessageFlag::DoNotLog));
}

TEST(FlexiiModChanges, NothingIsReportedUntilItIsSwitchedOn)
{
    MockApplication app;
    const auto *s = getSettings();
    EXPECT_FALSE(s->modChangesEnabled.getDefaultValue());
    EXPECT_TRUE(s->modChangesHideBots.getDefaultValue());
    EXPECT_FALSE(s->modChangesSound.getDefaultValue());
}

TEST(FlexiiBadgeAlerts, ThoseThatCostSomethingOnlyWhenAskedFor)
{
    const auto now = QDateTime::currentDateTimeUtc();
    auto free = bbBadge("1");
    free.paid = false;
    auto paid = bbBadge("2");
    paid.paid = true;
    const auto unknown = bbBadge("3");
    auto soon = bbBadge("4");
    soon.paid = true;

    BadgeAlerts::Options options;
    options.paid = false;
    const auto found = BadgeAlerts::events({free, paid, unknown}, {soon},
                                           std::nullopt, {}, now, options);
    // The free one and the one not known to cost anything
    ASSERT_EQ(found.size(), 2);
    EXPECT_EQ(found.at(0).badge.id, "1");
    EXPECT_EQ(found.at(1).badge.id, "3");

    options.paid = true;
    EXPECT_EQ(BadgeAlerts::events({free, paid, unknown}, {soon}, std::nullopt,
                                  {}, now, options)
                  .size(),
              4);
}

TEST(FlexiiAppIcon, FiveColoursAndEachOneIsThere)
{
    MockApplication app;
    const auto all = appicon::keys();
    EXPECT_EQ(all.size(), 16);
    // The one the program is built with comes first
    EXPECT_EQ(all.front(), "klassisch");

    for (const auto &key : all)
    {
        EXPECT_FALSE(appicon::nameOf(key).isEmpty());
        EXPECT_NE(appicon::nameOf(key), key);
        // The file is really there
        EXPECT_TRUE(QFile::exists(appicon::pathOf(key))) << key.toStdString();
    }

    // Nonsense falls back to the one it starts with
    EXPECT_EQ(appicon::pathOf("mauve"), appicon::pathOf("klassisch"));

    // With and without the square behind it - the file always keeps the
    // filled one, so a closed program looks like a running one
    auto *einstellungen = getSettings();
    einstellungen->appIconBare.setValue(false);
    EXPECT_EQ(appicon::shownPathOf("mitternacht"),
              appicon::pathOf("mitternacht"));
    einstellungen->appIconBare.setValue(true);
    EXPECT_NE(appicon::shownPathOf("mitternacht"),
              appicon::pathOf("mitternacht"));
    EXPECT_TRUE(appicon::shownPathOf("mitternacht").endsWith("-frei.png"));
    EXPECT_TRUE(QFile::exists(appicon::shownPathOf("mitternacht")));
    for (const auto &key : all)
    {
        EXPECT_TRUE(QFile::exists(appicon::shownPathOf(key)))
            << key.toStdString();
    }
    einstellungen->appIconBare.setValue(false);

    auto *s = getSettings();
    s->appIcon.setValue("rosa");
    EXPECT_EQ(appicon::picked(), "rosa");

    // Handing it over draws the picture the Dock needs
    appicon::apply();
    EXPECT_FALSE(QApplication::windowIcon().isNull());
#ifdef Q_OS_MACOS
    const auto drawn =
        QStandardPaths::writableLocation(QStandardPaths::TempLocation) +
        "/chattiflexii-dock-rosa.png";
    EXPECT_TRUE(QFile::exists(drawn)) << drawn.toStdString();
#endif

    s->appIcon.setValue("gibtsnicht");
    EXPECT_EQ(appicon::picked(), "klassisch");
    s->appIcon.setValue(s->appIcon.getDefaultValue());
}

TEST(FlexiiSecretBox, WhatIsLockedComesBackOnlyHere)
{
    const auto salt = secretbox::freshSalt();
    const auto key = secretbox::machineKey();
    EXPECT_FALSE(salt.isEmpty());
    EXPECT_FALSE(key.isEmpty());

    const QString secret = "oauth:abcdefghijklmnopqrstuvwxyz";
    const auto hidden = secretbox::hide(secret, salt, key);
    EXPECT_FALSE(hidden.isEmpty());
    // Nothing of it is readable
    EXPECT_FALSE(hidden.contains("oauth"));
    EXPECT_FALSE(hidden.contains(secret));
    EXPECT_EQ(secretbox::reveal(hidden, salt, key), secret);

    // Another computer, another salt: nothing
    EXPECT_TRUE(secretbox::reveal(hidden, secretbox::freshSalt(), key)
                    .isEmpty());
    EXPECT_TRUE(
        secretbox::reveal(hidden, salt, QByteArrayLiteral("anderer rechner"))
            .isEmpty());

    // Meddled with
    auto broken = hidden;
    broken[broken.size() - 2] = broken[broken.size() - 2] == u'A' ? u'B'
                                                                  : u'A';
    EXPECT_TRUE(secretbox::reveal(broken, salt, key).isEmpty());

    // Nothing in, nothing out - and what was written before it was locked
    // is handed back as it stands
    EXPECT_EQ(secretbox::hide("", salt, key), "");
    EXPECT_EQ(secretbox::reveal("", salt, key), "");
    EXPECT_EQ(secretbox::reveal("blankes geheimnis", salt, key),
              "blankes geheimnis");
}

TEST(FlexiiInputButtons, TheyKeepTheOrderYouGiveThem)
{
    MockApplication app;
    auto *s = getSettings();
    s->inputButtonOrder.setValue("");

    const auto standard = inputbuttons::defaults();
    EXPECT_EQ(inputbuttons::order(), standard);
    EXPECT_EQ(standard.front(), inputbuttons::MOD_ASSIST);
    EXPECT_EQ(standard.back(), inputbuttons::EMOTE);

    // One step towards the front, and back again
    EXPECT_TRUE(inputbuttons::move(inputbuttons::EMOTE, true));
    auto moved = inputbuttons::order();
    EXPECT_EQ(moved.back(), inputbuttons::GIF);
    EXPECT_EQ(moved.at(moved.size() - 2), inputbuttons::EMOTE);
    EXPECT_TRUE(inputbuttons::move(inputbuttons::EMOTE, false));
    EXPECT_EQ(inputbuttons::order(), standard);

    // Nowhere to go
    EXPECT_FALSE(inputbuttons::move(inputbuttons::MOD_ASSIST, true));
    EXPECT_FALSE(inputbuttons::move(inputbuttons::EMOTE, false));
    EXPECT_FALSE(inputbuttons::move("gibtsnicht", true));

    // A saved order that names only some keeps those in that order, and
    // the rest lands where it stood by default
    inputbuttons::setOrder({inputbuttons::EMOTE, inputbuttons::CLEAR});
    const auto mixed = inputbuttons::order();
    EXPECT_EQ(mixed.size(), standard.size());
    EXPECT_TRUE(mixed.contains(inputbuttons::BADGE));
    EXPECT_LT(mixed.indexOf(inputbuttons::EMOTE),
              mixed.indexOf(inputbuttons::CLEAR));

    s->inputButtonOrder.setValue("");
}

TEST(FlexiiBadgeOrder, TheSourcesKeepTheOrderYouGiveThem)
{
    MockApplication app;
    auto *s = getSettings();
    s->badgeOrder.setValue("");

    const auto standard = badgeorder::defaults();
    EXPECT_EQ(badgeorder::order(), standard);
    EXPECT_EQ(standard.front(), badgeorder::FROM_TWITCH);
    EXPECT_EQ(standard.back(), badgeorder::CHATTI_STATUS);

    // The supporter badge all the way to the front
    while (badgeorder::move(badgeorder::CHATTI_STATUS, true))
    {
    }
    EXPECT_EQ(badgeorder::order().front(), badgeorder::CHATTI_STATUS);
    EXPECT_EQ(badgeorder::order().at(1), badgeorder::FROM_TWITCH);
    EXPECT_FALSE(badgeorder::move(badgeorder::CHATTI_STATUS, true));

    // A saved order that names only some keeps the rest where it was
    badgeorder::setOrder({badgeorder::FROM_SEVENTV, badgeorder::FROM_TWITCH});
    const auto mixed = badgeorder::order();
    EXPECT_EQ(mixed.size(), standard.size());
    EXPECT_LT(mixed.indexOf(badgeorder::FROM_SEVENTV),
              mixed.indexOf(badgeorder::FROM_TWITCH));

    for (const auto &key : standard)
    {
        EXPECT_NE(badgeorder::nameOf(key), key);
    }
    s->badgeOrder.setValue("");
}

TEST(FlexiiInputButtons, EveryButtonHasAName)
{
    for (const auto &key : inputbuttons::defaults())
    {
        const auto name = inputbuttons::nameOf(key);
        EXPECT_FALSE(name.isEmpty());
        // Not just the key handed back
        EXPECT_NE(name, key);
    }
}

TEST(FlexiiWatchedPeople, ANameIsReadHoweverItIsWritten)
{
    // Lines, commas, spaces - and the @ people put in front of a name
    EXPECT_EQ(WatchedPeople::read("sonkertd\n@Zarbex, PapaPlatte"),
              (QStringList{"sonkertd", "zarbex", "papaplatte"}));
    // Nothing twice, nothing empty
    EXPECT_EQ(WatchedPeople::read("zarbex\n\nzarbex\n  "),
              QStringList{"zarbex"});
    EXPECT_TRUE(WatchedPeople::read("").isEmpty());
    EXPECT_EQ(WatchedPeople::write({"a", "b"}), "a\nb");
}

TEST(FlexiiWatchedPeople, OnlyTheOnesPicked)
{
    const QStringList picked{"sonkertd", "zarbex"};
    EXPECT_TRUE(WatchedPeople::watches("sonkertd", picked));
    // However Twitch writes the name
    EXPECT_TRUE(WatchedPeople::watches("SonkerTD", picked));
    EXPECT_FALSE(WatchedPeople::watches("fremder", picked));
    EXPECT_FALSE(WatchedPeople::watches("", picked));
    EXPECT_FALSE(WatchedPeople::watches("sonkertd", {}));
}

TEST(FlexiiWatchedPeople, TheListBecomesAFilter)
{
    EXPECT_EQ(WatchedPeople::expressionFor({"fx_flexii", "ardaslegacy"}),
              R"((author.name == "fx_flexii") || (author.name == "ardaslegacy"))");
    EXPECT_EQ(WatchedPeople::expressionFor({"zarbex"}),
              R"((author.name == "zarbex"))");
    EXPECT_EQ(WatchedPeople::expressionFor({}), "");
}

TEST(FlexiiWatchedPeople, AFilterIsCheckedBeforeItCounts)
{
    // Nothing written is fine - then the list counts
    EXPECT_EQ(WatchedPeople::problemWith(""), "");
    EXPECT_EQ(WatchedPeople::problemWith(
                  R"((author.name == "a") || (author.name == "b"))"),
              "");
    // Says nothing about yes or no
    EXPECT_FALSE(WatchedPeople::problemWith("author.name").isEmpty());
    // Not a filter at all
    EXPECT_FALSE(WatchedPeople::problemWith("author.name ==").isEmpty());
}

TEST(FlexiiWatchedPeople, TheListTakesAndGivesBack)
{
    MockApplication app;
    auto *s = getSettings();
    EXPECT_FALSE(s->watchedPeopleEnabled.getDefaultValue());
    s->watchedPeople.setValue("");

    EXPECT_TRUE(WatchedPeople::toggle("@SonkerTD"));
    EXPECT_TRUE(WatchedPeople::watches("sonkertd"));
    EXPECT_FALSE(WatchedPeople::toggle("sonkertd"));
    EXPECT_FALSE(WatchedPeople::watches("sonkertd"));
    EXPECT_FALSE(WatchedPeople::toggle("  "));

    s->watchedPeople.setValue("");
}

TEST(FlexiiSharedChat, OnlyTheOtherChannelsYouModerate)
{
    const QStringList session{"11", "22", "33", "44"};
    const auto moderates = [](const QString &id) {
        return id == "22" || id == "33";
    };
    // Not the one just acted in, not those without rights
    EXPECT_EQ(sharedchat::alsoIn("22", session, moderates),
              QStringList{"33"});
    EXPECT_EQ(sharedchat::alsoIn("11", session, moderates),
              (QStringList{"22", "33"}));
    // Alone in the session, or none to act in
    EXPECT_TRUE(sharedchat::alsoIn("11", {"11"}, moderates).isEmpty());
    EXPECT_TRUE(sharedchat::alsoIn("11", session, [](const QString &) {
                    return false;
                }).isEmpty());
    // A channel named twice stays one
    EXPECT_EQ(sharedchat::alsoIn("11", {"22", "22"}, moderates),
              QStringList{"22"});
}

TEST(FlexiiSharedChat, TheChatSaysWhatWasCarriedOver)
{
    EXPECT_EQ(sharedchat::noteFor("zarbex", {.duration = 600}),
              "Shared Chat: in #zarbex ebenfalls für 10m getimeoutet.");
    EXPECT_EQ(sharedchat::noteFor("zarbex", {}),
              "Shared Chat: in #zarbex ebenfalls gebannt.");
    EXPECT_EQ(sharedchat::noteFor("zarbex", {.lifted = true}),
              "Shared Chat: in #zarbex ebenfalls aufgehoben.");
}

TEST(FlexiiUserNotes, ANoteBecomesOneLineForTheList)
{
    EXPECT_EQ(usernotes::oneLine("  kennt sich mit OBS aus  "),
              "kennt sich mit OBS aus");
    // Only the first line, and it says that there is more
    EXPECT_EQ(usernotes::oneLine("Bruder von zarbex\nschreibt viel"),
              "Bruder von zarbex…");
    EXPECT_EQ(usernotes::oneLine("abcdefghij", 4), "abcd…");
    EXPECT_EQ(usernotes::oneLine(""), "");
}

TEST(FlexiiSavedMessages, TheSameMessageIsKeptUnderTheSameName)
{
    auto message = std::make_shared<Message>();
    message->id = "abc-123";
    message->loginName = "sonkertd";
    message->messageText = "hallo";

    const auto id = SavedMessages::idFor("zarbex", message);
    EXPECT_FALSE(id.isEmpty());
    EXPECT_EQ(SavedMessages::idFor("zarbex", message), id);
    // The same message in another channel is another entry
    EXPECT_NE(SavedMessages::idFor("fx_flexii", message), id);
    EXPECT_EQ(SavedMessages::idFor("zarbex", nullptr), "");

    // Without an id of its own - a system message - the text stands for it
    auto system = std::make_shared<Message>();
    system->loginName = "sonkertd";
    system->messageText = "hallo";
    const auto systemId = SavedMessages::idFor("zarbex", system);
    auto other = std::make_shared<Message>();
    other->loginName = "sonkertd";
    other->messageText = "tschüss";
    EXPECT_NE(SavedMessages::idFor("zarbex", other), systemId);
}

TEST(FlexiiSavedMessages, TwoClipsAreTwoEntriesThoughTheyReadTheSame)
{
    MockApplication app;
    // The note about a fresh clip: the same words every time, the address
    // only behind one of them
    const auto note = [](const QString &id) {
        MessageBuilder builder;
        builder->messageText = "Clip created! Link copied - or edit it in "
                               "browser.";
        builder
            .emplace<TextElement>("Link copied", MessageElementFlag::Text,
                                  MessageColor::Link)
            ->setLink(Link(Link::CopyToClipboard,
                           "https://clips.twitch.tv/" + id));
        return builder.release();
    };

    const auto first = note("AbcDef");
    const auto second = note("GhiJkl");
    EXPECT_NE(SavedMessages::idFor("zarbex", first),
              SavedMessages::idFor("zarbex", second));
    EXPECT_EQ(SavedMessages::linksOf(first),
              QStringList{"https://clips.twitch.tv/AbcDef"});
}

TEST(FlexiiSavedMessages, AKeptLinkStaysAWayThere)
{
    MockApplication app;
    // Written out in the text
    const SavedMessages::Entry written{
        .id = "1",
        .when = QDateTime::currentDateTimeUtc(),
        .channel = "zarbex",
        .displayName = "SonkerTD",
        .login = "sonkertd",
        .text = "guck mal https://clips.twitch.tv/AbcDef",
    };
    EXPECT_EQ(SavedMessages::messageFor(written)->messageText,
              "#zarbex SonkerTD: guck mal https://clips.twitch.tv/AbcDef");

    // Only pointed at - the address joins the line, so the tab keeps it
    auto hidden = written;
    hidden.id = "2";
    hidden.text = "Clip created!";
    hidden.links = {"https://clips.twitch.tv/AbcDef"};
    EXPECT_EQ(SavedMessages::messageFor(hidden)->messageText,
              "#zarbex SonkerTD: Clip created! "
              "https://clips.twitch.tv/AbcDef");

    // What the file keeps
    const auto back = SavedMessages::Entry::fromJson(hidden.toJson());
    EXPECT_EQ(back.links, hidden.links);
}

TEST(FlexiiSavedMessages, WhatIsKeptSurvivesTheFile)
{
    const SavedMessages::Entry entry{
        .id = "deadbeef",
        // Whole seconds, as the file keeps them
        .when = QDateTime::fromString("2026-09-24T11:30:00Z", Qt::ISODate),
        .channel = "zarbex",
        .displayName = "SonkerTD",
        .login = "sonkertd",
        .text = "das merk ich mir",
    };
    const auto back = SavedMessages::Entry::fromJson(entry.toJson());
    EXPECT_EQ(back.id, "deadbeef");
    EXPECT_EQ(back.when, entry.when);
    EXPECT_EQ(back.channel, "zarbex");
    EXPECT_EQ(back.displayName, "SonkerTD");
    EXPECT_EQ(back.login, "sonkertd");
    EXPECT_EQ(back.text, "das merk ich mir");
}

TEST(FlexiiSavedMessages, TheEntrySaysWhereItCameFrom)
{
    MockApplication app;
    const SavedMessages::Entry entry{
        .id = "deadbeef",
        .when = QDateTime::currentDateTimeUtc(),
        .channel = "zarbex",
        .displayName = "SonkerTD",
        .login = "sonkertd",
        .text = "das merk ich mir",
    };
    const auto message = SavedMessages::messageFor(entry, QColor(0, 0, 255, 90));
    EXPECT_EQ(message->messageText, "#zarbex SonkerTD: das merk ich mir");
    EXPECT_TRUE(message->flags.has(MessageFlag::Highlighted));
    EXPECT_TRUE(message->flags.has(MessageFlag::DoNotLog));
}

TEST(FlexiiSavedMessages, TheColourOnlyCountsWhileItIsSwitchedOn)
{
    MockApplication app;
    auto *s = getSettings();
    EXPECT_FALSE(s->savedMessagesColored.getDefaultValue());
    EXPECT_FALSE(SavedMessages::color().isValid());

    s->savedMessagesColored.setValue(true);
    EXPECT_TRUE(SavedMessages::color().isValid());
    s->savedMessagesColored.setValue(false);
}

TEST(FlexiiBadgeAlerts, OneSoundForABatchTheMostPressingKind)
{
    using Kind = BadgeAlerts::Kind;
    EXPECT_FALSE(BadgeAlerts::soundKind({}).has_value());
    EXPECT_EQ(BadgeAlerts::soundKind({{Kind::NewOnTwitch, bbBadge("1")},
                                      {Kind::Upcoming, bbBadge("2")}}),
              Kind::Upcoming);
    EXPECT_EQ(BadgeAlerts::soundKind({{Kind::Upcoming, bbBadge("1")},
                                      {Kind::Available, bbBadge("2")}}),
              Kind::Available);
    EXPECT_EQ(BadgeAlerts::soundKind({{Kind::Available, bbBadge("1")},
                                      {Kind::Ending, bbBadge("2")}}),
              Kind::Ending);
}

TEST(FlexiiBadgeAlerts, EveryKindKeepsItsOwnSound)
{
    MockApplication app;
    auto *s = getSettings();
    // Nothing picked is the ping Chatterino plays anyway
    EXPECT_EQ(BadgeAlerts::soundFor(BadgeAlerts::Kind::Available), "");

    s->badgeSoundEnding.setValue("qrc:/sounds/ding.wav");
    EXPECT_EQ(BadgeAlerts::soundFor(BadgeAlerts::Kind::Ending),
              "qrc:/sounds/ding.wav");
    EXPECT_EQ(BadgeAlerts::soundFor(BadgeAlerts::Kind::Upcoming), "");
    s->badgeSoundEnding.setValue("");
}

TEST(FlexiiModChanges, ComingAndGoingKeepTheirOwnSounds)
{
    MockApplication app;
    auto *s = getSettings();
    EXPECT_EQ(ModChanges::soundFor(true), "");

    s->modChangesSoundAdded.setValue("qrc:/sounds/ding.wav");
    EXPECT_EQ(ModChanges::soundFor(true), "qrc:/sounds/ding.wav");
    EXPECT_EQ(ModChanges::soundFor(false), "");
    s->modChangesSoundAdded.setValue("");
}

TEST(FlexiiHallOfBadges, APriceNotSaidIsNotKnown)
{
    EXPECT_FALSE(
        hallofbadges::normalize(QJsonObject{{"id", "1"}}).paid.has_value());
    EXPECT_EQ(
        hallofbadges::normalize(QJsonObject{{"id", "1"}, {"price", "FREE"}})
            .paid,
        false);
}

TEST(FlexiiMentionFlash, ItBlinksThreeTimesAndEndsClean)
{
    using namespace chatterino::mentionflash;

    // Nothing at the start and nothing at the end - the message has to be
    // left as it was
    EXPECT_NEAR(shapeAt(0.0), 1.0, 0.001);
    EXPECT_NEAR(shapeAt(1.0), 1.0, 0.001);

    // Three turns on, each a little weaker than the one before
    const auto first = shapeAt(1.0 / 6.0);
    const auto second = shapeAt(3.0 / 6.0);
    const auto third = shapeAt(5.0 / 6.0);
    EXPECT_LT(first, 0.1);
    EXPECT_LT(second, 0.3);
    EXPECT_LT(third, 0.5);
    EXPECT_LT(first, second);
    EXPECT_LT(second, third);

    // and in between it is off again
    EXPECT_NEAR(shapeAt(2.0 / 6.0), 1.0, 0.001);
    EXPECT_NEAR(shapeAt(4.0 / 6.0), 1.0, 0.001);
}

TEST(FlexiiMentionFlash, OnlyYourNameCounts)
{
    using namespace chatterino::mentionflash;

    EXPECT_TRUE(namedIn("@fx_flexii schau mal", "fx_flexii"));
    EXPECT_TRUE(namedIn("hey FX_Flexii, kurz?", "fx_flexii"));
    EXPECT_TRUE(namedIn("moin fx_flexii", "FX_Flexii"));

    // A highlight on a word or on someone watched is not a ping
    EXPECT_FALSE(namedIn("die mods sind schon da", "fx_flexii"));
    EXPECT_FALSE(namedIn("", "fx_flexii"));
    EXPECT_FALSE(namedIn("@fx_flexii schau mal", ""));
}

TEST(FlexiiHeaderParts, TheTrackerLinkWantsTheNameSmall)
{
    EXPECT_EQ(headerparts::trackerUrl("Papaplatte"),
              "https://twitchtracker.com/papaplatte");
    EXPECT_EQ(headerparts::trackerUrl(" fx_flexii "),
              "https://twitchtracker.com/fx_flexii");
    EXPECT_EQ(headerparts::trackerUrl(""), "");
    EXPECT_EQ(headerparts::trackerUrl("   "), "");
}

TEST(FlexiiHeaderParts, TheTrackerButtonIsOneOfTheParts)
{
    MockApplication app;
    using headerparts::Part;

    const auto &info = headerparts::info(Part::Tracker);
    EXPECT_EQ(info.id, "tracker");
    EXPECT_TRUE(info.canHide);

    // It stands between the mod tools and the menu, and an order saved
    // before it existed puts it back in that place
    const auto order = headerparts::parseOrder(
        "picture,cover,title,activity,mode,moderation,chatters,menu,add");
    const auto at = std::find(order.begin(), order.end(), Part::Tracker);
    ASSERT_NE(at, order.end());
    EXPECT_EQ(*std::prev(at), Part::ModTools);
    EXPECT_EQ(*std::next(at), Part::Clear);

    // and it can be switched off and on again like the others
    EXPECT_TRUE(headerparts::isShown(Part::Tracker));
    headerparts::setShown(Part::Tracker, false);
    EXPECT_FALSE(headerparts::isShown(Part::Tracker));
    headerparts::setShown(Part::Tracker, true);
    EXPECT_TRUE(headerparts::isShown(Part::Tracker));
}

TEST_F(FlexiiActivityGraphFixture, TheChatSpeedIsWhatCameInTheLastMinute)
{
    EXPECT_EQ(this->graph.messagesPerMinute(), 0);

    // Four every half minute is eight a minute, whether the half minute
    // running is through or has just begun
    for (int i = 0; i < 4; i++)
    {
        this->chat();
    }
    this->pass(30);
    EXPECT_EQ(this->graph.messagesPerMinute(), 8);

    // Steady stays steady, half minute after half minute
    for (int round = 0; round < 4; round++)
    {
        for (int i = 0; i < 4; i++)
        {
            this->chat();
        }
        this->pass(30);
        EXPECT_EQ(this->graph.messagesPerMinute(), 8) << "round " << round;
    }

    // Counted against the time it really covers: eight within fifteen
    // seconds is a faster chat, not the same one
    for (int i = 0; i < 8; i++)
    {
        this->chat();
    }
    this->pass(15);
    EXPECT_GT(this->graph.messagesPerMinute(), 8);

    // and what is older than a minute does not count any more
    this->pass(120);
    EXPECT_EQ(this->graph.messagesPerMinute(), 0);
}

TEST(FlexiiActivityGraphLabels, ALengthIsSaidInHoursAndMinutes)
{
    EXPECT_EQ(ActivityGraph::lengthLabel(0), "0 Min.");
    EXPECT_EQ(ActivityGraph::lengthLabel(59), "0 Min.");
    EXPECT_EQ(ActivityGraph::lengthLabel(42 * 60), "42 Min.");
    EXPECT_EQ(ActivityGraph::lengthLabel(3600), "1 Std. 0 Min.");
    EXPECT_EQ(ActivityGraph::lengthLabel((3600 * 2) + (13 * 60)),
              "2 Std. 13 Min.");
}

namespace {

/// A live stream, as the title bar sees one
TwitchChannel::StreamStatus sampleStream()
{
    TwitchChannel::StreamStatus status;
    status.live = true;
    status.streamType = "live";
    status.uptime = "2h 13m";
    status.viewerCount = 1234;
    status.game = "Just Chatting";
    status.title = "Titel";
    return status;
}

}  // namespace

TEST(FlexiiHeaderNumbers, EachNumberOnlyWhereItIsSwitchedOn)
{
    MockApplication app;
    auto *s = getSettings();
    const headerparts::Extras extras{
        .followers = 48250,
        .chatters = 1730,
        .messagesPerMinute = 42,
        .viewerTrend = 0.18,
    };

    // Nothing switched on, nothing said
    EXPECT_EQ(headerparts::extrasAfterName(extras), "");

    s->headerFollowers.setValue(true);
    EXPECT_TRUE(headerparts::extrasAfterName(extras).contains("Follows"));
    EXPECT_FALSE(headerparts::extrasAfterName(extras).contains("im Chat"));

    s->headerChatters.setValue(true);
    s->headerMessageRate.setValue(true);
    const auto text = headerparts::extrasAfterName(extras);
    EXPECT_TRUE(text.contains("im Chat")) << text.toStdString();
    EXPECT_TRUE(text.contains("42/min")) << text.toStdString();

    // A number nobody knows yet is simply left out
    EXPECT_EQ(headerparts::extrasAfterName({}), "");

    s->headerFollowers.setValue(false);
    s->headerChatters.setValue(false);
    s->headerMessageRate.setValue(false);
}

TEST(FlexiiHeaderNumbers, TheTrendStandsBehindTheViewers)
{
    MockApplication app;
    auto *s = getSettings();
    s->headerViewerCount.setValue(true);
    s->headerViewerTrend.setValue(true);

    auto title = headerparts::titleAfterName(sampleStream(),
                                             {.viewerTrend = 0.18});
    EXPECT_TRUE(title.contains("↑18 %")) << title.toStdString();

    title = headerparts::titleAfterName(sampleStream(), {.viewerTrend = -0.2});
    EXPECT_TRUE(title.contains("↓20 %")) << title.toStdString();

    // A channel holding steady says nothing
    title = headerparts::titleAfterName(sampleStream(), {.viewerTrend = 0.01});
    EXPECT_FALSE(title.contains("↑")) << title.toStdString();
    EXPECT_FALSE(title.contains("↓")) << title.toStdString();

    s->headerViewerCount.setValue(false);
    s->headerViewerTrend.setValue(false);
}

TEST(FlexiiChannelNumbers, TheTrendNeedsSomethingToCompareWith)
{
    using namespace chatterino::channelnumbers;
    forget();

    const auto start = QDateTime::currentDateTimeUtc();

    // One count on its own says nothing
    noteViewers("1", 1000, start);
    EXPECT_FALSE(viewerTrend("1", start).has_value());

    // and neither do two a few minutes apart - that is noise, not a trend
    noteViewers("1", 1100, start.addSecs(5 * 60));
    EXPECT_FALSE(viewerTrend("1", start.addSecs(5 * 60)).has_value());

    // Half an hour later it is worth saying: a fifth more
    noteViewers("1", 1200, start.addSecs(30 * 60));
    const auto trend = viewerTrend("1", start.addSecs(30 * 60));
    ASSERT_TRUE(trend.has_value());
    EXPECT_NEAR(*trend, 0.2, 0.001);

    // Once the newest count is old - the channel went offline - nothing
    EXPECT_FALSE(viewerTrend("1", start.addSecs(60 * 60)).has_value());

    // and a channel nobody watched has no trend either
    EXPECT_FALSE(viewerTrend("nobody", start).has_value());
    forget();
}

TEST(FlexiiChannelNumbers, OldCountsAreLetGo)
{
    using namespace chatterino::channelnumbers;
    forget();

    const auto start = QDateTime::currentDateTimeUtc();
    noteViewers("1", 1000, start);
    noteViewers("1", 1100, start.addSecs(30 * 60));
    // Three hours on, the first one is long gone - the trend can only
    // reach back as far as what is kept
    noteViewers("1", 1200, start.addSecs(3 * 3600));
    noteViewers("1", 1300, start.addSecs((3 * 3600) + (30 * 60)));

    const auto now = start.addSecs((3 * 3600) + (30 * 60));
    const auto trend = viewerTrend("1", now);
    ASSERT_TRUE(trend.has_value());
    // 1200 -> 1300, not 1000 -> 1300
    EXPECT_NEAR(*trend, 100.0 / 1200.0, 0.001);
    forget();
}

TEST(FlexiiHeaderNumbers, TheNumbersStandBeforeTheStreamTitle)
{
    MockApplication app;
    auto *s = getSettings();
    s->headerViewerCount.setValue(true);
    s->headerStreamTitle.setValue(true);
    s->headerGame.setValue(true);
    s->headerFollowers.setValue(true);
    s->headerMessageRate.setValue(true);

    const auto title = headerparts::titleAfterName(
        sampleStream(), {.followers = 48250, .messagesPerMinute = 42});

    // The stream's title is cut when the header is narrow - anything behind
    // it would never be seen
    const auto followersAt = title.indexOf("Follows");
    const auto rateAt = title.indexOf("42/min");
    const auto titleAt = title.indexOf("Titel");
    ASSERT_NE(followersAt, -1) << title.toStdString();
    ASSERT_NE(rateAt, -1) << title.toStdString();
    ASSERT_NE(titleAt, -1) << title.toStdString();
    EXPECT_LT(followersAt, titleAt) << title.toStdString();
    EXPECT_LT(rateAt, titleAt) << title.toStdString();
    // and they keep to the viewer count, before the category
    EXPECT_LT(rateAt, title.indexOf("Just Chatting")) << title.toStdString();

    s->headerViewerCount.setValue(false);
    s->headerStreamTitle.setValue(false);
    s->headerGame.setValue(false);
    s->headerFollowers.setValue(false);
    s->headerMessageRate.setValue(false);
}

TEST(FlexiiHeaderParts, PartsCanBeWidenedAndSetApart)
{
    MockApplication app;
    using headerparts::Part;

    // Nothing changed to begin with - the header Chatterino has
    EXPECT_EQ(headerparts::spacing(), 0);
    EXPECT_EQ(headerparts::widthDelta(Part::Menu), 0);

    headerparts::setWidthDelta(Part::Menu, 6);
    headerparts::setSpacing(8);
    EXPECT_EQ(headerparts::widthDelta(Part::Menu), 6);
    EXPECT_EQ(headerparts::spacing(), 8);

    // Dragged past what is sensible, it stops
    headerparts::setWidthDelta(Part::Menu, 500);
    EXPECT_EQ(headerparts::widthDelta(Part::Menu), headerparts::MOST_DELTA);
    headerparts::setSpacing(-5);
    EXPECT_EQ(headerparts::spacing(), 0);
    headerparts::setSpacing(500);
    EXPECT_EQ(headerparts::spacing(), headerparts::MOST_SPACING);

    // The title and the curve take what is left, so they are not dragged
    EXPECT_FALSE(headerparts::canResize(Part::Title));
    EXPECT_FALSE(headerparts::canResize(Part::Activity));
    EXPECT_FALSE(headerparts::canResize(Part::Mode));
    EXPECT_TRUE(headerparts::canResize(Part::Picture));
    headerparts::setWidthDelta(Part::Title, 10);
    EXPECT_EQ(headerparts::widthDelta(Part::Title), 0);

    // and everything goes back together
    headerparts::reset();
    EXPECT_EQ(headerparts::spacing(), 0);
    EXPECT_EQ(headerparts::widthDelta(Part::Menu), 0);
}

TEST(FlexiiHeaderParts, AColourBelongsToOnePartAlone)
{
    MockApplication app;
    using headerparts::Item;

    EXPECT_FALSE(headerparts::anyColor());
    EXPECT_FALSE(headerparts::colorOf(Item::Followers).isValid());

    headerparts::setColorOf(Item::Followers, QColor("#ffb185ff"));
    EXPECT_TRUE(headerparts::anyColor());
    EXPECT_EQ(headerparts::colorOf(Item::Followers).name(QColor::HexArgb),
              "#ffb185ff");
    EXPECT_FALSE(headerparts::colorOf(Item::Rate).isValid());

    // An invalid colour takes it back to the title's own
    headerparts::setColorOf(Item::Followers, QColor());
    EXPECT_FALSE(headerparts::colorOf(Item::Followers).isValid());
    EXPECT_FALSE(headerparts::anyColor());
}

TEST(FlexiiHeaderNumbers, AColouredPartIsMarkedWhereItStands)
{
    MockApplication app;
    auto *s = getSettings();
    s->headerViewerCount.setValue(true);
    s->headerFollowers.setValue(true);
    headerparts::setColorOf(headerparts::Item::Followers, QColor("#ffb185ff"));

    std::vector<headerparts::Run> runs;
    const auto title =
        headerparts::titleAfterName(sampleStream(), {.followers = 48250},
                                    &runs);

    ASSERT_EQ(runs.size(), 1u);
    // The separator before it keeps the title's colour
    // The number itself is written the way the system writes numbers
    EXPECT_TRUE(title.mid(runs.at(0).from, runs.at(0).length)
                    .endsWith("Follows"))
        << title.toStdString();
    EXPECT_TRUE(title.mid(runs.at(0).from, runs.at(0).length).contains("250"))
        << title.toStdString();
    EXPECT_EQ(runs.at(0).color.name(QColor::HexArgb), "#ffb185ff");

    // Dropping the name moves the marks along with the text
    std::vector<headerparts::Run> moved = runs;
    const auto whole = headerparts::composeTitle("kanal", title, false, &moved);
    ASSERT_EQ(moved.size(), 1u);
    EXPECT_TRUE(whole.mid(moved.at(0).from, moved.at(0).length)
                    .endsWith("Follows"))
        << whole.toStdString();

    headerparts::setColorOf(headerparts::Item::Followers, QColor());
    s->headerViewerCount.setValue(false);
    s->headerFollowers.setValue(false);
}

TEST(FlexiiHeaderNumbers, ColoursLandOnTheirOwnPartInAWholeTitle)
{
    MockApplication app;
    auto *s = getSettings();
    s->headerChannelName.setValue(false);
    s->headerLiveMarker.setValue(false);
    s->headerUptime.setValue(true);
    s->headerViewerCount.setValue(true);
    s->headerFollowers.setValue(true);
    s->headerMessageRate.setValue(true);
    s->headerGame.setValue(true);
    s->headerStreamTitle.setValue(true);

    using headerparts::Item;
    headerparts::setColorOf(Item::Uptime, QColor("#ff111111"));
    headerparts::setColorOf(Item::Viewers, QColor("#ff222222"));
    headerparts::setColorOf(Item::Followers, QColor("#ff333333"));
    headerparts::setColorOf(Item::Rate, QColor("#ff444444"));
    headerparts::setColorOf(Item::Game, QColor("#ff555555"));

    TwitchChannel::StreamStatus status;
    status.live = true;
    status.streamType = "live";
    status.uptime = "4h 22m";
    status.viewerCount = 9;
    status.game = "GeoBingo.io";
    status.title = "VOLLER LULLE";

    std::vector<headerparts::Run> runs;
    const auto after = headerparts::titleAfterName(
        status, {.followers = 119, .messagesPerMinute = 1}, &runs);
    const auto title = headerparts::composeTitle("kanal", after, true, &runs);

    for (const auto &run : runs)
    {
        qInfo() << run.color.name() << "->"
                << title.mid(run.from, run.length);
    }
    qInfo() << "Titel:" << title;

    const auto covers = [&](const QColor &color) {
        for (const auto &run : runs)
        {
            if (run.color == color)
            {
                return title.mid(run.from, run.length);
            }
        }
        return QString("<fehlt>");
    };
    EXPECT_EQ(covers(QColor("#ff111111")), "4h 22m");
    EXPECT_EQ(covers(QColor("#ff222222")), "9");
    EXPECT_EQ(covers(QColor("#ff333333")), "119 Follows");
    EXPECT_EQ(covers(QColor("#ff444444")), "1/min");
    EXPECT_EQ(covers(QColor("#ff555555")), "GeoBingo.io");

    headerparts::reset();
}

namespace {

/// Everything the title can say, switched on together
void everythingOn(Settings &s)
{
    s.headerChannelName.setValue(true);
    s.headerLiveMarker.setValue(true);
    s.headerUptime.setValue(true);
    s.headerViewerCount.setValue(true);
    s.headerViewerTrend.setValue(true);
    s.headerFollowers.setValue(true);
    s.headerChatters.setValue(true);
    s.headerMessageRate.setValue(true);
    s.headerGame.setValue(true);
    s.headerStreamTitle.setValue(true);
}

/// The stretch @a item was given a colour for, as it stands in @a title
QString coveredBy(const QString &title,
                  const std::vector<headerparts::Run> &runs,
                  headerparts::Item item)
{
    const auto color = headerparts::colorOf(item);
    for (const auto &run : runs)
    {
        if (run.color == color)
        {
            return title.mid(run.from, run.length);
        }
    }
    return QStringLiteral("<ohne Farbe>");
}

}  // namespace

TEST(FlexiiHeaderNumbers, EveryPartIsColouredWholeAndOnItsOwn)
{
    MockApplication app;
    auto *s = getSettings();
    everythingOn(*s);

    using headerparts::Item;
    // A colour of its own for each, so none can be mistaken for another
    const std::vector<std::pair<Item, QString>> colors{
        {Item::Name, "#ff010101"},   {Item::Live, "#ff020202"},
        {Item::Uptime, "#ff030303"}, {Item::Viewers, "#ff040404"},
        {Item::Trend, "#ff050505"},  {Item::Followers, "#ff060606"},
        {Item::Chatters, "#ff070707"}, {Item::Rate, "#ff080808"},
        {Item::Game, "#ff090909"},   {Item::StreamTitle, "#ff0a0a0a"},
    };
    for (const auto &[item, color] : colors)
    {
        headerparts::setColorOf(item, QColor(color));
    }

    TwitchChannel::StreamStatus status;
    status.live = true;
    status.streamType = "live";
    status.uptime = "2h 13m";
    status.viewerCount = 1234;
    status.game = "Just Chatting";
    status.title = "Titel des Streams";

    const headerparts::Extras extras{
        .followers = 48250,
        .chatters = 1730,
        .messagesPerMinute = 42,
        .viewerTrend = 0.18,
    };

    // With the channel's name in front of it
    std::vector<headerparts::Run> runs;
    auto after = headerparts::titleAfterName(status, extras, &runs);
    auto title = headerparts::composeTitle("kanal", after, true, &runs);

    EXPECT_EQ(coveredBy(title, runs, Item::Name), "kanal");
    EXPECT_EQ(coveredBy(title, runs, Item::Live), "(live)");
    EXPECT_EQ(coveredBy(title, runs, Item::Uptime), "2h 13m");
    EXPECT_EQ(coveredBy(title, runs, Item::Viewers), localizeNumbers(1234));
    EXPECT_EQ(coveredBy(title, runs, Item::Trend), "↑18 %");
    EXPECT_EQ(coveredBy(title, runs, Item::Followers),
              localizeNumbers(48250) + " Follows");
    EXPECT_EQ(coveredBy(title, runs, Item::Chatters),
              localizeNumbers(1730) + " im Chat");
    EXPECT_EQ(coveredBy(title, runs, Item::Rate), "42/min");
    EXPECT_EQ(coveredBy(title, runs, Item::Game), "Just Chatting");
    EXPECT_EQ(coveredBy(title, runs, Item::StreamTitle), "Titel des Streams");

    // and with the picture standing in for the name
    s->headerChannelName.setValue(false);
    runs.clear();
    after = headerparts::titleAfterName(status, extras, &runs);
    title = headerparts::composeTitle("kanal", after, true, &runs);

    EXPECT_FALSE(title.contains("kanal")) << title.toStdString();
    EXPECT_EQ(coveredBy(title, runs, Item::Live), "(live)");
    EXPECT_EQ(coveredBy(title, runs, Item::Uptime), "2h 13m");
    EXPECT_EQ(coveredBy(title, runs, Item::Viewers), localizeNumbers(1234));
    EXPECT_EQ(coveredBy(title, runs, Item::Trend), "↑18 %");
    EXPECT_EQ(coveredBy(title, runs, Item::Followers),
              localizeNumbers(48250) + " Follows");
    EXPECT_EQ(coveredBy(title, runs, Item::Chatters),
              localizeNumbers(1730) + " im Chat");
    EXPECT_EQ(coveredBy(title, runs, Item::Rate), "42/min");
    EXPECT_EQ(coveredBy(title, runs, Item::Game), "Just Chatting");
    EXPECT_EQ(coveredBy(title, runs, Item::StreamTitle), "Titel des Streams");

    // Nothing is marked twice, and no mark points past the end
    for (const auto &run : runs)
    {
        EXPECT_GE(run.from, 0);
        EXPECT_LE(run.from + run.length, int(title.size()))
            << title.toStdString();
    }

    headerparts::reset();
}

TEST(FlexiiHeaderNumbers, TheViewersKeepTheirTotalAndARerunIsMarkedToo)
{
    MockApplication app;
    auto *s = getSettings();
    everythingOn(*s);
    s->headerChannelName.setValue(false);

    using headerparts::Item;
    headerparts::setColorOf(Item::Viewers, QColor("#ff040404"));
    headerparts::setColorOf(Item::Live, QColor("#ff020202"));

    TwitchChannel::StreamStatus status;
    status.live = true;
    status.rerun = true;
    status.streamType = "rerun";
    status.uptime = "1h";
    status.viewerCount = 900;
    status.sharedParticipantCount = 2;
    status.sharedViewerCount = 5000;

    std::vector<headerparts::Run> runs;
    const auto after = headerparts::titleAfterName(status, {}, &runs);
    const auto title = headerparts::composeTitle("kanal", after, true, &runs);

    // A Stream Together says both numbers, and they belong together
    EXPECT_EQ(coveredBy(title, runs, Item::Viewers),
              localizeNumbers(900) + " (" + localizeNumbers(5000) + " total)");
    EXPECT_EQ(coveredBy(title, runs, Item::Live), "(rerun)");

    headerparts::reset();
}

TEST(FlexiiHeaderNumbers, AChannelThatIsNotLiveMarksItsNumbersToo)
{
    MockApplication app;
    auto *s = getSettings();
    everythingOn(*s);

    using headerparts::Item;
    headerparts::setColorOf(Item::Followers, QColor("#ff060606"));
    headerparts::setColorOf(Item::Chatters, QColor("#ff070707"));
    headerparts::setColorOf(Item::Rate, QColor("#ff080808"));

    std::vector<headerparts::Run> runs;
    const auto text = headerparts::extrasAfterName(
        {.followers = 48250, .chatters = 1730, .messagesPerMinute = 42}, &runs);

    EXPECT_EQ(coveredBy(text, runs, Item::Followers),
              localizeNumbers(48250) + " Follows");
    EXPECT_EQ(coveredBy(text, runs, Item::Chatters),
              localizeNumbers(1730) + " im Chat");
    EXPECT_EQ(coveredBy(text, runs, Item::Rate), "42/min");

    headerparts::reset();
}

TEST(FlexiiAdvanced, WithoutTheAccountItStaysShut)
{
    MockApplication app;

    // No account at all - nothing of it is there
    advanced::stopPretending();
    EXPECT_FALSE(advanced::unlocked());
    EXPECT_EQ(advanced::owner(), "fx_flexii");

    advanced::pretendUnlocked(true);
    EXPECT_TRUE(advanced::unlocked());
    advanced::pretendUnlocked(false);
    EXPECT_FALSE(advanced::unlocked());
    advanced::stopPretending();
}

TEST(FlexiiAdvanced, TheAccountsButtonsAreOfferedOnlyToIt)
{
    MockApplication app;
    const QStringList own{inputbuttons::MOD_ASSIST,
                          inputbuttons::AUTO_MESSAGES};

    advanced::pretendUnlocked(false);
    for (const auto &key : inputbuttons::defaults())
    {
        EXPECT_EQ(inputbuttons::ownerOnly(key), own.contains(key));
        EXPECT_EQ(inputbuttons::offered(key), !own.contains(key));
    }

    advanced::pretendUnlocked(true);
    for (const auto &key : inputbuttons::defaults())
    {
        EXPECT_TRUE(inputbuttons::offered(key));
    }
    advanced::stopPretending();
}

TEST(FlexiiAdvanced, LockedNothingIsPutInPlaceForTheWatchedPeople)
{
    MockApplication app;
    auto *s = getSettings();
    s->watchedPeopleEnabled.setValue(true);
    s->watchedPeople.setValue("zarbex");

    const auto filterCount = [] {
        return getSettings()->filterRecords.raw().size();
    };
    const auto before = filterCount();

    // Shut: no filter, no quiet highlight - the program stays as it was
    advanced::stopPretending();
    WatchedPeople::sync();
    EXPECT_EQ(filterCount(), before);

    // and with the account it belongs to, the filter is put in place
    advanced::pretendUnlocked(true);
    WatchedPeople::sync();
    EXPECT_GT(filterCount(), before);

    bool found = false;
    for (const auto &record : getSettings()->filterRecords.raw())
    {
        if (record->getName() == "Leute im Blick")
        {
            found = true;
        }
    }
    EXPECT_TRUE(found);

    advanced::stopPretending();
    s->watchedPeopleEnabled.setValue(false);
    s->watchedPeople.setValue("");
    WatchedPeople::sync();
}

TEST(FlexiiBundledPlugins, TheOneThatIsNeededComesOn)
{
    MockApplication app;
    auto *s = getSettings();
    s->pluginsEnabled.setValue(false);
    s->enabledPlugins.setValue({});

    // Only the one the rest is built on, and with it the plugin support
    enableBundledPlugins({"crossbanned", "WhoseTheMod"});
    EXPECT_TRUE(s->pluginsEnabled.getValue());
    const auto on = s->enabledPlugins.getValue();
    EXPECT_EQ(on.size(), 1u);
    EXPECT_EQ(on.front(), "WhoseTheMod");

    // Nothing lands in the list twice
    enableBundledPlugins({"WhoseTheMod"});
    EXPECT_EQ(s->enabledPlugins.getValue().size(), 1u);

    // and nothing at all happens for a plugin that was not just installed
    s->enabledPlugins.setValue({});
    s->pluginsEnabled.setValue(false);
    enableBundledPlugins({});
    EXPECT_FALSE(s->pluginsEnabled.getValue());
    EXPECT_TRUE(s->enabledPlugins.getValue().empty());
}

TEST_F(FlexiiActivityGraphFixture, TheChatSpeedSaysWhichWayItIsGoing)
{
    this->graph.followStream("1", this->clock);

    // Too little counted yet - five minutes say nothing about a trend
    for (int i = 0; i < 10; i++)
    {
        this->chat();
        this->chat();
        this->pass(30);
    }
    EXPECT_FALSE(this->graph.rateTrend().has_value());

    // Half an hour at four a minute, steady
    for (int i = 0; i < 60; i++)
    {
        this->chat();
        this->chat();
        this->pass(30);
    }
    const auto steady = this->graph.rateTrend();
    ASSERT_TRUE(steady.has_value());
    EXPECT_NEAR(*steady, 0.0, 0.2) << "a steady chat has no trend";

    // and now it takes off: twice as much in the last minute
    this->chat();
    this->chat();
    this->chat();
    this->chat();
    this->pass(30);
    this->chat();
    this->chat();
    this->chat();
    this->chat();
    this->pass(30);

    const auto faster = this->graph.rateTrend();
    ASSERT_TRUE(faster.has_value());
    EXPECT_GT(*faster, 0.5) << "twice the pace is worth saying";

    // A chat that fell silent goes the other way
    this->pass(60);
    const auto quiet = this->graph.rateTrend();
    ASSERT_TRUE(quiet.has_value());
    EXPECT_LT(*quiet, -0.5);
}

TEST(FlexiiHeaderNumbers, ThePaceCarriesItsArrow)
{
    MockApplication app;
    auto *s = getSettings();
    s->headerMessageRate.setValue(true);
    s->headerMessageRateTrend.setValue(true);

    auto text = headerparts::extrasAfterName(
        {.messagesPerMinute = 42, .rateTrend = 0.30});
    EXPECT_TRUE(text.contains("42/min ↑30 %")) << text.toStdString();

    text = headerparts::extrasAfterName(
        {.messagesPerMinute = 9, .rateTrend = -0.5});
    EXPECT_TRUE(text.contains("9/min ↓50 %")) << text.toStdString();

    // A chat going along as it was says nothing
    text = headerparts::extrasAfterName(
        {.messagesPerMinute = 42, .rateTrend = 0.01});
    EXPECT_TRUE(text.contains("42/min")) << text.toStdString();
    EXPECT_FALSE(text.contains("↑")) << text.toStdString();

    // and without the box ticked there is no arrow either
    s->headerMessageRateTrend.setValue(false);
    text = headerparts::extrasAfterName(
        {.messagesPerMinute = 42, .rateTrend = 0.30});
    EXPECT_FALSE(text.contains("↑")) << text.toStdString();

    s->headerMessageRate.setValue(false);
}

TEST(FlexiiActivityMarks, OnlyWhatFallsInTheStretchAsked)
{
    using namespace chatterino::activitymarks;
    forget();

    const auto now = QDateTime::currentDateTimeUtc();
    note("Kanal", Kind::Mention, "tom", now.addSecs(-3600));
    note("kanal", Kind::Alert, "spammer", now.addSecs(-1800));
    note("kanal", Kind::ModAction, "spammer", now.addSecs(-60));
    note("woanders", Kind::Mention, "tom", now.addSecs(-60));

    // However the channel is written
    const auto all = marks("KANAL", now.addSecs(-7200), now);
    ASSERT_EQ(all.size(), 3u);
    EXPECT_EQ(all.at(0).kind, Kind::Mention);
    EXPECT_EQ(all.at(2).kind, Kind::ModAction);
    EXPECT_EQ(all.at(1).who, "spammer");

    // Only what falls inside
    EXPECT_EQ(marks("kanal", now.addSecs(-900), now).size(), 1u);
    EXPECT_TRUE(marks("kanal", now.addSecs(-7200), now.addSecs(-7000)).empty());
    EXPECT_TRUE(marks("niemand", now.addSecs(-7200), now).empty());

    // and each channel keeps to itself
    EXPECT_EQ(marks("woanders", now.addSecs(-7200), now).size(), 1u);

    EXPECT_EQ(nameOf(Kind::Mention), "Erwähnung");
    EXPECT_EQ(nameOf(Kind::Alert), "Alarm");
    EXPECT_EQ(nameOf(Kind::ModAction), "Moderiert");
    forget();
}

TEST(FlexiiActivityMarks, ALongDayDoesNotGrowWithoutEnd)
{
    using namespace chatterino::activitymarks;
    forget();

    const auto now = QDateTime::currentDateTimeUtc();
    for (size_t i = 0; i < MOST_PER_CHANNEL + 50; i++)
    {
        note("kanal", Kind::Mention, QString::number(i),
             now.addSecs(-qint64(MOST_PER_CHANNEL + 50 - i)));
    }

    const auto kept = marks("kanal", now.addSecs(-100000), now);
    EXPECT_EQ(kept.size(), MOST_PER_CHANNEL);
    // The oldest ones went, the newest stayed
    EXPECT_EQ(kept.back().who, QString::number(MOST_PER_CHANNEL + 49));
    forget();
}

TEST(FlexiiChannelNumbers, WhatWasWatchedOverAStretch)
{
    using namespace chatterino::channelnumbers;
    forget();

    const auto start = QDateTime::currentDateTimeUtc().addSecs(-3600);
    noteViewers("7", 1000, start);
    noteViewers("7", 3000, start.addSecs(600));
    noteViewers("7", 2000, start.addSecs(1200));

    const auto all = viewersBetween("7", start, start.addSecs(1800));
    ASSERT_TRUE(all.has_value());
    EXPECT_EQ(all->average, 2000);
    EXPECT_EQ(all->most, 3000);

    // Only what falls inside the stretch asked about
    const auto later = viewersBetween("7", start.addSecs(900),
                                      start.addSecs(1800));
    ASSERT_TRUE(later.has_value());
    EXPECT_EQ(later->average, 2000);
    EXPECT_EQ(later->most, 2000);

    // and nothing where nothing was counted
    EXPECT_FALSE(viewersBetween("7", start.addSecs(3000),
                                start.addSecs(3600)).has_value());
    EXPECT_FALSE(viewersBetween("niemand", start, start.addSecs(1800))
                     .has_value());
    forget();
}

TEST_F(FlexiiActivityGraphFixture, HoveringSaysHowTheStretchWent)
{
    this->graph.resize(400, 28);
    this->graph.followStream("1", this->clock);
    this->graph.noteCategory("Just Chatting");

    for (int i = 0; i < 40; i++)
    {
        this->chat();
        this->chat();
        this->pass(60);
    }

    // Without the mouse over it, the plain description
    const auto plain = this->graph.description();
    EXPECT_FALSE(plain.contains("Hier:")) << plain.toStdString();

    // With it, the stretch under the mouse comes first, with its numbers
    const auto over = this->graph.description(200);
    EXPECT_TRUE(over.contains("Hier:")) << over.toStdString();
    EXPECT_TRUE(over.contains("Just Chatting")) << over.toStdString();
    EXPECT_TRUE(over.contains("⌀")) << over.toStdString();
    EXPECT_TRUE(over.contains("Spitze")) << over.toStdString();
    // Two every minute
    EXPECT_TRUE(over.contains("⌀ 2/min")) << over.toStdString();
}

TEST_F(FlexiiActivityGraphFixture, MarksAreOnlyCountedWhereTheyAreWanted)
{
    using namespace chatterino::activitymarks;
    forget();
    this->graph.resize(400, 28);
    this->graph.followStream("1", this->clock);
    this->graph.noteCategory("Just Chatting");
    for (int i = 0; i < 20; i++)
    {
        this->chat();
        this->pass(60);
    }

    note("test", Kind::Mention, "tom", this->clock.addSecs(-600));
    note("test", Kind::ModAction, "spammer", this->clock.addSecs(-300));

    auto *s = getSettings();
    // Moderating leaves a lot of them, so those start out hidden
    EXPECT_TRUE(s->curveMarkMentions.getValue());
    EXPECT_FALSE(s->curveMarkActions.getValue());

    auto text = this->graph.description(200);
    EXPECT_TRUE(text.contains("Erwähnung")) << text.toStdString();
    EXPECT_FALSE(text.contains("Moderiert")) << text.toStdString();

    s->curveMarkActions.setValue(true);
    text = this->graph.description(200);
    EXPECT_TRUE(text.contains("Moderiert")) << text.toStdString();

    s->curveMarkMentions.setValue(false);
    s->curveMarkActions.setValue(false);
    text = this->graph.description(200);
    EXPECT_FALSE(text.contains("Erwähnung")) << text.toStdString();
    EXPECT_FALSE(text.contains("Moderiert")) << text.toStdString();

    s->curveMarkMentions.setValue(s->curveMarkMentions.getDefaultValue());
    forget();
}

TEST(FlexiiPerformance, AnimationsRestWhileYouAreElsewhere)
{
    MockApplication app;
    auto *s = getSettings();

    // Animated emotes stand still while another program is in front - with
    // many tabs open that is the single biggest thing being drawn, and
    // Chatterino leaves it off
    EXPECT_TRUE(s->animationsWhenFocused.getValue());

    // The fade stays a choice, off to begin with as every look of ours does
    EXPECT_FALSE(s->fadeInMessages.getDefaultValue());
}

TEST(FlexiiHiddenUsers, HiddenIsHiddenHoweverItIsWritten)
{
    MockApplication app;
    getSettings()->hiddenUsers.setValue("");

    EXPECT_FALSE(hiddenusers::hides("tom"));
    EXPECT_TRUE(hiddenusers::add("@Tom"));
    EXPECT_TRUE(hiddenusers::hides("tom"));
    EXPECT_TRUE(hiddenusers::hides("TOM"));
    // The same one twice changes nothing
    EXPECT_FALSE(hiddenusers::add("tom"));
    EXPECT_EQ(hiddenusers::all().size(), 1);

    EXPECT_TRUE(hiddenusers::remove("TOM"));
    EXPECT_FALSE(hiddenusers::hides("tom"));
    EXPECT_FALSE(hiddenusers::remove("tom"));

    // Several at once, however they are written down
    EXPECT_EQ(hiddenusers::read("@tom, Mira\nkai"),
              (QStringList{"tom", "mira", "kai"}));
    EXPECT_TRUE(hiddenusers::read("").isEmpty());

    getSettings()->hiddenUsers.setValue("");
}

TEST(FlexiiCommandSuggestions, WhatNeedsAModStaysAwayWhereYouAreNone)
{
    using namespace chatterino::completion;

    EXPECT_TRUE(ModAwareCommandStrategy::onlyForMods("ban"));
    EXPECT_TRUE(ModAwareCommandStrategy::onlyForMods("timeout"));
    EXPECT_TRUE(ModAwareCommandStrategy::onlyForMods("blockterm"));
    EXPECT_TRUE(ModAwareCommandStrategy::onlyForMods("Ban"));
    EXPECT_FALSE(ModAwareCommandStrategy::onlyForMods("me"));
    EXPECT_FALSE(ModAwareCommandStrategy::onlyForMods("hide"));
    EXPECT_FALSE(ModAwareCommandStrategy::onlyForMods("clip"));

    const std::vector<CommandItem> items{
        {.name = "ban", .prefix = "/"},
        {.name = "clip", .prefix = "/"},
        {.name = "hide", .prefix = "/"},
    };

    // As a moderator everything stands there
    std::vector<CommandItem> asMod;
    ModAwareCommandStrategy(true, true).apply(items, asMod, "/");
    EXPECT_EQ(asMod.size(), 3u);

    // and otherwise only what is of use
    std::vector<CommandItem> asViewer;
    ModAwareCommandStrategy(true, false).apply(items, asViewer, "/");
    ASSERT_EQ(asViewer.size(), 2u);
    for (const auto &item : asViewer)
    {
        EXPECT_NE(item.name, "ban");
    }
}

TEST(FlexiiHeaderNumbers, BothArrowsShareTheTrendColour)
{
    MockApplication app;
    auto *s = getSettings();
    s->headerViewerCount.setValue(true);
    s->headerViewerTrend.setValue(true);
    s->headerMessageRate.setValue(true);
    s->headerMessageRateTrend.setValue(true);

    using headerparts::Item;
    headerparts::setColorOf(Item::Trend, QColor("#ffec0a0a"));
    headerparts::setColorOf(Item::Rate, QColor("#ff00ff40"));

    std::vector<headerparts::Run> runs;
    const auto title = headerparts::titleAfterName(
        sampleStream(), {.messagesPerMinute = 42, .rateTrend = 0.30,
                         .viewerTrend = 0.18},
        &runs);

    // Both arrows carry the trend colour, the number keeps its own
    QStringList inTrend;
    QStringList inRate;
    for (const auto &run : runs)
    {
        const auto text = title.mid(run.from, run.length);
        if (run.color.name(QColor::HexArgb) == "#ffec0a0a")
        {
            inTrend.append(text);
        }
        if (run.color.name(QColor::HexArgb) == "#ff00ff40")
        {
            inRate.append(text);
        }
    }
    ASSERT_EQ(inTrend.size(), 2) << title.toStdString();
    EXPECT_EQ(inTrend.at(0), "↑18 %");
    EXPECT_EQ(inTrend.at(1), "↑30 %");
    ASSERT_EQ(inRate.size(), 1) << title.toStdString();
    EXPECT_EQ(inRate.at(0), "42/min");

    headerparts::reset();
    s->headerViewerCount.setValue(false);
    s->headerMessageRate.setValue(false);
}

// Emote suggestions appear while a plain word is typed, so no box may take
// the Enter key away from the message. Tab picks what is selected either
// way - that is the pair of keys the switch below settles.
TEST(FlexiiCompletionKeys, ABoxThatOpenedByItselfLeavesEnterAlone)
{
    GenericListModel model;
    GenericListView view;
    view.setModel(&model);

    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);

    // As Chatterino has it: the box takes Enter
    EXPECT_TRUE(view.eventFilter(nullptr, &enter));

    // Switched off, Enter travels on and the message is sent
    view.setInvokeActionOnEnter(false);
    EXPECT_FALSE(view.eventFilter(nullptr, &enter));

    // Tab still picks what is selected, whatever Enter does
    view.setInvokeActionOnTab(true);
    QKeyEvent tab(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
    EXPECT_TRUE(view.eventFilter(nullptr, &tab));

    // And so do the arrow keys
    QKeyEvent down(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
    EXPECT_TRUE(view.eventFilter(nullptr, &down));
}

TEST(FlexiiCompletionKeys, EnterBelongsToTheMessageUnlessTurnedOff)
{
    MockApplication app;

    // Out of the box Enter belongs to the message in every box, so a key
    // macro that types a word and presses Enter once still sends
    EXPECT_TRUE(getSettings()->enterAlwaysSends.getDefaultValue());
    EXPECT_TRUE(getSettings()->enterAlwaysSends.getValue());

    // Turned off, it is Chatterino's own behaviour again
    getSettings()->enterAlwaysSends.setValue(false);
    EXPECT_FALSE(getSettings()->enterAlwaysSends.getValue());
    getSettings()->enterAlwaysSends.setValue(
        getSettings()->enterAlwaysSends.getDefaultValue());
}

// Dragging a border with Alt leaves empty room behind the chat before it
// instead of handing the space to the next one. The room is kept as a share
// of the container, so it holds through a resize - and it may never swallow
// a chat whole.
TEST(FlexiiSplitGap, TheRoomLeavesEveryChatSomethingToStandIn)
{
    const qreal container = 800;
    const qreal slot = 400;
    const qreal minSize = 48;

    // Nothing dragged in, nothing taken away
    EXPECT_EQ(SplitContainer::gapSize(0, container, slot, minSize), 0);
    EXPECT_EQ(SplitContainer::gapSize(-0.5, container, slot, minSize), 0);

    // A quarter of the container is a quarter of the container
    EXPECT_EQ(SplitContainer::gapSize(0.25, container, slot, minSize), 200);

    // More than the chat has to give leaves it its smallest size
    EXPECT_EQ(SplitContainer::gapSize(0.5, container, slot, minSize),
              slot - minSize);

    // And nine tenths is as far as it goes, whatever was dragged
    EXPECT_EQ(SplitContainer::gapSize(2.0, container, container, minSize),
              container * 0.9);

    // A chat that is already at its smallest gives up nothing
    EXPECT_EQ(SplitContainer::gapSize(0.5, container, minSize, minSize), 0);
    EXPECT_EQ(SplitContainer::gapSize(0.5, container, 20, minSize), 0);

    // No container, no room
    EXPECT_EQ(SplitContainer::gapSize(0.5, 0, slot, minSize), 0);
}

// The curve can be left out of a single chat - in the mentions tab, where
// a dozen channels run into one, it says nothing worth the room. What was
// switched off is kept with the tab.
TEST(FlexiiActivityPerSplit, ACurveLeftOutIsKeptWithTheTab)
{
    auto read = [](const char *json) {
        return TabDescriptor::loadFromJSON(
            QJsonDocument::fromJson(QByteArray(json)).object());
    };

    // Nothing written down: the curve is there, as it always was
    auto plain = read(
        R"({"splits2":{"type":"split","data":{"type":"twitch","name":"a"}}})");
    ASSERT_TRUE(plain.rootNode_.has_value());
    const auto *one = std::get_if<SplitNodeDescriptor>(&*plain.rootNode_);
    ASSERT_NE(one, nullptr);
    EXPECT_TRUE(one->showActivity_);

    // Switched off in one chat of a tab, on in the other
    auto mixed = read(R"({"splits2":{"type":"horizontal","items":[
        {"type":"split","data":{"type":"mentions"},"activityGraph":false},
        {"type":"split","data":{"type":"twitch","name":"b"}}]}})");
    ASSERT_TRUE(mixed.rootNode_.has_value());
    const auto *root = std::get_if<ContainerNodeDescriptor>(&*mixed.rootNode_);
    ASSERT_NE(root, nullptr);
    ASSERT_EQ(root->items_.size(), 2);

    const auto *mentions = std::get_if<SplitNodeDescriptor>(&root->items_[0]);
    ASSERT_NE(mentions, nullptr);
    EXPECT_FALSE(mentions->showActivity_);

    const auto *chat = std::get_if<SplitNodeDescriptor>(&root->items_[1]);
    ASSERT_NE(chat, nullptr);
    EXPECT_TRUE(chat->showActivity_);
}

TEST(FlexiiSplitGap, TheRoomIsWrittenDownWithTheLayout)
{
    auto read = [](const char *json) {
        return TabDescriptor::loadFromJSON(
            QJsonDocument::fromJson(QByteArray(json)).object());
    };

    // A tab with a chat above and two beside each other below it, and room
    // dragged in between the two blocks
    auto tab = read(R"({"splits2":{"type":"vertical","items":[
        {"type":"split","data":{"type":"twitch","name":"a"},"gap":0.3},
        {"type":"horizontal","items":[
            {"type":"split","data":{"type":"twitch","name":"b"}},
            {"type":"split","data":{"type":"twitch","name":"c"}}]}]}})");

    ASSERT_TRUE(tab.rootNode_.has_value());
    const auto *root = std::get_if<ContainerNodeDescriptor>(&*tab.rootNode_);
    ASSERT_NE(root, nullptr);
    ASSERT_EQ(root->items_.size(), 2);

    const auto *above = std::get_if<SplitNodeDescriptor>(&root->items_[0]);
    ASSERT_NE(above, nullptr);
    EXPECT_DOUBLE_EQ(above->gap_, 0.3);

    // The block below has none written down, so it has none
    const auto *below = std::get_if<ContainerNodeDescriptor>(&root->items_[1]);
    ASSERT_NE(below, nullptr);
    EXPECT_DOUBLE_EQ(below->gap_, 0);

    // A container can carry the room as well
    auto other = read(R"({"splits2":{"type":"vertical","items":[
        {"type":"horizontal","gap":0.15,"items":[
            {"type":"split","data":{"type":"twitch","name":"b"}}]},
        {"type":"split","data":{"type":"twitch","name":"a"}}]}})");
    ASSERT_TRUE(other.rootNode_.has_value());
    const auto *otherRoot =
        std::get_if<ContainerNodeDescriptor>(&*other.rootNode_);
    ASSERT_NE(otherRoot, nullptr);
    ASSERT_EQ(otherRoot->items_.size(), 2);
    const auto *first =
        std::get_if<ContainerNodeDescriptor>(&otherRoot->items_[0]);
    ASSERT_NE(first, nullptr);
    EXPECT_DOUBLE_EQ(first->gap_, 0.15);
}

namespace {

/// Reaches the protected switches of the banner base
class TestBanner : public SplitBanner
{
public:
    using SplitBanner::isDismissed;
    using SplitBanner::setDismissed;
    using SplitBanner::showUnlessDismissed;
};

}  // namespace

// A banner the user put away has to stay away. Twitch sends an update for a
// running hype train every few seconds, and each one used to open it again.
TEST(FlexiiBanners, WhatWasPutAwayStaysAway)
{
    MockApplication app;
    TestBanner banner;

    EXPECT_FALSE(banner.isDismissed());
    banner.showUnlessDismissed();
    EXPECT_FALSE(banner.isHidden());

    // Put away by hand
    banner.setDismissed(true);
    banner.hide();

    // Every update of the same thing leaves it alone
    banner.showUnlessDismissed();
    banner.showUnlessDismissed();
    EXPECT_TRUE(banner.isHidden());

    // Something new of its own brings it back
    banner.setDismissed(false);
    banner.showUnlessDismissed();
    EXPECT_FALSE(banner.isHidden());
}

// A pinned message pops up once, when it is pinned, and then waits for the
// button. Chatterino takes it away again after half a minute.
TEST(FlexiiBanners, APinnedMessageWaitsForTheButton)
{
    MockApplication app;

    EXPECT_TRUE(getSettings()->alwaysShowPinnedMessage.getDefaultValue());
    EXPECT_TRUE(getSettings()->alwaysShowPinnedMessage.getValue());
}

TEST(FlexiiBanners, AChannelCanBeLeftOutOfTheHypeTrain)
{
    MockApplication app;
    const auto kept = getSettings()->hypeTrainOffChannels.getValue();

    EXPECT_TRUE(banners::hypeShownIn("forsen"));

    // However it is written, it is the same channel
    banners::setHypeShownIn("Forsen", false);
    EXPECT_FALSE(banners::hypeShownIn("forsen"));
    EXPECT_FALSE(banners::hypeShownIn("FORSEN"));

    // and only that one
    EXPECT_TRUE(banners::hypeShownIn("nymn"));

    banners::setHypeShownIn("forsen", true);
    EXPECT_TRUE(banners::hypeShownIn("forsen"));

    // A channel with no name says nothing either way
    EXPECT_TRUE(banners::hypeShownIn(""));

    getSettings()->hypeTrainOffChannels.setValue(kept);
}

TEST(FlexiiCompletion, TheBoxStandsAtTheInput)
{
    // A window standing in the middle of the screen - the box sits right
    // over the input and is centred on it
    const QRect screen(0, 0, 1000, 800);
    const QRect input(100, 700, 400, 40);
    const QSize box(300, 130);

    const auto place = SplitInput::completionPlace(input, box, screen);
    EXPECT_EQ(place.y() + box.height(), input.top());
    EXPECT_EQ(place.x() + box.width() / 2, input.left() + input.width() / 2);
}

TEST(FlexiiCompletion, WithoutRoomAboveItGoesUnder)
{
    // Full screen on a tall screen used to put the box at the very top of
    // the window, far from the input. Where it does not fit over the
    // input, it belongs under it.
    const QRect screen(0, 0, 1000, 800);
    const QRect input(100, 20, 400, 40);
    const QSize box(300, 130);

    const auto place = SplitInput::completionPlace(input, box, screen);
    EXPECT_GE(place.y(), input.bottom());
    EXPECT_LE(place.y() + box.height(), screen.bottom() + 1);
}

TEST(FlexiiCompletion, ItStaysOnTheScreenItIsOn)
{
    // A screen whose corner is not at zero - a second monitor left of and
    // above the first, as one of them has
    const QRect screen(-3000, -475, 1080, 1920);
    const QRect input(-2990, -465 + 1850, 1060, 40);
    const QSize box(300, 130);

    const auto place = SplitInput::completionPlace(input, box, screen);
    EXPECT_GE(place.x(), screen.left());
    EXPECT_GE(place.y(), screen.top());
    EXPECT_LE(place.x() + box.width(), screen.right() + 1);
    EXPECT_LE(place.y() + box.height(), screen.bottom() + 1);
}

namespace {

AutoMessages::Rule autoRule(AutoMessages::Kind kind, int minCount,
                            const QString &reply)
{
    AutoMessages::Rule rule;
    rule.kind = kind;
    rule.minCount = minCount;
    rule.replies = {reply};
    return rule;
}

}  // namespace

TEST(FlexiiAutoMessages, KeepsToWhatWasSaidLately)
{
    const auto start = QDateTime::currentDateTimeUtc();
    const QStringList replies{"@{user} bis aus ist ka", "@{user} bis er off is ka"};
    AutoMessages::ChatMemory memory;

    // Nothing said since the question: there is something to answer
    memory.heard("zarbex", "jesse", "wie lange streamst du heute", start);
    EXPECT_FALSE(memory.answeredSince("zarbex", "jesse", start, replies));

    // The one who asked, and talk about something else, change nothing
    memory.heard("zarbex", "jesse", "hallo??", start.addSecs(1));
    memory.heard("zarbex", "other", "krasser move", start.addSecs(1));
    EXPECT_FALSE(memory.answeredSince("zarbex", "jesse", start, replies));
    // Another name that starts the same is not this person
    memory.heard("zarbex", "other", "@jesse123 lol", start.addSecs(1));
    EXPECT_FALSE(memory.answeredSince("zarbex", "jesse", start, replies));

    // Someone names the person, however it is written
    memory.heard("zarbex", "helper", "@Jesse kp", start.addSecs(2));
    EXPECT_TRUE(memory.answeredSince("zarbex", "jesse", start, replies));
    // ... but not before the question, and not in another channel
    EXPECT_FALSE(memory.answeredSince("zarbex", "jesse", start.addSecs(3), replies));
    EXPECT_FALSE(memory.answeredSince("papaplatte", "jesse", start, replies));

    // Someone says what the answer says, to anyone
    const QStringList link{"Lasst mal liebe da https://www.twitch.tv/noxstasy"};
    memory.heard("zarbex", "x", "wie heißt kenny", start);
    EXPECT_FALSE(memory.answeredSince("zarbex", "x", start, link));
    memory.heard("zarbex", "y", "lasst mal LIEBE da https://www.twitch.tv/noxstasy",
                 start.addSecs(1));
    EXPECT_TRUE(memory.answeredSince("zarbex", "x", start, link));

    // Who had this answer does not get it again for a while, others do
    const auto key = AutoMessages::cooldownKey(1, "zarbex");
    EXPECT_FALSE(memory.answeredLately(key, "jesse", start));
    memory.answered(key, "Jesse", start);
    EXPECT_TRUE(memory.answeredLately(key, "jesse", start.addSecs(599)));
    EXPECT_FALSE(memory.answeredLately(key, "jesse", start.addSecs(600)));
    EXPECT_FALSE(memory.answeredLately(key, "other", start.addSecs(1)));
    EXPECT_FALSE(memory.answeredLately(AutoMessages::cooldownKey(2, "zarbex"),
                                       "jesse", start.addSecs(1)));

    // The same answer never twice in a row while there is another
    for (int random = 0; random < 6; random++)
    {
        const auto first = memory.pickReply("r", replies, random);
        EXPECT_NE(memory.pickReply("r", replies, random), first);
    }
    EXPECT_EQ(memory.pickReply("one", {"nur die"}, 3), "nur die");
    EXPECT_EQ(memory.pickReply("one", {"nur die"}, 3), "nur die");
}

TEST(FlexiiAutoMessages, LeavesWhatIsMeantForSomeoneElse)
{
    const auto check = [](const QString &text, const QString &replyTo = {}) {
        return AutoMessages::meantForSomeoneElse(text, replyTo, "zarbex",
                                                 "fx_flexii");
    };
    EXPECT_FALSE(check("wie lange streamst du heute"));
    EXPECT_FALSE(check("@zarbex wie lange streamst du heute"));
    EXPECT_FALSE(check("@ZARBEX wie lange"));
    EXPECT_FALSE(check("@FX_Flexii wie lange"));
    EXPECT_FALSE(check("wie lange noch @freund"));
    EXPECT_TRUE(check("@freund wie lange streamst du heute"));
    EXPECT_TRUE(check("  @freund wie lange"));
    // A Twitch reply counts by whom it replies to, whatever the text says
    EXPECT_TRUE(check("wie lange noch", "freund"));
    EXPECT_FALSE(check("wie lange noch", "zarbex"));
}

TEST(FlexiiAutoMessages, RememberingIsOnUnlessSwitchedOff)
{
    const auto old = AutoMessages::read(
        R"([{"kind":"chat","text":"hallo","replies":["hi"]}])");
    ASSERT_EQ(old.size(), 1);
    EXPECT_TRUE(old[0].remember);

    auto rules = old;
    rules[0].remember = false;
    const auto back = AutoMessages::read(AutoMessages::write(rules));
    ASSERT_EQ(back.size(), 1);
    EXPECT_FALSE(back[0].remember);
}

TEST(FlexiiAutoMessages, HighestGiftThresholdAnswers)
{
    using Kind = AutoMessages::Kind;
    const std::vector<AutoMessages::Rule> rules{
        autoRule(Kind::Gift, 1, "danke"),
        autoRule(Kind::Gift, 10, "Kussdigga {anzahl}"),
        autoRule(Kind::Gift, 50, "WAHNSINN"),
    };
    const auto now = QDateTime::currentDateTimeUtc();
    AutoMessages::Event event{.kind = Kind::Gift, .channel = "zarbex",
                              .login = "a", .displayName = "A", .count = 10};

    auto index = AutoMessages::pick(rules, event, {}, now);
    ASSERT_TRUE(index.has_value());
    EXPECT_EQ(*index, 1);
    EXPECT_EQ(AutoMessages::fill(rules[*index].replies.first(), event),
              "Kussdigga 10");

    event.count = 1;
    EXPECT_EQ(AutoMessages::pick(rules, event, {}, now), 0);
    event.count = 99;
    EXPECT_EQ(AutoMessages::pick(rules, event, {}, now), 2);

    // Cooling down: nobody steps in for it
    QHash<QString, QDateTime> fired{
        {AutoMessages::cooldownKey(2, "zarbex"), now.addSecs(-3)}};
    EXPECT_FALSE(AutoMessages::pick(rules, event, fired, now).has_value());
}

TEST(FlexiiAutoMessages, PatternFromPlainText)
{
    using Kind = AutoMessages::Kind;
    auto rule = autoRule(Kind::Chat, 1, "@username ich baue ein Haus");
    rule.pattern = AutoMessages::patternFromText(" was baust du , !discord ");
    EXPECT_TRUE(AutoMessages::problemWith(rule.pattern).isEmpty());
    const std::vector<AutoMessages::Rule> rules{rule};
    const auto now = QDateTime::currentDateTimeUtc();

    AutoMessages::Event event{.kind = Kind::Chat, .channel = "zarbex",
                              .login = "tom", .displayName = "Tom",
                              .text = "Hey, WAS   baust du da?"};
    EXPECT_EQ(AutoMessages::pick(rules, event, {}, now), 0);
    EXPECT_EQ(AutoMessages::fill(rule.replies.first(), event),
              "@Tom ich baue ein Haus");
    event.text = "was, baust... du";
    EXPECT_EQ(AutoMessages::pick(rules, event, {}, now), 0);
    event.text = "!discord";
    EXPECT_EQ(AutoMessages::pick(rules, event, {}, now), 0);
    event.text = "etwas baust du";  // "was" inside another word
    EXPECT_FALSE(AutoMessages::pick(rules, event, {}, now).has_value());
    event.text = "was du baust";
    EXPECT_FALSE(AutoMessages::pick(rules, event, {}, now).has_value());

    // Special characters stay plain text
    const auto plus = AutoMessages::patternFromText("c++ (neu)");
    EXPECT_TRUE(AutoMessages::problemWith(plus).isEmpty());
    EXPECT_TRUE(QRegularExpression(plus).match("lernst du c++ (neu)?").hasMatch());
    EXPECT_FALSE(QRegularExpression(plus).match("cxx neu").hasMatch());

    EXPECT_TRUE(AutoMessages::patternFromText(" , ").isEmpty());

    // Punctuation typed in the words counts for nothing - a question finds
    // the same question without its question mark
    const auto question = AutoMessages::patternFromText("wann stream?");
    const auto found = [](const QString &pattern, const QString &message) {
        return QRegularExpression(
                   pattern, QRegularExpression::CaseInsensitiveOption |
                                QRegularExpression::UseUnicodePropertiesOption)
            .match(message)
            .hasMatch();
    };
    EXPECT_TRUE(found(question, "wann stream"));
    EXPECT_TRUE(found(question, "Wann Stream?!"));
    EXPECT_TRUE(found(question, "hey, wann... stream heute"));
    EXPECT_FALSE(found(question, "wanna stream"));

    // & wants every part, in any order
    const auto both = AutoMessages::patternFromText("wann & stream");
    EXPECT_TRUE(found(both, "stream heute? wann denn"));
    EXPECT_FALSE(found(both, "wann denn"));

    // * stands for the rest of the word
    const auto star = AutoMessages::patternFromText("was bau* du");
    EXPECT_TRUE(found(star, "was baust du"));
    EXPECT_TRUE(found(star, "was bau du"));
    EXPECT_FALSE(found(star, "was kaust du"));

    // However it is written, if asked for
    const auto loose = AutoMessages::patternFromText("wann stream", true);
    EXPECT_TRUE(found(loose, "w4nn str3am"));
    EXPECT_TRUE(found(loose, "waaann stream"));
    EXPECT_FALSE(found(AutoMessages::patternFromText("wann stream"),
                       "w4nn str3am"));

    // The words are kept with the rule and the pattern built from them
    auto kept = autoRule(Kind::Chat, 1, "hi");
    kept.text = "wann stream?";
    kept.variants = true;
    const auto back = AutoMessages::read(AutoMessages::write({kept}));
    ASSERT_EQ(back.size(), 1U);
    EXPECT_EQ(back[0].text, "wann stream?");
    EXPECT_TRUE(back[0].variants);
    EXPECT_TRUE(found(back[0].pattern, "w4nn stream"));

    // A pattern the first builder made is turned back into its words
    auto old = autoRule(Kind::Chat, 1, "hi");
    old.pattern = QStringLiteral(
        R"((?<!\w)(?:wann[\s,.!?]+stream\?|was[\s,.!?]+baust[\s,.!?]+du)(?!\w))");
    const auto migrated = AutoMessages::read(AutoMessages::write({old}));
    ASSERT_EQ(migrated.size(), 1U);
    EXPECT_EQ(migrated[0].text, "wann stream?, was baust du");
    EXPECT_TRUE(found(migrated[0].pattern, "wann stream"));
    // A regex written by hand stays as it is
    auto own = autoRule(Kind::Chat, 1, "hi");
    own.pattern = R"(^!discord$)";
    EXPECT_TRUE(AutoMessages::read(AutoMessages::write({own}))[0].text.isEmpty());
    EXPECT_EQ(AutoMessages::fill("{username} usernames {USER}", event),
              "Tom usernames Tom");
}

TEST(FlexiiAutoMessages, OneSentenceFindsTheSameQuestionPutOtherwise)
{
    using Kind = AutoMessages::Kind;
    auto rule = autoRule(Kind::Chat, 1, "{user} bis aus ist ka");
    rule.text = "wie lange streamst du heute?";
    rule.similar = true;
    rule.pattern = AutoMessages::patternFromText(rule.text);

    // The words that matter, cut to their stem - three of four needed
    const auto similar = AutoMessages::similarOf(rule.text, false);
    EXPECT_EQ(similar.words,
              QStringList({"wie", "lang", "stream", "heut"}));
    EXPECT_EQ(similar.needed, 3);

    for (const auto *message :
         {"wie lange stream heute", "Wie lange streamst du heute",
          "wie lange heute noch?", "was sagst du wie lang bist du heute am start",
          "heute wie lange noch", "WIE LANGE HEUTE"})
    {
        EXPECT_TRUE(AutoMessages::matches(rule, message)) << message;
    }
    for (const auto *message :
         {"wie gehts dir heute", "lange nicht gesehen", "stream heute?",
          "wann streamst du"})
    {
        EXPECT_FALSE(AutoMessages::matches(rule, message)) << message;
    }

    // Switched off, the sentence is found only as written
    rule.similar = false;
    EXPECT_FALSE(AutoMessages::matches(rule, "wie lange heute noch?"));
    EXPECT_TRUE(AutoMessages::matches(rule, "Wie lange streamst du heute"));

    // A short question needs all its words
    auto fitna = autoRule(Kind::Chat, 1, "!termine");
    fitna.text = "wann ist fitna?";
    EXPECT_TRUE(AutoMessages::matches(fitna, "Wann fitna"));
    EXPECT_TRUE(AutoMessages::matches(fitna, "fitna wann denn"));
    EXPECT_FALSE(AutoMessages::matches(fitna, "wann stream"));

    // However it is written, if asked for
    auto loose = rule;
    loose.similar = true;
    loose.variants = true;
    EXPECT_TRUE(AutoMessages::matches(loose, "w1e laaange h3ute"));

    // And through pick, as in the chat
    const std::vector<AutoMessages::Rule> rules{loose};
    AutoMessages::Event event{.kind = Kind::Chat, .channel = "zarbex",
                              .login = "tom", .displayName = "Tom",
                              .text = "wie lang bist du heute am start"};
    EXPECT_EQ(AutoMessages::pick(rules, event, {},
                                 QDateTime::currentDateTimeUtc()),
              0);
}

TEST(FlexiiAutoMessages, ChatPatternAndChannel)
{
    using Kind = AutoMessages::Kind;
    auto rule = autoRule(Kind::Chat, 1, "hi {user}");
    rule.pattern = R"(\bwann\s+stream\b)";
    rule.channel = "zarbex";
    const std::vector<AutoMessages::Rule> rules{rule};
    const auto now = QDateTime::currentDateTimeUtc();

    AutoMessages::Event event{.kind = Kind::Chat, .channel = "Zarbex",
                              .login = "a", .displayName = "A",
                              .text = "WANN STREAM heute?"};
    EXPECT_EQ(AutoMessages::pick(rules, event, {}, now), 0);
    event.text = "streamt er wann";
    EXPECT_FALSE(AutoMessages::pick(rules, event, {}, now).has_value());
    event.text = "wann stream";
    event.channel = "trymacs";
    EXPECT_FALSE(AutoMessages::pick(rules, event, {}, now).has_value());

    EXPECT_TRUE(AutoMessages::problemWith(R"(\bok)").isEmpty());
    EXPECT_FALSE(AutoMessages::problemWith("(kaputt").isEmpty());
}

TEST(FlexiiAutoMessages, RulesSurviveSaving)
{
    auto rule = autoRule(AutoMessages::Kind::Raid, 5, "Willkommen {user}");
    rule.delayMin = 0.5;
    rule.delayMax = 3;
    rule.cooldown = 30;
    rule.channel = "Zarbex";
    const auto back = AutoMessages::read(AutoMessages::write({rule}));
    ASSERT_EQ(back.size(), 1);
    EXPECT_EQ(back[0].kind, AutoMessages::Kind::Raid);
    EXPECT_EQ(back[0].minCount, 5);
    EXPECT_EQ(back[0].channel, "zarbex");
    EXPECT_EQ(back[0].replies, QStringList{"Willkommen {user}"});
    EXPECT_DOUBLE_EQ(back[0].delayMax, 3);
    EXPECT_EQ(back[0].cooldown, 30);
}

TEST(FlexiiAutoMessages, AnAdAnswerCanGoOutSeveralTimes)
{
    auto rule = autoRule(AutoMessages::Kind::Ad, 1, "!prime");
    rule.repeat = 3;
    rule.repeatGap = 4;
    const auto back = AutoMessages::read(AutoMessages::write({rule}));
    ASSERT_EQ(back.size(), 1);
    EXPECT_EQ(back[0].kind, AutoMessages::Kind::Ad);
    EXPECT_EQ(back[0].repeat, 3);
    EXPECT_DOUBLE_EQ(back[0].repeatGap, 4);

    // Rules from before the repeat was there go out once
    const auto old = AutoMessages::read(
        R"([{"kind":"raid","replies":["hi"],"minCount":1}])");
    ASSERT_EQ(old.size(), 1);
    EXPECT_EQ(old[0].repeat, 1);

    // An ad starting is answered in its channel like any other event
    const auto picked = AutoMessages::pick(
        back, {.kind = AutoMessages::Kind::Ad, .channel = "zarbex"}, {},
        QDateTime::currentDateTimeUtc());
    EXPECT_TRUE(picked.has_value());
}

namespace {

QJsonObject titled(const QString &title, const QString &game)
{
    return QJsonObject{{"title", title},
                       {"game", game},
                       {"gameId", game.isEmpty() ? QString() : game + "-id"}};
}

QStringList shown(const QJsonArray &list)
{
    QStringList out;
    for (const auto &value : list)
    {
        const auto entry = value.toObject();
        out.append(entry.value("title").toString() + "|" +
                   entry.value("game").toString());
    }
    return out;
}

}  // namespace

TEST(FlexiiTitleHistory, EachTitleWithEachCategoryComesOnce)
{
    const QJsonArray list{titled("A", "LoL"), titled("A", "Just Chatting"),
                          titled("A", "LoL"), titled("B", "Minecraft"),
                          titled("A", "Just Chatting")};
    EXPECT_EQ(shown(chatterino::titlehistory::tidy(list)),
              (QStringList{"A|LoL", "A|Just Chatting", "B|Minecraft"}));
}

TEST(FlexiiTitleHistory, ATitleWithoutItsCategoryGoesWhereItIsKnown)
{
    const QJsonArray list{titled("A", ""), titled("A", "LoL"), titled("C", "")};
    // C is only known without one, so it stays
    EXPECT_EQ(shown(chatterino::titlehistory::tidy(list)),
              (QStringList{"A|LoL", "C|"}));
}

#include "providers/twitch/api/ModGql.hpp"

namespace {

chatterino::modgql::Drop subDrop(const QString &id, const QString &benefit,
                                 int subs)
{
    chatterino::modgql::Drop drop;
    drop.campaignId = "gta";
    drop.dropId = id;
    drop.benefitId = benefit;
    drop.requiredSubs = subs;
    return drop;
}

}  // namespace

TEST(FlexiiDrops, SubsGiftedElsewhereCountForTheCampaign)
{
    using namespace chatterino::modgql;
    std::vector<Drop> here{subDrop("e1", "emote", 1), subDrop("e2", "emote", 2),
                           subDrop("e3", "emote", 3), subDrop("b1", "badge", 1),
                           subDrop("dvd", "dvd", 0)};
    here.back().required = 60;

    DropInventory mine;
    // Working on the campaign: the subs were gifted in another channel
    auto progress = subDrop("e1", "emote", 1);
    progress.subs = 3;
    mine.inProgress.push_back(progress);
    // Two emote rewards and the badge already got
    mine.awarded["emote"] = 2;
    mine.awarded["badge"] = 1;

    applyInventory(here, mine);

    EXPECT_EQ(here[0].subs, 3);
    EXPECT_EQ(here[2].subs, 3);
    EXPECT_TRUE(here[0].claimed);
    EXPECT_TRUE(here[1].claimed);
    EXPECT_FALSE(here[2].claimed);
    EXPECT_TRUE(here[3].claimed);
    EXPECT_FALSE(here[4].claimed);
}
