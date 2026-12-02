#include "cn105.h"
#include <gtest/gtest.h>
#include <array>

using namespace esphome;
using namespace esphome::climate;
using cn105::HeatPumpProtocol;

heatpumpStatus cn105::Cn105ProtocolProfile::decode_room_status(const uint8_t* data,
                                                               const heatpumpStatus& previous) const {
    return cn105::CommonProtocol::decode_room_status(data, previous);
}

namespace {

constexpr uint8_t kVaneFlag = 0x10;  // every SET carries the vane (7e94ff2)

// The head changes only the fields flagged in the real profile's SET payload.
// The UART integration bench separately exercises framing, scheduling and ACKs.
class BandProfile : public ::testing::Test {
protected:
    CN105Climate hp;
    uint8_t mode = 8, vane = 0, fan = 0, wide = 0;
    float target = 21, room = 22;
    bool on = true;
    std::vector<std::array<uint8_t, 22>> writes;

    void SetUp() override {
        profile_test_ms = 100000;
        test_preferences.records.clear();
    }
    void settings(bool whole = false, bool missing = false) {
        std::fill_n(hp.data, sizeof(hp.data), 0);
        hp.data[0] = 2;
        hp.data[3] = on;
        hp.data[4] = mode;
        hp.data[6] = fan;
        hp.data[7] = vane;
        hp.data[10] = wide;
        hp.data[5] = static_cast<uint8_t>(31 - static_cast<int>(target));
        hp.data[11] = missing ? 0x80 : whole ? 0 : static_cast<uint8_t>(128 + 2 * target);
        hp.profile.decode_settings();
    }
    void telemetry(uint8_t direction = 2) {
        uint8_t data[16]{};
        data[0] = 3;
        data[6] = static_cast<uint8_t>(128 + 2 * room);
        hp.statusChanged(hp.profile.decode_room_status(data, hp.currentStatus));
        std::fill_n(hp.data, sizeof(hp.data), 0);
        hp.data[0] = 9;
        hp.data[5] = direction;  // AUTO_HEAT by default, including on heads that give no OFF hint
        hp.profile.decode_submode();
    }
    void send(bool apply = true) {
        // The scheduler ends the poll cycle with a settings request when the profile asks.
        if (hp.profile.wants_settings_recheck()) settings();
        if (!hp.wantedSettings.hasChanged || !hp.can_send_settings()) return;
        auto& frame = writes.emplace_back();
        hp.profile.encode_control(frame.data());
        if (apply) {
            if (frame[6] & 1) on = frame[8] != 0;
            if (frame[6] & 2) mode = frame[9];
            if (frame[6] & 4) target = (frame[19] - 128) / 2.0f;
            if (frame[6] & 8) fan = frame[11];
            if (frame[6] & 16) vane = frame[12];
            if (frame[7] & 1) wide = frame[18];
        }
        hp.profile.apply_wanted_settings();
        hp.wantedSettings.resetSettings();
    }
    void polls(int count) {
        for (int i = 0; i < count; ++i) {
            profile_test_ms += 2000;
            settings();
            telemetry();
            send();
        }
    }
    void select_band() {
        hp.mode = CLIMATE_MODE_HEAT_COOL;
        hp.low = 21;
        hp.high = 23;
        hp.profile.control_mode();
        hp.wantedSettings.hasChanged = true;
    }
    void establish() {
        polls(2);
        select_band();
        send();
        polls(8);
        ASSERT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
        ASSERT_EQ(mode, 8);
        ASSERT_EQ(target, 21);
        writes.clear();
    }
    void queue_cool() {
        room = 25;
        telemetry();
        settings();
        ASSERT_TRUE(hp.wantedSettings.hasChanged);
        ASSERT_STREQ(hp.wantedSettings.mode, "COOL");
    }
};

TEST_F(BandProfile, RemoteAutoWithRequestedTargetReleasesWithoutRetry) {
    establish();
    queue_cool();
    send();
    ASSERT_EQ(writes.size(), 1U);
    EXPECT_EQ(writes.front()[6], 0x06 | kVaneFlag);
    ASSERT_EQ(mode, 3);
    ASSERT_EQ(target, 23);
    mode = 8;  // IR selects AUTO/23 before any settings confirmation.
    settings();
    EXPECT_EQ(hp.mode, CLIMATE_MODE_AUTO);
    polls(90);
    EXPECT_EQ(writes.size(), 1U);
    EXPECT_EQ(mode, 8);
    EXPECT_EQ(target, 23);
}

TEST_F(BandProfile, UnchangedPreWritePairCannotAuthorizeARetry) {
    establish();
    queue_cool();
    send(false);  // Same observations as IR returning to AUTO/21.
    polls(90);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);  // given up: AUTO/21 is kept, not fought
    EXPECT_EQ(writes.size(), 1U);
    EXPECT_EQ(mode, 8);
    EXPECT_EQ(target, 21);
}

