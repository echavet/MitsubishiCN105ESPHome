#include "cn105.h"
#include <algorithm>
#include <cmath>
#include <esphome/core/helpers.h>
#include "esphome/core/version.h"

using namespace esphome;


void CN105Climate::generateExtraComponents() {
    /*this->iSee_sensor = new binary_sensor::BinarySensor();
    this->iSee_sensor->set_name("iSee sensor");
    this->iSee_sensor->publish_initial_state(false);
    App.register_binary_sensor(this->iSee_sensor);*/

}

void CN105Climate::set_vertical_vane_select(
    VaneOrientationSelect* vertical_vane_select) {

    this->vertical_vane_select_ = vertical_vane_select;

    // builds option list from SwiCago vaneMap
    this->vertical_vane_select_->traits.set_options({
        VANE_MAP[0], VANE_MAP[1], VANE_MAP[2], VANE_MAP[3], VANE_MAP[4], VANE_MAP[5], VANE_MAP[6]
        });

    this->vertical_vane_select_->setCallbackFunction([this](const char* setting) {

        ESP_LOGD("EVT", "vane.control() -> Demande un chgt de réglage de la vane: %s", setting);

        this->setVaneSetting(setting);
        this->wantedSettings.hasChanged = true;
        this->wantedSettings.hasBeenSent = false;
        this->wantedSettings.lastChange = CUSTOM_MILLIS;
        });

}

void CN105Climate::set_left_vane_select(
    VaneOrientationSelect* left_vane_select) {

    this->left_vane_select_ = left_vane_select;

    this->left_vane_select_->traits.set_options({
        LEFT_VANE_MAP[0], LEFT_VANE_MAP[1], LEFT_VANE_MAP[2], LEFT_VANE_MAP[3],
        LEFT_VANE_MAP[4], LEFT_VANE_MAP[5], LEFT_VANE_MAP[6]
        });

    this->left_vane_select_->setCallbackFunction([this](const char* setting) {
        ESP_LOGD("EVT", "left vane.control() -> %s", setting);
        this->sendLeftVane(setting);
        });
}

void CN105Climate::set_horizontal_vane_select(
    VaneOrientationSelect* horizontal_vane_select, const std::vector<std::string>& options) {
    this->horizontal_vane_select_ = horizontal_vane_select;

    // Use provided options if not empty, and filter out any options that are not in WIDEVANE_MAP to ensure validity,
    // otherwise use all options from WIDEVANE_MAP
    if (!options.empty()) {
        this->horizontal_vane_options_strings_.clear();
        for (const auto& option : options) {
            if (std::find(std::begin(WIDEVANE_MAP), std::end(WIDEVANE_MAP), option) != std::end(WIDEVANE_MAP)) {
                this->horizontal_vane_options_strings_.push_back(option);
            }
        }
    } else {
        this->horizontal_vane_options_strings_.assign(std::begin(WIDEVANE_MAP), std::end(WIDEVANE_MAP));
    }

    // SelectTraits::set_options takes FixedVector on ESPHome 2025.11+ and
    // std::vector<std::string> on older releases (#733).
    cn105_set_select_options(this->horizontal_vane_select_->traits,
                             this->horizontal_vane_options_strings_);

    this->horizontal_vane_select_->setCallbackFunction([this](const char* setting) {
        ESP_LOGD("EVT", "wideVane.control() -> Demande un chgt de réglage de la wideVane: %s", setting);

        this->setWideVaneSetting(setting);
        this->wantedSettings.hasChanged = true;
        this->wantedSettings.hasBeenSent = false;
        this->wantedSettings.lastChange = CUSTOM_MILLIS;
        });

}

void CN105Climate::set_airflow_control_select(
    VaneOrientationSelect* airflow_control_select) {
    this->airflow_control_select_ = airflow_control_select;

    this->airflow_control_select_->traits.set_options({
        AIRFLOW_CONTROL_MAP[0], AIRFLOW_CONTROL_MAP[1], AIRFLOW_CONTROL_MAP[2]
        });

    this->airflow_control_select_->setCallbackFunction([this](const char* setting) {
        if (this->profile_->can_control_airflow()) {
            ESP_LOGD("EVT", "airFlow -> Request for change of airflow control setting: %s", setting);

            this->setAirflowControlSetting(setting);
            this->wantedRunStates.hasChanged = true;
            this->wantedRunStates.hasBeenSent = false;
            this->wantedRunStates.lastChange = CUSTOM_MILLIS;
        } else {
            // Re-publish current state; guard against null (not yet received from heat pump)
            if (this->currentRunStates.airflow_control != nullptr) {
                this->airflow_control_select_->publish_state(this->currentRunStates.airflow_control);
            }
        }
        });
}

