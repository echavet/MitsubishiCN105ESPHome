#pragma once
#include "cn105_protocol.h"
#include "cn105_types.h"
#include "heat_cool_controller.h"
#include "heatpumpFunctions.h"
#include "localization.h"
#include <cmath>
#include "esphome/components/climate/climate_mode.h"

namespace esphome::cn105 {

// Production PAC state transitions; the standalone tests use these same helpers.
struct HeatPumpProtocol {
    struct SetpointState {
        uint8_t version;
        uint8_t mode;
        float target_low;
        float target_high;
    } __attribute__((packed));
    static SetpointState saved_setpoint_state(climate::ClimateMode mode, float low, float high) {
        return {1, static_cast<uint8_t>(mode), low, high};
    }
    static std::optional<SetpointState> restored_setpoint_state(bool enabled, bool loaded, const SetpointState& state, bool supports_dual) {
        if (!enabled || !loaded || state.version != 1 || state.mode != static_cast<uint8_t>(climate::CLIMATE_MODE_HEAT_COOL) ||
            std::isnan(state.target_low) || std::isnan(state.target_high) || !supports_dual) return std::nullopt;
        return state;
    }
    static bool manages_heat_cool(bool enabled, bool dual_setpoint, climate::ClimateMode mode) {
        return enabled && dual_setpoint && mode == climate::CLIMATE_MODE_HEAT_COOL;
    }
    // Band control queues the mode and the setpoint. Power goes with them only when
    // Home Assistant selects HEAT_COOL.
    static void queue_heat_cool(wantedHeatpumpSettings& wanted, const cn105_protocol::HeatCoolCommand& command,
                                bool encoding_b, bool special_table, uint32_t now, bool switch_on = false) {
        if (switch_on) wanted.power = POWER_MAP[1];
        const int index = cn105_protocol::lookup_index(MODE_MAP, 5, cn105_protocol::heat_cool_mode_name(command.drive));
        wanted.mode = MODE_MAP[index >= 0 ? index : 4];
        wanted.temperature = calculate_temperature_setting(command.setpoint, encoding_b, special_table);
        wanted.last_user_temperature = wanted.temperature;
        wanted.last_user_temperature_ms = now;
    }
    // Drops the mode and setpoint band control queued on its own. Anything else that is queued stays.
    static void cancel_heat_cool(wantedHeatpumpSettings& wanted) {
        wanted.mode = nullptr;
        wanted.temperature = -1.0f;
        if (wanted.power == nullptr && wanted.fan == nullptr && wanted.vane == nullptr && wanted.wideVane == nullptr)
            wanted.hasChanged = false;
    }
    // A reply that shows the head off was not caused by a command that has not been
    // written. What a running head shows is judged by HeatCoolController::settings_report().
    static bool supersedes_queued_heat_cool(const heatpumpSettings& settings) {
        return settings.power != nullptr && std::strcmp(settings.power, "ON") != 0;
    }
    // The setpoint a settings reply carries after `setting` was requested.
    static float readback_temperature(float setting, bool encoding_b, bool special_table) {
        setting = calculate_temperature_setting(setting, encoding_b, special_table);
        return encoding_b || special_table ? setting : std::trunc(setting);
    }
    // The setpoint a settings reply shows once the head has taken `temperature` the way
    // encode_control() writes it. A value queued for whole degrees is cut to the half
    // degree below when the head turned out to take half degrees before the write.
    static float written_temperature(float temperature, bool encoding_b, bool special_table) {
        if (special_table) {
            return cn105_protocol::decode_msz_a24na_setpoint(cn105_protocol::encode_msz_a24na_setpoint(temperature));
        }
        if (encoding_b) return (static_cast<uint8_t>(temperature * 2 + 128) - 128) / 2.0f;
        return std::trunc(temperature);
    }
    // Whether a settings reply carries a setpoint of its own. decode_temperature() repeats
    // the previous value otherwise, and a whole-degree reply from a head that reports
    // half degrees is a coarser reading of the same setpoint.
    static bool carries_temperature(const uint8_t* data, bool special_table, bool encoding_b_latched) {
        if (special_table) return true;
        if (data[11] == 0x80) return false;
        if (data[11] != 0x00) return true;
        return !encoding_b_latched && cn105_protocol::lookup_value_opt(TEMP_MAP, TEMP, 16, data[5]).has_value();
    }
    // A settings reply for a head under band control. True when band control has to
    // stop: another controller chose what the reply shows, or the head is off although
    // a request had time to switch it on.
    static bool heat_cool_released(cn105_protocol::HeatCoolController& controller, const heatpumpSettings& received,
                                   bool carries_temperature, uint32_t now, uint32_t poll_ms) {
        if (received.power == nullptr || received.mode == nullptr) return false;
        if (std::strcmp(received.power, "ON") != 0) return controller.off_report(now, poll_ms);
        return controller.settings_report(received.mode, carries_temperature ? received.temperature : NAN, now,
                                          poll_ms) == cn105_protocol::HeatCoolReadback::FOREIGN;
    }
    // The first settings replies of a session, after a reboot with restore_setpoints or
    // a reconnect, before band control has taken the head over again. True when the
    // head runs a mode and setpoint band control would not have set for this band: the
    // remote chose them in the meantime. DRY, FAN and OFF leave HEAT_COOL through the
    // mode resolver, and a reply without a setpoint is neither taken over nor followed.
    static bool heat_cool_taken_over(const cn105_protocol::HeatCoolController& controller,
                                     const heatpumpSettings& received, bool carries_temperature, float low,
                                     float high, bool encoding_b, bool special_table) {
        if (controller.drive() != cn105_protocol::HeatCoolDrive::NONE || !carries_temperature) return false;
        if (received.power == nullptr || received.mode == nullptr || std::strcmp(received.power, "ON") != 0)
            return false;
        if (std::strcmp(received.mode, "AUTO") != 0 && std::strcmp(received.mode, "HEAT") != 0 &&
            std::strcmp(received.mode, "COOL") != 0) return false;
        return !cn105_protocol::HeatCoolController::could_have_set(
            received.mode, received.temperature, low, high, [encoding_b, special_table](float setpoint) {
                return readback_temperature(setpoint, encoding_b, special_table);
            });
    }
    // The climate mode once the remote has taken a head out of HEAT_COOL band control.
    static climate::ClimateMode released_mode(const char* power, const char* reported) {
        return resolve_mode(power, reported, climate::CLIMATE_MODE_AUTO, false);
    }
    static float deadband_setting(float current, float low, float high) {
        if (current < low) return low;
        if (current > high) return high;
        return current;
    }
    template<typename Targets>
    static void reconcile_target_temperatures(Targets& targets, climate::ClimateMode mode, bool two_point, float temperature) {
        if (!two_point) {
            targets.setTargetTemperature(temperature);
            return;
        }
        if (mode == climate::CLIMATE_MODE_HEAT) {
            targets.setTargetTemperatureLow(temperature);
            if (std::isnan(targets.getTargetTemperatureHigh())) targets.setTargetTemperatureHigh(temperature);
        } else if (mode == climate::CLIMATE_MODE_COOL || mode == climate::CLIMATE_MODE_DRY) {
            targets.setTargetTemperatureHigh(temperature);
            if (std::isnan(targets.getTargetTemperatureLow())) targets.setTargetTemperatureLow(temperature);
        } else if (mode == climate::CLIMATE_MODE_AUTO || mode == climate::CLIMATE_MODE_HEAT_COOL) {
            // The hardware setpoint carries no information about an existing band.
            // Recentring it also ratchets Fahrenheit bands through the non-idempotent
            // conversion table (issue #673). Preserve both known bounds exactly.
            const bool low_defined = !std::isnan(targets.getTargetTemperatureLow());
            const bool high_defined = !std::isnan(targets.getTargetTemperatureHigh());
            if (low_defined && !high_defined) {
                targets.setTargetTemperatureHigh(targets.getTargetTemperatureLow() + 2.0f);
            } else if (!low_defined && high_defined) {
                targets.setTargetTemperatureLow(targets.getTargetTemperatureHigh() - 2.0f);
            } else if (!low_defined && !high_defined) {
                targets.setTargetTemperatureLow(temperature - 2.0f);
                targets.setTargetTemperatureHigh(temperature + 2.0f);
            }
        } else {
            // OFF / FAN_ONLY: keep the band for the next HEAT_COOL. Only write an edge
            // that changed: the Fahrenheit table round trip is not idempotent (#673).
            const float low = targets.getTargetTemperatureLow();
            const float high = targets.getTargetTemperatureHigh();
            const cn105_protocol::DualBand band = cn105_protocol::idle_dual_band(
                low, high, temperature,
                [&targets](float setting) { return targets.calculateTemperatureSetting(setting); });
            if (std::isnan(low) || band.low != low) targets.setTargetTemperatureLow(band.low);
            if (std::isnan(high) || band.high != high) targets.setTargetTemperatureHigh(band.high);
        }
    }

