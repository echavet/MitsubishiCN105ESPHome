// Host and ESPHome entities for exercising the production HeatPumpProfile on a desktop.
#pragma once

#include "esphome_stubs.h"
#include "heatpump_profile.h"
#include <vector>

namespace esphome {
inline uint32_t profile_test_ms;
#define CUSTOM_MILLIS esphome::profile_test_ms

namespace climate {
enum ClimateSwingMode { CLIMATE_SWING_OFF, CLIMATE_SWING_VERTICAL, CLIMATE_SWING_HORIZONTAL, CLIMATE_SWING_BOTH };
struct ClimateTraits {
    bool supports_mode(ClimateMode) const { return true; }
    bool supports_swing_mode(ClimateSwingMode) const { return true; }
};
struct ClimateCall {
    std::optional<float> low, high, target;
    auto get_target_temperature_low() const { return low; }
    auto get_target_temperature_high() const { return high; }
    auto get_target_temperature() const { return target; }
};
}  // namespace climate
inline bool cn105_traits_requires_two_point(const climate::ClimateTraits&) { return true; }

struct TestEntity {
    bool state = false;
    template<typename T> void publish_state(T) {}
    float get_raw_state() const { return 0; }
    const char* current_option() const { return nullptr; }
    int get_code() const { return 0; }
    void update_state_from_value(int) {}
};

struct CN105Climate {
    cn105::HeatPumpProfile profile{*this};
    climate::ClimateMode mode = climate::CLIMATE_MODE_OFF;
    climate::ClimateAction action = climate::CLIMATE_ACTION_OFF;
    climate::ClimateSwingMode swing_mode = climate::CLIMATE_SWING_OFF;
    std::optional<climate::ClimateFanMode> fan_mode;
    climate::ClimateTraits traits_;
    auto& traits() { return traits_; }
    uint8_t data[16]{};
    heatpumpSettings currentSettings;
    wantedHeatpumpSettings wantedSettings;
    heatpumpRunStates currentRunStates;
    wantedHeatpumpRunStates wantedRunStates;
    heatpumpStatus currentStatus{};
    heatpumpFunctions functions;
    FahrenheitSupport fahrenheitSupport_;
    bool supports_dual_setpoint_ = true, auto_band_control_ = true, restore_setpoints_ = false;
    bool use_msz_a24na_setpoint_table_ = false, use_stage_for_operating_status_ = false;
    bool compressor_frequency_report_when_idle_ = false;
    uint32_t update_interval_ = 2000, debounce_delay_ = 100;
    int nonResponseCounter = 0;
    float remoteTemperature_ = NAN;
    float low = NAN, high = NAN, target = NAN;

    enum class VaneType { STANDARD, SPLIT_HORIZONTAL };
    VaneType vane_type_ = VaneType::STANDARD;
    std::vector<TestEntity*> hardware_settings_;
    TestEntity *iSee_sensor_ = nullptr, *target_humidity_sensor_ = nullptr, *stage_sensor_ = nullptr,
        *Sub_mode_sensor_ = nullptr, *Auto_sub_mode_sensor_ = nullptr, *Functions_sensor_ = nullptr,
        *last_received_packet_sensor = nullptr, *vertical_vane_select_ = nullptr, *horizontal_vane_select_ = nullptr,
        *airflow_control_select_ = nullptr, *night_mode_switch_ = nullptr, *circulator_switch_ = nullptr,
        *air_purifier_switch_ = nullptr;

    uint32_t get_object_id_hash() const { return 1; }
    uint32_t get_update_interval() const { return update_interval_; }
    float convert_input_power_to_W(float value) const { return value; }
    float convert_energy_usage_to_kWh(float value) const { return value; }
    float calculateTemperatureSetting(float value) { return profile.calculate_temperature_setting(value); }
    float getTargetTemperatureLow() const { return low; }
    float getTargetTemperatureHigh() const { return high; }
    float getTargetTemperature() const { return target; }
    float getCurrentTemperature() const { return currentStatus.roomTemperature; }
    void setTargetTemperatureLow(float value) { low = value; }
    void setTargetTemperatureHigh(float value) { high = value; }
    void setTargetTemperature(float value) { target = value; }
    float getTemperatureSetting() const {
        return wantedSettings.temperature != -1 ? wantedSettings.temperature : currentSettings.temperature;
    }
    void setModeSetting(const char* value) { wantedSettings.mode = profile.mode_setting(value); }
    void setPowerSetting(const char* value) { wantedSettings.power = value; }
    void setFanSpeed(const char* value) { wantedSettings.fan = profile.fan_setting(value); }
    void setVaneSetting(const char* value) { profile.set_vane_setting(value); }
    void setWideVaneSetting(const char* value) { profile.set_wide_vane_setting(value); }
    bool hasChanged(const char* old, const char* value, const char*) {
        return value && (!old || std::strcmp(value, old) != 0);
    }
    int lookupByteMapIndex(const char** map, int count, const char* value, const char* = "") {
        return cn105_protocol::lookup_index(map, count, value);
    }
    void heatpumpUpdate(heatpumpSettings& report) {
        if (report != currentSettings) profile.apply_received_settings(report);
    }
    void statusChanged(heatpumpStatus status) {
        currentStatus = status;
        profile.reevaluate_heat_cool();
    }
    bool can_send_settings() const { return profile.can_send_settings(); }
    void check_settings_timeout() { profile.check_settings_timeout(); }
    unsigned publishes = 0;
    void publish_state() { ++publishes; }
    void debugSettings(const char*, heatpumpSettings&) {}
    void setActionIfOperatingAndCompressorIsActiveTo(climate::ClimateAction value) { action = value; }
};
}  // namespace esphome
