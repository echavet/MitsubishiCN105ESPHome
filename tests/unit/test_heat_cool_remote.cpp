// Exercise the real decoder, band controller, queue and SET encoder against a
// simulated head. Tests can deliver settings and telemetry separately.
#include "cn105.h"
#include <gtest/gtest.h>

using namespace esphome;
using namespace cn105_protocol;
using namespace esphome::climate;
using esphome::cn105::HeatPumpProtocol;

namespace {

const uint8_t kPower = CONTROL_PACKET_1[0];
const uint8_t kMode = CONTROL_PACKET_1[1];
const uint8_t kTemperature = CONTROL_PACKET_1[2];
const uint8_t kVane = CONTROL_PACKET_1[4];

// An indoor unit with half-degree setpoints (temperature encoding B).
struct Head {
    const char *power = "ON";
    const char *mode = "AUTO";
    const char *vane = "AUTO";
    float temperature = 22;
    int deaf = 0;              // SET packets it will not apply
    bool no_setpoint = false;  // its settings reply carries 0x80 in place of the setpoint
    bool whole_degrees = false;  // its settings reply carries the setpoint in whole degrees only

    void apply(const uint8_t *packet) {
        if (deaf > 0) {
            --deaf;
            return;
        }
        if (packet[6] & kPower) power = *lookup_value_opt(POWER_MAP, POWER, 2, packet[8]);
        if (packet[6] & kMode) mode = *lookup_value_opt(MODE_MAP, MODE, 5, packet[9]);
        if (packet[6] & kTemperature) temperature = (packet[19] - 128) / 2.0f;
        if (packet[6] & kVane) vane = *lookup_value_opt(VANE_MAP, VANE, 7, packet[12]);
    }
    // The data bytes of the 0x02 settings reply.
    void reply(uint8_t *data) const {
        std::memset(data, 0, 16);
        data[0] = 0x02;
        data[3] = POWER[lookup_index(POWER_MAP, 2, power)];
        data[4] = MODE[lookup_index(MODE_MAP, 5, mode)];
        data[7] = VANE[lookup_index(VANE_MAP, 7, vane)];
        if (whole_degrees) data[5] = TEMP[lookup_index(TEMP_MAP, 16, static_cast<int>(temperature))];
        else data[11] = no_setpoint ? 0x80 : static_cast<uint8_t>(temperature * 2 + 128);
    }
};

class HeatCoolRemoteTest : public ::testing::Test {
protected:
    Head head;
    std::unique_ptr<CN105Climate> hp;
    float room = 22;
    uint32_t& now = profile_test_ms;
    uint8_t packet[22]{};
    int packets = 0;