TEST_F(BandProfile, ISeeCoolCannotConfirmAPlainCoolSet) {
    establish();
    queue_cool();
    send(false);
    mode = 0x0b;
    target = 23;
    settings();
    EXPECT_EQ(hp.mode, CLIMATE_MODE_COOL);
    EXPECT_TRUE(hp.currentSettings.iSee);
    room = 22;
    polls(310);  // Past the dwell, when an erroneous confirmation would send AUTO.
    EXPECT_EQ(writes.size(), 1U);
    EXPECT_EQ(mode, 0x0b);
}

TEST_F(BandProfile, CoarseEchoWaitsForHalfDegreesAndAnUnexplainedWholeDegreeReleases) {
    establish();
    hp.high = 23.5f;
    hp.profile.control_temperature();
    hp.wantedSettings.hasChanged = true;
    send();
    polls(3);
    writes.clear();
    queue_cool();
    send();
    ASSERT_EQ(target, 23.5f);
    settings(true);  // COOL/23 is consistent with the half-degree write.
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
    settings();      // COOL/23.5 confirms it.
    target = 25;
    settings(true);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_COOL);
    polls(20);
    EXPECT_EQ(writes.size(), 1U);
    EXPECT_EQ(target, 25);
}

TEST_F(BandProfile, LateOffAfterAnIgnoredHAWriteReconcilesAndStaysOff) {
    polls(2);
    room = 19;
    telemetry();
    select_band();
    send(false);
    ASSERT_EQ(writes.size(), 1U);
    ASSERT_EQ(writes.front()[6], 7 | kVaneFlag);
    profile_test_ms += 12000;
    settings();
    telemetry();  // A retry would now be waiting for the transmit slot.
    on = false;
    settings();
    polls(90);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_OFF);
    EXPECT_STREQ(hp.currentSettings.power, "OFF");
    EXPECT_EQ(writes.size(), 1U);
    EXPECT_FALSE(on);
}

TEST_F(BandProfile, MissingSettingsExpireAnIgnoredWriteWithoutAnotherReply) {
    profile_test_ms = UINT32_MAX - 26000;
    establish();
    hp.update_interval_ = 5000;  // Three intervals exceed the ten-second floor.
    queue_cool();
    send(false);
    const unsigned before = hp.publishes;
    profile_test_ms += 14999;
    hp.check_settings_timeout();
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
    ++profile_test_ms;
    hp.check_settings_timeout();  // given up without another reply
    EXPECT_EQ(hp.publishes, before);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
    polls(20);
    EXPECT_EQ(writes.size(), 1U);
    EXPECT_EQ(target, 21);
}

TEST_F(BandProfile, SilentLinkAfterAHomeAssistantBandEditShowsTheLastReport) {
    establish();
    hp.low = 22;
    hp.profile.control_temperature();
    hp.wantedSettings.hasChanged = true;
    send(false);
    ASSERT_EQ(writes.size(), 1U);
    const unsigned before = hp.publishes;
    profile_test_ms += 9999;
    hp.check_settings_timeout();
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
    ++profile_test_ms;
    hp.check_settings_timeout();  // no reply at all: the request is not shown as applied
    EXPECT_NE(hp.mode, CLIMATE_MODE_HEAT_COOL);
    EXPECT_GT(hp.publishes, before);
    polls(5);
    EXPECT_EQ(writes.size(), 1U);
}

