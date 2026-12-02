/// test_heat_cool_remote.cpp — band control leaves the IR remote in charge.
///
/// A head applies the fields a SET packet flags and answers a settings request with
/// the bytes of a 0x02 reply. The remote changes the same state without the component
/// seeing a command. The fixture decodes those bytes and calls the production
/// controller, queue helpers, encoder and mode resolver in the order HeatPumpProfile
/// calls them, and checks the bytes on the wire and the state the head ends in.
#include <gtest/gtest.h>
#include <cstring>
#include "heat_cool_controller.h"
#include "heatpump_profile_protocol.h"

using namespace cn105_protocol;
using namespace esphome::climate;
using esphome::cn105::HeatPumpProtocol;

namespace {

const uint8_t kPower = CONTROL_PACKET_1[0];
const uint8_t kMode = CONTROL_PACKET_1[1];
const uint8_t kTemperature = CONTROL_PACKET_1[2];
const uint8_t kVane = CONTROL_PACKET_1[4];

// CN105Climate's target temperatures, for the production band reconciliation.
struct Band {
    float low = 21, high = 23;
    float getTargetTemperatureLow() const { return low; }
    float getTargetTemperatureHigh() const { return high; }
    void setTargetTemperatureLow(float value) { low = value; }
    void setTargetTemperatureHigh(float value) { high = value; }
    void setTargetTemperature(float) {}
    float calculateTemperatureSetting(float setting) const {
        return HeatPumpProtocol::calculate_temperature_setting(setting, true);
    }
};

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
    HeatCoolController controller;
    wantedHeatpumpSettings wanted;
    heatpumpSettings current;
    ClimateMode mode = CLIMATE_MODE_HEAT_COOL;
    ClimateMode saved_mode = CLIMATE_MODE_HEAT_COOL;  // what restore_setpoints has in flash
    Band band;
    float room = 22;
    bool queued = false;          // HeatPumpProfile::heat_cool_queued_
    bool request_queued = false;  // HeatPumpProfile::heat_cool_request_queued_
    bool carries = true;          // HeatPumpProfile::settings_carry_temperature_
    bool written = false;         // HeatPumpProfile::setting_written_
    uint32_t written_ms = 0;      // HeatPumpProfile::setting_written_ms_
    bool encoding_b = false, encoding_b_latched = false;
    uint32_t now = 1000;
    const uint32_t poll_ms = 2000;
    uint8_t packet[22] = {};
    int packets = 0;

    // A head in HEAT_COOL that band control already runs: AUTO at the midpoint.
    void SetUp() override { poll(); }

    bool manages() const { return HeatPumpProtocol::manages_heat_cool(true, true, mode); }

    // HeatPumpProfile::queueHeatCoolCommand
    bool queue(bool user_command, bool direction_reply, bool switch_on = false) {
        const auto command = controller.update(room, band.low, band.high, wanted.hasChanged, user_command,
            direction_reply, now, poll_ms,
            [](float setpoint) { return HeatPumpProtocol::readback_temperature(setpoint, true, false); });
        if (!command) return false;
        HeatPumpProtocol::queue_heat_cool(wanted, *command, true, false, now, switch_on);
        queued = !user_command;
        request_queued = user_command;
        wanted.hasChanged = true;
        return true;
    }

    // HeatPumpProfile::reevaluate_heat_cool
    void reevaluate(bool direction_reply) {
        if (!manages()) {
            controller = {};
            return;
        }
        queue(false, direction_reply);
    }

    // HeatPumpProfile::releaseHeatCool
    void release(const heatpumpSettings &report) {
        if (queued) HeatPumpProtocol::cancel_heat_cool(wanted);
        queued = request_queued = false;
        mode = HeatPumpProtocol::released_mode(report.power, report.mode);
        controller = {};
        saved_mode = mode;
    }