    void SetUp() override {
        test_preferences.records.clear();
        now = 100000;
        head = {};
        room = 22;
        reboot();
        poll();
        hp->low = 21;
        hp->high = 23;
        select_heat_cool();
        ASSERT_TRUE(send());
        now += 20000;
        poll();
        packets = 0;
    }
    void settings_reply() {
        head.reply(hp->data);
        hp->profile.decode_settings();
    }
    void telemetry(const char* direction) {
        uint8_t data[16]{};
        data[6] = static_cast<uint8_t>(room * 2 + 128);
        hp->statusChanged(hp->profile.decode_room_status(data, hp->currentStatus));
        std::fill_n(hp->data, sizeof(hp->data), 0);
        const int index = lookup_index(AUTO_SUB_MODE_MAP, 7, direction);
        ASSERT_GE(index, 0);
        hp->data[0] = 9;
        hp->data[5] = AUTO_SUB_MODE[index];
        hp->profile.decode_submode();
    }
    // Bracket telemetry with settings replies so send() can service a validated command.
    void poll(const char* direction = "AUTO_OFF") {
        now += hp->update_interval_;
        settings_reply();
        telemetry(direction);
        settings_reply();
    }
    bool send() {
        if (!hp->wantedSettings.hasChanged) return false;
        std::fill_n(packet, sizeof(packet), 0);
        hp->profile.encode_control(packet);
        head.apply(packet);
        ++packets;
        hp->profile.apply_wanted_settings();
        hp->wantedSettings.resetSettings();
        return true;
    }
    void select_mode(ClimateMode mode) {
        hp->mode = mode;
        hp->profile.control_mode();
        hp->wantedSettings.hasChanged = true;
        hp->profile.save_setpoints();
    }
    void select_heat_cool() { select_mode(CLIMATE_MODE_HEAT_COOL); }
    void edit_band(float low, float high) {
        hp->low = low;
        hp->high = high;
        hp->profile.control_temperature();
        hp->wantedSettings.hasChanged = true;
        hp->profile.save_setpoints();
    }
    void reboot() {
        hp = std::make_unique<CN105Climate>();
        hp->restore_setpoints_ = true;
        hp->profile.restore_setpoints();
        hp->profile.reset();
    }
    // Forget the confirmed mode and setpoint, as on a first boot with restore_setpoints.
    void forget_confirmed() { test_preferences.records[1 ^ 0x48434350UL].clear(); }
    ClimateMode saved_mode() {
        HeatPumpProtocol::SetpointState record{};
        EXPECT_TRUE(global_preferences->make_preference<decltype(record)>(1 ^ 0x53504E54UL).load(&record));
        return static_cast<ClimateMode>(record.mode);
    }
    // Every SET also carries the vane: some heads reset it otherwise (7e94ff2).
    void expect_packet(uint8_t flags, uint8_t mode_byte, float temperature) {
        EXPECT_EQ(packet[6], flags | kVane);
        if (flags & kMode) EXPECT_EQ(packet[9], mode_byte);
        if (flags & kTemperature) EXPECT_EQ(packet[19], static_cast<uint8_t>(temperature * 2 + 128));
    }
    void expect_head(const char *power, const char *head_mode, float temperature) {
        EXPECT_STREQ(head.power, power);
        EXPECT_STREQ(head.mode, head_mode);
        EXPECT_FLOAT_EQ(head.temperature, temperature);
    }
    // Several polls, sending whatever the component queues.
    void run(int polls) {
        for (int i = 0; i < polls; ++i) {
            send();
            poll();
        }
    }
};

TEST_F(HeatCoolRemoteTest, AutomaticCommandCarriesModeAndSetpointButNeverPower) {
    room = 20.5f;
    poll();
    ASSERT_TRUE(send());
    expect_packet(kMode | kTemperature, 0x01, 21);
    expect_head("ON", "HEAT", 21);

    // Back in the band after the dwell: AUTO at the midpoint, again without power.
    room = 21.5f;
    now += 10 * 60 * 1000;
    poll();
    ASSERT_TRUE(send());
    expect_packet(kMode | kTemperature, 0x08, 22);
    expect_head("ON", "AUTO", 22);
}

TEST_F(HeatCoolRemoteTest, RemoteCoolOrHeatIsFollowedAndNeverOverwritten) {
    struct Case { const char *mode; float temperature; ClimateMode expected; };
    for (const Case &c : {Case{"COOL", 24, CLIMATE_MODE_COOL}, Case{"HEAT", 20, CLIMATE_MODE_HEAT}}) {
        SetUp();

        head.mode = c.mode;
        head.temperature = c.temperature;
        poll();
        EXPECT_EQ(hp->mode, c.expected) << c.mode;
        // Ten minutes of polls, with the room outside the band the remote left.
        room = c.expected == CLIMATE_MODE_COOL ? 20.0f : 24.0f;
        run(300);
        EXPECT_EQ(packets, 0) << c.mode;
        expect_head("ON", c.mode, c.temperature);
        EXPECT_EQ(hp->mode, c.expected) << c.mode;
        room = 22;
    }
}

TEST_F(HeatCoolRemoteTest, RemoteSetpointInAutoIsKeptThroughLaterDirectionChanges) {
    poll("AUTO_HEAT");
    ASSERT_TRUE(send());
    expect_head("ON", "AUTO", 21);
    poll("AUTO_HEAT");

    head.temperature = 24;
    poll("AUTO_HEAT");
    EXPECT_EQ(hp->mode, CLIMATE_MODE_AUTO);
    for (const char *direction : {"AUTO_COOL", "AUTO_HEAT", "AUTO_OFF"}) {
        poll(direction);
        EXPECT_FALSE(send()) << direction;
    }
    expect_head("ON", "AUTO", 24);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_AUTO);
}

TEST_F(HeatCoolRemoteTest, RemoteSetpointInExplicitHeatIsKept) {
    room = 20.5f;
    poll();
    ASSERT_TRUE(send());
    poll();
    expect_head("ON", "HEAT", 21);

    head.temperature = 25;
    poll();
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT);
    room = 22;
    now += 10 * 60 * 1000;
    run(5);
    EXPECT_EQ(packets, 1);
    expect_head("ON", "HEAT", 25);
}