void CN105Climate::set_compressor_frequency_sensor(
    sensor::Sensor* compressor_frequency_sensor) {
    this->compressor_frequency_sensor_ = compressor_frequency_sensor;
}

void CN105Climate::set_compressor_frequency_report_when_idle(bool value) {
    this->compressor_frequency_report_when_idle_ = value;
    // Prevent warning since property in YAML.
    this->compressor_frequency_report_when_idle_warning_shown_ = true;
}

void CN105Climate::set_target_humidity_sensor(
    sensor::Sensor* target_humidity_sensor) {
    this->target_humidity_sensor_ = target_humidity_sensor;
}

void CN105Climate::set_input_power_sensor(
    sensor::Sensor* input_power_sensor) {
    this->input_power_sensor_ = input_power_sensor;
}

void CN105Climate::set_kwh_sensor(
    sensor::Sensor* kwh_sensor) {
    this->kwh_sensor_ = kwh_sensor;
}

void CN105Climate::set_runtime_hours_sensor(
    sensor::Sensor* runtime_hours_sensor) {
    this->runtime_hours_sensor_ = runtime_hours_sensor;
}

void CN105Climate::set_outside_air_temperature_sensor(
    sensor::Sensor* outside_air_temperature_sensor) {
    this->outside_air_temperature_sensor_ = outside_air_temperature_sensor;
}

void CN105Climate::set_isee_sensor(esphome::binary_sensor::BinarySensor* iSee_sensor) {
    this->iSee_sensor_ = iSee_sensor;
}

void CN105Climate::set_stage_sensor(esphome::text_sensor::TextSensor* stage_sensor) {
    this->stage_sensor_ = stage_sensor;
}
void CN105Climate::set_use_stage_for_operating_status(bool value) {
    this->use_stage_for_operating_status_ = value;
    ESP_LOGI(TAG, "Using stage sensor as operating fallback: %s", value ? "true" : "false");
}

void CN105Climate::set_functions_sensor(esphome::text_sensor::TextSensor* Functions_sensor) {
    this->Functions_sensor_ = Functions_sensor;
}

void CN105Climate::set_functions_get_button(FunctionsButton* Button) {
    this->Functions_get_button_ = Button;
    this->Functions_get_button_->setCallbackFunction([this]() {
        ESP_LOGI(LOG_CYCLE_TAG, "Retrieving functions");

        if (this->Functions_sensor_ != nullptr) {
            this->Functions_sensor_->publish_state("Operation pending, please wait.");
        }

        // Request function settings from the heat pump.
        this->isGetFunctions_ = true;

        // The response is handled in heatpumpFunctions.cpp
        });
}

void CN105Climate::set_functions_set_button(FunctionsButton* Button) {
    this->Functions_set_button_ = Button;
    this->Functions_set_button_->setCallbackFunction([this]() {

        if (!this->functions.isValid()) {
            if (this->Functions_sensor_ != nullptr) {
                this->Functions_sensor_->publish_state("Please get the functions first.");
            }
            return;
        }

        ESP_LOGI(LOG_CYCLE_TAG, "Setting code %i to value %i", this->functions_code_, this->functions_value_);
        this->functions.setValue(this->functions_code_, this->functions_value_);

        if (this->Functions_sensor_ != nullptr) {
            this->Functions_sensor_->publish_state("Operation pending, please wait.");
        }

        // Now send the codes.
        this->isSetFunctions_ = true;

        });
}

void CN105Climate::set_functions_set_code(FunctionsNumber* Number) {
    this->Functions_set_code_ = Number;
    this->Functions_set_code_->setCallbackFunction([this](float x) {
        // store the code
        this->functions_code_ = (int)x;
        });

}
void CN105Climate::set_functions_set_value(FunctionsNumber* Number) {
    this->Functions_set_value_ = Number;
    this->Functions_set_value_->setCallbackFunction([this](float x) {
        // store the value
        this->functions_value_ = (int)x;
        });
}

void CN105Climate::set_air_purifier_switch(HVACOptionSwitch* Switch) {
    this->air_purifier_switch_ = Switch;
    this->air_purifier_switch_->setCallbackFunction([this](bool state) {
        this->wantedRunStates.air_purifier = state;

        this->wantedRunStates.hasChanged = true;
        this->wantedRunStates.hasBeenSent = false;
        this->wantedRunStates.lastChange = CUSTOM_MILLIS;
        });
}