    // HeatPumpProfile::apply_received_settings
    void apply_received_settings(const heatpumpSettings &report) {
        if (queued && HeatPumpProtocol::supersedes_queued_heat_cool(report)) {
            HeatPumpProtocol::cancel_heat_cool(wanted);
            queued = false;
        }
        if (wanted.mode == nullptr && wanted.power == nullptr && !(manages() && controller.in_flight())) {
            const bool managed = manages();
            mode = HeatPumpProtocol::reconcile_power_mode(report, current, mode, true, true);
            if (managed && !manages()) saved_mode = mode;
            else if (managed && std::strcmp(report.power, "ON") == 0)
                controller.adopt(report.mode, carries ? report.temperature : NAN, now);
        }
        reevaluate(false);
        if (wanted.vane == nullptr &&
            !vane_disagrees_within_grace(report.vane, wanted.last_user_vane, wanted.last_user_vane_ms, now,
                                         RECEIVED_SETPOINT_GRACE_WINDOW_MS))
            current.vane = report.vane;
        if (wanted.temperature == -1.0f &&
            !setpoint_disagrees_within_grace(report.temperature, wanted.last_user_temperature,
                                             wanted.last_user_temperature_ms, now, RECEIVED_SETPOINT_GRACE_WINDOW_MS)) {
            HeatPumpProtocol::reconcile_target_temperatures(band, mode, true, report.temperature);
            current.temperature = report.temperature;
        }
    }

    // The 0x02 settings reply: HeatPumpProfile::decode_settings, then CN105Climate::heatpumpUpdate.
    void settings_reply() {
        uint8_t data[16];
        head.reply(data);
        heatpumpSettings report;
        report.power = *lookup_value_opt(POWER_MAP, POWER, 2, data[3]);
        report.mode = *lookup_value_opt(MODE_MAP, MODE, 5, data[4]);
        report.vane = *lookup_value_opt(VANE_MAP, VANE, 7, data[7]);
        const bool half_degrees_known = encoding_b_latched;
        report.temperature =
            HeatPumpProtocol::decode_temperature(data, current.temperature, false, encoding_b, encoding_b_latched);
        if (!half_degrees_known && encoding_b_latched) controller.precision_changed();
        carries = HeatPumpProtocol::carries_temperature(data, false, encoding_b_latched);
        if (manages() && HeatPumpProtocol::heat_cool_released(controller, report, carries, now, poll_ms))
            release(report);
        if (queued && !controller.queued()) {
            HeatPumpProtocol::cancel_heat_cool(wanted);
            queued = false;
        }
        if (report != current) apply_received_settings(report);
    }

    // One poll: the settings reply, the room temperature and the AUTO direction.
    void poll(const char *auto_sub_mode = "AUTO_OFF") {
        now += poll_ms;
        settings_reply();
        reevaluate(false);  // CN105Climate::statusChanged
        // HeatPumpProfile::decode_submode
        if (manages()) controller.direction_report(auto_direction(auto_sub_mode), now, poll_ms);
        reevaluate(true);
    }

    // CN105Climate::sendWantedSettings: returns whether a packet went out.
    bool send() {
        if (!wanted.hasChanged) return false;
        std::memset(packet, 0, sizeof(packet));
        const char *vane = queued
            ? HeatPumpProtocol::vane_for_automatic_packet(wanted, current, now, RECEIVED_SETPOINT_GRACE_WINDOW_MS)
            : HeatPumpProtocol::vane_for_packet(wanted);
        HeatPumpProtocol::encode_control(packet, wanted, current, true, false, false, false, vane);
        head.apply(packet);
        ++packets;
        // HeatPumpProfile::apply_wanted_settings
        if (wanted.mode != nullptr || wanted.power != nullptr)
            mode = HeatPumpProtocol::reconcile_power_mode(wanted, current, mode, true, false);
        if (wanted.mode != nullptr || wanted.temperature != -1.0f) {
            controller.transmitted(now, wanted.temperature != -1.0f
                ? HeatPumpProtocol::written_temperature(wanted.temperature, true, false) : NAN);
        }
        if (wanted.power != nullptr || wanted.mode != nullptr || wanted.temperature != -1.0f) {
            written = true;
            written_ms = now;
        }
        queued = request_queued = false;
        wanted.resetSettings();
        return true;
    }