TEST_F(HeatCoolRemoteTest, RemoteSetpointWhileAnAutomaticCommandIsQueuedIsKept) {
    // The command waits out the debounce delay when the next settings reply arrives.
    room = 20.5f;
    poll();
    ASSERT_TRUE(hp->wantedSettings.hasChanged);
    ASSERT_STREQ(hp->wantedSettings.mode, "HEAT");

    head.temperature = 24;
    poll();
    EXPECT_FALSE(hp->wantedSettings.hasChanged);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_AUTO);
    run(300);
    EXPECT_EQ(packets, 0);
    expect_head("ON", "AUTO", 24);
}

TEST_F(HeatCoolRemoteTest, RemoteChoosingTheQueuedModeWithItsOwnSetpointIsKept) {
    room = 20.5f;
    poll();
    ASSERT_TRUE(hp->wantedSettings.hasChanged);
    ASSERT_STREQ(hp->wantedSettings.mode, "HEAT");

    head.mode = "HEAT";
    head.temperature = 20;
    poll();
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT);
    now += 10 * 60 * 1000;
    room = 22;
    run(300);
    EXPECT_EQ(packets, 0);
    expect_head("ON", "HEAT", 20);
}

TEST_F(HeatCoolRemoteTest, RemoteSetpointRightAfterAnAutomaticSetpointCommandIsKept) {
    poll("AUTO_HEAT");
    ASSERT_TRUE(send());
    expect_head("ON", "AUTO", 21);

    head.temperature = 24;  // before the next settings reply
    poll("AUTO_HEAT");
    EXPECT_EQ(hp->mode, CLIMATE_MODE_AUTO);
    for (const char *direction : {"AUTO_COOL", "AUTO_HEAT", "AUTO_OFF"}) {
        poll(direction);
        EXPECT_FALSE(send()) << direction;
    }
    expect_head("ON", "AUTO", 24);
}

TEST_F(HeatCoolRemoteTest, ReplyWithoutASetpointAfterAnAutomaticCommandKeepsBandControl) {
    // 0x80 in the reply makes the decoder repeat the last setpoint: HEAT at the 22 of
    // the AUTO before it. That is the command half read, not the remote.
    room = 20.5f;
    poll();
    ASSERT_TRUE(send());
    expect_head("ON", "HEAT", 21);

    head.no_setpoint = true;
    poll();
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);
    head.no_setpoint = false;
    run(20);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);
    EXPECT_EQ(packets, 1);
    expect_head("ON", "HEAT", 21);
    // Band control is still at work.
    room = 21.5f;
    now += 10 * 60 * 1000;
    poll();
    ASSERT_TRUE(send());
    expect_head("ON", "AUTO", 22);
}

TEST_F(HeatCoolRemoteTest, SettingsReplyCarriesItsOwnSetpointOrNone) {
    uint8_t data[16] = {};
    data[11] = 0x80;
    EXPECT_FALSE(HeatPumpProtocol::carries_temperature(data, false));
    data[11] = 0xAA;
    EXPECT_TRUE(HeatPumpProtocol::carries_temperature(data, false));
    // The A field can also provide a genuine readback.
    data[11] = 0x00;
    data[5] = 0x09;
    EXPECT_TRUE(HeatPumpProtocol::carries_temperature(data, false));
    data[5] = 0x1F;
    EXPECT_FALSE(HeatPumpProtocol::carries_temperature(data, false));
    EXPECT_TRUE(HeatPumpProtocol::carries_temperature(data, true));
}

// A lost SET is not repeated, and does not end band control: the head still shows the
// state band control last confirmed, so band control keeps that state.
TEST_F(HeatCoolRemoteTest, DroppedAutomaticCommandLeavesTheReportedStateAlone) {
    room = 20.5f;
    head.deaf = 1;
    run(40);
    EXPECT_EQ(packets, 1);
    expect_head("ON", "AUTO", 22);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);
}

TEST_F(HeatCoolRemoteTest, HeadThatIgnoresTheCommandIsNotRepeated) {
    room = 20.5f;
    head.deaf = 100;
    run(300);
    EXPECT_EQ(packets, 1);
    expect_packet(kMode | kTemperature, 0x01, 21);
    expect_head("ON", "AUTO", 22);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);
    EXPECT_EQ(saved_mode(), CLIMATE_MODE_HEAT_COOL);
}