TEST_F(BandProfile, CoarseRequestedPairCannotConfirmOrExtendTheWriteDeadline) {
    establish();
    queue_cool();
    send();
    settings(true);  // COOL/23 happens to be an integer, but is reported with lower precision.
    mode = 8;
    target = 21;
    profile_test_ms += 5000;
    settings();  // A delayed complete pre-write pair is still allowed while unconfirmed.
    ASSERT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
    profile_test_ms += 5000;
    hp.check_settings_timeout();
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);  // AUTO/21 kept; COOL/23 never confirmed
    polls(20);
    EXPECT_EQ(writes.size(), 1U);
}

TEST_F(BandProfile, SustainedCoarseSettingsCannotValidateAnAutomaticSet) {
    establish();
    room = 25;
    for (int i = 0; i < 6; ++i) {
        telemetry();
        settings(true);
        hp.check_settings_timeout();
        send();
        profile_test_ms += 2000;
    }
    EXPECT_TRUE(writes.empty());
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);  // nothing was written, so nothing expires
    telemetry();
    settings();  // half degrees again
    send();
    EXPECT_EQ(writes.size(), 1U);
}

TEST_F(BandProfile, SettingsWithoutATargetCannotValidateAnAutomaticSet) {
    establish();
    room = 25;
    for (int i = 0; i < 6; ++i) {
        telemetry();
        settings(false, true);  // 0x80 repeats the cached temperature in the UI.
        hp.check_settings_timeout();
        send();
        profile_test_ms += 2000;
    }
    EXPECT_TRUE(writes.empty());
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
}

TEST_F(BandProfile, ObservedOffCancelsAnUnsentHAOnButKeepsAnExplicitVane) {
    polls(2);
    select_band();
    hp.profile.set_vane_setting("SWING");
    on = false;
    settings();
    polls(15);
    ASSERT_EQ(writes.size(), 1U);
    EXPECT_EQ(writes.front()[6], 0x10);
    EXPECT_EQ(vane, 7);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_OFF);
    EXPECT_FALSE(on);
}

TEST_F(BandProfile, OffCancelsQueuedAutomaticFieldsAndPreservesExplicitFan) {
    establish();
    queue_cool();
    hp.fan_mode = CLIMATE_FAN_QUIET;
    hp.profile.control_fan();
    on = false;
    settings();
    polls(15);
    ASSERT_EQ(writes.size(), 1U);
    EXPECT_EQ(writes.front()[6], 0x08 | kVaneFlag);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_OFF);
}

TEST_F(BandProfile, IRVaneInGraceIsKeptByTheNextAutomaticCommand) {
    establish();
    hp.profile.set_vane_setting("SWING");
    hp.wantedSettings.hasChanged = true;
    send();
    ASSERT_EQ(vane, 7);
    profile_test_ms += 500;
    vane = 4;
    room = 25;
    settings();
    polls(15);
    EXPECT_EQ(vane, 4);
    ASSERT_EQ(writes.size(), 2U);
    EXPECT_EQ(writes.back()[6], 0x06 | kVaneFlag);
    EXPECT_EQ(mode, 3);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
}

TEST_F(BandProfile, IRVaneSupersedesAPendingVaneButPreservesTheRequestedFan) {
    establish();
    hp.profile.set_vane_setting("SWING");
    hp.fan_mode = CLIMATE_FAN_QUIET;
    hp.profile.control_fan();
    hp.wantedSettings.hasChanged = true;
    vane = 4;
    settings();
    polls(10);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
    EXPECT_EQ(vane, 4);
    ASSERT_EQ(writes.size(), 1U);
    EXPECT_EQ(writes.front()[6], 0x08 | kVaneFlag);
}

TEST_F(BandProfile, BandEditCarriesOnlyRequestedFields) {
    establish();
    hp.profile.set_vane_setting("SWING");
    hp.wantedSettings.hasChanged = true;
    send();
    polls(2);
    hp.low = 20;
    hp.profile.control_temperature();
    hp.wantedSettings.hasChanged = true;
    vane = 4;  // IR changes the vane after the last poll.
    send();
    ASSERT_EQ(writes.size(), 2U);
    EXPECT_EQ(writes.back()[6], 0x06 | kVaneFlag);
    // Known limit, as without band control: the SET repeats the last reported vane.
    EXPECT_EQ(vane, 7);
    polls(5);
    EXPECT_EQ(writes.size(), 2U);
}

