#pragma once
#include "protocol_profile.h"
#include "heat_cool_controller.h"
#include "heatpump_profile_protocol.h"
#include "esphome/core/preferences.h"

namespace esphome::cn105 {

class HeatPumpProfile final : public Cn105ProtocolProfile {
 public:
    using Cn105ProtocolProfile::Cn105ProtocolProfile;
    uint8_t id() const override { return HEATPUMP_PROFILE; }
    const char* name() const override { return "Heat pump"; }
    bool supports(ProfileFeature) const override { return true; }
    bool accepts_handshake(uint8_t command, uint8_t) const override { return command == 0x7A || command == 0x7B; }
    const char* mode_setting(const char* setting) const override;
    const char* fan_setting(const char* setting) const override;
    const char* wide_vane_setting() override;
    void decode_settings() override;
    void decode_status() override;
    bool decode_submode() override;
    void decode_hvac_options() override;
    bool decode_functions(uint8_t code, const uint8_t* data, size_t length) override;
    void encode_control(uint8_t* packet) override;
    void encode_remote_temperature(uint8_t* packet) override;
    void encode_run_states(uint8_t* packet) override;
    bool encode_functions(uint8_t* first, uint8_t* second, const heatpumpFunctions& functions) override;
    void apply_functions() override;
    void reconcile_power_mode(heatpumpSettings& settings, bool update_current) override;
    void apply_received_settings(heatpumpSettings& settings) override;
    void apply_wanted_settings() override;
    void apply_wanted_run_states() override;
    void control_mode() override;
    void control_fan() override;
    void reconcile_fan(heatpumpSettings& settings, bool update_current) override;
    void update_target_temperatures(float temperature) override;
    bool process_temperature_change(const climate::ClimateCall& call) override;
    void control_temperature() override;
    float calculate_temperature_setting(float setting) const override;
    void control_swing() override;
    void set_vane_setting(const char* setting) override;
    void set_wide_vane_setting(const char* setting) override;
    void set_airflow_setting(const char* setting) override;
    bool accepts_remote_temperature(float setting) override;
    bool can_control_airflow() const override;
    void update_action() override;
    void restore_setpoints() override;
    void save_setpoints() override;
    void sanitize_setpoints() override;
    void reset() override;
    bool can_send_settings() const override;
    bool wants_settings_recheck() const override;
    void check_settings_timeout() override;
    void reevaluate_heat_cool(bool direction_reply = false) override;

 private:
    void debug_functions(const uint8_t* packet, unsigned int length);
    bool use_temperature_encoding_b_ = false;
    bool use_temperature_encoding_b_latched_ = false;
    bool wide_vane_adjust_ = false;
    uint32_t last_dual_setpoint_change_ms_ = 0;
    char last_dual_setpoint_side_ = 'N';
    using SetpointState = HeatPumpProtocol::SetpointState;
    using ConfirmedState = HeatPumpProtocol::ConfirmedState;
    ESPPreferenceObject setpoint_pref_;
    ESPPreferenceObject confirmed_pref_;
    ConfirmedState saved_confirmed_{};
    bool setpoint_pref_ready_ = false;
    void handleDualSetpointBoth(float low, float high);
    void handleDualSetpointLowOnly(float low);
    void handleDualSetpointHighOnly(float high);
    void handleSingleTargetInAutoOrDry(float requested);
    void checkVaneSettings(heatpumpSettings& settings, bool updateCurrentSettings = true);
    void checkWideVaneSettings(heatpumpSettings& settings, bool updateCurrentSettings = true);
    void updateExtraSelectComponents(heatpumpSettings& settings);
    float decodeSettingsTemperature(const uint8_t* data);
    bool hasPendingUserTemperature() const;
    bool isWithinPostSendGrace() const;
    bool disagreesWithLastUserSetpoint(float incoming) const;
    bool shouldApplyIncomingSetpoint(const heatpumpSettings& settings);
    bool shouldIgnoreIncomingVane(const heatpumpSettings& settings) const;

    void setActionIfOperatingTo(climate::ClimateAction action);
    bool setActionFromAutoDirection();

    cn105_protocol::HeatCoolController heat_cool_;
    struct AirflowWrite {
        const char* value = nullptr;
        uint32_t sent_ms = 0;
        bool observe(const char*& previous, const char* reported, const char*& queued, bool managed, uint32_t poll_ms);
    };
    AirflowWrite sent_fan_, sent_vane_, sent_wide_vane_;
    bool telemetry_received_ = false;  // room/status or submode since the last settings reply
    uint32_t telemetry_ms_ = 0;
    bool direction_received_ = false;
    heatpumpSettings last_report_;  // raw ownership evidence survives the driver's reconnect cache reset
    bool last_report_precise_ = false;
    bool waiting_for_settings_ = false;
    uint32_t settings_watch_ms_ = 0;
    std::optional<cn105_protocol::HeatCoolCommand> heat_cool_queued_;  // unsent automatic decision
    heatpumpSettings validated_report_;  // the settings reply that made it eligible
    bool settings_fresh_ = false;        // ... and the last reply since then still shows that state
    bool heat_cool_request_queued_ = false;  // ... or one a HEAT_COOL request from Home Assistant queued
    bool setting_written_ = false;            // a packet with power, mode or setpoint has been written
    uint32_t setting_written_ms_ = 0;
    bool managesHeatCool() const;
    void requestHeatCool(bool switch_on);
    bool queueHeatCoolCommand(bool user_command, bool direction_reply, bool switch_on = false);
    void cancelAutomaticCommand();
    std::optional<cn105_protocol::HeatCoolCommand> heatCoolDecision(bool user_command, bool direction_reply, bool pending);
    void orderHeatCoolBand();
    void releaseHeatCool(const heatpumpSettings& settings);

    // What a settings reply tells band control, beyond the decoded settings.
    struct SettingsEvidence {
        bool valid = false;    // power and mode decoded
        bool carries = false;  // carries a setpoint of its own
        bool coarse = false;   // only whole degrees from a known half-degree head
        bool running = false;  // the power byte says ON
        bool off = false;      // the power byte says OFF
        bool precise() const { return valid && carries && !coarse; }
        const char* fan = nullptr;
        const char* vane = nullptr;
        const char* wide_vane = nullptr;
    };
    bool trackBandControl(const heatpumpSettings& received, const SettingsEvidence& evidence);
    void observeAirflow(const SettingsEvidence& evidence, bool managed);
    bool headLeftBandControl(const heatpumpSettings& received, const SettingsEvidence& evidence);
    bool reconnectChanged(const heatpumpSettings& received, const SettingsEvidence& evidence) const;
    bool switchedOff(const SettingsEvidence& evidence) const;
    void recordReport(const heatpumpSettings& received, const SettingsEvidence& evidence);
    bool validateAutomaticCommand(const SettingsEvidence& evidence);
    bool showsValidatedState() const;
    const char* vaneForSet() const;
    void giveUpOrRelease();
    void resumeConfirmedBand();
    void persistConfirmedBand();
};

}  // namespace esphome::cn105