TEST_F(HeatCoolRemoteTest, GivenUpCommandStillActsOnADifferentDecision) {
    room = 20.5f;
    head.deaf = 1;
    run(40);
    ASSERT_EQ(packets, 1);
    room = 24;  // above the band: COOL 23 is a new decision
    now += 10 * 60 * 1000;
    run(3);
    EXPECT_EQ(packets, 2);
    expect_head("ON", "COOL", 23);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);
}

TEST_F(HeatCoolRemoteTest, CommandAppliedAfterItsDeadlineIsAcceptedLate) {
    room = 20.5f;
    head.deaf = 1;
    run(10);  // past the readback deadline
    ASSERT_EQ(packets, 1);
    ASSERT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);
    head.mode = "HEAT";  // a very slow head applies it after all
    head.temperature = 21;
    run(10);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);
    EXPECT_EQ(packets, 1);
    expect_head("ON", "HEAT", 21);
}

TEST_F(HeatCoolRemoteTest, RemoteRestoringTheStateBeforeACommandIsKeptLikeALostCommand) {
    // Indistinguishable from a lost SET: band control keeps AUTO 22 and does not fight.
    room = 20.5f;
    poll();
    ASSERT_TRUE(send());
    expect_head("ON", "HEAT", 21);
    head.mode = "AUTO";  // before the next settings reply
    head.temperature = 22;
    run(300);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);  // known limit: kept, never fought
    EXPECT_EQ(packets, 1);
    expect_head("ON", "AUTO", 22);
}

TEST_F(HeatCoolRemoteTest, RemoteOffStaysOff) {
    head.power = "OFF";
    poll();
    EXPECT_EQ(hp->mode, CLIMATE_MODE_OFF);
    room = 19;
    run(300);
    EXPECT_EQ(packets, 0);
    expect_head("OFF", "AUTO", 22);
}

TEST_F(HeatCoolRemoteTest, RemoteOffJustBeforeADriveChangeStaysOff) {
    // The remote switches off after the last settings reply. The readings of that poll
    // then take the drive to HEAT while the component still believes the head is on.
    head.power = "OFF";
    room = 20.5f;
    telemetry("AUTO_OFF");
    EXPECT_FALSE(send());
    EXPECT_STREQ(head.power, "OFF");

    poll();
    EXPECT_EQ(hp->mode, CLIMATE_MODE_OFF);
    run(300);
    EXPECT_EQ(packets, 0);
    EXPECT_STREQ(head.power, "OFF");
}

TEST_F(HeatCoolRemoteTest, OffReportDropsAQueuedAutomaticCommand) {
    room = 20.5f;
    poll();
    ASSERT_TRUE(hp->wantedSettings.hasChanged);
    ASSERT_STREQ(hp->wantedSettings.mode, "HEAT");

    head.power = "OFF";
    poll();
    EXPECT_EQ(hp->wantedSettings.mode, nullptr);
    EXPECT_FLOAT_EQ(hp->wantedSettings.temperature, -1.0f);
    EXPECT_FALSE(hp->wantedSettings.hasChanged);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_OFF);
    run(5);
    EXPECT_EQ(packets, 0);
    expect_head("OFF", "AUTO", 22);
}

TEST_F(HeatCoolRemoteTest, OffReportKeepsWhatTheUserQueuedBesideTheAutomaticCommand) {
    room = 20.5f;
    poll();
    hp->wantedSettings.fan = "QUIET";  // chosen in Home Assistant before the automatic command left
    head.power = "OFF";
    poll();
    EXPECT_EQ(hp->wantedSettings.mode, nullptr);
    EXPECT_FLOAT_EQ(hp->wantedSettings.temperature, -1.0f);
    EXPECT_STREQ(hp->wantedSettings.fan, "QUIET");
    EXPECT_TRUE(hp->wantedSettings.hasChanged);
    ASSERT_TRUE(send());
    EXPECT_EQ(packet[6], CONTROL_PACKET_1[3] | kVane);
    EXPECT_STREQ(head.power, "OFF");
}

TEST_F(HeatCoolRemoteTest, RemoteModeDropsAQueuedAutomaticCommand) {
    room = 20.5f;
    poll();
    ASSERT_TRUE(hp->wantedSettings.hasChanged);
    head.mode = "DRY";
    poll();
    EXPECT_EQ(hp->mode, CLIMATE_MODE_DRY);
    run(5);
    EXPECT_EQ(packets, 0);
    expect_head("ON", "DRY", 22);
}

