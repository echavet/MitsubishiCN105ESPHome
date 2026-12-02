#include <gtest/gtest.h>
#include "heat_cool_controller.h"
#include "heatpump_profile_protocol.h"

using namespace cn105_protocol;
using namespace esphome::climate;
using esphome::cn105::HeatPumpProtocol;

namespace {
class HeatCoolControllerTest : public ::testing::Test {
protected:
    HeatCoolController controller;
    float room = 22, low = 21, high = 23;
    // The head: it reports the mode and setpoint of the last command it applied.
    const char *head_mode = "AUTO";
    float head_target = 22;
    bool pending = false;
    uint32_t now = 100, poll_ms = 2000;

    void SetUp() override { controller.adopt(head_mode, head_target, now); report_direction(0x00); }

    // Called for the 0x09 reply of a poll unless the test says it is the room reply.
    std::optional<HeatCoolCommand> update(bool user_command = false, bool direction_reply = true) {
        return controller.update(room, low, high, pending, user_command, direction_reply, now, poll_ms);
    }
    HeatCoolReadback report() { return controller.settings_report(head_mode, head_target, now, poll_ms); }
    // The command is requested, written, applied by the head and read back.
    void expect_command(HeatCoolDrive drive, float setpoint, bool user_command = false) {
        expect_request(drive, setpoint, user_command);
        head_mode = heat_cool_mode_name(drive);
        head_target = setpoint;
        EXPECT_EQ(report(), HeatCoolReadback::OURS);
    }
    // The command is requested and written. Whether the head applies it is up to the test.
    void expect_request(HeatCoolDrive drive, float setpoint, bool user_command = false) {
        expect_decision(drive, setpoint, user_command);
        controller.transmitted(now);
    }
    // The command is requested and waits in the queue.
    void expect_decision(HeatCoolDrive drive, float setpoint, bool user_command = false) {
        const auto command = update(user_command);
        ASSERT_TRUE(command.has_value());
        EXPECT_EQ(command->drive, drive);
        EXPECT_FLOAT_EQ(command->setpoint, setpoint);
    }
    // At the readback deadline an unshown automatic command is given up: band control
    // keeps the state the head still shows, without a release.
    void expect_given_up(HeatCoolDrive kept = HeatCoolDrive::AUTO) {
        EXPECT_EQ(report(), HeatCoolReadback::OURS);
        EXPECT_FALSE(controller.awaiting_readback());
        EXPECT_EQ(controller.drive(), kept);
    }
    void report_direction(uint8_t byte) {
        const auto submode = lookup_value_opt(AUTO_SUB_MODE_MAP, AUTO_SUB_MODE, 7, byte);
        ASSERT_TRUE(submode.has_value());
        controller.direction_report(auto_direction(*submode), now, poll_ms);
    }
};

TEST_F(HeatCoolControllerTest, AmbiguousAutoReportsDoNotEnableControlByDefault) {
    for (auto byte : {0x01, 0x03}) {
        report_direction(byte); // synthetic 0x09 payload field from issue #768
        EXPECT_FALSE(HeatPumpProtocol::manages_heat_cool(false, true, CLIMATE_MODE_HEAT_COOL));
        EXPECT_FLOAT_EQ(HeatPumpProtocol::deadband_setting(21.5f, low, high), 21.5f);
    }
    EXPECT_TRUE(HeatPumpProtocol::manages_heat_cool(true, true, CLIMATE_MODE_HEAT_COOL));
    EXPECT_FALSE(HeatPumpProtocol::manages_heat_cool(true, false, CLIMATE_MODE_HEAT_COOL));
    for (auto mode : {CLIMATE_MODE_OFF, CLIMATE_MODE_AUTO, CLIMATE_MODE_HEAT, CLIMATE_MODE_COOL, CLIMATE_MODE_FAN_ONLY, CLIMATE_MODE_DRY})
        EXPECT_FALSE(HeatPumpProtocol::manages_heat_cool(true, true, mode));
}

TEST_F(HeatCoolControllerTest, InBandHeadFollowsDirectionWithoutRequestingExplicitHeatOrCool) {
    EXPECT_FALSE(update());
    report_direction(0x02);
    expect_command(HeatCoolDrive::AUTO, 21);
    EXPECT_FALSE(update());
    // Another head calls for cooling. This head remains in band.
    room = 22.5f;
    report_direction(0x01);
    expect_command(HeatCoolDrive::AUTO, 23);
    report_direction(0x01);
    EXPECT_FALSE(update());
}

TEST_F(HeatCoolControllerTest, MissingDirectionExpiresOnceEvenWithConstantRoomAndAcrossWrap) {
    now = UINT32_MAX - 30000;
    report_direction(0x01);
    expect_command(HeatCoolDrive::AUTO, 23);
    now += 50000;
    report_direction(0x01); // a valid identical report refreshes the clock
    now += 59999;
    EXPECT_FALSE(update());
    ++now;
    expect_command(HeatCoolDrive::AUTO, 22);
    EXPECT_FALSE(update());
    report_direction(0x01);
    expect_command(HeatCoolDrive::AUTO, 23);
}

TEST_F(HeatCoolControllerTest, SlowPollingAllowsThreeIntervalsBeforeExpiry) {
    poll_ms = 30000;
    report_direction(0x01);
    expect_command(HeatCoolDrive::AUTO, 23);
    now += 89999;
    EXPECT_FALSE(update());
    ++now;
    expect_command(HeatCoolDrive::AUTO, 22);
}

TEST_F(HeatCoolControllerTest, RoomSourceStepAndRecoveryEmitOnceAtEachTransition) {
    room = NAN;
    EXPECT_FALSE(update());
    room = 22;
    EXPECT_FALSE(update());
    room = 20.5f;
    expect_command(HeatCoolDrive::HEAT, 21);
    EXPECT_FALSE(update());
    room = 21;
    now += 599999;
    EXPECT_FALSE(update());
    ++now;
    expect_command(HeatCoolDrive::AUTO, 22);
    room = 23.5f;
    expect_command(HeatCoolDrive::COOL, 23);
}

TEST_F(HeatCoolControllerTest, NewBandCanReleaseDwellAndWaitsForItsReadback) {
    room = 20;
    expect_command(HeatCoolDrive::HEAT, 21);
    low = 19;
    expect_request(HeatCoolDrive::AUTO, 21, true);
    room = 18;
    pending = true;
    EXPECT_FALSE(update());
    pending = false;
    // The reply from before the band edit does not release the next decision.
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    EXPECT_FALSE(update());
    head_mode = "AUTO";
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    expect_command(HeatCoolDrive::HEAT, 19);
}

TEST_F(HeatCoolControllerTest, UnappliedCommandWaitsForReadbackAndIsGivenUp) {
    room = 20.5f;
    expect_request(HeatCoolDrive::HEAT, 21);
    now += 9999;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    EXPECT_TRUE(controller.awaiting_readback());
    EXPECT_FALSE(update());
    ++now;
    expect_given_up();
    EXPECT_FALSE(update());  // the same decision is not repeated
    now += 30 * 60 * 1000;
    EXPECT_FALSE(update());
}

TEST_F(HeatCoolControllerTest, RestoredOldSetpointCannotAuthorizeARepeat) {
    report_direction(0x02);
    expect_request(HeatCoolDrive::AUTO, 21);
    now += 10000;
    expect_given_up();
    EXPECT_FALSE(update());
}

TEST_F(HeatCoolControllerTest, GivenUpCommandIsAcceptedWhenItShowsUpLate) {
    room = 20.5f;
    expect_request(HeatCoolDrive::HEAT, 21);
    now += 10000;
    expect_given_up();
    now += 20000;
    head_mode = "HEAT";
    head_target = 21;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    EXPECT_EQ(controller.drive(), HeatCoolDrive::HEAT);
    ASSERT_TRUE(controller.confirmed().has_value());
    EXPECT_STREQ(controller.confirmed()->mode, "HEAT");
    EXPECT_EQ(controller.confirmed()->late_mode, nullptr);
}

TEST_F(HeatCoolControllerTest, GivenUpCommandLeavesOnADifferentDecision) {
    room = 20.5f;
    expect_request(HeatCoolDrive::HEAT, 21);
    now += 10000;
    expect_given_up();
    room = 24;
    now += 10 * 60 * 1000;
    expect_request(HeatCoolDrive::COOL, 23);
}

TEST_F(HeatCoolControllerTest, RoomReplyAloneDoesNotEndTheWaitAfterAGivenUpCommand) {
    room = 20.5f;
    expect_command(HeatCoolDrive::HEAT, 21);
    room = 24;
    now += 10 * 60 * 1000;
    expect_request(HeatCoolDrive::AUTO, 22);
    now += 10000;
    expect_given_up(HeatCoolDrive::HEAT);
    room = 20.5f;
    now += 2000;
    EXPECT_FALSE(update(false, false).has_value());  // room reply only, e.g. after a link drop
    room = 24;
    now += 10 * 60 * 1000;
    EXPECT_FALSE(update(false, false).has_value());
    EXPECT_FALSE(update().has_value());  // the same decision on a complete poll is still not repeated
}

TEST_F(HeatCoolControllerTest, ChangedStateAtTheDeadlineIsForeign) {
    room = 20.5f;
    expect_request(HeatCoolDrive::HEAT, 21);
    now += 10000;
    head_target = 25;
    EXPECT_EQ(report(), HeatCoolReadback::FOREIGN);
}

TEST_F(HeatCoolControllerTest, UnconfirmedHomeAssistantRequestIsNotGivenUp) {
    room = 20.5f;
    ASSERT_TRUE(update(true).has_value());
    controller.transmitted(now);
    EXPECT_FALSE(controller.give_up(now + 10000));
    now += 10000;
    EXPECT_EQ(report(), HeatCoolReadback::FOREIGN);
}

TEST_F(HeatCoolControllerTest, ReconnectKeepsAGivenUpCommandSuppressed) {
    room = 20.5f;
    expect_request(HeatCoolDrive::HEAT, 21);
    controller.reconnected(now + 1000);
    EXPECT_FALSE(controller.awaiting_readback());
    EXPECT_EQ(controller.drive(), HeatCoolDrive::AUTO);
    now += 60000;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    EXPECT_FALSE(update());
    head_mode = "HEAT";
    head_target = 21;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    EXPECT_EQ(controller.drive(), HeatCoolDrive::HEAT);
}

TEST_F(HeatCoolControllerTest, ConfirmedStateRoundTripsThroughResume) {
    room = 20.5f;
    expect_command(HeatCoolDrive::HEAT, 21);
    const auto state = controller.confirmed();
    ASSERT_TRUE(state.has_value());
    HeatCoolController other;
    other.resume(*state, now);
    EXPECT_EQ(other.drive(), HeatCoolDrive::HEAT);
    EXPECT_EQ(other.settings_report("HEAT", 21, now, poll_ms), HeatCoolReadback::OURS);
    EXPECT_EQ(other.settings_report("HEAT", 22, now, poll_ms), HeatCoolReadback::FOREIGN);
}

TEST_F(HeatCoolControllerTest, MissingSetpointCannotConfirmTheWrite) {
    room = 20.5f;
    expect_request(HeatCoolDrive::HEAT, 21);
    now += 2000;
    EXPECT_EQ(controller.settings_report("HEAT", NAN, now, poll_ms), HeatCoolReadback::OURS);
    now += 8000;
    EXPECT_EQ(controller.settings_report("HEAT", NAN, now, poll_ms), HeatCoolReadback::FOREIGN);
    EXPECT_FALSE(update());
}

TEST_F(HeatCoolControllerTest, SlowPollingWaitsThreeIntervalsForReadback) {
    poll_ms = 30000;
    room = 20.5f;
    expect_request(HeatCoolDrive::HEAT, 21);
    now += 89999;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    EXPECT_TRUE(controller.awaiting_readback());
    EXPECT_FALSE(update());
    ++now;
    expect_given_up();
    EXPECT_FALSE(update());
}

TEST_F(HeatCoolControllerTest, RequestedPairSettlesAfterOlderReplies) {
    room = 20.5f;
    expect_request(HeatCoolDrive::HEAT, 21);
    now += 8000;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    head_mode = "HEAT";
    head_target = 21;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    now += 30000;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    EXPECT_FALSE(update());
}

TEST_F(HeatCoolControllerTest, ReadbackTimeStartsWhenThePacketIsWritten) {
    // A long debounce: the packet leaves 15 s after the decision.
    room = 20.5f;
    expect_decision(HeatCoolDrive::HEAT, 21);
    now += 15000;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    EXPECT_FALSE(update());
    controller.transmitted(now);
    now += 9999;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    EXPECT_TRUE(controller.awaiting_readback());
    EXPECT_FALSE(update());
    ++now;
    expect_given_up();
    EXPECT_FALSE(update());
}

TEST_F(HeatCoolControllerTest, ReadbackDeadlineHandlesClockWrapAndHugePollIntervals) {
    now = UINT32_MAX - 5000;
    room = 20.5f;
    expect_request(HeatCoolDrive::HEAT, 21);
    now += 9999;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    EXPECT_TRUE(controller.awaiting_readback());
    EXPECT_FALSE(update());
    ++now;
    expect_given_up();
    EXPECT_FALSE(update());

    // Three poll intervals would not fit in 32 bits.
    poll_ms = UINT32_MAX / 2;
    now += 600000;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    EXPECT_FALSE(update());
}

TEST_F(HeatCoolControllerTest, QueuedCommandYieldsToAStateItHasNotSeen) {
    room = 20.5f;
    expect_decision(HeatCoolDrive::HEAT, 21);
    EXPECT_EQ(report(), HeatCoolReadback::OURS); // still AUTO at 22
    head_target = 24;                            // the remote moved the setpoint
    EXPECT_EQ(report(), HeatCoolReadback::FOREIGN);

    // The remote chose the very mode that is queued, with its own setpoint.
    controller = {};
    head_target = 22;
    SetUp();
    expect_decision(HeatCoolDrive::HEAT, 21);
    head_mode = "HEAT";
    head_target = 20;
    EXPECT_EQ(report(), HeatCoolReadback::FOREIGN);
}

TEST_F(HeatCoolControllerTest, QueuedHomeAssistantRequestYieldsToAnUnexplainedPair) {
    low = 20;
    expect_decision(HeatCoolDrive::AUTO, 21.5f, true);
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    head_mode = "COOL";
    head_target = 24;
    EXPECT_EQ(report(), HeatCoolReadback::FOREIGN);
}

TEST_F(HeatCoolControllerTest, RequestedModeWithOldTargetReleases) {
    room = 20.5f;
    expect_request(HeatCoolDrive::HEAT, 21);
    head_mode = "HEAT";
    EXPECT_EQ(report(), HeatCoolReadback::FOREIGN);
    EXPECT_FALSE(update());
}

TEST_F(HeatCoolControllerTest, OldModeWithRequestedTargetReleases) {
    room = 20.5f;
    expect_request(HeatCoolDrive::HEAT, 21);
    head_target = 21;
    EXPECT_EQ(report(), HeatCoolReadback::FOREIGN);
    EXPECT_FALSE(update());
}

TEST_F(HeatCoolControllerTest, ReplyWithoutASetpointCannotContradictOne) {
    room = 20.5f;
    expect_request(HeatCoolDrive::HEAT, 21);
    head_mode = "HEAT";
    EXPECT_EQ(controller.settings_report("HEAT", NAN, now, poll_ms), HeatCoolReadback::OURS);
    EXPECT_FALSE(update()); // not confirmed either
    head_target = 21;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    EXPECT_EQ(controller.settings_report("HEAT", NAN, now, poll_ms), HeatCoolReadback::OURS);
    // The mode is still read.
    EXPECT_EQ(controller.settings_report("COOL", NAN, now, poll_ms), HeatCoolReadback::FOREIGN);
}

TEST_F(HeatCoolControllerTest, RemoteSetpointRightAfterASetpointRequestIsExternal) {
    // 21.5 lies between the old and the requested setpoint and could be a limit of
    // the head. Nothing tells a limit from the remote, so the remote wins.
    for (float remote : {24.0f, 21.5f}) {
        controller = {};
        head_target = 22;
        SetUp();
        report_direction(0x02);
        expect_request(HeatCoolDrive::AUTO, 21);
        EXPECT_EQ(report(), HeatCoolReadback::OURS); // AUTO at 22, from before the request
        head_target = remote;
        EXPECT_EQ(report(), HeatCoolReadback::FOREIGN) << remote;
    }
}

TEST_F(HeatCoolControllerTest, OvertakenRequestCanStillShowUpInAReply) {
    room = 20.5f;
    expect_request(HeatCoolDrive::HEAT, 21);
    low = 20; // Home Assistant edits the band before a reply shows HEAT
    expect_request(HeatCoolDrive::AUTO, 21.5f, true);
    EXPECT_EQ(report(), HeatCoolReadback::OURS); // AUTO at 22
    head_mode = "HEAT";
    head_target = 21;
    EXPECT_EQ(report(), HeatCoolReadback::OURS); // the overtaken request
    head_mode = "AUTO";
    head_target = 21.5f;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    EXPECT_FALSE(update());
    head_mode = "HEAT";
    head_target = 21;
    EXPECT_EQ(report(), HeatCoolReadback::FOREIGN);
}

TEST_F(HeatCoolControllerTest, HeadThatStaysOffEndsTheRequest) {
    controller = {};
    EXPECT_FALSE(controller.off_report(now, poll_ms));
    expect_decision(HeatCoolDrive::AUTO, 22, true);
    now += 20000;
    EXPECT_FALSE(controller.off_report(now, poll_ms)); // not written yet
    controller.transmitted(now);
    now += 9999;
    EXPECT_FALSE(controller.off_report(now, poll_ms)); // a reply can predate the request
    ++now;
    EXPECT_TRUE(controller.off_report(now, poll_ms));
}

TEST_F(HeatCoolControllerTest, DirectionOfTheSamePollDecidesWhetherToLeaveAuto) {
    // The room reply arrives before the 0x09 reply. AUTO starts to heat in this poll.
    room = 20.5f;
    EXPECT_FALSE(update(false, false));
    report_direction(0x02);
    expect_command(HeatCoolDrive::AUTO, 21); // stays in AUTO and follows its edge
    // AUTO does not heat: explicit HEAT, decided on the 0x09 reply.
    report_direction(0x00);
    expect_command(HeatCoolDrive::HEAT, 21);
    // Leaving HEAT or COOL does not depend on the direction.
    room = 22;
    now += 600000;
    report_direction(0x00);
    EXPECT_TRUE(update(false, false));
}

TEST_F(HeatCoolControllerTest, HeadWithoutDirectionRepliesDecidesOnTheRoomReply) {
    room = 20.5f;
    now += 60000;
    const auto command = update(false, false);
    ASSERT_TRUE(command.has_value());
    EXPECT_EQ(command->drive, HeatCoolDrive::HEAT);
}

TEST_F(HeatCoolControllerTest, ReconnectKeepsARequestFromHomeAssistantOnly) {
    room = 20.5f;
    expect_decision(HeatCoolDrive::HEAT, 21);
    controller.reconnected(now);
    EXPECT_EQ(controller.drive(), HeatCoolDrive::NONE);

    low = 20;
    expect_decision(HeatCoolDrive::AUTO, 21.5f, true);
    controller.reconnected(now);
    EXPECT_EQ(controller.drive(), HeatCoolDrive::AUTO);
    controller.adopt("COOL", 24, now); // the first reply after the reconnect
    EXPECT_EQ(controller.drive(), HeatCoolDrive::AUTO);

    // An unconfirmed write cannot establish authority in a new session.
    controller.transmitted(now);
    controller.reconnected(now);
    EXPECT_EQ(controller.drive(), HeatCoolDrive::NONE);
    controller.adopt("AUTO", 22, now);
    report_direction(0x00);
    expect_command(HeatCoolDrive::AUTO, 21.5f);
}

TEST_F(HeatCoolControllerTest, HeadThatAnswersWithItsOwnLimitEndsBandControl) {
    low = 17;
    report_direction(0x02);
    expect_request(HeatCoolDrive::AUTO, 17);
    head_target = 19; // the head's own lower limit in AUTO, or the remote
    EXPECT_EQ(report(), HeatCoolReadback::FOREIGN);
}

TEST_F(HeatCoolControllerTest, RemoteChoosingTheRequestedModeWithItsOwnSetpointIsExternal) {
    room = 20.5f;
    expect_request(HeatCoolDrive::HEAT, 21);
    head_mode = "HEAT";
    head_target = 25;
    EXPECT_EQ(report(), HeatCoolReadback::FOREIGN);
}

TEST_F(HeatCoolControllerTest, ExplicitEntryFromAKnownStateSeesARemoteChoice) {
    // Home Assistant selects HEAT_COOL on a head known to run COOL at 24.
    controller = {};
    controller.observed("COOL", 24, 60000, poll_ms);
    expect_request(HeatCoolDrive::AUTO, 22, true);
    head_mode = "COOL";
    head_target = 24;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    head_mode = "HEAT"; // neither what the head had nor what was asked
    head_target = 20;
    EXPECT_EQ(report(), HeatCoolReadback::FOREIGN);
}

TEST_F(HeatCoolControllerTest, ExplicitEntryRightAfterAnotherCommandLearnsTheStateFromTheFirstReply) {
    // Home Assistant sent HEAT at 20 two seconds ago. The last report still shows COOL at 24.
    controller = {};
    controller.observed("COOL", 24, 2000, poll_ms);
    expect_request(HeatCoolDrive::AUTO, 22, true);
    head_mode = "HEAT";
    head_target = 20;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    head_mode = "AUTO";
    head_target = 22;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
}

TEST_F(HeatCoolControllerTest, ReplyBeforeTheWriteIsTheStateAHomeAssistantRequestReplaces) {
    controller = {};
    expect_decision(HeatCoolDrive::AUTO, 22, true);
    head_mode = "COOL";
    head_target = 24;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    controller.transmitted(now);
    head_target = 25; // changed before the first reply after the write
    EXPECT_EQ(report(), HeatCoolReadback::FOREIGN);
}

TEST_F(HeatCoolControllerTest, UnknownSetpointCannotExplainRequestedModeWithForeignTarget) {
    controller = {};
    controller.adopt("AUTO", NAN, now);
    report_direction(0x00);
    room = 20.5f;
    expect_request(HeatCoolDrive::HEAT, 21);
    head_mode = "HEAT";
    head_target = 22; // the mode first, with the setpoint AUTO had
    EXPECT_EQ(report(), HeatCoolReadback::FOREIGN);
    head_target = 24;
    EXPECT_EQ(report(), HeatCoolReadback::FOREIGN);
}

TEST_F(HeatCoolControllerTest, ObservedStateDoesNotReplaceWhatBandControlTracks) {
    controller.observed("COOL", 24, 60000, poll_ms);
    EXPECT_EQ(report(), HeatCoolReadback::OURS); // still AUTO at 22
}

TEST_F(HeatCoolControllerTest, AdoptionWithoutASetpointLearnsTheFirstOne) {
    controller = {};
    controller.adopt("AUTO", NAN, now);
    EXPECT_EQ(controller.settings_report("AUTO", NAN, now, poll_ms), HeatCoolReadback::OURS);
    EXPECT_EQ(controller.settings_report("AUTO", 22, now, poll_ms), HeatCoolReadback::OURS);
    report_direction(0x00);
    EXPECT_FALSE(update()); // 22 is the midpoint already
    EXPECT_EQ(controller.settings_report("AUTO", 24, now, poll_ms), HeatCoolReadback::FOREIGN);
}

TEST_F(HeatCoolControllerTest, HigherPrecisionCannotSilentlyReplaceTheKnownTarget) {
    head_target = 22.5f;
    EXPECT_EQ(report(), HeatCoolReadback::FOREIGN);
}

TEST_F(HeatCoolControllerTest, ReadbackExpectsTheSetpointThatWasWritten) {
    // Decided while the head was taken to report whole degrees: 22.5 reads back as 22.
    high = 24;
    const auto command = controller.update(room, low, high, false, true, true, now, poll_ms,
                                           [](float setpoint) { return std::trunc(setpoint); });
    ASSERT_TRUE(command.has_value());
    EXPECT_FLOAT_EQ(command->setpoint, 22.5f);
    // Half degrees were detected before the write, so the packet carries 22.5.
    controller.transmitted(now, 22.5f);
    head_target = 22.5f;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    EXPECT_FALSE(update());
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
}

TEST_F(HeatCoolControllerTest, RemoteModeOrSetpointIsExternal) {
    for (auto mode : {"COOL", "HEAT", "DRY", "FAN"}) {
        controller = {};
        SetUp();
        head_mode = mode;
        EXPECT_EQ(report(), HeatCoolReadback::FOREIGN) << mode;
        head_mode = "AUTO";
    }
    controller = {};
    SetUp();
    head_target = 24;
    EXPECT_EQ(report(), HeatCoolReadback::FOREIGN);
}

TEST_F(HeatCoolControllerTest, RemoteModeIsExternalWhileACommandAwaitsItsReadback) {
    room = 20.5f;
    expect_request(HeatCoolDrive::HEAT, 21);
    EXPECT_EQ(report(), HeatCoolReadback::OURS); // the reply from before the command
    head_mode = "COOL";
    head_target = 24;
    EXPECT_EQ(report(), HeatCoolReadback::FOREIGN);
}

TEST_F(HeatCoolControllerTest, FirstCommandLearnsTheStateItReplaces) {
    // Home Assistant selects HEAT_COOL on a head that was running COOL at 25.
    controller = {};
    head_mode = "COOL";
    head_target = 25;
    expect_request(HeatCoolDrive::AUTO, 22, true);
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    head_mode = "AUTO";
    head_target = 22;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    head_mode = "COOL";
    EXPECT_EQ(report(), HeatCoolReadback::FOREIGN);
}

TEST_F(HeatCoolControllerTest, RebootAdoptsRunningModeAndDisconnectClearsDirection) {
    for (auto mode : {HeatCoolDrive::AUTO, HeatCoolDrive::HEAT, HeatCoolDrive::COOL}) {
        controller = {};
        head_mode = heat_cool_mode_name(mode);
        head_target = 22;
        if (mode == HeatCoolDrive::HEAT) head_target = low;
        if (mode == HeatCoolDrive::COOL) head_target = high;
        controller.adopt(head_mode, head_target, now);
        EXPECT_EQ(controller.drive(), mode);
        EXPECT_FALSE(update());
        EXPECT_EQ(report(), HeatCoolReadback::OURS);
    }
    controller = {};
    EXPECT_FALSE(update());
    head_mode = "AUTO";
    head_target = 23;
    controller.adopt(head_mode, head_target, now);
    EXPECT_FALSE(update());
    report_direction(0x00);
    expect_command(HeatCoolDrive::AUTO, 22);
}

TEST_F(HeatCoolControllerTest, AdoptedAutoKeepsItsEdgeUntilTheDirectionOfThatPollArrives) {
    // Reconnect while AUTO heats toward the low edge with the room still below it.
    controller = {};
    room = 20.4f;
    controller.adopt("AUTO", low, now);
    EXPECT_FALSE(update());
    report_direction(0x02);
    EXPECT_FALSE(update());
    EXPECT_EQ(controller.drive(), HeatCoolDrive::AUTO);

    // The same reconnect with AUTO cooling asks for explicit HEAT once that is known.
    controller = {};
    controller.adopt("AUTO", low, now);
    EXPECT_FALSE(update());
    report_direction(0x01);
    expect_request(HeatCoolDrive::HEAT, low);
}

TEST_F(HeatCoolControllerTest, AdoptedDriveStopsWaitingWhenNoDirectionIsReported) {
    controller = {};
    controller.adopt("AUTO", low, now);
    now += 59999;
    EXPECT_FALSE(update());
    ++now;
    expect_request(HeatCoolDrive::AUTO, 22);

    // A band edit is never held back.
    controller = {};
    controller.adopt("AUTO", low, now);
    expect_request(HeatCoolDrive::AUTO, 22, true);
}

TEST_F(HeatCoolControllerTest, NothingIsRequestedBeforeTheHeadReportsOrHomeAssistantAsks) {
    controller = {};
    EXPECT_FALSE(update());
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    expect_request(HeatCoolDrive::AUTO, 22, true);
}

TEST_F(HeatCoolControllerTest, StaleDirectionCannotSuppressAnOutOfBandRequest) {
    report_direction(0x02);
    expect_command(HeatCoolDrive::AUTO, 21);
    room = 20.5f;
    EXPECT_FALSE(update());
    now += 60000;
    expect_command(HeatCoolDrive::HEAT, 21);
}

TEST_F(HeatCoolControllerTest, ReturningAfterLostReportsDoesNotReviveOldEdge) {
    report_direction(0x01);
    expect_command(HeatCoolDrive::AUTO, 23);
    now += 120000;
    report_direction(0x00); // first report after the gap has no direction
    expect_command(HeatCoolDrive::AUTO, 22);
}

TEST_F(HeatCoolControllerTest, HardwareOffReleasesBandControlAndPreservesBothEdges) {
    report_direction(0x01);
    expect_command(HeatCoolDrive::AUTO, 23);
    const auto mode = HeatPumpProtocol::resolve_mode("OFF", "AUTO", CLIMATE_MODE_HEAT_COOL, true);
    EXPECT_EQ(mode, CLIMATE_MODE_OFF);
    EXPECT_FALSE(HeatPumpProtocol::manages_heat_cool(true, true, mode));
    const auto band = idle_dual_band(20, 23.5f, 23, [](float t) { return std::round(t * 2) / 2; });
    EXPECT_EQ(band.low, 20);
    EXPECT_EQ(band.high, 23.5f);
}

TEST_F(HeatCoolControllerTest, ReadbackUsesTheSetpointTheHeadCanReport) {
    // Whole degrees on a head without half-degree setpoints: 20.5 is reported as 20.
    low = 20.5f;
    report_direction(0x02);
    const auto command = controller.update(room, low, high, false, false, true, now, poll_ms, [](float setpoint) {
        return HeatPumpProtocol::readback_temperature(setpoint, false, false);
    });
    ASSERT_TRUE(command.has_value());
    EXPECT_FLOAT_EQ(command->setpoint, 20.5f);
    controller.transmitted(now);
    head_target = 20;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    head_target = 20.5f;
    EXPECT_EQ(report(), HeatCoolReadback::FOREIGN);
    EXPECT_FLOAT_EQ(HeatPumpProtocol::readback_temperature(22.25f, true, false), 22.5f);
    EXPECT_FLOAT_EQ(HeatPumpProtocol::readback_temperature(22.25f, false, true), 22.5f);
    EXPECT_FLOAT_EQ(HeatPumpProtocol::readback_temperature(9, true, false), 10);
    EXPECT_FLOAT_EQ(HeatPumpProtocol::readback_temperature(9, false, false), 16);
}

}  // namespace