    // HeatPumpProfile::requestHeatCool
    bool request(bool switch_on) {
        const DualBand ordered = ordered_band(band.low, band.high);
        band.low = ordered.low;
        band.high = ordered.high;
        if (current.mode != nullptr) {
            controller.observed(current.mode, current.temperature > 0.0f ? current.temperature : NAN,
                                written ? now - written_ms : UINT32_MAX, poll_ms);
        }
        return queue(true, false, switch_on);
    }

    // Home Assistant selects HEAT_COOL: HeatPumpProfile::control_mode.
    void select_heat_cool() {
        if (queued) HeatPumpProtocol::cancel_heat_cool(wanted);
        queued = false;
        mode = CLIMATE_MODE_HEAT_COOL;
        ASSERT_TRUE(request(true));
        saved_mode = mode;
    }

    // Home Assistant selects another mode without a temperature: HeatPumpProfile::control_mode.
    void select_mode(ClimateMode selected, const char *hardware_mode) {
        mode = selected;
        if (queued || request_queued) HeatPumpProtocol::cancel_heat_cool(wanted);
        queued = request_queued = false;
        controller = {};
        wanted.mode = hardware_mode;
        wanted.power = POWER_MAP[1];
        wanted.hasChanged = true;
        saved_mode = mode;
    }

    // Home Assistant moves a band edge: HeatPumpProfile::control_temperature.
    void edit_band(float low, float high) {
        band.low = low;
        band.high = high;
        ASSERT_TRUE(request(false));
    }

    // The connection is set up again: CN105Climate::handleConnectionSuccess and HeatPumpProfile::reset.
    void reconnect() {
        current = {};
        if (queued) HeatPumpProtocol::cancel_heat_cool(wanted);
        queued = false;
        controller.reconnected();
    }

    // Power cycle of the ESP with restore_setpoints enabled. The head keeps running.
    void reboot() {
        const auto restored = HeatPumpProtocol::restored_setpoint_state(
            true, true, HeatPumpProtocol::saved_setpoint_state(saved_mode, band.low, band.high), true);
        controller = {};
        wanted = wantedHeatpumpSettings{};
        current = {};
        queued = request_queued = written = false;
        encoding_b = encoding_b_latched = false;
        mode = restored ? CLIMATE_MODE_HEAT_COOL : CLIMATE_MODE_OFF;
        if (restored) {
            // HeatPumpProfile::restore_setpoints
            const DualBand ordered = ordered_band(restored->target_low, restored->target_high);
            band.low = ordered.low;
            band.high = ordered.high;
        }
    }