void CN105Climate::set_night_mode_switch(HVACOptionSwitch* Switch) {
    this->night_mode_switch_ = Switch;
    this->night_mode_switch_->setCallbackFunction([this](bool state) {
        this->wantedRunStates.night_mode = state;

        this->wantedRunStates.hasChanged = true;
        this->wantedRunStates.hasBeenSent = false;
        this->wantedRunStates.lastChange = CUSTOM_MILLIS;
        });
}

void CN105Climate::set_circulator_switch(HVACOptionSwitch* Switch) { // only in HEAT mode? Manual says so, but it is possible to set the bit. The remote will not do it.
    this->circulator_switch_ = Switch;
    this->circulator_switch_->setCallbackFunction([this](bool state) {
        this->wantedRunStates.circulator = state;

        this->wantedRunStates.hasChanged = true;
        this->wantedRunStates.hasBeenSent = false;
        this->wantedRunStates.lastChange = CUSTOM_MILLIS;
        });
}

void CN105Climate::set_sub_mode_sensor(esphome::text_sensor::TextSensor* Sub_mode_sensor) {
    this->Sub_mode_sensor_ = Sub_mode_sensor;
}

void CN105Climate::set_auto_sub_mode_sensor(esphome::text_sensor::TextSensor* Auto_sub_mode_sensor) {
    this->Auto_sub_mode_sensor_ = Auto_sub_mode_sensor;
}

void CN105Climate::set_error_code_sensor(esphome::text_sensor::TextSensor* error_code_sensor) {
    this->error_code_sensor_ = error_code_sensor;
}

void CN105Climate::set_remote_temp_source(esphome::sensor::Sensor* source) {
    this->remote_temp_source_ = source;
    // Subscribe to source sensor state changes and auto-feed remote temperature
    source->add_on_state_callback([this](float value) {
        // NaN means the source is unavailable (e.g. its Home Assistant entity is). Fall back to the
        // internal sensor now rather than keep re-sending the last value; the next value resumes.
        if (std::isnan(value)) {
            if (this->remoteTemperature_ > 0) {
                ESP_LOGW(LOG_REMOTE_TEMP, "Remote temperature source unavailable, fall back to internal temperature!");
                this->set_remote_temperature(0);
            }
            return;
        }
        this->set_remote_temperature(value);
    });
}

void CN105Climate::set_remote_temp_source_info_sensor(esphome::text_sensor::TextSensor* info_sensor) {
    this->remote_temp_source_info_sensor_ = info_sensor;
    // Publish the source sensor name on next loop
    if (this->remote_temp_source_ != nullptr) {
        #if ESPHOME_VERSION_CODE >= VERSION_CODE(2026, 11, 0)
            char name_buf[ENTITY_NAME_BUF_SIZE];
            info_sensor->publish_state(this->remote_temp_source_->get_name_to(name_buf));
        #else
            info_sensor->publish_state(this->remote_temp_source_->get_name());
        #endif
    }
}

void CN105Climate::set_hp_uptime_connection_sensor(cn105::HpUpTimeConnectionSensor* hp_up_connection_sensor) {
    this->hp_uptime_connection_sensor_ = hp_up_connection_sensor;
}

void CN105Climate::set_use_fahrenheit_support_mode(FahrenheitMode mode) {
    this->fahrenheitSupport_.setUseFahrenheitSupportMode(mode);
    const char* mode_name = (mode == FahrenheitMode::OFF) ? "disabled" :
                           (mode == FahrenheitMode::STANDARD) ? "standard" :
                           (mode == FahrenheitMode::ALT) ? "alt" : "msz_a24na";
    ESP_LOGI(TAG, "Fahrenheit compatibility mode: %s", mode_name);
}

void CN105Climate::set_msz_a24na_setpoint_table(bool value) {
    this->use_msz_a24na_setpoint_table_ = value;
    if (value) {
        this->traits_.set_visual_min_temperature(16.0f);
        this->traits_.set_visual_max_temperature(31.0f);
    }
    ESP_LOGI(TAG, "MSZ-A24NA setpoint table: %s", value ? "enabled" : "disabled");
}

void CN105Climate::add_hardware_setting(HardwareSettingSelect* setting) {
    this->hardware_settings_.push_back(setting);
    setting->setCallbackFunction([this, setting](const std::string& value, int int_value) {
        ESP_LOGI(LOG_FUNCTIONS_TAG, "Hardware setting change: Code %d -> %d (%s)", setting->get_code(), int_value, value.c_str());

        // Optimistic update done in component

        // Update internal structure
        this->functions.setValue(setting->get_code(), int_value);

        // Trigger write to device
        this->isSetFunctions_ = true;
        });
}