TEST_F(BandProfile, BandEditKeepsAVaneTheRemoteChoseBeforeTheLastPoll) {
    establish();
    hp.profile.set_vane_setting("SWING");
    hp.wantedSettings.hasChanged = true;
    send();
    polls(2);
    vane = 4;
    polls(1);
    hp.low = 20;
    hp.profile.control_temperature();
    hp.wantedSettings.hasChanged = true;
    send();
    ASSERT_EQ(writes.size(), 2U);
    EXPECT_EQ(writes.back()[6], 0x06 | kVaneFlag);
    EXPECT_EQ(vane, 4);
}

TEST_F(BandProfile, DelayedFanReportPreservesANewerHARequest) {
    establish();
    hp.fan_mode = CLIMATE_FAN_LOW;
    hp.profile.control_fan();
    hp.wantedSettings.hasChanged = true;
    send(false);
    hp.fan_mode = CLIMATE_FAN_HIGH;
    hp.profile.control_fan();
    hp.wantedSettings.hasChanged = true;
    settings();  // Still the original AUTO, then the delayed LOW echo.
    fan = 2;
    settings();
    send();
    polls(10);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
    ASSERT_EQ(writes.size(), 2U);
    EXPECT_EQ(writes.back()[6], 8 | kVaneFlag);
    EXPECT_EQ(fan, 6);
}

TEST_F(BandProfile, DelayedVaneReportPreservesANewerHARequest) {
    vane = 7;
    establish();
    hp.profile.set_vane_setting("AUTO");
    hp.wantedSettings.hasChanged = true;
    send(false);
    hp.profile.set_vane_setting("SWING");
    hp.wantedSettings.hasChanged = true;
    settings();  // Repeats SWING from before the first write.
    vane = 0;
    settings();
    send();
    polls(10);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
    ASSERT_EQ(writes.size(), 2U);
    EXPECT_EQ(writes.back()[6], 0x10);
    EXPECT_EQ(vane, 7);
}

// Only mode and setpoint decide who controls the head. Airflow chosen with the remote
// is followed and kept by the next automatic command.
TEST_F(BandProfile, FanTakeoverIsFollowed) {
    establish();
    fan = 2;
    room = 25;
    polls(15);
    ASSERT_EQ(writes.size(), 1U);
    EXPECT_EQ(writes.front()[6], 0x06 | kVaneFlag);
    EXPECT_EQ(fan, 2);
    EXPECT_EQ(mode, 3);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
}

TEST_F(BandProfile, HorizontalVaneTakeoverIsFollowed) {
    wide = 3;
    establish();
    wide = 4;
    room = 25;
    polls(15);
    ASSERT_EQ(writes.size(), 1U);
    EXPECT_EQ(writes.front()[7] & 1, 0);
    EXPECT_EQ(wide, 4);
    EXPECT_EQ(mode, 3);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
}

TEST_F(BandProfile, VaneTakeoverIsFollowed) {
    vane = 2;
    establish();
    vane = 5;
    room = 25;
    polls(15);
    ASSERT_EQ(writes.size(), 1U);
    EXPECT_EQ(vane, 5);
    EXPECT_EQ(mode, 3);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
}

TEST_F(BandProfile, ReconnectDropsACommandQueuedOnThePreviousSession) {
    establish();
    queue_cool();
    hp.currentSettings.resetSettings();
    hp.profile.reset();
    send();  // nothing from the old session goes out before a new settings reply
    EXPECT_TRUE(writes.empty());
    polls(5);  // the room is still above the band: one fresh decision
    ASSERT_EQ(writes.size(), 1U);
    EXPECT_EQ(mode, 3);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
}

TEST_F(BandProfile, ReconnectWithAQueuedCommandKeepsTheConfirmedState) {
    establish();
    queue_cool();
    hp.currentSettings.resetSettings();
    hp.profile.reset();
    room = 22;  // back inside the band: nothing to do
    mode = 1;   // the remote chose HEAT/20 during the drop
    target = 20;
    polls(5);
    EXPECT_TRUE(writes.empty());
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT);
}