namespace {
TEST_F(HeatCoolControllerTest, OnlyACompletePollEndsTheWaitForADifferentDecision) {
    room = 20.5f;
    expect_request(HeatCoolDrive::HEAT, 21);
    now += 10000;
    expect_given_up();
    room = 22;  // a room reply alone (no 0x09) sees the head back in the band
    EXPECT_FALSE(update(false, false));
    room = 20.5f;
    now += 20 * 60 * 1000;
    EXPECT_FALSE(update());  // HEAT 21 is still the command that was given up
    room = 22;
    report_direction(0x02);
    // A complete poll in the band ends the wait, with or without an in-band command.
    if (const auto command = update()) {
        controller.transmitted(now);
        head_mode = heat_cool_mode_name(command->drive);
        head_target = command->setpoint;
        EXPECT_EQ(report(), HeatCoolReadback::OURS);
    }
    room = 20.5f;
    now += 20 * 60 * 1000;
    expect_request(HeatCoolDrive::HEAT, 21);
}
}  // namespace

namespace {
TEST_F(HeatCoolControllerTest, GivenUpCommandShowingUpMuchLaterIsTheRemote) {
    room = 20.5f;
    expect_request(HeatCoolDrive::HEAT, 21);
    now += 10000;
    expect_given_up();
    now += 2 * 60 * 1000;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);  // still AUTO 22
    head_mode = "HEAT";
    head_target = 21;
    EXPECT_EQ(report(), HeatCoolReadback::FOREIGN);
}

TEST_F(HeatCoolControllerTest, LateAcceptanceScalesWithSlowPolling) {
    poll_ms = 60000;
    room = 20.5f;
    expect_request(HeatCoolDrive::HEAT, 21);
    now += 180000;
    expect_given_up();
    now += 5 * 60 * 1000;  // five slow polls later
    head_mode = "HEAT";
    head_target = 21;
    EXPECT_EQ(report(), HeatCoolReadback::OURS);
    EXPECT_EQ(controller.drive(), HeatCoolDrive::HEAT);
}
}  // namespace