TEST_F(HeatCoolRemoteTest, RemoteOffIsStillOffAfterAReboot) {
    head.power = "OFF";
    poll();
    ASSERT_EQ(hp->mode, CLIMATE_MODE_OFF);
    head.power = "ON";
    head.mode = "COOL";
    head.temperature = 24;
    poll();
    ASSERT_EQ(hp->mode, CLIMATE_MODE_COOL);

    reboot();
    room = 20;
    run(300);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_COOL);
    EXPECT_EQ(packets, 0);
    expect_head("ON", "COOL", 24);
}

// A restart right after a write: band control resumes from the state confirmed before
// it, and the reply showing the written command confirms it instead of releasing.
TEST_F(HeatCoolRemoteTest, RebootResumesAndAcceptsTheCommandWrittenJustBefore) {
    room = 20.5f;
    poll();
    ASSERT_TRUE(send());
    expect_head("ON", "HEAT", 21);

    reboot();
    run(5);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);
    EXPECT_EQ(packets, 1);
    room = 21.5f;
    now += 10 * 60 * 1000;
    poll();
    EXPECT_TRUE(send());  // back in the band after the dwell
    EXPECT_STREQ(head.mode, "AUTO");
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);
}

TEST_F(HeatCoolRemoteTest, HomeAssistantSwitchesOnFromOffAndResumesBandControl) {
    head.power = "OFF";
    poll();
    ASSERT_EQ(hp->mode, CLIMATE_MODE_OFF);

    select_heat_cool();
    ASSERT_TRUE(send());
    expect_packet(kPower | kMode | kTemperature, 0x08, 22);
    EXPECT_EQ(packet[8], 0x01);
    expect_head("ON", "AUTO", 22);

    poll("AUTO_HEAT");
    ASSERT_TRUE(send());
    expect_packet(kMode | kTemperature, 0x08, 21);
    expect_head("ON", "AUTO", 21);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);
}

TEST_F(HeatCoolRemoteTest, LostSwitchOnIsNotRepeatedAndHomeAssistantShowsOff) {
    head.power = "OFF";
    poll();
    select_heat_cool();
    head.deaf = 1;
    ASSERT_TRUE(send());
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);  // shown at once, as for any mode

    run(4);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);  // replies from before the request are possible
    run(2);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_OFF);
    EXPECT_EQ(saved_mode(), CLIMATE_MODE_OFF);
    EXPECT_EQ(packets, 1);

    // The remote switches on later. Nothing is left over to undo that.
    head.power = "ON";
    head.mode = "COOL";
    head.temperature = 24;
    run(300);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_COOL);
    EXPECT_EQ(packets, 1);
    expect_head("ON", "COOL", 24);
}

TEST_F(HeatCoolRemoteTest, SelectingHeatCoolAgainResumesAfterTheRemoteTookOver) {
    head.mode = "COOL";
    head.temperature = 24;
    poll();
    ASSERT_EQ(hp->mode, CLIMATE_MODE_COOL);

    // The COOL setpoint of the remote became the high edge, as for any dual-setpoint head.
    EXPECT_FLOAT_EQ(hp->low, 21);
    EXPECT_FLOAT_EQ(hp->high, 24);

    select_heat_cool();
    ASSERT_TRUE(send());
    expect_packet(kPower | kMode | kTemperature, 0x08, 22.5f);
    run(3);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);
    expect_head("ON", "AUTO", 22.5f);
    room = 24.5f;
    poll();
    ASSERT_TRUE(send());
    expect_head("ON", "COOL", 24);
}

TEST_F(HeatCoolRemoteTest, HeatCoolAfterRemoteDryBelowTheBandSendsAValidBand) {
    // The DRY setpoint replaces the high edge: 21 - 23 becomes 21 - 20.
    head.mode = "DRY";
    head.temperature = 20;
    poll();
    ASSERT_EQ(hp->mode, CLIMATE_MODE_DRY);
    ASSERT_FLOAT_EQ(hp->low, 21);
    ASSERT_FLOAT_EQ(hp->high, 20);

    room = 20.5f;
    telemetry("AUTO_OFF");
    select_heat_cool();
    EXPECT_FLOAT_EQ(hp->low, 20);
    EXPECT_FLOAT_EQ(hp->high, 21);
    ASSERT_TRUE(send());
    expect_packet(kPower | kMode | kTemperature, 0x08, 20.5f);
    expect_head("ON", "AUTO", 20.5f);
}