TEST_F(BandProfile, ReconnectWithAQueuedCommandResumesOnAnUnchangedHead) {
    establish();
    queue_cool();
    hp.currentSettings.resetSettings();
    hp.profile.reset();
    room = 22;
    polls(5);
    EXPECT_TRUE(writes.empty());
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
    room = 25;
    polls(5);
    ASSERT_EQ(writes.size(), 1U);
    EXPECT_EQ(mode, 3);
    EXPECT_EQ(target, 23);
}

TEST_F(BandProfile, ReconnectDoesNotDecideOnTelemetryFromThePreviousSession) {
    establish();
    room = 25;
    telemetry();
    hp.currentSettings.resetSettings();
    hp.profile.reset();
    profile_test_ms += 2000;
    settings();  // first reply of the new session, no telemetry of its own yet
    EXPECT_FALSE(hp.wantedSettings.hasChanged);
    EXPECT_FALSE(hp.profile.wants_settings_recheck());
    polls(3);
    EXPECT_EQ(writes.size(), 1U);
}

TEST_F(BandProfile, ReconnectKeepsTheRemoteTarget) {
    establish();
    hp.currentSettings.resetSettings();
    hp.profile.reset();
    mode = 1;
    target = 20;
    polls(15);
    EXPECT_TRUE(writes.empty());
    EXPECT_EQ(target, 20);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT);
}

TEST_F(BandProfile, MatchingReconnectCanResumeOnNewTelemetry) {
    establish();
    hp.currentSettings.resetSettings();
    hp.profile.reset();
    polls(5);
    EXPECT_TRUE(writes.empty());
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
    room = 25;
    polls(5);
    ASSERT_EQ(writes.size(), 1U);
    EXPECT_EQ(writes.front()[6], 0x06 | kVaneFlag);
    EXPECT_EQ(mode, 3);
    EXPECT_EQ(target, 23);
}

TEST_F(BandProfile, ReconnectHoldsHAOnUntilSettingsAndKeepsTheExplicitFan) {
    establish();
    select_band();  // Queued while the transport was disconnected.
    hp.fan_mode = CLIMATE_FAN_HIGH;
    hp.profile.control_fan();
    on = false;
    hp.currentSettings.resetSettings();
    hp.profile.reset();  // Handshake, before the next settings poll.
    send();
    EXPECT_TRUE(writes.empty());
    mode = 0xff;
    settings();  // A known ON -> OFF is authoritative even with an invalid mode.
    mode = 8;
    polls(10);
    ASSERT_EQ(writes.size(), 1U);
    EXPECT_EQ(writes.front()[6], 8 | kVaneFlag);
    EXPECT_EQ(fan, 6);
    EXPECT_FALSE(on);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_OFF);
}

TEST_F(BandProfile, ReconnectDropsAnOfflineSwitchOnAfterIRChangesTheTargetOfAnOffHead) {
    establish();
    on = false;  // switched off with the remote
    polls(5);
    ASSERT_EQ(hp.mode, CLIMATE_MODE_OFF);
    ASSERT_TRUE(writes.empty());
    select_band();  // Queued while the transport was disconnected.
    target = 20;    // The remote changed only the target of the switched-off head.
    hp.currentSettings.resetSettings();
    hp.profile.reset();
    polls(10);
    EXPECT_TRUE(writes.empty());
    EXPECT_FALSE(on);
    EXPECT_EQ(target, 20);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_OFF);
}

TEST_F(BandProfile, ReconnectRejectsAnOfflineBandEditAfterIRChangesTheTarget) {
    establish();
    hp.low = 19;
    hp.profile.control_temperature();
    hp.profile.set_vane_setting("SWING");
    hp.wantedSettings.hasChanged = true;
    target = 20;  // Only the target changed on the remote.
    hp.currentSettings.resetSettings();
    hp.profile.reset();
    send();
    EXPECT_TRUE(writes.empty());
    polls(10);
    ASSERT_EQ(writes.size(), 1U);
    EXPECT_EQ(writes.front()[6], 0x10);
    EXPECT_EQ(vane, 7);
    EXPECT_EQ(target, 20);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_AUTO);
}

