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

// The head changes only the fields flagged in the real profile's SET payload.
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
    void settings() {
        std::fill_n(hp.data, sizeof(hp.data), 0);
        hp.data[0] = 2;
        hp.data[3] = on;
        hp.data[4] = mode;
        hp.data[6] = fan;
        hp.data[7] = vane;
        hp.data[10] = wide;
        hp.data[11] = static_cast<uint8_t>(128 + 2 * target);
        hp.profile.decode_settings();
    }
    void telemetry() {
        uint8_t data[16]{};
        data[0] = 3;
        data[6] = static_cast<uint8_t>(128 + 2 * room);
        hp.statusChanged(hp.profile.decode_room_status(data, hp.currentStatus));
        std::fill_n(hp.data, sizeof(hp.data), 0);
        hp.data[0] = 9;
        hp.data[5] = 2;  // AUTO_HEAT, including on heads that give no OFF hint
        hp.profile.decode_submode();
    }
    void send(bool apply = true) {
        if (!hp.wantedSettings.hasChanged) return;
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
    // CN105Climate::handleConnectionSuccess
    void reconnect() {
        hp.currentSettings.resetSettings();
        hp.profile.reset();
    }
    // A boot with restore_setpoints and a HEAT_COOL band saved before it.
    void restore(float low, float high) {
        hp.restore_setpoints_ = true;
        auto record = HeatPumpProtocol::saved_setpoint_state(CLIMATE_MODE_HEAT_COOL, low, high);
        global_preferences->make_preference<decltype(record)>(1 ^ 0x53504E54UL).save(&record);
        hp.profile.restore_setpoints();
        hp.profile.reset();
    }
    void expect_followed(uint8_t remote_mode, float remote_target, ClimateMode expected_mode) {
        mode = remote_mode;
        target = remote_target;
        polls(15);
        EXPECT_TRUE(writes.empty());
        EXPECT_EQ(hp.mode, expected_mode);
        EXPECT_EQ(mode, remote_mode);
        EXPECT_EQ(target, remote_target);
    }
    void expect_resumed() {
        polls(5);
        EXPECT_TRUE(writes.empty());
        EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
        room = 25;
        polls(5);
        ASSERT_EQ(writes.size(), 1U);
        EXPECT_EQ(writes.front()[6], 0x16);
        EXPECT_EQ(mode, 3);
        EXPECT_EQ(target, 23);
    }
    void queue_cool() {
        room = 25;
        telemetry();
        settings();
        ASSERT_TRUE(hp.wantedSettings.hasChanged);
        ASSERT_STREQ(hp.wantedSettings.mode, "COOL");
    }
    void check_remote_takeover(uint8_t remote_mode, float remote_target, ClimateMode expected_mode) {
        establish();
        queue_cool();
        send();
        ASSERT_EQ(writes.size(), 1U);
        ASSERT_EQ(writes.front()[6], 0x16);  // mode, setpoint and the reported vane, no power
        ASSERT_EQ(mode, 3);
        ASSERT_EQ(target, 23);
        mode = remote_mode;
        target = remote_target;
        settings();
        EXPECT_EQ(hp.mode, expected_mode);
        polls(90);  // three minutes, well past the old retry deadline
        EXPECT_EQ(writes.size(), 1U);
        EXPECT_EQ(mode, remote_mode);
        EXPECT_EQ(target, remote_target);
        EXPECT_EQ(hp.currentSettings.temperature, remote_target);
    }
};

TEST_F(BandProfile, RemoteAutoWithRequestedTargetReleasesWithoutRetry) {
    check_remote_takeover(8, 23, CLIMATE_MODE_AUTO);
}

TEST_F(BandProfile, RemoteCoolWithPreviousTargetReleasesWithoutRetry) {
    check_remote_takeover(3, 21, CLIMATE_MODE_COOL);
}

TEST_F(BandProfile, UnchangedPreWritePairCannotAuthorizeARetry) {
    establish();
    queue_cool();
    send(false);  // Same observations as IR returning to AUTO/21.
    polls(90);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_AUTO);
    EXPECT_EQ(writes.size(), 1U);
    EXPECT_EQ(mode, 8);
    EXPECT_EQ(target, 21);
}

// Some heads move the vane to its default on a SET without one. An automatic command
// repeats the vane the head reports, also when Home Assistant never chose one.
TEST_F(BandProfile, AutomaticCommandRepeatsAVaneChosenWithTheRemote) {
    establish();
    vane = 4;  // the remote
    polls(1);
    queue_cool();
    send();
    ASSERT_EQ(writes.size(), 1U);
    EXPECT_EQ(writes.front()[6], 0x16);
    EXPECT_EQ(writes.front()[12], 4);
    EXPECT_EQ(vane, 4);
    polls(5);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
    EXPECT_EQ(writes.size(), 1U);
}

// Band control continues after a link drop or a reboot only from a mode and setpoint
// it could have set itself. The remote may have been used in the meantime.
TEST_F(BandProfile, ReconnectFollowsTheModeTheRemoteChoseDuringTheDrop) {
    establish();
    reconnect();
    expect_followed(1, 20, CLIMATE_MODE_HEAT);
}

TEST_F(BandProfile, ReconnectFollowsTheSetpointTheRemoteChoseDuringTheDrop) {
    establish();
    reconnect();
    expect_followed(8, 25, CLIMATE_MODE_AUTO);
}

TEST_F(BandProfile, ReconnectResumesOnTheStateBandControlLeft) {
    establish();
    reconnect();
    expect_resumed();
}

TEST_F(BandProfile, ReconnectResumesWhenACommandOfThePreviousSessionWasLost) {
    establish();
    queue_cool();
    send(false);
    ASSERT_EQ(writes.size(), 1U);
    writes.clear();
    reconnect();
    room = 22;
    expect_resumed();
}

TEST_F(BandProfile, RestoredBandFollowsWhatTheRemoteChoseDuringTheReboot) {
    restore(21, 23);
    expect_followed(1, 20, CLIMATE_MODE_HEAT);
}

TEST_F(BandProfile, RestoredBandResumesOnTheStateBandControlLeft) {
    restore(21, 23);
    expect_resumed();
}

TEST_F(BandProfile, RestoredBandResumesFromAutoAtTheMidpoint) {
    restore(21, 23);
    target = 22;
    polls(5);
    EXPECT_EQ(hp.mode, CLIMATE_MODE_HEAT_COOL);
    ASSERT_EQ(writes.size(), 1U);  // AUTO is heating: the low edge
    EXPECT_EQ(writes.front()[6], 0x16);
    EXPECT_EQ(mode, 8);
    EXPECT_EQ(target, 21);
}

TEST_F(BandProfile, RestoredBandOrdersCrossedEdges) {
    restore(23, 21);
    EXPECT_EQ(hp.low, 21);
    EXPECT_EQ(hp.high, 23);
}

// Without the option a saved band is restored as it was, crossed edges included.
TEST_F(BandProfile, OptionOffRestoreKeepsACrossedBandAndItsWireTarget) {
    hp.auto_band_control_ = false;
    restore(24, 20);
    EXPECT_EQ(hp.low, 24);
    EXPECT_EQ(hp.high, 20);
    polls(5);
    hp.high = 23;
    hp.profile.control_temperature();
    hp.wantedSettings.hasChanged = true;
    send();
    ASSERT_EQ(writes.size(), 1U);
    EXPECT_EQ(writes.front()[6], 0x04);
    EXPECT_EQ(writes.front()[19], 0xb0);
}

}  // namespace