TEST_F(HeatCoolRemoteTest, DirectionOfTheSamePollKeepsAutoThatStartsToHeat) {
    // Below the band, and the 0x09 reply of this poll says AUTO has started heating.
    // Explicit HEAT would hold the outdoor unit in heating for the dwell.
    room = 20.5f;
    poll("AUTO_HEAT");
    ASSERT_TRUE(send());
    expect_packet(kMode | kTemperature, 0x08, 21);
    expect_head("ON", "AUTO", 21);
    for (int i = 0; i < 5; ++i) {
        poll("AUTO_HEAT");
        EXPECT_FALSE(send());
    }
}

TEST_F(HeatCoolRemoteTest, AutomaticCommandKeepsAVaneChosenWithTheRemote) {
    hp->profile.set_vane_setting(VANE_MAP[2]);  // chosen in Home Assistant
    hp->wantedSettings.hasChanged = true;
    ASSERT_TRUE(send());
    EXPECT_STREQ(head.vane, VANE_MAP[2]);
    poll();

    now += RECEIVED_SETPOINT_GRACE_WINDOW_MS;
    head.vane = VANE_MAP[5];  // the remote
    poll();
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);  // a vane is not a mode or setpoint
    room = 20.5f;
    poll();
    ASSERT_TRUE(send());
    EXPECT_TRUE(packet[6] & kVane);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);
    expect_head("ON", "HEAT", 21);
    EXPECT_STREQ(head.vane, VANE_MAP[5]);
}

TEST_F(HeatCoolRemoteTest, AutomaticCommandRepeatsAnHAVaneTheHeadHasNotShownYet) {
    hp->profile.set_vane_setting(VANE_MAP[2]);
    hp->wantedSettings.hasChanged = true;
    head.deaf = 1;  // the vane SET is lost
    ASSERT_TRUE(send());
    room = 20.5f;
    poll();
    ASSERT_TRUE(send());
    EXPECT_EQ(packet[12], VANE[2]);
    EXPECT_STREQ(head.vane, VANE_MAP[2]);
}

TEST_F(HeatCoolRemoteTest, RestoreWithoutASetpointCannotStartBandControl) {
    forget_confirmed();
    reboot();
    head.no_setpoint = true;
    poll();
    head.no_setpoint = false;
    for (int i = 0; i < 4; ++i) {
        EXPECT_FALSE(send());
        poll();
    }
    EXPECT_EQ(hp->mode, CLIMATE_MODE_AUTO);
    EXPECT_EQ(saved_mode(), CLIMATE_MODE_HEAT_COOL);
    expect_head("ON", "AUTO", 22);
}

TEST_F(HeatCoolRemoteTest, DifferentHalfDegreeReadbackReleases) {
    head.temperature = 22.5f;
    reboot();
    head.whole_degrees = true;
    poll();
    EXPECT_FALSE(send());  // read as 22, the midpoint
    head.whole_degrees = false;
    poll();  // the same setpoint, now read as 22.5
    EXPECT_EQ(hp->mode, CLIMATE_MODE_AUTO);
    EXPECT_FALSE(send());
    expect_head("ON", "AUTO", 22.5f);
}

TEST_F(HeatCoolRemoteTest, ModeChosenInHomeAssistantDropsTheBandSetpointQueuedJustBefore) {
    head.mode = "DRY";
    head.temperature = 24;
    poll();
    ASSERT_EQ(hp->mode, CLIMATE_MODE_DRY);
    select_heat_cool();  // queues ON, AUTO and the band midpoint
    select_mode(CLIMATE_MODE_COOL);  // before that was written, and without a temperature
    ASSERT_TRUE(send());
    expect_packet(kPower | kMode, 0x03, 0);
    expect_head("ON", "COOL", 24);
    run(3);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_COOL);
    EXPECT_EQ(packets, 1);
}

TEST_F(HeatCoolRemoteTest, HeatCoolSelectedOverAKnownModeYieldsToARemoteChoice) {
    head.mode = "COOL";
    head.temperature = 24;
    poll();
    ASSERT_EQ(hp->mode, CLIMATE_MODE_COOL);
    now += 60000;
    select_heat_cool();
    ASSERT_TRUE(send());
    expect_packet(kPower | kMode | kTemperature, 0x08, 22.5f);
    // The remote before the next poll: neither what the head had nor what was asked.
    head.mode = "HEAT";
    head.temperature = 20;
    run(8);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT);
    EXPECT_EQ(packets, 1);
    expect_head("ON", "HEAT", 20);
}