TEST_F(BandProfile, UnchangedOffReconnectPermitsExplicitHAOnAfterTheFirstValidReply) {
    on = false;
    settings();
    hp.currentSettings.resetSettings();
    hp.profile.reset();
    select_band();  // This call came between the handshake and its first settings reply.
    mode = 0xff;
    settings();
    send();
    EXPECT_TRUE(writes.empty());
    mode = 8;
    settings();
    send();
    ASSERT_EQ(writes.size(), 1U);
    EXPECT_EQ(writes.front()[6], 7 | kVaneFlag);
    EXPECT_TRUE(on);
}

TEST_F(BandProfile, RestoredBandCannotTakeOverRemoteHeat) {
    hp.restore_setpoints_ = true;
    auto record = HeatPumpProtocol::saved_setpoint_state(CLIMATE_MODE_HEAT_COOL, 21, 23);
    global_preferences->make_preference<decltype(record)>(1 ^ 0x53504E54UL).save(&record);
    hp.profile.restore_setpoints();
    hp.profile.reset();
    mode = 1;
    target = 20;
    polls(15);
    EXPECT_TRUE(writes.empty());
    EXPECT_EQ(target, 20);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT);
}

TEST_F(BandProfile, RemoteOffBetweenSettingsAndTelemetryNeedsNoSubmodeHint) {
    establish();
    settings();
    on = false;
    room = 25;
    telemetry();
    send();
    polls(15);
    EXPECT_TRUE(writes.empty());
    EXPECT_EQ(hp.mode, CLIMATE_MODE_OFF);
    EXPECT_FALSE(on);
}

TEST_F(BandProfile, NewRoomReadingCancelsUnsentCoolWithoutStartingTheDwell) {
    establish();
    queue_cool();
    hp.profile.set_vane_setting("SWING");
    room = 23;
    telemetry();
    send();
    ASSERT_EQ(writes.size(), 1U);
    EXPECT_EQ(writes.front()[6], 0x10);
    EXPECT_EQ(mode, 8);
    room = 25;
    telemetry();
    send();
    EXPECT_EQ(writes.size(), 1U);
    settings();  // A fresh decision can now go out.
    send();
    polls(10);
    ASSERT_EQ(writes.size(), 2U);
    EXPECT_EQ(writes.back()[6], 6 | kVaneFlag);
    EXPECT_EQ(mode, 3);
}

TEST_F(BandProfile, NewDirectionVetoesCoolAndWaitsForSettingsBeforeMovingTheAutoEdge) {
    establish();
    queue_cool();
    telemetry(1);  // Room is still hot, but hardware AUTO is already cooling.
    send();
    EXPECT_TRUE(writes.empty());
    settings();
    send();
    ASSERT_EQ(writes.size(), 1U);
    EXPECT_EQ(writes.front()[6], 6 | kVaneFlag);
    EXPECT_EQ(mode, 8);
    EXPECT_EQ(target, 23);
}

TEST_F(BandProfile, OffSubmodeAfterValidationCancelsBeforeTransmit) {
    establish();
    queue_cool();
    on = false;
    std::fill_n(hp.data, sizeof(hp.data), 0);
    hp.data[0] = 9;
    hp.data[3] = 0x10;
    hp.profile.decode_submode();
    send();
    polls(10);
    EXPECT_TRUE(writes.empty());
    EXPECT_EQ(hp.mode, CLIMATE_MODE_OFF);
}

TEST_F(BandProfile, OffHintSupersedesHAOnOnlyAfterAReportedOn) {
    on = false;
    settings();
    select_band();
    auto off_hint = [&] {
        std::fill_n(hp.data, sizeof(hp.data), 0);
        hp.data[0] = 9;
        hp.data[3] = 0x10;
        hp.profile.decode_submode();
    };
    off_hint();  // HA explicitly started from OFF.
    send();
    ASSERT_TRUE(on);
    ASSERT_EQ(writes.size(), 1U);
    ASSERT_EQ(writes.back()[6], 7 | kVaneFlag);
    settings();

    select_band();
    hp.profile.set_vane_setting("SWING");
    on = false;  // IR switched the running unit off after the HA call.
    off_hint();
    send();
    polls(10);
    ASSERT_EQ(writes.size(), 2U);
    EXPECT_EQ(writes.back()[6], 0x10);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_OFF);
    EXPECT_FALSE(on);
}