    void expect_packet(uint8_t flags, uint8_t mode_byte, float temperature) {
        EXPECT_EQ(packet[6], flags);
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
        head = {};
        controller = {};
        current = {};
        band = {};
        mode = CLIMATE_MODE_HEAT_COOL;
        packets = 0;
        poll();

        head.mode = c.mode;
        head.temperature = c.temperature;
        poll();
        EXPECT_EQ(mode, c.expected) << c.mode;
        // Ten minutes of polls, with the room outside the band the remote left.
        room = c.expected == CLIMATE_MODE_COOL ? 20.0f : 24.0f;
        run(300);
        EXPECT_EQ(packets, 0) << c.mode;
        expect_head("ON", c.mode, c.temperature);
        EXPECT_EQ(mode, c.expected) << c.mode;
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
    EXPECT_EQ(mode, CLIMATE_MODE_AUTO);
    for (const char *direction : {"AUTO_COOL", "AUTO_HEAT", "AUTO_OFF"}) {
        poll(direction);
        EXPECT_FALSE(send()) << direction;
    }
    expect_head("ON", "AUTO", 24);
    EXPECT_EQ(mode, CLIMATE_MODE_AUTO);
}

TEST_F(HeatCoolRemoteTest, RemoteSetpointInExplicitHeatIsKept) {
    room = 20.5f;
    poll();
    ASSERT_TRUE(send());
    poll();
    expect_head("ON", "HEAT", 21);

    head.temperature = 25;
    poll();
    EXPECT_EQ(mode, CLIMATE_MODE_HEAT);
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
    ASSERT_TRUE(queued);
    ASSERT_STREQ(wanted.mode, "HEAT");

    head.temperature = 24;
    poll();
    EXPECT_FALSE(wanted.hasChanged);
    EXPECT_EQ(mode, CLIMATE_MODE_AUTO);
    run(300);
    EXPECT_EQ(packets, 0);
    expect_head("ON", "AUTO", 24);
}

TEST_F(HeatCoolRemoteTest, RemoteChoosingTheQueuedModeWithItsOwnSetpointIsKept) {
    room = 20.5f;
    poll();
    ASSERT_TRUE(queued);
    ASSERT_STREQ(wanted.mode, "HEAT");

    head.mode = "HEAT";
    head.temperature = 20;
    poll();
    EXPECT_EQ(mode, CLIMATE_MODE_HEAT);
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
    EXPECT_EQ(mode, CLIMATE_MODE_AUTO);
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
    EXPECT_EQ(mode, CLIMATE_MODE_HEAT_COOL);
    head.no_setpoint = false;
    run(20);
    EXPECT_EQ(mode, CLIMATE_MODE_HEAT_COOL);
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
    EXPECT_FALSE(HeatPumpProtocol::carries_temperature(data, false, true));
    data[11] = 0xAA;
    EXPECT_TRUE(HeatPumpProtocol::carries_temperature(data, false, true));
    // A whole-degree reply: a reading of its own only on a head that never sent half degrees.
    data[11] = 0x00;
    data[5] = 0x09;
    EXPECT_TRUE(HeatPumpProtocol::carries_temperature(data, false, false));
    EXPECT_FALSE(HeatPumpProtocol::carries_temperature(data, false, true));
    data[5] = 0x1F;
    EXPECT_FALSE(HeatPumpProtocol::carries_temperature(data, false, false));
    EXPECT_TRUE(HeatPumpProtocol::carries_temperature(data, true, false));
}

TEST_F(HeatCoolRemoteTest, DroppedAutomaticCommandIsRepeated) {
    room = 20.5f;
    head.deaf = 1;
    run(40);
    EXPECT_EQ(packets, 2);
    expect_head("ON", "HEAT", 21);
    EXPECT_EQ(mode, CLIMATE_MODE_HEAT_COOL);
}

TEST_F(HeatCoolRemoteTest, HeadThatIgnoresTheCommandGetsItThreeTimesAndIsThenFollowed) {
    room = 20.5f;
    head.deaf = 100;
    run(300);
    EXPECT_EQ(packets, 3);
    expect_packet(kMode | kTemperature, 0x01, 21);
    expect_head("ON", "AUTO", 22);
    EXPECT_EQ(mode, CLIMATE_MODE_AUTO);
    EXPECT_EQ(saved_mode, CLIMATE_MODE_AUTO);
}

TEST_F(HeatCoolRemoteTest, RemoteOffStaysOff) {
    head.power = "OFF";
    poll();
    EXPECT_EQ(mode, CLIMATE_MODE_OFF);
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
    reevaluate(true);
    ASSERT_TRUE(send());
    expect_packet(kMode | kTemperature, 0x01, 21);
    EXPECT_STREQ(head.power, "OFF");

    poll();
    EXPECT_EQ(mode, CLIMATE_MODE_OFF);
    run(300);
    EXPECT_EQ(packets, 1);
    EXPECT_STREQ(head.power, "OFF");
}

TEST_F(HeatCoolRemoteTest, OffReportDropsAQueuedAutomaticCommand) {
    room = 20.5f;
    reevaluate(true);
    ASSERT_TRUE(queued);
    ASSERT_STREQ(wanted.mode, "HEAT");

    head.power = "OFF";
    poll();
    EXPECT_EQ(wanted.mode, nullptr);
    EXPECT_FLOAT_EQ(wanted.temperature, -1.0f);
    EXPECT_FALSE(wanted.hasChanged);
    EXPECT_EQ(mode, CLIMATE_MODE_OFF);
    run(5);
    EXPECT_EQ(packets, 0);
    expect_head("OFF", "AUTO", 22);
}

TEST_F(HeatCoolRemoteTest, OffReportKeepsWhatTheUserQueuedBesideTheAutomaticCommand) {
    room = 20.5f;
    reevaluate(true);
    wanted.fan = "QUIET";  // chosen in Home Assistant before the automatic command left
    head.power = "OFF";
    poll();
    EXPECT_EQ(wanted.mode, nullptr);
    EXPECT_FLOAT_EQ(wanted.temperature, -1.0f);
    EXPECT_STREQ(wanted.fan, "QUIET");
    EXPECT_TRUE(wanted.hasChanged);
    ASSERT_TRUE(send());
    EXPECT_EQ(packet[6], CONTROL_PACKET_1[3]);
    EXPECT_STREQ(head.power, "OFF");
}

TEST_F(HeatCoolRemoteTest, RemoteModeDropsAQueuedAutomaticCommand) {
    room = 20.5f;
    reevaluate(true);
    ASSERT_TRUE(queued);
    head.mode = "DRY";
    poll();
    EXPECT_EQ(mode, CLIMATE_MODE_DRY);
    run(5);
    EXPECT_EQ(packets, 0);
    expect_head("ON", "DRY", 22);
}

TEST_F(HeatCoolRemoteTest, RemoteOffIsStillOffAfterAReboot) {
    head.power = "OFF";
    poll();
    ASSERT_EQ(mode, CLIMATE_MODE_OFF);
    head.power = "ON";
    head.mode = "COOL";
    head.temperature = 24;
    poll();
    ASSERT_EQ(mode, CLIMATE_MODE_COOL);

    reboot();
    room = 20;
    run(300);
    EXPECT_EQ(mode, CLIMATE_MODE_COOL);
    EXPECT_EQ(packets, 0);
    expect_head("ON", "COOL", 24);
}

TEST_F(HeatCoolRemoteTest, BandControlIsRestoredAfterARebootAndAdoptsTheRunningDrive) {
    room = 20.5f;
    poll();
    ASSERT_TRUE(send());
    expect_head("ON", "HEAT", 21);

    reboot();
    run(5);
    EXPECT_EQ(mode, CLIMATE_MODE_HEAT_COOL);
    EXPECT_EQ(packets, 1);
    room = 21.5f;
    now += 10 * 60 * 1000;
    poll();
    ASSERT_TRUE(send());
    expect_head("ON", "AUTO", 22);
}

TEST_F(HeatCoolRemoteTest, HomeAssistantSwitchesOnFromOffAndResumesBandControl) {
    head.power = "OFF";
    poll();
    ASSERT_EQ(mode, CLIMATE_MODE_OFF);

    select_heat_cool();
    ASSERT_TRUE(send());
    expect_packet(kPower | kMode | kTemperature, 0x08, 22);
    EXPECT_EQ(packet[8], 0x01);
    expect_head("ON", "AUTO", 22);

    poll("AUTO_HEAT");
    ASSERT_TRUE(send());
    expect_packet(kMode | kTemperature, 0x08, 21);
    expect_head("ON", "AUTO", 21);
    EXPECT_EQ(mode, CLIMATE_MODE_HEAT_COOL);
}

TEST_F(HeatCoolRemoteTest, LostSwitchOnIsNotRepeatedAndHomeAssistantShowsOff) {
    head.power = "OFF";
    poll();
    select_heat_cool();
    head.deaf = 1;
    ASSERT_TRUE(send());
    EXPECT_EQ(mode, CLIMATE_MODE_HEAT_COOL);  // shown at once, as for any mode

    run(4);
    EXPECT_EQ(mode, CLIMATE_MODE_HEAT_COOL);  // replies from before the request are possible
    run(2);
    EXPECT_EQ(mode, CLIMATE_MODE_OFF);
    EXPECT_EQ(saved_mode, CLIMATE_MODE_OFF);
    EXPECT_EQ(packets, 1);

    // The remote switches on later. Nothing is left over to undo that.
    head.power = "ON";
    head.mode = "COOL";
    head.temperature = 24;
    run(300);
    EXPECT_EQ(mode, CLIMATE_MODE_COOL);
    EXPECT_EQ(packets, 1);
    expect_head("ON", "COOL", 24);
}

TEST_F(HeatCoolRemoteTest, SelectingHeatCoolAgainResumesAfterTheRemoteTookOver) {
    head.mode = "COOL";
    head.temperature = 24;
    poll();
    ASSERT_EQ(mode, CLIMATE_MODE_COOL);

    // The COOL setpoint of the remote became the high edge, as for any dual-setpoint head.
    EXPECT_FLOAT_EQ(band.low, 21);
    EXPECT_FLOAT_EQ(band.high, 24);

    select_heat_cool();
    ASSERT_TRUE(send());
    expect_packet(kPower | kMode | kTemperature, 0x08, 22.5f);
    run(3);
    EXPECT_EQ(mode, CLIMATE_MODE_HEAT_COOL);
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
    ASSERT_EQ(mode, CLIMATE_MODE_DRY);
    ASSERT_FLOAT_EQ(band.low, 21);
    ASSERT_FLOAT_EQ(band.high, 20);

    room = 20.5f;
    select_heat_cool();
    EXPECT_FLOAT_EQ(band.low, 20);
    EXPECT_FLOAT_EQ(band.high, 21);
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
    HeatPumpProtocol::set_vane_setting(wanted, VANE_MAP[2], now);  // chosen in Home Assistant
    wanted.hasChanged = true;
    ASSERT_TRUE(send());
    EXPECT_STREQ(head.vane, VANE_MAP[2]);
    poll();

    now += RECEIVED_SETPOINT_GRACE_WINDOW_MS;
    head.vane = VANE_MAP[5];  // the remote
    poll();
    room = 20.5f;
    poll();
    ASSERT_TRUE(send());
    expect_packet(kMode | kTemperature | kVane, 0x01, 21);
    EXPECT_EQ(packet[12], VANE[5]);
    EXPECT_STREQ(head.vane, VANE_MAP[5]);
}

TEST_F(HeatCoolRemoteTest, AutomaticCommandKeepsAVaneHomeAssistantJustChose) {
    current.vane = VANE_MAP[5];
    HeatPumpProtocol::set_vane_setting(wanted, VANE_MAP[2], now);
    wanted.resetSettings();  // sent; the head has not reported it yet
    EXPECT_STREQ(HeatPumpProtocol::vane_for_automatic_packet(wanted, current, now + 2999, 3000), VANE_MAP[2]);
    EXPECT_STREQ(HeatPumpProtocol::vane_for_automatic_packet(wanted, current, now + 3000, 3000), VANE_MAP[5]);
    // Home Assistant never chose a vane: no vane field, as before.
    wantedHeatpumpSettings untouched;
    EXPECT_EQ(HeatPumpProtocol::vane_for_automatic_packet(untouched, current, now, 3000), nullptr);
}

TEST_F(HeatCoolRemoteTest, RestoredHeadWhoseFirstReplyHasNoSetpointKeepsBandControl) {
    reboot();
    head.no_setpoint = true;
    poll();
    head.no_setpoint = false;
    for (int i = 0; i < 4; ++i) {
        if (send()) expect_packet(kMode | kTemperature, 0x08, 22);
        poll();
    }
    EXPECT_EQ(mode, CLIMATE_MODE_HEAT_COOL);
    EXPECT_EQ(saved_mode, CLIMATE_MODE_HEAT_COOL);
    expect_head("ON", "AUTO", 22);
}

TEST_F(HeatCoolRemoteTest, WholeDegreeReplyBeforeHalfDegreesIsNotARemoteChange) {
    head.temperature = 22.5f;
    reboot();
    head.whole_degrees = true;
    poll();
    EXPECT_FALSE(send());  // read as 22, the midpoint
    head.whole_degrees = false;
    poll();  // the same setpoint, now read as 22.5
    EXPECT_EQ(mode, CLIMATE_MODE_HEAT_COOL);
    ASSERT_TRUE(send());
    expect_packet(kMode | kTemperature, 0x08, 22);
    run(3);
    EXPECT_EQ(mode, CLIMATE_MODE_HEAT_COOL);
    expect_head("ON", "AUTO", 22);
}

TEST_F(HeatCoolRemoteTest, ModeChosenInHomeAssistantDropsTheBandSetpointQueuedJustBefore) {
    head.mode = "DRY";
    head.temperature = 24;
    poll();
    ASSERT_EQ(mode, CLIMATE_MODE_DRY);
    select_heat_cool();  // queues ON, AUTO and the band midpoint
    select_mode(CLIMATE_MODE_COOL, "COOL");  // before that was written, and without a temperature
    ASSERT_TRUE(send());
    expect_packet(kPower | kMode, 0x03, 0);
    expect_head("ON", "COOL", 24);
    run(3);
    EXPECT_EQ(mode, CLIMATE_MODE_COOL);
    EXPECT_EQ(packets, 1);
}

TEST_F(HeatCoolRemoteTest, HeatCoolSelectedOverAKnownModeYieldsToARemoteChoice) {
    head.mode = "COOL";
    head.temperature = 24;
    poll();
    ASSERT_EQ(mode, CLIMATE_MODE_COOL);
    now += 60000;
    select_heat_cool();
    ASSERT_TRUE(send());
    expect_packet(kPower | kMode | kTemperature, 0x08, 22.5f);
    // The remote before the next poll: neither what the head had nor what was asked.
    head.mode = "HEAT";
    head.temperature = 20;
    run(8);
    EXPECT_EQ(mode, CLIMATE_MODE_HEAT);
    EXPECT_EQ(packets, 1);
    expect_head("ON", "HEAT", 20);
}

TEST_F(HeatCoolRemoteTest, ReconnectWithTheRepeatOfAHomeAssistantRequestQueuedDoesNotStall) {
    head.deaf = 1;
    edit_band(20, 23);
    ASSERT_TRUE(send());
    expect_packet(kMode | kTemperature, 0x08, 21.5f);
    for (int i = 0; i < 6 && !queued; ++i) poll();
    ASSERT_TRUE(queued);  // the repeat waits to be written
    reconnect();
    EXPECT_FALSE(send());
    run(4);
    EXPECT_EQ(mode, CLIMATE_MODE_HEAT_COOL);
    expect_head("ON", "AUTO", 21.5f);
    EXPECT_EQ(packets, 2);
}

TEST_F(HeatCoolRemoteTest, LateConfirmationDropsTheQueuedRepeat) {
    poll("AUTO_HEAT");
    head.deaf = 1;
    ASSERT_TRUE(send());
    expect_packet(kMode | kTemperature, 0x08, 21);
    for (int i = 0; i < 6 && !queued; ++i) poll("AUTO_HEAT");
    ASSERT_TRUE(queued);
    head.temperature = 21;  // the head shows the setpoint after all
    poll("AUTO_HEAT");
    EXPECT_FALSE(send());
    EXPECT_EQ(mode, CLIMATE_MODE_HEAT_COOL);
    EXPECT_EQ(packets, 1);
}

TEST_F(HeatCoolRemoteTest, BandSavedWithCrossedEdgesIsRestoredInOrder) {
    band.low = 23;
    band.high = 21;
    reboot();
    EXPECT_FLOAT_EQ(band.low, 21);
    EXPECT_FLOAT_EQ(band.high, 23);
    room = 20.4f;
    run(3);
    expect_head("ON", "HEAT", 21);
}

TEST_F(HeatCoolRemoteTest, SwitchOnThatShowsThePowerBeforeTheModeKeepsBandControl) {
    // Off in DRY: a mode band control does not run in, so following a reply that shows
    // the power with it would end band control.
    head.power = "OFF";
    head.mode = "DRY";
    poll();
    ASSERT_EQ(mode, CLIMATE_MODE_OFF);
    now += 60000;
    select_heat_cool();
    head.deaf = 1;
    ASSERT_TRUE(send());
    expect_packet(kPower | kMode | kTemperature, 0x08, 22);
    head.power = "ON";  // the first reply shows the power, still with the old mode and setpoint
    poll();
    EXPECT_EQ(mode, CLIMATE_MODE_HEAT_COOL);
    head.mode = "AUTO";
    head.temperature = 22;
    run(4);
    EXPECT_EQ(mode, CLIMATE_MODE_HEAT_COOL);
    EXPECT_EQ(saved_mode, CLIMATE_MODE_HEAT_COOL);
    EXPECT_EQ(packets, 1);
    // Confirmed, so COOL from here on is the remote again.
    head.mode = "COOL";
    poll();
    EXPECT_EQ(mode, CLIMATE_MODE_COOL);
}

TEST_F(HeatCoolRemoteTest, HalfAppliedReplyKeepsTheQueuedRepeat) {
    room = 20.5f;
    poll();
    head.deaf = 1;
    ASSERT_TRUE(send());
    for (int i = 0; i < 6 && !queued; ++i) poll();
    ASSERT_TRUE(queued);
    head.mode = "HEAT";  // the mode after all, the setpoint not yet
    poll();
    EXPECT_EQ(mode, CLIMATE_MODE_HEAT_COOL);
    ASSERT_TRUE(send());
    expect_packet(kMode | kTemperature, 0x01, 21);
    run(3);
    EXPECT_EQ(mode, CLIMATE_MODE_HEAT_COOL);
    expect_head("ON", "HEAT", 21);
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
        HeatPumpProtocol::encode_control(bytes, request, current, true, false, false, false);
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
    current.vane = VANE_MAP[5];

    uint8_t half_degrees[22] = {};
    half_degrees[6] = 0x17;  // power, mode, temperature, vane
    half_degrees[8] = 0x01;
    half_degrees[9] = 0x08;
    half_degrees[12] = 0x02;
    half_degrees[19] = 0xAC;
    uint8_t encoded[22] = {};
    HeatPumpProtocol::encode_control(encoded, user, current, true, false, false, false);
    EXPECT_EQ(0, std::memcmp(encoded, half_degrees, sizeof(encoded)));

    uint8_t whole_degrees[22] = {};
    whole_degrees[6] = 0x17;
    whole_degrees[8] = 0x01;
    whole_degrees[9] = 0x08;
    whole_degrees[10] = 0x09;
    whole_degrees[12] = 0x02;
    std::memset(encoded, 0, sizeof(encoded));
    HeatPumpProtocol::encode_control(encoded, user, current, false, false, false, false);
    EXPECT_EQ(0, std::memcmp(encoded, whole_degrees, sizeof(encoded)));
}

}  // namespace