TEST_F(HeatCoolRemoteTest, UnconfirmedHomeAssistantBandEditYieldsAtDeadline) {
    head.deaf = 1;
    edit_band(20, 23);
    ASSERT_TRUE(send());
    run(20);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_AUTO);
    expect_head("ON", "AUTO", 22);
    EXPECT_EQ(packets, 1);
}

TEST_F(HeatCoolRemoteTest, LateConfirmationBeforeDeadlineKeepsControl) {
    poll("AUTO_HEAT");
    head.deaf = 1;
    ASSERT_TRUE(send());
    expect_packet(kMode | kTemperature, 0x08, 21);
    for (int i = 0; i < 3; ++i) poll("AUTO_HEAT");
    ASSERT_FALSE(hp->wantedSettings.hasChanged);
    head.temperature = 21;  // the head shows the setpoint after all
    poll("AUTO_HEAT");
    EXPECT_FALSE(send());
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);
    EXPECT_EQ(packets, 1);
}

TEST_F(HeatCoolRemoteTest, BandSavedWithCrossedEdgesIsRestoredInOrder) {
    hp->low = 23;
    hp->high = 21;
    hp->profile.save_setpoints();
    forget_confirmed();
    reboot();
    EXPECT_FLOAT_EQ(hp->low, 21);
    EXPECT_FLOAT_EQ(hp->high, 23);
    room = 20.4f;
    run(3);
    expect_head("ON", "AUTO", 22);
    EXPECT_EQ(packets, 0);
}

TEST_F(HeatCoolRemoteTest, SwitchOnThatShowsThePowerBeforeTheModeKeepsBandControl) {
    // Off in DRY: a mode band control does not run in, so following a reply that shows
    // the power with it would end band control.
    head.power = "OFF";
    head.mode = "DRY";
    poll();
    ASSERT_EQ(hp->mode, CLIMATE_MODE_OFF);
    now += 60000;
    select_heat_cool();
    head.deaf = 1;
    ASSERT_TRUE(send());
    expect_packet(kPower | kMode | kTemperature, 0x08, 22);
    head.power = "ON";  // the first reply shows the power, still with the old mode and setpoint
    poll();
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);
    head.mode = "AUTO";
    head.temperature = 22;
    run(4);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);
    EXPECT_EQ(saved_mode(), CLIMATE_MODE_HEAT_COOL);
    EXPECT_EQ(packets, 1);
    // Confirmed, so COOL from here on is the remote again.
    head.mode = "COOL";
    poll();
    EXPECT_EQ(hp->mode, CLIMATE_MODE_COOL);
}

TEST_F(HeatCoolRemoteTest, HybridReplyLeavesTheHeadInCharge) {
    room = 20.5f;
    poll();
    head.deaf = 1;
    ASSERT_TRUE(send());
    head.mode = "HEAT";
    run(20);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT);
    expect_head("ON", "HEAT", 22);
    EXPECT_EQ(packets, 1);
}

TEST_F(HeatCoolRemoteTest, ReadbackOfAWrittenSetpointFollowsTheEncoder) {
    // Queued for whole degrees, written to a head that takes half degrees: cut, not rounded.
    EXPECT_FLOAT_EQ(HeatPumpProtocol::written_temperature(22.75f, true, false), 22.5f);
    EXPECT_FLOAT_EQ(HeatPumpProtocol::written_temperature(22.5f, true, false), 22.5f);
    EXPECT_FLOAT_EQ(HeatPumpProtocol::written_temperature(22.5f, false, false), 22);
    EXPECT_FLOAT_EQ(HeatPumpProtocol::written_temperature(22.5f, false, true), 22.5f);
    for (float setting : {16.0f, 21.5f, 22.75f, 31.0f}) {
        wantedHeatpumpSettings request;
        request.temperature = setting;
        uint8_t bytes[22] = {};
        HeatPumpProtocol::encode_control(bytes, request, hp->currentSettings, true, false, false, false);
        EXPECT_FLOAT_EQ(HeatPumpProtocol::written_temperature(setting, true, false), (bytes[19] - 128) / 2.0f);
    }
}