TEST_F(BandProfile, InfiniteBandEditLeavesTheQueueAndSlidersAlone) {
    establish();
    ClimateCall invalid;
    invalid.low = INFINITY;
    invalid.high = 23;
    EXPECT_FALSE(hp.profile.process_temperature_change(invalid));
    EXPECT_EQ(hp.low, 21);
    EXPECT_EQ(hp.high, 23);
    EXPECT_FALSE(hp.wantedSettings.hasChanged);
    polls(10);
    EXPECT_TRUE(writes.empty());
}

TEST_F(BandProfile, OptionOffCrossedRestorePreservesTheLegacyWireTarget) {
    hp.auto_band_control_ = false;
    hp.restore_setpoints_ = true;
    auto record = HeatPumpProtocol::saved_setpoint_state(CLIMATE_MODE_HEAT_COOL, 24, 20);
    global_preferences->make_preference<decltype(record)>(1 ^ 0x53504E54UL).save(&record);
    hp.profile.restore_setpoints();
    EXPECT_EQ(hp.low, 24);
    EXPECT_EQ(hp.high, 20);
    polls(5);
    hp.high = 23;
    hp.profile.control_temperature();
    hp.wantedSettings.hasChanged = true;
    send();
    ASSERT_EQ(writes.size(), 1U);
    EXPECT_EQ(writes.front()[6], 4);
    EXPECT_EQ(writes.front()[19], 0xb0);
}
}  // namespace

namespace {
// A link drop with nothing written does not end band control.
TEST_F(BandProfile, SettingsThatStopWithNothingPendingKeepBandControl) {
    establish();
    for (int i = 0; i < 60; ++i) {
        profile_test_ms += 1000;
        hp.check_settings_timeout();
    }
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
    polls(3);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
    EXPECT_TRUE(writes.empty());
}

// The settings reply that made a command eligible came before that poll's telemetry.
// The SET only leaves after one more settings reply still showing the same state.
TEST_F(BandProfile, QueuedCommandWaitsForASettingsReplyAfterTheTelemetry) {
    establish();
    queue_cool();
    EXPECT_FALSE(hp.profile.wants_settings_recheck());
    EXPECT_TRUE(hp.can_send_settings());
    telemetry();  // the rest of the poll cycle
    EXPECT_TRUE(hp.profile.wants_settings_recheck());
    EXPECT_FALSE(hp.can_send_settings());
    settings();
    EXPECT_FALSE(hp.profile.wants_settings_recheck());
    EXPECT_TRUE(hp.can_send_settings());
}

TEST_F(BandProfile, RemoteChangeJustAfterTheValidatingReplyIsNotOverwritten) {
    for (int what = 0; what < 3; ++what) {
        SCOPED_TRACE(what);
        writes.clear();
        mode = 8;
        target = 21;
        room = 22;
        on = true;
        hp.mode = CLIMATE_MODE_HEAT_COOL;
        if (what == 0) establish();
        else polls(3);
        if (hp.mode != CLIMATE_MODE_HEAT_COOL) {
            select_band();
            send();
            polls(8);
            writes.clear();
        }
        ASSERT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
        profile_test_ms += 11 * 60 * 1000;
        queue_cool();
        telemetry();
        if (what == 0) target = 19;       // the remote, before the final settings request
        if (what == 1) mode = 1;
        if (what == 2) on = false;
        send();
        EXPECT_TRUE(writes.empty());
        EXPECT_NE(hp.mode, CLIMATE_MODE_HEAT_COOL);
        polls(5);
        EXPECT_TRUE(writes.empty());
    }
}

TEST_F(BandProfile, OptionOffNeverAsksForARecheck) {
    hp.auto_band_control_ = false;
    polls(2);
    room = 25;
    telemetry();
    EXPECT_FALSE(hp.profile.wants_settings_recheck());
    EXPECT_TRUE(hp.can_send_settings());
}
}  // namespace

namespace {
TEST_F(BandProfile, TelemetryFromBeforeALinkDropDecidesNothing) {
    establish();
    room = 25;
    telemetry();
    profile_test_ms += 60000;  // no settings reply for a minute
    settings();
    EXPECT_FALSE(hp.wantedSettings.hasChanged);
    telemetry();
    settings();  // a complete poll after the drop decides again
    EXPECT_TRUE(hp.wantedSettings.hasChanged);
}
}  // namespace