    // Packet 0x09 data[3] is a bitmask. Bit 0x01 is the filter reminder and can
    // stay set for weeks (#758). When another bit is set, drop 0x01 so 0x03
    // still maps to DEFROST and 0x05 to PREHEAT. Bare 0x01 stays WARMUP.
    static std::optional<const char*> decode_sub_mode(uint8_t raw) {
        uint8_t byte = raw;
        if (byte & 0xFE) {
            byte = static_cast<uint8_t>(byte & 0xFE);
        }
        return cn105_protocol::lookup_value_opt(SUB_MODE_MAP, SUB_MODE, 6, byte);
    }

    // The protocol cache and action refresh must not depend on a diagnostic sensor.
    template<typename RefreshAction>
    static bool apply_sub_mode(heatpumpSettings& current, const char* sub_mode, RefreshAction refresh_action) {
        if (sub_mode == nullptr || (current.sub_mode != nullptr && std::strcmp(current.sub_mode, sub_mode) == 0))
            return false;
        current.sub_mode = sub_mode;
        refresh_action();
        return true;
    }
    static bool accepts_remote_temperature(float setting) { return !std::isnan(setting); }
    static float normalize_remote_temperature(float setting, FahrenheitSupport& fahrenheit) {
        return setting > 0 ? fahrenheit.normalizeUiTemperatureToHeatpumpTemperature(setting) : setting;
    }
    static bool can_control_airflow(const heatpumpSettings& current) {
        return current.wideVane != nullptr && std::strcmp(current.wideVane, WIDEVANE_MAP[7]) == 0;
    }
    static bool decode_functions(heatpumpFunctions& functions, uint8_t code, const uint8_t* data, size_t length) {
        if (length < 16 || data[0] != code || (code != 0x20 && code != 0x22)) return false;
        // Codes with a zero value still announce support (e.g. SEZ outside installer mode).
        if (std::all_of(data + 1, data + length, [](uint8_t byte) { return byte == 0; })) return false;
        if (code == 0x20) functions.setData1(data + 1);
        else functions.setData2(data + 1);
        return true;
    }
    static bool encode_functions(uint8_t* first, uint8_t* second, const heatpumpFunctions& functions) {
        if (!functions.isValid()) return false;
        first[5] = 0x1F;
        second[5] = 0x21;
        functions.getData1(first + 6);
        functions.getData2(second + 6);
        return true;
    }
    static heatpumpRunStates optimistic_run_states(const wantedHeatpumpRunStates& wanted, const heatpumpRunStates& current) {
        heatpumpRunStates states = current;
        if (wanted.airflow_control != nullptr) states.airflow_control = wanted.airflow_control;
        if (wanted.air_purifier > -1) states.air_purifier = wanted.air_purifier;
        if (wanted.night_mode > -1) states.night_mode = wanted.night_mode;
        if (wanted.circulator > -1) states.circulator = wanted.circulator;
        return states;
    }
    static void encode_run_states(uint8_t* packet, const wantedHeatpumpRunStates& wanted, const heatpumpRunStates& current) {
        packet[5] = 0x08;
        if (wanted.airflow_control != nullptr) {
            const int index = cn105_protocol::lookup_index(AIRFLOW_CONTROL_MAP, 3, wanted.airflow_control);
            if (index >= 0) { packet[11] = AIRFLOW_CONTROL[index]; packet[6] |= RUN_STATE_PACKET_1[4]; }
        }
        if (wanted.air_purifier > -1 && static_cast<bool>(wanted.air_purifier) != current.air_purifier) {
            packet[17] = wanted.air_purifier ? 1 : 0; packet[7] |= RUN_STATE_PACKET_2[1];
        }
        if (wanted.night_mode > -1 && static_cast<bool>(wanted.night_mode) != current.night_mode) {
            packet[18] = wanted.night_mode ? 1 : 0; packet[7] |= RUN_STATE_PACKET_2[2];
        }
        if (wanted.circulator > -1 && static_cast<bool>(wanted.circulator) != current.circulator) {
            packet[19] = wanted.circulator ? 1 : 0; packet[7] |= RUN_STATE_PACKET_2[3];
        }
    }
    static float calculate_temperature_setting(float setting, bool encoding_b, bool special_table = false) {
        if (special_table) {
            setting = std::round(2.0f * setting) / 2.0f;
            return setting < 16.0f ? 16.0f : (setting > 31.0f ? 31.0f : setting);
        }
        if (!encoding_b) {
            // Encoding A: TEMP_MAP is stored 31..16. Clamp to that range before lookup
            // so a miss never falls through to TEMP_MAP[0] (31°C) for a low setpoint.
            if (std::isnan(setting))
                return setting;
            setting = setting < 16.0f ? 16.0f : (setting > 31.0f ? 31.0f : setting);
            if (cn105_protocol::lookup_index(TEMP_MAP, 16, static_cast<int>(setting + 0.5)) > -1)
                return setting;
            return setting;  // already clamped to the nearer bound of 16–31
        }
        setting = std::round(2.0f * setting) / 2.0f;
        return setting < 10 ? 10 : (setting > 31 ? 31 : setting);
    }
    static void set_vane_setting(wantedHeatpumpSettings& wanted, const char* setting, uint32_t now) {
        const int index = cn105_protocol::lookup_index(VANE_MAP, 7, setting);
        wanted.vane = VANE_MAP[index >= 0 ? index : 0];
        if (index >= 0) {
            wanted.last_user_vane = wanted.vane;
            wanted.last_user_vane_ms = now;
        }
    }
    static const char* vane_for_packet(const wantedHeatpumpSettings& wanted) {
        return wanted.vane != nullptr ? wanted.vane : wanted.last_user_vane;
    }
    // A command the component queued on its own always carries a vane: some heads move
    // the vane to its default on a SET without one (7e94ff2), and nobody asked for
    // that. It repeats the vane the head reports, so that a vane chosen with the remote
    // is kept. A vane chosen in Home Assistant comes first until the head has had time
    // to report it.
    static const char* vane_for_automatic_packet(const wantedHeatpumpSettings& wanted, const heatpumpSettings& current,
                                                 uint32_t now, uint32_t grace_ms) {
        if (wanted.vane != nullptr || current.vane == nullptr) return vane_for_packet(wanted);
        if (wanted.last_user_vane != nullptr && wanted.last_user_vane_ms != 0 &&
            now - wanted.last_user_vane_ms < grace_ms) return wanted.last_user_vane;
        return current.vane;
    }
    static const char* wide_vane_setting(wantedHeatpumpSettings& wanted, const heatpumpSettings& current) {
        if (wanted.wideVane == nullptr) return current.wideVane;
        // AIRFLOW CONTROL requires an active i-See sensor. Keep the current position otherwise,
        // including in the optimistic settings that will be published after this write.
        if (std::strcmp(wanted.wideVane, WIDEVANE_MAP[7]) == 0 && !current.iSee)
            wanted.wideVane = current.wideVane;
        return wanted.wideVane;
    }
    static void encode_control(uint8_t* packet, wantedHeatpumpSettings& wanted, const heatpumpSettings& current,
                               bool encoding_b, bool special_table, bool wide_adjust, bool split_horizontal) {
        encode_control(packet, wanted, current, encoding_b, special_table, wide_adjust, split_horizontal,
                       vane_for_packet(wanted));
    }
    static void encode_control(uint8_t* packet, wantedHeatpumpSettings& wanted, const heatpumpSettings& current,
                               bool encoding_b, bool special_table, bool wide_adjust, bool split_horizontal,
                               const char* vane) {
        const auto field = [&](const char* value, const char** names, const uint8_t* bytes,
                               int size, int offset, int mask_offset, uint8_t mask) {
            if (value == nullptr) return;
            const int index = cn105_protocol::lookup_index(names, size, value);
            if (index >= 0) { packet[offset] = bytes[index]; packet[mask_offset] |= mask; }
        };
        field(wanted.power, POWER_MAP, POWER, 2, 8, 6, CONTROL_PACKET_1[0]);
        field(wanted.mode, MODE_MAP, MODE, 5, 9, 6, CONTROL_PACKET_1[1]);
        if (wanted.temperature != -1.0f) {
            if (special_table) {
                packet[10] = cn105_protocol::encode_msz_a24na_setpoint(wanted.temperature);
                packet[6] |= CONTROL_PACKET_1[2];
            } else if (encoding_b) {
                packet[19] = static_cast<uint8_t>(wanted.temperature * 2 + 128);
                packet[6] |= CONTROL_PACKET_1[2];
            } else {
                const int index = cn105_protocol::lookup_index(TEMP_MAP, 16, static_cast<int>(wanted.temperature));
                if (index >= 0) { packet[10] = TEMP[index]; packet[6] |= CONTROL_PACKET_1[2]; }
            }
        }
        field(wanted.fan, FAN_MAP, FAN, 6, 11, 6, CONTROL_PACKET_1[3]);
        field(vane, VANE_MAP, VANE, 7, 12, 6, CONTROL_PACKET_1[4]);
        if (wanted.wideVane != nullptr) {
            const char* setting = wide_vane_setting(wanted, current);
            const int index = setting != nullptr ? cn105_protocol::lookup_index(WIDEVANE_MAP, 8, setting) : -1;
            if (index >= 0) {
                packet[18] = WIDEVANE[index] | (wide_adjust ? 0x80 : 0x00);
                packet[7] |= CONTROL_PACKET_2[0];
                if (split_horizontal) packet[16] = WIDEVANE[index];
            }
        }
    }
    static void encode_remote_temperature(uint8_t* packet, float temperature) {
        packet[5] = 0x07;
        if (temperature > 0) {
            packet[6] = 0x01;
            cn105_protocol::encode_remote_temperature(temperature, packet[7], packet[8]);
        } else packet[8] = 0x80;
    }
    static climate::ClimateMode resolve_mode(const char* power, const char* reported,
                                             climate::ClimateMode mode, bool supports_dual) {
        if (power == nullptr) return mode;
        if (std::strcmp(power, "ON") != 0) return climate::CLIMATE_MODE_OFF;
        if (reported == nullptr) return mode;
        const bool hold = supports_dual && mode == climate::CLIMATE_MODE_HEAT_COOL;
        if (std::strcmp(reported, "HEAT") == 0) return hold ? mode : climate::CLIMATE_MODE_HEAT;
        if (std::strcmp(reported, "COOL") == 0) return hold ? mode : climate::CLIMATE_MODE_COOL;
        if (std::strcmp(reported, "DRY") == 0) return climate::CLIMATE_MODE_DRY;
        if (std::strcmp(reported, "FAN") == 0) return climate::CLIMATE_MODE_FAN_ONLY;
        if (std::strcmp(reported, "AUTO") == 0)
            return mode == climate::CLIMATE_MODE_HEAT_COOL ? mode : climate::CLIMATE_MODE_AUTO;
        return mode;
    }
    static climate::ClimateMode reconcile_power_mode(const heatpumpSettings& settings, heatpumpSettings& current,
                                                      climate::ClimateMode mode, bool supports_dual, bool update_current) {
        const auto changed = [](const char* value, const char* previous) {
            return value != nullptr && (previous == nullptr || std::strcmp(value, previous) != 0);
        };
        const bool update = changed(settings.power, current.power) || changed(settings.mode, current.mode);
        if (update_current) {
            if (settings.power != nullptr) current.power = settings.power;
            if (settings.mode != nullptr) current.mode = settings.mode;
        }
        return update ? resolve_mode(settings.power, settings.mode, mode, supports_dual) : mode;
    }
    static uint8_t compressor_frequency(const uint8_t* data, bool report_when_idle) {
        return report_when_idle || data[4] > 0 ? data[3] : 0;
    }
    static climate::ClimateAction operating_action(bool operating, bool use_stage, const char* stage,
                                                    climate::ClimateAction active_action) {
        const bool stage_active = use_stage && stage != nullptr && std::strcmp(stage, STAGE_MAP[0]) != 0;
        return operating || stage_active ? active_action : climate::CLIMATE_ACTION_IDLE;
    }
    static float decode_temperature(const uint8_t* data, float previous, bool special_table,
                                    bool& encoding_b, bool& encoding_b_latched) {
        if (special_table) return cn105_protocol::decode_msz_a24na_setpoint(data[5]);
        if (data[11] == 0x80) return previous;
        if (data[11] != 0x00) {
            encoding_b = true;
            encoding_b_latched = true;
            return static_cast<float>(data[11] - 128) / 2.0f;
        }
        const auto value = cn105_protocol::lookup_value_opt(TEMP_MAP, TEMP, 16, data[5]);
        return value ? static_cast<float>(*value) : previous;
    }
};

}  // namespace esphome::cn105