TEST_F(HeatCoolRemoteTest, UserCommandPacketsAreUnchanged) {
    // ON, AUTO, 22 C and the vane last chosen in Home Assistant, as the encoder on
    // main writes them. The head reports another vane, which a user command ignores.
    wantedHeatpumpSettings user;
    user.power = "ON";
    user.mode = "AUTO";
    user.temperature = 22;
    HeatPumpProtocol::set_vane_setting(user, VANE_MAP[2], now);
    user.vane = nullptr;
    hp->currentSettings.vane = VANE_MAP[5];

    uint8_t half_degrees[22] = {};
    half_degrees[6] = 0x17;  // power, hp->mode, temperature, vane
    half_degrees[8] = 0x01;
    half_degrees[9] = 0x08;
    half_degrees[12] = 0x02;
    half_degrees[19] = 0xAC;
    uint8_t encoded[22] = {};
    HeatPumpProtocol::encode_control(encoded, user, hp->currentSettings, true, false, false, false);
    EXPECT_EQ(0, std::memcmp(encoded, half_degrees, sizeof(encoded)));

    uint8_t whole_degrees[22] = {};
    whole_degrees[6] = 0x17;
    whole_degrees[8] = 0x01;
    whole_degrees[9] = 0x08;
    whole_degrees[10] = 0x09;
    whole_degrees[12] = 0x02;
    std::memset(encoded, 0, sizeof(encoded));
    HeatPumpProtocol::encode_control(encoded, user, hp->currentSettings, false, false, false, false);
    EXPECT_EQ(0, std::memcmp(encoded, whole_degrees, sizeof(encoded)));
}

}  // namespace

namespace {
// Restart with restore_setpoints: band control resumes from the mode and setpoint it last
// saw confirmed, only if the first settings reply shows exactly that with the head on.
TEST_F(HeatCoolRemoteTest, RestartResumesWhenTheHeadShowsTheConfirmedState) {
    reboot();
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);
    poll();
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);
    room = 20.5f;
    run(3);
    EXPECT_EQ(packets, 1);
    expect_head("ON", "HEAT", 21);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);
}

TEST_F(HeatCoolRemoteTest, RestartFollowsARemoteChangeMadeWhileDown) {
    head.temperature = 25;  // the remote, while the ESP restarted
    reboot();
    poll();
    EXPECT_EQ(hp->mode, CLIMATE_MODE_AUTO);
    room = 20.5f;
    run(20);
    EXPECT_EQ(packets, 0);
    expect_head("ON", "AUTO", 25);
}

TEST_F(HeatCoolRemoteTest, RestartFollowsAHeadSwitchedOffWhileDown) {
    head.power = "OFF";
    reboot();
    poll();
    EXPECT_EQ(hp->mode, CLIMATE_MODE_OFF);
    room = 19;
    run(20);
    EXPECT_EQ(packets, 0);
    EXPECT_STREQ(head.power, "OFF");
}

TEST_F(HeatCoolRemoteTest, RestartAfterAReleaseDoesNotResume) {
    head.temperature = 25;
    poll();
    ASSERT_EQ(hp->mode, CLIMATE_MODE_AUTO);
    head.temperature = 22;  // back to the last confirmed state, but band control had ended
    reboot();
    poll();
    EXPECT_EQ(hp->mode, CLIMATE_MODE_AUTO);
    room = 20.5f;
    run(10);
    EXPECT_EQ(packets, 0);
}

TEST_F(HeatCoolRemoteTest, RestartWithAnUnconfirmedCommandStartsFromTheStateBeforeIt) {
    room = 20.5f;
    head.deaf = 1;
    poll();
    ASSERT_TRUE(send());
    reboot();  // before the deadline
    poll();
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);
    run(300);
    EXPECT_EQ(packets, 1);  // HEAT 21 was decided again, but it is the command that was lost
    expect_head("ON", "AUTO", 22);
}
}  // namespace

namespace {
TEST_F(HeatCoolRemoteTest, RestartLongAfterAGivenUpCommandStillDoesNotRepeatIt) {
    room = 20.5f;
    head.deaf = 1;
    poll();
    ASSERT_TRUE(send());
    run(100);  // given up, and past the time a late echo is accepted
    ASSERT_EQ(packets, 1);
    reboot();
    run(300);
    EXPECT_EQ(packets, 1);
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT_COOL);
    expect_head("ON", "AUTO", 22);
}

TEST_F(HeatCoolRemoteTest, RestartLongAfterAGivenUpCommandTreatsItAsTheRemote) {
    room = 20.5f;
    head.deaf = 1;
    poll();
    ASSERT_TRUE(send());
    run(100);
    reboot();
    head.mode = "HEAT";  // the remote, now choosing what band control had given up
    head.temperature = 21;
    poll();
    EXPECT_EQ(hp->mode, CLIMATE_MODE_HEAT);
}
}  // namespace
