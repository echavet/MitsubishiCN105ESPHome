# Mitsubishi CN105 ESPHome

This project is a firmware for ESP32 microcontrollers supporting UART communication via the CN105 Mitsubishi connector. Its purpose is to enable complete control of a compatible Mitsubishi heat pump or Lossnay through Home Assistant, a web interface, or any MQTT client.

It uses the ESPHome framework and is compatible with the Arduino framework and ESP-IDF.

This component version is an adaptation of [geoffdavis's esphome-mitsubishiheatpump](https://github.com/geoffdavis/esphome-mitsubishiheatpump). Its purpose is to integrate the Mitsubishi heat pump protocol (enabled by the [SwiCago library](https://github.com/SwiCago/HeatPump)) directly into the ESPHome component classes for a more seamless integration.

The intended use case is for owners of a Mitsubishi Electric heat pump, air conditioner, or Lossnay that includes a CN105 communication port to directly control their air handler or indoor unit using local communication through a web browser, or most commonly, the [HomeAssistant](https://www.home-assistant.io/) home automation platform. Installation requires a WiFi capable ESP32 or ESP8266 device, a bidirectional logic level shifter, and a 5-pin plug to connect to the heat pump indoor unit. ESPHome is used to load the custom firmware onto the device, and the web browser or HomeAssistant software is used to send temperature setpoints, external temperature references, and settings to the heat pump. Installation requires basic soldering skills, and basic skills in flashing a firmware to a microcontroller (though ESPHome makes this as painless as possible).

The benefits include fully local control over your heat pump system, without reliance on a vendor network. Additional visibility, finer control, and even improved energy efficiency and comfort are possible when utilizing the remote temperature features.

> [!CAUTION]
> Use at your own risk.
> This is an unofficial implementation of the reverse-engineered Mitsubishi protocol based on the Swicago library. The authors and contributors have extensively tested this firmware across several similar implementations and forks. However, it's important to note that not all units support every feature. While free to use, it is at your own risk. If you are seeking an officially supported method to remotely control your Mitsubishi device via WiFi, a commercial solution is available [here](https://www.mitsubishi-electric.co.nz/wifi/).

### New Features

- Support Fahrenheit users better by mapping unit conversions to Mitsubishi's "creative" math, ensuring that HomeAssistant and external thermostats stay in sync. Thanks [@ams2990](https://github.com/ams2990) and [@dsstewa](https://github.com/dsstewa)!
- Support the MSZ-A24NA setpoint table using a unique bytecode-to-Celsius mapping. Enable with `msz_a24na_setpoint_table: true`. Thanks [@GraphicHealer](https://github.com/GraphicHealer)!
- Additional components for supported units: vane orientation (fully supporting the Swicago map), compressor frequency for energy monitoring, and i-see sensor.
- Additional diagnostic sensors for understanding the behavior of the indoor units while in AUTO mode.
- Additional sensors for power usage and outdoor temperature (not supported by all units).
- Code is divided into distinct concerns for better readability.
- Extensive logging for easier troubleshooting and development.
- Ongoing refactoring to further improve the code quality.
- Enhanced UART communication with the Heatpump to eliminate delays in the ESPHome loop(), which was a limitation of the original [SwiCago library](https://github.com/SwiCago/HeatPump).
- Byte-by-byte reading within the loop() function ensures no data loss or lag, as the component continuously reads without blocking ESPHome.
- UART writes are followed by non-blocking reads. The responses are accumulated byte-by-byte in the loop() method and processed when complete, allowing command stacking without delays for a more responsive UI.
- Support for Lossnay heat recovery ventilation systems

### Retained Features

This project maintains all functionalities of the original [geoffdavis](https://github.com/geoffdavis/esphome-mitsubishiheatpump) project, including:

- Wireless Mitsubishi Comfort HVAC equipment control via ESP8266 or ESP32, using the [ESPHome](https://esphome.io) framework.
- Instant feedback of command changes via RF Remote to HomeAssistant or MQTT.
- Direct control independent of the remote.
- A slightly modified version of the [SwiCago/HeatPump](https://github.com/SwiCago/HeatPump) Arduino library for direct communication via the internal `CN105` connector.
- Full mode and vane orientation support (added as an extra component within the Core Climate Component).
- Thermostat in HomeAssistant with compressor frequency monitoring (an extra component within the Core Climate Component).

## Requirements

- [ESPHome](https://esphome.io/) — **2025.7 or later**. ESPHome **2025.11+** is recommended (native `ClimateTraits` feature flags and `FixedVector` select options). 2025.7–2025.10 remain buildable via compile-time API shims (see issue #733). Install independently or as a Home Assistant add-on.

## Supported Microcontrollers

> [!IMPORTANT]
> ESP8266 boards such as the WeMos D1 Mini clones (LOLIN in particular) tend to be unreliable in this application, and may require an external voltage regulator to work. While some users have successfully used ESP8266 based devices, if you are purchasing new hardware for use with this project, it is recommended to focus on the more modern and powerful ESP32-S3 based devices.

- Generic ESP32 Dev Kit (ESP32): tested
- M5Stack ATOM Lite : tested
- M5Stack ATOM S3 Lite: tested w/ [modifications](https://github.com/MitsubishiCN105ESPHome/MitsubishiCN105ESPHome/discussions/83)
- M5Stack NanoC6: [tested over both wifi and thread](https://github.com/MitsubishiCN105ESPHome/MitsubishiCN105ESPHome/discussions/340)
- M5Stack StampS3
- Seeed Studios Xiao ESP32S3: tested
- WeMos D1 Mini Pro (ESP8266): tested (but not currently recommended, see above)

## Supported Mitsubishi Climate Units

Generally, indoor units with a `CN105` header are compatible. Refer to the [HeatPump wiki](https://github.com/SwiCago/HeatPump/wiki/Supported-models) for a comprehensive list. Additionally, Mitsubishi units listed as compatible with the [Mitsubishi PAC-USWHS002-WF-2 Kumo Cloud interface](https://mylinkdrive.com/USA/Controls/kumo_cloud/kumo_cloud_Devices/PAC_USWHS002_WF_2?product) will _likely_ be compatible with this project, as they use the same CN105 connector and serial protocol.

Units tested by project contributors include:

- `MFZ-KA09NA`
- `MLZ-KP12NA`
- `MSXY-FN10VE` (https://github.com/MitsubishiCN105ESPHome/MitsubishiCN105ESPHome/discussions/368)
- 'MSXY-FN10VE R2', 'MSXY-FN13VE R2','MSXY-FN24VE R2'
- `MSZ-AP20VGK`, `MSZ-AP25VGK`, `MSZ-AP35VGK`, `MSZ-AP42VGK`, `MSZ-AP50VGK`
- `MSZ-AP35VGD2` (https://github.com/MitsubishiCN105ESPHome/MitsubishiCN105ESPHome/discussions/254)
- `MSZ-AY` series (e.g. `MSZ-AY20`, `MSZ-AY25`, `MSZ-AY35`, `MSZ-AY42`, `MSZ-AY50`)
- `MSZ-AP80VGD` (https://github.com/echavet/MitsubishiCN105ESPHome/discussions/792)
- `MSZ-EF` series (e.g. `MSZ-EF09NA`, `MSZ-EF15NA`, `MSZ-EF42VE`, `MSZ-EF50VE`)
- `MSZ-FHxxNA`
- `MSZ-FSxxNA`
- `MSZ-FT50VG2`
- `MSZ-GE24NA`
- `MSZ-GL` series (e.g. `MSZ-GL06NA`, `MSZ-GL09NA`, `MSZ-GL12NA`, `MSZ-GL15NA`, `MSZ-GL18NA`, `MSZ-GL24NA`)
- `MSZ-GS12NA`
- `MSZ-HR` series (e.g. `MSZ-HR25VF`, `MSZ-HR35VF`, `MSZ-HR45VF`, `MSZ-HR50VF`)
- `MSZ-LN35VGW`
- `MSZ-SF35VE3`, `MSZ-SF50VE3`
- `PEFY-P32VMA-E2`
- `SEZ-KD25VAQ`
- `SEZ-M50DAL`
- `MSZ-A24NA` (See `msz_a24na_setpoint_table` and `fahrenheit_compatibility`)

Known working Lossnay units using `lossnay: true`:

- `LGH-50RVS-E`
- `VL-350CZPVU-L-E`

## Usage

### Step 1: Building the Control Circuit

The CN105 port is a **5V TTL UART** (2400 baud). ESP32 (and ESP8266) GPIO pins are **3.3V**. The proper way to hook them up is a **bidirectional logic level shifter** on the TX and RX lines. Do not wire the heat pump UART directly to the ESP32 GPIO pins because the ESP32 GPIO pins are not 5V tolerant.

The indoor unit also supplies 5V on CN105. The ESP32 can be powered from that 5V rail via the board's `5V` pin, so a separate USB supply is not required once the device is installed.

#### Circuit diagram

The diagram below shows a Seeed Studio XIAO ESP32-C6 with a 4-channel bidirectional level shifter. The same wiring applies to other ESP32 boards: use that board's `5V`, `GND`, `3V3`, UART TX, and UART RX pins (and match `tx_pin` / `rx_pin` in your ESPHome YAML).

![CN105 to ESP32 via bidirectional level shifter. The ESP32 5V pin is powered from the CN105 5V supply.](docs/cn105-esp32-level-shifter.png)

#### Wiring

| CN105 (5V side) | Level shifter | ESP32 (3.3V side) | Notes |
| --------------- | ------------- | ----------------- | ----- |
| 5V              | `HV`          | `5V`              | Powers both the shifter HV rail and the ESP32 |
| GND             | `GND` (HV and LV) | `GND`         | Common ground |
| —               | `LV`          | `3V3`             | 3.3V reference for the shifter LV rail |
| RX (into HVAC)  | `HV1` ↔ `LV1` | UART TX           | ESP32 TX is shifted up to 5V |
| TX (from HVAC)  | `HV2` ↔ `LV2` | UART RX           | HVAC TX is shifted down to 3.3V |
| 12V             | —             | —                 | Leave disconnected |

TX and RX must be crossed: ESP32 TX → heat pump RX, ESP32 RX ← heat pump TX. Unused shifter channels (`HV3`/`LV3`, `HV4`/`LV4`) can be left open.

#### CN105 pinout

The indoor-unit connector is a JST PA 5-pin header (housing [PAP-05V-S](https://www.digikey.com/en/products/detail/jst-sales-america-inc/PAP-05V-S/608655)). Pin 1 is typically nearest the board silkscreen `1` / the keyed edge of the housing.

| Pin | Signal | Use |
| --- | ------ | --- |
| 1   | 12V    | Not used (leave empty) |
| 2   | GND    | Ground |
| 3   | 5V     | Power for the ESP32 `5V` pin and the shifter `HV` rail |
| 4   | TX     | Data **from** the indoor unit (5V logic) → shifter HV → ESP32 RX |
| 5   | RX     | Data **to** the indoor unit (5V logic) ← shifter HV ← ESP32 TX |

> [!NOTE]
> Some indoor units provide only limited current on the CN105 5V pin. Compact boards such as the XIAO series typically draw little enough to run from that rail. If the ESP32 brownouts, resets, or Wi-Fi is unstable, power it from the CN105 12V pin through a 5V regulator instead, and keep 12V off the ESP32 `5V` pin and GPIO.

Connector part numbers and pre-crimped pigtails are listed in the [SwiCago/HeatPump README](https://github.com/SwiCago/HeatPump/blob/master/README.md#demo-circuit).

### Step 2: Using ESPHome

Add a new device in your ESPHome dashboard. Create a yaml configuration file for the new device using the templates below, and flash to your device. Refer to the ESPHome documentation for guides on how to install ESPHome, add new devices, and flash the initial firmware.

- [Getting Started with ESPHome and HomeAssistant](https://esphome.io/guides/getting_started_hassio)
- [Installing ESPHome Locally](https://esphome.io/guides/installing_esphome)

> [!NOTE]
> This code uses the ESPHome [external components](https://esphome.io/components/external_components.html) integration feature. This means the project is not part of the ESPHome framework, it is an external component not managed by the core ESPHome project.

### Step 3: Configure the board and UART settings

Your ESPHome device configuration file starts with common defaults for ESPHome. To these defaults, add these minimum sections:

#### For ESP32-based Devices

```yaml
esp32:
  board: esp32doit-devkit-v1 #or esp32-s3-devkitc-1
  framework:
    type: esp-idf

uart:
  id: HP_UART
  baud_rate: 2400
  tx_pin: GPIO17
  rx_pin: GPIO16
```

#### For ESP8266-based Devices

```yaml
esp8266:
  board: d1_mini

uart:
  id: HP_UART
  baud_rate: 2400
  tx_pin: 1
  rx_pin: 3
```

> [!IMPORTANT]
> **Logger UART vs CN105 UART.** ESPHome's `logger:` uses UART0 by default. If CN105 is wired to the same pins (typical ESP8266 `GPIO1`/`GPIO3`, and several ESP32 boards such as the M5Stack ATOM Lite), serial logs collide with heat-pump traffic and the unit looks “wired correctly but dead”. Move the logger off UART0:
>
> ```yaml
> logger:
>   hardware_uart: UART1  # ESP8266 *and* ESP32 when UART0 is used by CN105
>   level: INFO
> ```
>
> On ESP32-S3 boards that log over USB, `hardware_uart: USB_CDC` (often with `baud_rate: 0`) is the usual alternative. See issue #725.

### Step 4: Configure the climate component

Add these sections to load the external component, setup logging, and enable the climate entity.

```yaml
# External component reference
external_components:
  - source: github://MitsubishiCN105ESPHome/MitsubishiCN105ESPHome

# Climate entity configuration
climate:
  - platform: cn105
    id: hp
    name: "My Heat Pump"
    update_interval: 2s # update interval can be adjusted after a first run and logs monitoring

# Default logging level
logger:
  # hardware_uart: UART1  # Uncomment on ESP8266 *and* ESP32 if UART0 is used by CN105 (see #725)
  level: INFO
```

#### Adjusting the `update_interval`

An ESPHome firmware implements the esphome::Component interface to be integrated into the Inversion Of Control mechanism of the ESPHome framework.
The main method of this process is the `loop()` method. MitsubishiCN105ESPHome performs a series of exchanges with the heat pump through a cycle. This cycle is timed, and its duration is displayed in the logs, provided the `CYCLE` logger is set to at least `INFO`.

If this is the case, you will see logs in the form:

```
[09:48:36][I][CYCLE:052]: 6: Cycle ended in 1.2 seconds (with timeout?: NO)
```

This will give you a good idea of your microcontroller's performance in completing an entire cycle. It is unnecessary to set the `update_interval` below this value.
In this example, setting an `update_interval` to 1500ms could be a fine tuned value.

### Step 5: Optional components and variables

These optional additional configurations add customization and additional capabilities. The examples below assume you have added a substitutions component to your configuration file to allow for easy renaming, and that you have added a `secrets.yaml` file to your ESPHome configuration to hide private variables like your random API keys, OTA passwords, and Wifi passwords.

```yaml
substitutions:
  name: heatpump-1 # Do not use underscores, which are not fully compatible with mDNS
  friendly_name: My Heatpump 1
```

#### Climate component full example

This example adds support for configuring the temperature steps, adding an icon, and the optional climate sensors supported by SwiCago (but not supported by all indoor units), `compressor_frequency_sensor`, `vertical_vane_select`, `horizontal_vane_select` and `isee_sensor`. Supports many of the other features of the [ESPHome climate component](https://esphome.io/components/climate/index.html) as well for additional customization.

The `remote_temperature_timeout` setting allows the unit to revert back to the internal temperature measurement if it does not receive an update in the specified time range (highly recommended if using remote temperature updates).

`remote_temperature_keepalive_interval` configures the automatic keep-alive that periodically re-sends the external temperature to the heat pump (similar to Kumo Cloud behavior). Default is `20s`. Set to `0s` to disable. See [Methods for updating external temperature](#methods-for-updating-external-temperature) for details.

`debounce_delay` adds a small delay to the command processing to account for some HomeAssistant buttons that may send repeat commands too quickly. A shorter value creates a more responsive UI, a longer value protects against repeat commands. (See https://github.com/MitsubishiCN105ESPHome/MitsubishiCN105ESPHome/issues/21)

`connection_bootstrap_delay` delays the initial CN105 UART connection sequence (UART init + CONNECT handshake) **after boot**, to ensure the OTA log stream has time to attach. This is useful when troubleshooting cold-boot issues remotely: without a delay, the very first connection logs can be missed because the log client connects a few seconds after reboot. While this delay is active, the component will **not start communication cycles** until the heatpump replies with the connection success packet.

Recommended: start with `10s` and increase (e.g., `30s`) if you still miss early logs. A safety fallback starts anyway after 120s.

`installer_mode` enables an extended CN105 connection handshake (CONNECT command `0x5B`) **after** a successful standard handshake (`0x5A`). Some indoor units (notably some ducted SEZ variants) may require this to unlock installer/service privileges so that Function Settings (ISU / `hardware_settings`) return real values instead of `0`. Default is `false` for maximum compatibility. The sequence is:

1. The component sends `0x5A` and waits for `0x7A`, exactly as without `installer_mode`.
2. After `0x7A`, it lets the line go idle for 10 ms (the same gap as between poll requests), then sends `0x5B` and waits for `0x7B`. The poll cycle starts only once `0x7B` has arrived.
3. If the unit does not answer `0x5B` with `0x7B` within 5 s, the component keeps the standard session it already has (no reconnect) and skips `0x5B` on later reconnects until the next reboot.

Handshake replies that do not answer the pending CONNECT (a `0x7A` after `0x5B`, a `0x7B` before `0x5B` is sent or after the fallback, any reply once connected) are logged and ignored. The option is ignored for protocol profiles that do not support the installer handshake.

> [!NOTE]
> **Behaviour change for existing `installer_mode` users.** Earlier versions sent `0x5B` *instead of* `0x5A`, and went back to `0x5A` if the unit did not answer within 10 s. The component now always sends `0x5A` first and uses `0x5B` only as an upgrade, with a 5 s fallback. A unit that ignores `0x5B` therefore ends up on a working standard session without a reconnect. It is not yet documented which units need `0x5B` to follow `0x5A` rather than replace it. If `installer_mode` worked for you before and no longer does, please open an issue with your model and the `CN105_CONN` logs (set `CN105_CONN: DEBUG`).

`restore_state_after_functions` protects against units that power themselves off after a Function Settings read or write (`hardware_settings`, or the functions get/set buttons). The component saves the unit's state (power, mode, setpoint, fan, vanes) before the access and, if the unit turns off within 5 s (plus one `update_interval`) of the read finishing, queues a command to put it back. Default is `false`; set it to `true` to enable. **It cannot tell a remote OFF from the OFF caused by a functions access**, so when enabled it can turn back on a unit you just switched off with the IR remote. See [Restoring the unit state after a functions access](#restoring-the-unit-state-after-a-functions-access).

`fahrenheit_compatibility` improves compatibility with HomeAssistant installations using Fahrenheit units. Mitsubishi uses a custom lookup table to convert F to C which doesn't correspond to the actual math in all cases. This can result in external thermostats and HomeAssistant "disagreeing" on what the current setpoint is. Setting this value to `standard` (or `alt` for alternative conversion tables) forces the component to use the same lookup tables, resulting in more consistent display of setpoints. For MSZ-A24NA and similar units, use `msz_a24na` to use the MSZ-A24NA Fahrenheit-to-Celsius table. Recommended for Fahrenheit users. (See https://github.com/MitsubishiCN105ESPHome/MitsubishiCN105ESPHome/pull/298.)

`msz_a24na_setpoint_table` enables the alternate temperature setpoint encoding used by some indoor units such as the MSZ-A24NA. Default is `false`. When enabled, setpoints are encoded/decoded with the A24NA lookup table and restricted to 16–31 °C in 0.5 °C steps. If you use Fahrenheit with an A24NA, pair this with `fahrenheit_compatibility: "msz_a24na"`.

`use_as_operating_fallback` in the `stage_sensor` enables a fallback mechanism for the activity indicator (idle/heating/cooling/etc.). By default, the activity status is based on the compressor running state. When this option is enabled, the system uses an OR logic: it shows active status if the compressor is running OR if the stage sensor indicates activity (not IDLE). This is particularly useful for 2-stage heating systems where the second stage (e.g., gas heating) may be active while the compressor is off. (See https://github.com/MitsubishiCN105ESPHome/MitsubishiCN105ESPHome/issues/277 and https://github.com/MitsubishiCN105ESPHome/MitsubishiCN105ESPHome/issues/469)

```yaml
climate:
  - platform: cn105
    id: hp
    name: "${friendly_name}"
    icon: mdi:heat-pump
    visual:
      min_temperature: 10 # Adjust to your unit's min temp. SmartSet units can go to 10C for heating
      max_temperature: 31
      temperature_step:
        target_temperature: 1
        current_temperature: 0.5
    # Fahrenheit compatibility mode - uses Mitsubishi's "custom" unit conversions, set to
    # "standard" (or "alt" or "msz_a24na") for better support of Fahrenheit units in HomeAssistant.
    # Options: "disabled" (default), "standard", "alt", "msz_a24na"
    fahrenheit_compatibility: "disabled"
    # MSZ-A24NA setpoint table - set to true for units that use the unique A24NA setpoint byte mapping
    msz_a24na_setpoint_table: false
    # Timeout and communication settings
    remote_temperature_timeout: 30min
    remote_temperature_keepalive_interval: 20s # Auto re-send external temp (like Kumo)
    update_interval: 2s
    debounce_delay: 100ms
    # Delay the initial UART/CONNECT bootstrap to avoid missing early OTA logs
    connection_bootstrap_delay: 30s
    # Optional: use extended CONNECT handshake (0x5B) for installer/service privileges
    installer_mode: false
    # Re-apply the unit's previous state if a Function Settings read/write switches it off (default: false)
    restore_state_after_functions: false
    # Various optional sensors, not all sensors are supported by all heatpumps
    compressor_frequency_sensor:
      name: Compressor Frequency
      # report_when_idle: true     # set to false to report 0 Hz while this indoor unit is idle (filters noise on some models, e.g. PAA/PUZ)
      entity_category: diagnostic
      disabled_by_default: true
    outside_air_temperature_sensor:
      name: Outside Air Temp
      disabled_by_default: true
    vertical_vane_select:
      name: Vertical Vane
      disabled_by_default: false
    horizontal_vane_select:
      name: Horizontal Vane
      disabled_by_default: true
    isee_sensor:
      name: ISEE Sensor
      disabled_by_default: true
    stage_sensor:
      name: Stage
      # use_as_operating_fallback: false     # set to true for 2-stage systems or if activity indicator is unreliable
      entity_category: diagnostic
      disabled_by_default: true
    sub_mode_sensor:
      name: Sub Mode
      entity_category: diagnostic
      disabled_by_default: true
    auto_sub_mode_sensor:
      name: Auto Sub Mode
      entity_category: diagnostic
      disabled_by_default: true
    input_power_sensor:
      name: Input Power
      disabled_by_default: true
    kwh_sensor:
      name: Energy Usage
      disabled_by_default: true
    runtime_hours_sensor:
      name: Runtime Hours
      entity_category: diagnostic
      disabled_by_default: true
    air_purifier_switch:
      name: Air purifier
      disabled_by_default: true
    night_mode_switch:
      name: Night mode
      disabled_by_default: true
    circulator_switch:
      name: Circulator
      disabled_by_default: true
    airflow_control_select:
      name: Airflow Control
      disabled_by_default: true
    supports:
      # Explicitly control dual setpoint support in the UI/traits
      # Defaults to false when omitted
      dual_setpoint: true
      # You can still specify supported modes as before
      mode: [AUTO, COOL, HEAT, DRY, FAN_ONLY]
      fan_mode: [AUTO, QUIET, LOW, MEDIUM, HIGH]
      swing_mode: ["OFF", VERTICAL]
      # Specify which options to display in horizontal_vane_select dropdown
      # Defaults to all options: ["←←", "←", "|", "→", "→→", "←→", "SWING", "AIRFLOW CONTROL"]
      # Example to hide "←→" and "AIRFLOW CONTROL" if not supported by your unit:
      horizontal_vane_mode: ["←←", "←", "|", "→", "→→", SWING]
```

#### Lossnay example

Lossnay ventilation units can use the same component with the explicit `lossnay: true` option. Heat Recovery is exposed as `heat`, Bypass as `fan_only`, and Automatic as `auto`. Lossnay does not have a target temperature, swing, vane, compressor, or auxiliary-control packet. ESPHome climate entities always expose a target temperature; their traits cannot disable it. Any target-temperature control shown in Home Assistant has no effect on Lossnay and its commands are ignored.

```yaml
climate:
  - platform: cn105
    id: lossnay
    name: Lossnay
    uart_id: uart_lossnay
    lossnay: true
    supports:
      mode: [AUTO, HEAT, FAN_ONLY]
      fan_mode: [LOW, MEDIUM, MIDDLE, HIGH]
```

> [!TIP]
> An `update_interval` between 1s and 4s is recommended, because the underlying process divides this into three separate requests which need time to complete. If some updates get "missed" from your heatpump, consider making this interval longer.

#### When the heat pump link is down

Changes you make while the CN105 link is down or reconnecting are handled as follows. Some of this differs from earlier versions, which kept a failed write as a raw packet and sent it again a few seconds later.

- **Climate changes (mode, temperature, fan, vane):** a change that could not be written stays queued and is sent as soon as the link is back. If it is still unsent after 30 seconds plus `debounce_delay`, it is dropped and a warning is logged, because it may no longer be what you want. The climate entity then shows what the unit reports after the next poll.
- **Long `debounce_delay`:** the 30 seconds start after the debounce, so a long `debounce_delay` does not cause changes to be dropped on a healthy link.
- **Air purifier, night mode, circulator, airflow control:** these stay queued and are not dropped by age. They are sent when the link is back.
- **Remote temperature:** it is retried until it has been sent. The keep-alive and the timeout fallback described above still apply.
- **Hardware settings (function codes):** if writing part 1 or part 2 fails, or the unit does not acknowledge it, the write is **not repeated**. The component reads the function settings again so that the entities show what the unit actually holds. This avoids rewriting installer settings blindly after a reconnect, and a half-applied write is visible after the re-read. If a change did not stick, set it again.

#### Logger granularity

This firmware supports detailed log granularity for troubleshooting. Below is the full list of logger components and recommended defaults.

```yaml
logger:
  # hardware_uart: UART1  # Uncomment on ESP8266 *and* ESP32 if UART0 is used by CN105 (see #725)
  level: INFO
  logs:
    EVT_SETS: INFO
    WIFI: INFO
    MQTT: INFO
    WRITE_SETTINGS: INFO
    SETTINGS: INFO
    STATUS: INFO
    # CN105 connection/bootstrap diagnostics (UART init + CONNECT handshake)
    CN105_CONN: INFO
    CN105Climate: WARN
    CN105: INFO
    climate: WARN
    sensor: WARN
    chkSum: INFO
    WRITE: WARN
    READ: WARN
    Header: INFO
    Decoder: INFO
    CONTROL_WANTED_SETTINGS: INFO
# Swap the above settings with these debug settings for development or troubleshooting
#  level: DEBUG
#  logs:
#    EVT_SETS : DEBUG
#    WIFI : INFO
#    MQTT : INFO
#    WRITE_SETTINGS : DEBUG
#    SETTINGS : DEBUG
#    STATUS : INFO
#    CN105Climate: WARN
#    CN105: DEBUG
#    climate: WARN
#    sensor: WARN
#    chkSum : INFO
#    WRITE : WARN
#    READ : WARN
#    Header: INFO
#    Decoder : DEBUG
#    CONTROL_WANTED_SETTINGS: DEBUG
```

#### Raw packet logging

Every frame sent to and received from the heat pump can be printed in the logs. This is useful for bug reports and for working out unknown packets. The frames are logged at `DEBUG` level under the `READ` and `WRITE` tags. The global `level` must also be `DEBUG`, otherwise ESPHome leaves these logs out of the firmware.

```yaml
logger:
  level: DEBUG
  logs:
    wifi: INFO
    api: INFO
    component: INFO
    sensor: WARN
    text_sensor: WARN
    CN105: DEBUG
    READ: DEBUG            # frames received from the heat pump
    WRITE: DEBUG           # frames sent to the heat pump
    WRITE_SETTINGS: DEBUG  # settings (SET) frames
    ACK: DEBUG             # heat pump replies to SET frames
    Decoder: DEBUG         # decoded values
```

A frame looks like this: header (5 bytes), payload, checksum, and the packet type:

```
[D][READ]: |FC 62 01 30 10 |->[02 00 00 01 0B 19 00 00 00 00 80 AD 00 00 00 00 ](xx) <RESPONSE:Settings>
```

`GET` and `RESPONSE` are info requests and replies, `SET` and `ACK` are commands and their confirmations. Debug logging adds load on the ESP, so switch back to `INFO` when you are done.

### Step 6: Build the project and install

Build the project in ESPHome and install to your device. Install the device in your indoor unit connected to the CN105 port, and confirm that it powers up and connects to the Wifi. Visit the local IP address of the device, and confirm that you can change modes and temperature setpoints. HomeAssistant should now include a climate entity for your heatpump.

> [!TIP]
> To force an OTA upload via command line without interactive prompts, use:
> `esphome run myfirmware/clim-chambre-awox.yaml --device <IP_ADDRESS>`

### Step 7: (Optional) Install Mitsubishi Climate Proxy via HACS

This repository also contains a Home Assistant Custom Component that solves the "Auto vs Heat/Cool" UI issue by wrapping your ESPHome entity. It enables a dynamic UI that shows a single temperature slider for HEAT/COOL/AUTO modes and dual sliders only for HEAT_COOL mode.

1.  Open **HACS** > **Integrations**.
2.  Click the three dots in the top right > **Custom repositories**.
3.  Add `MitsubishiCN105ESPHome/MitsubishiCN105ESPHome` as category **Integration**.
4.  Adding the repository will allow you to find "Mitsubishi Climate Proxy" in the list.
5.  Install **Mitsubishi Climate Proxy** and restart Home Assistant.

#### Configuration (UI Method - Recommended)

1.  Navigate to **Settings** > **Devices & Services**.
2.  Click the **+ ADD INTEGRATION** button at the bottom right.
3.  Search for **Mitsubishi Climate Proxy**.
4.  Follow the on-screen instructions:
    - Select the source ESPHome entity (e.g., `climate.living_room_esphome`).
    - Give your new proxy entity a name (e.g., `Living Room Climate`).
5.  Click **Submit**.

Your new entity (e.g., `climate.living_room_climate`) is created immediately and can be used in your dashboard.

#### Configuration (YAML Method - Legacy)

If you prefer configuration via YAML, add this to your `configuration.yaml`:

```yaml
climate:
  - platform: mitsubishi_climate_proxy
    source_entity: climate.my_esphome_entity # Replace with your actual ESPHome entity ID
    name: "Bedroom Hybrid" # Name for the new wrapper entity
```

## Example Configuration - Minimal

This minimal configuration includes the basic components necessary for the firmware to operate. Note that you need to choose between the ESP32 and the ESP8266 sections to get the correct UART configuration. Utilizes a `secrets.yaml` file to store your credentials.

<details>

<summary>Minimal Configuration</summary>

```yaml
esphome:
  name: heatpump-1
  friendly_name: My Heatpump 1

# For ESP8266 Devices

#esp8266:

# board: d1_mini

#uart:

# id: HP_UART

# baud_rate: 2400

# tx_pin: 1

# rx_pin: 3

# For ESP32 Devices

esp32:
board: esp32doit-devkit-v1
framework:
type: esp-idf

uart:
id: HP_UART
baud_rate: 2400
tx_pin: GPIO17
rx_pin: GPIO16

external_components:

- source: github://MitsubishiCN105ESPHome/MitsubishiCN105ESPHome

# Climate entity configuration

climate:

- platform: cn105
  name: "My Heat Pump"
  update_interval: 2s

# Default logging level

logger:

# hardware_uart: UART1  # Uncomment on ESP8266 *and* ESP32 if UART0 is used by CN105 (see #725)

level: INFO

# Enable Home Assistant API

api:
encryption:
key: !secret api_key

ota:
platform: esphome # Required for ESPhome 2024.6.0 and greater
password: !secret ota_password

wifi:
ssid: !secret wifi_ssid
password: !secret wifi_password

# Enable fallback hotspot (captive portal) in case wifi connection fails

  ap:
    ssid: "Heatpump Fallback Hotspot"
    password: !secret fallback_password

captive_portal:

```

</details>

## Example Configuration - Complete

This example includes all the bells and whistles, optional components, remote temperature sensing, reboot button, and additional sensors in HomeAssistant including uptime, the current wifi SSID, and signal strength. Note that you need to choose between the ESP32 and the ESP8266 sections to get the correct UART configuration. Utilizes a `secrets.yaml` file to store your credentials. Comment out or remote features your unit doesn't support (such as the isee sensor or horizontal vane). It doesn't hurt to try them, but if your unit doesn't support that feature then it will be inactive.

<details>

<summary>Complete Configuration</summary>

```yaml
substitutions:
  name: heatpump-1
  friendly_name: My Heatpump 1
  remote_temp_sensor: sensor.my_room_temperature # Homeassistant sensor providing remote temperature

esphome:
  name: ${name}
  friendly_name: ${friendly_name}

# For ESP8266 Devices
#esp8266:
#  board: d1_mini
#
#uart:
#  id: HP_UART
#  baud_rate: 2400
#  tx_pin: 1
#  rx_pin: 3

# For ESP32 Devices
esp32:
  board: esp32doit-devkit-v1
  framework:
    type: esp-idf

uart:
  id: HP_UART
  baud_rate: 2400
  tx_pin: GPIO17
  rx_pin: GPIO16

external_components:
  - source: github://MitsubishiCN105ESPHome/MitsubishiCN105ESPHome
#    refresh: 0s

wifi:
  ssid: !secret ssid
  password: !secret password
  domain: !secret domain

  # Enable fallback hotspot (captive portal) in case wifi connection fails
  ap:
    ssid: "${friendly_name} ESP"
    password: !secret fallback_password

captive_portal:

# Enable logging
logger:
  # hardware_uart: UART1  # Uncomment on ESP8266 *and* ESP32 if UART0 is used by CN105 (see #725)
  level: INFO
  logs:
    EVT_SETS: INFO
    WIFI: INFO
    MQTT: INFO
    WRITE_SETTINGS: INFO
    SETTINGS: INFO
    STATUS: INFO
    CN105Climate: WARN
    CN105: INFO
    climate: WARN
    sensor: WARN
    chkSum: INFO
    WRITE: WARN
    READ: WARN
    Header: INFO
    Decoder: INFO
    CONTROL_WANTED_SETTINGS: INFO
#  level: DEBUG
#  logs:
#    EVT_SETS : DEBUG
#    WIFI : INFO
#    MQTT : INFO
#    WRITE_SETTINGS : DEBUG
#    SETTINGS : DEBUG
#    STATUS : INFO
#    CN105Climate: WARN
#    CN105: DEBUG
#    climate: WARN
#    sensor: WARN
#    chkSum : INFO
#    WRITE : WARN
#    READ : WARN
#    Header: INFO
#    Decoder : DEBUG
#    CONTROL_WANTED_SETTINGS: DEBUG

# Enable Home Assistant API
api:
  encryption:
    key: !secret api_key

sensor:
  # Uptime sensor.
  - platform: uptime
    name: Uptime

  # WiFi Signal sensor.
  - platform: wifi_signal
    name: WiFi Signal
    update_interval: 120s

  - platform: homeassistant
    name: "Remote Temperature Sensor"
    entity_id: ${remote_temp_sensor} # Replace with your HomeAssistant remote sensor entity id, or include in substitutions
    internal: false
    disabled_by_default: true
    device_class: temperature
    state_class: measurement
    unit_of_measurement: "°C"
    filters:
      # Uncomment the lambda line to convert F to C on incoming temperature
      #  - lambda: return (x - 32) * (5.0/9.0);
      - clamp: # Limits values to range accepted by Mitsubishi units
          min_value: 1
          max_value: 40
          ignore_out_of_range: true
      - throttle: 30s
    on_value:
      then:
        - logger.log:
            level: INFO
            format: "Remote temperature received from HA: %.1f C"
            args: ["x"]
        - lambda: "id(hp).set_remote_temperature(x);"

ota:
  platform: esphome # Required for ESPhome 2024.6.0 and greater

# Enable Web server.
web_server:
  port: 80

# Sync time with Home Assistant.
time:
  - platform: homeassistant
    id: homeassistant_time

# Text sensors with general information.
text_sensor:
  # Expose ESPHome version as sensor.
  - platform: version
    name: ESPHome Version
  # Expose WiFi information as sensors.
  - platform: wifi_info
    ip_address:
      name: IP
    ssid:
      name: SSID
    bssid:
      name: BSSID

# Create a button to restart the unit from HomeAssistant. Rarely needed, but can be handy.
button:
  - platform: restart
    name: "Restart ${friendly_name}"

# Creates the sensor used to receive the remote temperature from Home Assistant
# Uses sensor selected in substitutions area at top of config
# Customize the filters to your application:
#   Uncomment the first line to convert F to C when remote temps are sent
#   If you have a fast or noisy sensor, consider some of the other filter
#   options such as throttle_average.
climate:
  - platform: cn105
    id: hp
    name: "${friendly_name}"
    icon: mdi:heat-pump
    visual:
      min_temperature: 10 # Adjust to your unit's min temp. SmartSet units can go to 10C for heating
      max_temperature: 31
      temperature_step:
        target_temperature: 1
        current_temperature: 0.5
    # Fahrenheit compatibility mode - uses Mitsubishi's "custom" unit conversions, set to
    # "standard" (or "alt" or "msz_a24na") for better support of Fahrenheit units in HomeAssistant.
    # Options: "disabled" (default), "standard", "alt", "msz_a24na"
    fahrenheit_compatibility: "disabled"
    # MSZ-A24NA setpoint table - set to true for units that use the unique A24NA setpoint byte mapping
    msz_a24na_setpoint_table: false
    # Timeout and communication settings
    remote_temperature_timeout: 30min
    remote_temperature_keepalive_interval: 20s # Auto re-send external temp (like Kumo)
    update_interval: 2s
    debounce_delay: 100ms
    # Various optional sensors, not all sensors are supported by all heatpumps
    compressor_frequency_sensor:
      name: Compressor Frequency
      # report_when_idle: true     # set to false to report 0 Hz while this indoor unit is idle (filters noise on some models, e.g. PAA/PUZ)
      entity_category: diagnostic
      disabled_by_default: true
    outside_air_temperature_sensor:
      name: Outside Air Temp
      disabled_by_default: true
    vertical_vane_select:
      name: Vertical Vane
      disabled_by_default: false
    horizontal_vane_select:
      name: Horizontal Vane
      disabled_by_default: true
    isee_sensor:
      name: ISEE Sensor
      disabled_by_default: true
    stage_sensor:
      name: Stage
      entity_category: diagnostic
      disabled_by_default: true
    sub_mode_sensor:
      name: Sub Mode
      entity_category: diagnostic
      disabled_by_default: true
    auto_sub_mode_sensor:
      name: Auto Sub Mode
      entity_category: diagnostic
      disabled_by_default: true
    input_power_sensor:
      name: Input Power
      disabled_by_default: true
    kwh_sensor:
      name: Energy Usage
      disabled_by_default: true
    runtime_hours_sensor:
      name: Runtime Hours
      entity_category: diagnostic
      disabled_by_default: true
```

</details>

## Methods for updating external temperature

There are several methods for updating the unit with an remote temperature value. This replaces the heat pump's internal temperature measurement with an external temperature measurement as the Mitsubishi wireless thermostats do, allowing you to more precisely control room comfort and improve energy efficiency by increasing cycle length.

### Automatic Keep-Alive and Configuration Options

When using an external temperature sensor, the heat pump requires periodic updates to maintain the external temperature reference. Without regular updates, the unit may fall back to its internal sensor.

This component includes a **built-in keep-alive mechanism** (similar to how Mitsubishi's Kumo Cloud module works) that automatically re-sends the external temperature at regular intervals. This eliminates the need for manual heartbeat automations in your YAML configuration.

**Configuration options:**

| Option                                  | Default | Description                                                                                 |
| --------------------------------------- | ------- | ------------------------------------------------------------------------------------------- |
| `remote_temperature_timeout`            | `never` | Time without updates before falling back to internal sensor. Recommended: `5min` to `30min` |
| `remote_temperature_keepalive_interval` | `20s`   | Interval for automatic re-sending of temperature to the heat pump. Set to `0s` to disable   |

**Example configuration:**

```yaml
climate:
  - platform: cn105
    id: hp
    # ... other options ...
    remote_temperature_timeout: 5min # Fallback to internal sensor after 5 min without HA updates
    remote_temperature_keepalive_interval: 20s # Re-send temperature every 20s (like Kumo does)
```

**How it works:**

1. When Home Assistant sends a temperature value via `set_remote_temperature()`, the value is sent to the heat pump immediately
2. The keep-alive timer starts automatically and re-sends the same value every 20 seconds (configurable)
3. A debounce mechanism prevents flooding the bus if you have existing automations that send updates too frequently
4. If Home Assistant stops sending updates (sensor offline, network issue), the `remote_temperature_timeout` triggers a fallback to the internal sensor

> [!NOTE]
> If you have an existing heartbeat/interval automation in your YAML that periodically calls `set_remote_temperature()`, you can safely remove it - the built-in keep-alive handles this automatically. You may see a warning in the logs if conflicting heartbeat patterns are detected.

### Recommended — Native `remote_temperature_source` binding (no lambda needed)

Since PR [#624](https://github.com/MitsubishiCN105ESPHome/MitsubishiCN105ESPHome/pull/624), the component supports a **native sensor binding** that eliminates the need for lambda code. Simply declare a Home Assistant sensor and reference it directly in your climate config. The component automatically subscribes to sensor updates and forwards the temperature to the heat pump.

**Step 1:** Declare the Home Assistant sensor (in your sensor section):

```yaml
sensor:
  - platform: homeassistant
    id: ha_remote_temp
    entity_id: sensor.my_room_temperature # Your HA temperature sensor
    internal: true
    # Uncomment the filter and lambda lines to convert F to C on incoming temperature
#    filters:
#      - lambda: return (x - 32) * (5.0/9.0);
```

**Step 2:** Reference it in the climate config:

```yaml
climate:
  - platform: cn105
    id: hp
    # ... other options ...
    remote_temperature_source:
      sensor_id: ha_remote_temp # References the sensor declared above
      info: # Optional: exposes a text sensor showing the source name
        name: "Remote Temp Source"
    remote_temperature_timeout: 30min
    remote_temperature_keepalive_interval: 20s
```

That's it — no lambda, no `on_value` block, no manual `set_remote_temperature()` call. The component handles everything internally.

If the source becomes unavailable (Home Assistant reports the entity as unavailable or unknown), the unit reverts to its internal sensor at once instead of holding the last value until `remote_temperature_timeout` expires. Remote control resumes with the next value.

> [!TIP]
> The optional `info` sub-key creates a text sensor that displays the name of the source sensor in Home Assistant, making it easy to verify which sensor is providing the remote temperature.

### Alternate — Lambda with a [HomeAssistant Sensor](https://esphome.io/components/sensor/homeassistant.html) through the HomeAssistant API

Creates the sensor used to receive the remote temperature from Home Assistant. Uses sensor selected in substitutions area at top of config or manually entered into the sensor configuration. When the HomeAssistant sensor updates, it will send the new value to the ESP device, which will update the heatpump's remote temperature value.

Customize the filters to your application:

- Uncomment the first line to convert F to C when remote temps are sent.
- If you have a fast or noisy sensor, consider some of the other filter options such as throttle_average.

```yaml
sensor:
  - platform: homeassistant
    name: "Remote Temperature Sensor"
    entity_id: ${remote_temp_sensor} # Replace with your HomeAssistant remote sensor entity id, or include in substitutions
    internal: false
    disabled_by_default: true
    device_class: temperature
    state_class: measurement
    unit_of_measurement: "°C"
    filters:
      # Uncomment the lambda line to convert F to C on incoming temperature
      #  - lambda: return (x - 32) * (5.0/9.0);
      - clamp: # Limits values to range accepted by Mitsubishi units
          min_value: 1
          max_value: 40
          ignore_out_of_range: true
      - throttle: 30s
    on_value:
      then:
        - logger.log:
            level: INFO
            format: "Remote temperature received from HA: %.1f C"
            args: ["x"]
        - lambda: "id(hp).set_remote_temperature(x);"
```

### Alternate - Get external temperature from a networked sensor with a throttle filter

```yaml
sensor:
  - platform: pvvx_mithermometer
    mac_address: "A4:C1:38:XX:XX:XX"
    temperature:
      name: Thermometer
      id: temperature
      device_class: temperature
      state_class: measurement
      filters:
        throttle_average: 90s
      on_value:
        then:
          - lambda: "id(hp).set_remote_temperature(x);"
```

### Alternate - HomeAssistant Action

This example extends to default `api:` component to add a `set_remote_temperature` action that can be called from within HomeAssistant, allowing you to send a remote temperature value to the heat pump. You will need to include an automation in HomeAssistant to periodically call the action and update the temperature with `set_remote_temperature`, or disable remote temperature with `use_internal_temperature`. No longer recommended as the default method of updating remote temperature.

```yaml
api:
  encryption:
    key: !secret api_key
  services:
    - service: set_remote_temperature
      variables:
        temperature: float
      then:
        # Select between the C version and the F version
        # Uncomment just ONE of the below lines. The top receives the temperature value in C,
        # the bottom receives the value in F, converting to C here.
        - lambda: "id(hp).set_remote_temperature(temperature);"
    #        - lambda: 'id(hp).set_remote_temperature((temperature - 32.0) * (5.0 / 9.0));'
    - service: use_internal_temperature
      then:
        - lambda: "id(hp).set_remote_temperature(0);"
```

## Diagnostic Sensors

### Outside Air Temperature

This sensor reads the outdoor unit's air temperature reading, in 1.0 degree C increments. Not all outdoor units support this sensor. Some outdoor units will send an accurate value while the unit is operating, or in heat/cool mode, but will send -63.5C when offline.

```yaml
outside_air_temperature_sensor:
  name: Outside Air Temperature
```

Compatible units (as reported by users):

| Indoor         | Outdoor          | Temperature                        |
| -------------- | ---------------- | ---------------------------------- |
| MSZ-AP25VGD    | MXZ-4F80VGD      | Works                              |
| MSZ-AP35VGD    | MUZ-AP35VG       | Works but reports -63.5C when idle |
| MSZ-AP60VGD    | MUZ-AP60VG       | Works                              |
| MSZ-AP71VGD    | MUZ-AP71VG       | Works but reports -63.5C when idle |
| MSZ-AY35VGKP   | MUZ-AY35VG       | Works                              |
| MSZ-GLxxNA     | MXZ-SM42NAMHZ    | Works                              |
|                | MXZ-3C24NA2      | Not working                        |
| MSZ-RW25VG-SC1 | MUZ-RW25VGHZ-SC1 | Works                              |
| MSZ-FSxxNA     | MXZ-4C36NA2      | Works                              |
|                | MUZ-FD25NA       | Not working                        |
| MSZ-LN35       | MUZ-LN35         | Not working                        |
| MSZ-LN50       | MXZ-2F53VFHZ     | Works                              |
| MSZ-KT25       | MXZ-2F53VFHZ     | Works                              |
| MSZ-LNxx       | MXZ-4F83VFHZ     | Works                              |
| MSZ-AP20VGK    | MXZ-4F83VF       | Works                              |
| MSZ-FT50VG2    | MUZ-FT50VG       | Works                              |

### Auto and Stage Sensors

The below sensors were added recently based on the work of others in sorting out other messages and bytes. The names are likely to change as we work to determine exactly what the units are doing.

```yaml
stage_sensor:
  name: Stage Sensor
sub_mode_sensor:
  name: Sub Mode Sensor
auto_sub_mode_sensor:
  name: Auto Sub Mode Sensor
```

- `stage_sensor` is the actual fan speed of the indoor unit. This is called stage in some documentation. Reported speeds include `IDLE`, `LOW`, `GENTLE`, `MEDIUM`, `MODERATE`, `HIGH` and `DIFFUSE`, named using Mitsubishi documentation conventions.

- `auto_sub_mode_sensor` indicates what actual mode the unit is in when in AUTO. Modes are `AUTO_OFF`, meaning AUTO is disabled, `AUTO_COOL`, meaning AUTO and cooling, `AUTO_HEAT`, meaning AUTO and heating and `AUTO_LEADER`, meaning this unit is the leader in a multi-head unit and selects the heat/cool mode that the others follow.

- `sub_mode_sensor` indicates additional detail on the current behavior of the unit. The Sub Modes are:
  - `NORMAL` - the unit is in an active mode (heat, cool, dry, etc.) and is either running, or waiting to run
  - `PREHEAT` - a cold-climate feature that electrically preheats the compressor windings prior to start of operation
  - `DEFROST` - a cold climate behavior that runs a short AC cycle during heating mode to melt ice from the coils
  - `STANDBY` - unit is off, or has been put into a "sleep" state through AUTO operation on another indoor unit

Some examples of how these all fit together: Unit 1 is in AUTO set to 20C and Unit 2 is in AUTO and set to 20C. Unit 1 senses that the room is 24C and tries to enter `AUTO_COOL`. If Unit 2 wants to heat the room it is in, it will enter `STANDBY` (and in the case of a few units tested, this mean it will go to "sleep" as if it is off, but not really be off) making Unit 1 enter `AUTO_LEADER` sub mode. With ESPHome 2026.3.0 or newer, `DEFROST` is exposed to HA as the `defrosting` climate action. The other sub-modes are not currently mapped to HA climate actions.

It is also important to note that the Kumo adapter has many more settings that impact the behaviour above (such as thermal fan behaviour) and if you have set these the exact actions the untis take in these modes/submodes/stages is determined by those. Some of these can also be set by remotes and other devices. The setup you have will dictate the exact actions you see. If you have permutations, please share!

### UART Diagnostic Sensors

The following ESPHome sensors will not be needed by most users, but can be helpful in diagnosting problems with UART connectivity. Only implement if you are currently troubleshooting or developing new functionality.

```yaml
sensor:
  - platform: template
    name: "dg_uart_connected"
    entity_category: DIAGNOSTIC
    lambda: |-
      return (bool) id(hp).isUARTReady_();
    update_interval: 30s
  - platform: template
    name: "dg_complete_cycles"
    entity_category: DIAGNOSTIC
    accuracy_decimals: 0
    lambda: |-
      return (unsigned long) id(hp).nbCompleteCycles_;
    update_interval: 60s
  - platform: template
    name: "dg_total_cycles"
    accuracy_decimals: 0
    entity_category: DIAGNOSTIC
    lambda: |-
      return (unsigned long) id(hp).nbCycles_;
    update_interval: 60s
  - platform: template
    name: "dg_nb_hp_connections"
    accuracy_decimals: 0
    entity_category: DIAGNOSTIC
    lambda: |-
      return (unsigned int) id(hp).nbHeatpumpConnections_;
    update_interval: 60s
  - platform: template
    name: "dg_complete_cycles_percent"
    unit_of_measurement: "%"
    accuracy_decimals: 1
    entity_category: DIAGNOSTIC
    lambda: |-
      unsigned long nbCompleteCycles = id(hp).nbCompleteCycles_;
      unsigned long nbCycles = id(hp).nbCycles_;
      if (nbCycles == 0) {
        return 0.0;
      }
      return (float) nbCompleteCycles / nbCycles * 100.0;
    update_interval: 60s
```

### Polling-cycle state for advanced automations

`id(hp).isCycleRunning()` returns the component's existing CN105 polling-cycle
state. It is `true` between `cycleStarted()` and `cycleEnded()`, and `false`
before a cycle starts or after it ends, including a timeout reset. This is the
communication polling cycle, not the heat pump's heating/cooling action.

This is useful when an advanced automation needs to observe the interval
between polling cycles, for example before a model-specific UART action. It
avoids guessing the cycle duration with fixed delays or maintaining a local
component copy just to access this state. A connection-aware condition is:

```yaml
condition:
  lambda: |-
    return id(hp).isHeatpumpConnected() && !id(hp).isCycleRunning();
```

Use the climate component ID from your own configuration in place of `hp`.
To observe a cycle ending, wait for the state to become `true`, then `false`,
with appropriate timeout handling in the automation.

The getter is a read-only snapshot. It does not reserve the UART, pause polling,
queue a custom command, or confirm that a cycle completed successfully. Other
component writes may occur outside a polling cycle, so custom UART operations
still need their own coordination and response handling.

## Hardware Settings (Function Settings)

This advanced feature allows you to read and modify the internal "Function Settings" (ISU) of your Mitsubishi unit directly from Home Assistant. These settings control hardware behaviors like auto-restart, temperature sensing location, or static pressure.

### Reference Documentation

These Mitsubishi resources document the function setting codes for various equipment:

- [Function Settings List (PDF)](https://www.mitsubishitechinfo.ca/sites/default/files/Function%20Settings%20List.pdf) - covers a wide range of Mitsubishi equipment models
- [MHK2 Installation Manual (PDF)](https://mylinkdrive.com/viewPdf?srcUrl=http://s3.amazonaws.com/enter.mehvac.com/DAMRoot/Original/10007%5CMHK2_Installation_Manual_2025_Update.pdf) - detailed function code reference
- [MyLinkDrive](https://www.mylinkdrive.com/usa) - Mitsubishi's portal for additional reference materials and documentation

> [!TIP]
> The setting descriptions in the code examples below are based on general documentation. Your specific unit's function setting behavior may differ from what's listed here. Cross-reference with the documentation above for your model.

> [!NOTE]
> This feature depends on your unit's compatibility. If your unit returns only zeros, it likely does not support reading/writing function settings via CN105, or it may require installer/service privileges. Try setting `installer_mode: true` if your unit supports Function Settings but reports `0` values (seen on some SEZ units). The component will automatically detect fully-zero responses and disable the polling to save resources.
> Note that the firmware autor's units do not support theses functions settings. So implementation might not be reliable.

> [!WARNING]
> On at least one ducted P-series unit (PVA with a PAR-40MAAU wired remote), enabling `hardware_settings` switched
> the unit **off** a few seconds after the ESP connected, even though the settings read back correctly. See
> #784. `restore_state_after_functions: true` (off by default) turns the unit back on, but the unit may still stop briefly.
> Watch the unit's state after the first boot with this block, and remove it if the unit keeps stopping.

### Restoring the unit state after a functions access

Reading or writing Function Settings can make some units power themselves off. The `restore_state_after_functions` option (default `false`) detects this and puts the unit back.

> [!WARNING]
> **This option cannot tell a remote OFF from the OFF caused by a functions access (the one it is meant to restore).** If you switch the unit off with the IR remote inside the restore window, the component turns it back on.

- **When the state is saved:** just before the functions read (`0x20`) starts, or before a functions write. A write followed by its read-back keeps the state saved before the write.
- **What is saved:** power, mode, target temperature, fan speed, vane and horizontal vane, as last reported by the unit. Nothing is saved until the unit has reported power and mode at least once.
- **When it restores:** only if the unit was **on** before the access and reports **off** within 5 s plus one `update_interval` after the read finishes (second functions packet, `0x22`). The window opens even when the unit's functions payload is all zeros.
- **What is re-sent:** power ON and the saved mode, plus any of fan, vanes and setpoint that differ from what the unit now reports. They go out as a normal queued command, and a warning is logged: `Unit was powered off by the functions access, restoring previous state`.
- **When the saved state is discarded without restoring:**
  - the unit was already off before the access
  - you change anything from Home Assistant (an explicit user change always wins), or a command is already pending
  - the read does not finish within 10 s
  - the window (5 s plus one `update_interval`) ends with the unit still on
- **Limitations:**
  - it only restores the *power-off* case. Other side effects of a functions access are not corrected.
  - a second functions access within 10 s of the first keeps the state saved by the first, even if the unit was changed in between.
  - it has no effect when no functions access happens (no `hardware_settings`, and the get/set buttons are never pressed).

To turn it on:

```yaml
climate:
  - platform: cn105
    restore_state_after_functions: true
```

### Configuration

Add the `hardware_settings` block to your configuration. You can choose which codes to expose and customize the labels.

```yaml
climate:
  - platform: cn105
    # ... your existing config ...

    # Configure the update interval for reading settings (default: 24h)
    # These settings rarely change, so a long interval is recommended.
    hardware_settings:
      update_interval: 20s
      list:
        # Code 101: Auto Restart
        - code: 101
          name: "Auto Restart after Power Failure"
          icon: "mdi:restart"
          options:
            1: "ON (Default)"
            2: "OFF"

        # Code 102: Temperature Sensing Source (Mitsubishi Mode 02, "Thermistor selection")
        # Important for remote temperature control!
        - code: 102
          name: "Temperature Source"
          icon: "mdi:thermometer-check"
          options:
            1: "Average of Indoor Units in Operation"
            2: "Indoor Unit Thermistor"
            3: "Wired Remote Controller Sensor"

        # Code 103: Ventilation / Lossnay interaction (Mitsubishi Mode 03, "LOSSNAY connection")
        - code: 103
          name: "Ventilation Link"
          options:
            1: "Not Connected (Default)"
            2: "Lossnay, No Outdoor Air Intake"
            3: "Lossnay, With Outdoor Air Intake"

        # Code 105: Auto Energy Saving
        - code: 105
          name: "Auto Energy Saving"
          options:
            1: "ON (Default)"
            2: "OFF"

        # Code 107: Filter Sign Interval
        - code: 107
          name: "Filter Sign Interval"
          icon: "mdi:air-filter"
          options:
            1: "100 Hours (Default)"
            2: "2500 Hours"
            3: "No Indication"

        # Code 108: Ceiling Height / Static Pressure
        - code: 108
          name: "Ceiling Height Mode"
          icon: "mdi:arrow-expand-vertical"
          options:
            1: "Standard (Default)"
            2: "High Ceiling"
            3: "Low Ceiling"

        # Code 109: Number of Air Outlets (Cassette models only)
        - code: 109
          name: "Air Outlets"
          options:
            1: "4 Directions (Default)"
            2: "3 Directions"
            3: "2 Directions"

        # Code 110: Auto Mode Switching Logic
        - code: 110
          name: "Auto Mode Logic"
          icon: "mdi:sync"
          options:
            1: "Energy Saving (Default)"
            2: "Comfort / Performance"

        # Code 111: Vane Setting (for specific models)
        - code: 111
          name: "Vane Geometry"
          options:
            1: "Standard (Default)"
            2: "Type 1"
            3: "Type 2"

        # Code 117: Defrost Control
        - code: 117
          name: "Defrost Logic"
          icon: "mdi:snowflake-melt"
          options:
            1: "Standard (Default)"
            2: "High Humidity / Frequent"

        # Code 124: Heating Temperature Offset
        - code: 124
          name: "Heating Offset (+2°C)"
          options:
            1: "ON (Default)"
            2: "OFF"

        # Code 125: Fan behavior during Thermo-OFF (Heating)
        - code: 125
          name: "Fan during Thermo-OFF (Heat)"
          icon: "mdi:fan-off"
          options:
            1: "Extra Low (Default)"
            2: "Stop"
            3: "Set Speed"

        # Code 127: Fan behavior during Thermo-OFF (Cooling)
        - code: 127
          name: "Fan during Thermo-OFF (Cool)"
          icon: "mdi:fan-off"
          options:
            1: "Set Speed (Default)"
            2: "Stop"

        # Code 128: System Error Display
        - code: 128
          name: "Error Display on Remote"
          options:
            1: "ON (Default)"
            2: "OFF"
```

## Experimental Features

The following features are considered experimental. They rely on protocol bytes or behaviors that are not officially documented by Mitsubishi and may not work on all unit models. Community feedback is essential to validate and improve them.

### Target Humidity Sensor

Some premium Mitsubishi models (e.g. MSZ-LN series) expose a target humidity value in byte 12 of the `0x02` settings response packet. This value changes automatically when the operating mode is switched via the IR remote (e.g. COOL→70%, DRY→50%, HEAT→40%).

This read-only diagnostic sensor allows you to monitor this value in Home Assistant.

```yaml
climate:
  - platform: cn105
    # ... your existing config ...
    target_humidity_sensor:
      name: Target Humidity
```

The sensor appears in Home Assistant with:

- **Unit**: `%`
- **Icon**: `mdi:water-percent`
- **Category**: Diagnostic
- **Precision**: 0 decimals

> [!NOTE]
> This sensor is **read-only** and **optional**. On units that do not populate byte 12, the value will remain unavailable (the sensor won't publish `0`). If your unit reports valid humidity values, please share your model and observations in [Discussion #649](https://github.com/MitsubishiCN105ESPHome/MitsubishiCN105ESPHome/issues/649) to help the community validate this feature.

### Split Vane (Dual Motor) Support

Some Mitsubishi wall-mount units feature split vanes with two independent motors. This component supports controlling both motors together via the `vane_type` option in the `supports` block.

There are two split-vane configurations depending on your unit's hardware:

| `vane_type`          | Description                                                                            | Tested on                                                              |
| -------------------- | -------------------------------------------------------------------------------------- | ---------------------------------------------------------------------- |
| `standard` (default) | Single motor per vane axis — standard behavior                                         | Most units                                                             |
| `split_horizontal`   | Dual horizontal (wide) vane motors — both left/right wide-vane motors are synchronized | MSZ-GE24NA (confirmed by [@polskikrol](https://github.com/polskikrol)) |
| `split_vertical`     | Dual vertical vane motors — **not implemented yet**, behaves like `standard`           | —                                                                      |

The older `horizontal_vanes: 2` option still works and is the same as `vane_type: split_horizontal`.

#### Example: Split Horizontal Vane Configuration

For units with two independent horizontal (wide) vane motors (e.g. MSZ-GE24NA):

```yaml
climate:
  - platform: cn105
    name: "My Heat Pump"
    # ... your existing config ...
    horizontal_vane_select:
      name: Horizontal Vane
    vertical_vane_select:
      name: Vertical Vane
    supports:
      mode: [HEAT_COOL, COOL, HEAT, DRY, FAN_ONLY]
      fan_mode: [AUTO, QUIET, LOW, MEDIUM, HIGH]
      swing_mode: ["OFF", HORIZONTAL, VERTICAL]
      vane_type: split_horizontal # ← Synchronizes both horizontal vane motors
```

#### Dual vertical vanes (left/right)

Some units (e.g. MSZ-LN, MSZ-FH, MSZ-EF) have separate left and right vertical vanes, and the IR remote can set each side on its own. Over CN105 this is not possible today: the vertical vane setting moves both sides together, and no packet is known that sets one side only.

- The [mUART protocol docs](https://muart-group.github.io/developer/it-protocol/) state that both vanes update in sync and there is no known way to set them separately.
- [Tasmota tested an MSZ-LN](https://github.com/arendst/Tasmota/pull/25027): the vane byte in the settings reply follows the right vane only, and moving the left vane with the remote changes nothing in that reply.

`vane_type: split_vertical` is accepted for now, but it has no effect and ESPHome prints a warning when it is used. If you have a dual vertical vane unit and want to help, turn on [raw packet logging](#raw-packet-logging), move each vane with the remote, and share the logs in [Issue #505](https://github.com/MitsubishiCN105ESPHome/MitsubishiCN105ESPHome/issues/505).

## Comparison with ESPHome Native `mitsubishi_cn105`

Since ESPHome 2026.4.0, a native `mitsubishi_cn105` component (by [@crnjan](https://github.com/crnjan)) is available directly in the ESPHome core. Both projects implement the same CN105 serial protocol originally reverse-engineered by [SwiCago](https://github.com/SwiCago/HeatPump). This section helps you decide which one fits your needs.

### Feature Comparison

| Feature                                         |               This Project (echavet)               |                              Native ESPHome (crnjan)                              |
| ----------------------------------------------- | :------------------------------------------------: | :-------------------------------------------------------------------------------: |
| **Basic HVAC control** (power, mode, fan, temp) |                         ✅                         |                                        ✅                                         |
| **Half-degree setpoint** (0.5°C steps)          |                         ✅                         |          ✅ (PR [#15919](https://github.com/esphome/esphome/pull/15919))          |
| **HEAT_COOL / AUTO mode**                       |              ✅ Hybrid dual setpoint               | ✅ HEAT_COOL mapping (PR [#15748](https://github.com/esphome/esphome/pull/15748)) |
| **Dual setpoint support**                       |   ✅ Native via `supports: dual_setpoint: true`    |                              ❌ Single setpoint only                              |
| **Vertical vane (swing) select**                |               ✅ 5 positions + SWING               |        ⏳ Draft PR [#15653](https://github.com/esphome/esphome/pull/15653)        |
| **Horizontal vane (wide vane) select**          |             ✅ All 8 positions + SWING             |        ⏳ Draft PR [#15653](https://github.com/esphome/esphome/pull/15653)        |
| **Dual/split vane support**                     |     ✅ `vane_type: split_horizontal` (synced)      |                                  ❌ Not planned                                   |
| **Remote temperature sensor**                   | ✅ Built-in keep-alive + debounce + native binding | ⏳ Open PR [#15558](https://github.com/esphome/esphome/pull/15558) (lambda-only)  |
| **Remote temperature timeout / fallback**       |   ✅ Configurable auto-revert to internal sensor   |                                  ❌ Manual only                                   |
| **Fahrenheit compatibility**                    |          ✅ Standard + Alt lookup tables           |        ⏳ Draft PR [#15488](https://github.com/esphome/esphome/pull/15488)        |
| **Compressor frequency sensor**                 |                         ✅                         |                                  ❌ Not planned                                   |
| **Input power sensor**                          |                         ✅                         |                                  ❌ Not planned                                   |
| **Energy (kWh) sensor**                         |                         ✅                         |                                  ❌ Not planned                                   |
| **Outside air temperature**                     |                         ✅                         |                                  ❌ Not planned                                   |
| **Operating status / hvac_action**              |            ✅ Based on compressor state            |                                        ❌                                         |
| **Stage / Sub Mode / Auto Sub Mode**            |               ✅ Diagnostic sensors                |                                        ❌                                         |
| **Runtime hours sensor**                        |                         ✅                         |                                        ❌                                         |
| **iSee sensor**                                 |                         ✅                         |                                        ❌                                         |
| **Hardware settings (ISU / Function codes)**    |        ✅ Read & Write (0x20/0x22 packets)         |                                  ❌ Not planned                                   |
| **Installer mode (0x5B handshake)**             |                         ✅                         |                                        ❌                                         |
| **Air purifier / Night mode / Circulator**      |             ✅ Switches (0x08 packets)             |                                        ❌                                         |
| **Airflow control select**                      |                         ✅                         |                                        ❌                                         |
| **HACS integration (Climate Proxy)**            |          ✅ Dynamic single/dual slider UI          |                            N/A (native HA integration)                            |
| **ESP8266 support**                             |                         ✅                         |                                        ✅                                         |
| **ESP32 (Arduino + IDF)**                       |                         ✅                         |                                        ✅                                         |
| **RP2040 / BK72xx**                             |                         ❌                         |                                        ✅                                         |

### Architecture & Reliability Comparison

| Aspect                     |                                                          This Project                                                           |                                       Native ESPHome                                       |
| -------------------------- | :-----------------------------------------------------------------------------------------------------------------------------: | :----------------------------------------------------------------------------------------: |
| **Installation**           |                                                 `external_components` reference                                                 |                            Zero-config, built into ESPHome core                            |
| **UART communication**     |              Non-blocking, byte-by-byte in `loop()` with debounce and retry. Battle-tested across 100+ real units               | Non-blocking FSM with `FrameParser`. Clean design but field-tested on fewer configurations |
| **Connection recovery**    |              Multi-layer: UART reinit fallback for ESP-IDF 5.4.x regressions, auto-reconnect, pending packet queue              |                     State machine with `READ_TIMEOUT` state for retry                      |
| **Request orchestration**  | `RequestScheduler` — prioritized, round-robin multi-packet cycling (settings, room temp, status, timers, HVAC options, standby) |                     Simple sequential poll: settings → room temp only                      |
| **Concurrency protection** |                                   Mutex (ESP32) / emulated mutex (ESP8266) on settings writes                                   |                     Single-threaded state machine (no contention risk)                     |
| **State management**       |                                         Distributed booleans (pragmatic, field-proven)                                          |                  Formal `enum class State` FSM with validated transitions                  |
| **Frame parsing**          |                                    Inline in main class, overflow-protected (64-byte buffer)                                    |         Encapsulated `FrameParser` class, template callback-based (32-byte buffer)         |
| **Type safety**            |                                     `const char*` parallel arrays (legacy SwiCago pattern)                                      |                    `enum class` + `std::optional` + `constexpr` lookup                     |
| **Temperature encoding**   |                                                 Dual A/B encoding, auto-detect                                                  |                               Dual A/B encoding, auto-detect                               |
| **Unit test suite**        |                                                    ❌ (community-validated)                                                     |                                 ✅ Full C++ test coverage                                  |
| **ESPHome API stability**  |                                        ⚠️ May require updates on ESPHome major releases                                         |                      ✅ Maintained by core team, no breaking changes                       |
| **Binary size**            |                                             ~5900 lines C++ (all features included)                                             |                            ~700 lines C++ (minimal feature set)                            |
| **Codebase maturity**      |                                           2+ years, 600+ issues/PRs, active community                                           |                           Released April 2026, rapidly evolving                            |

### When to Use Which?

**Choose this project** if you need:

- 🔧 **Full diagnostic visibility** — compressor frequency, power consumption, energy tracking, operating stages
- 🌡️ **Advanced remote temperature** — built-in keep-alive, auto-timeout fallback, native sensor binding
- 🎛️ **Complete vane control** — all positions, dual/split vane support for multi-motor units
- ⚙️ **Hardware settings (ISU)** — read/write Mitsubishi function codes directly
- 🔄 **Dual setpoint** — independent heat/cool targets with the Climate Proxy HACS integration
- 📊 **Energy monitoring** — kWh tracking, input power sensor
- 🛡️ **Proven reliability** — battle-tested firmware running on hundreds of units for 2+ years

**Choose the native ESPHome component** if you need:

- 🚀 **Simplest setup** — 5-line YAML, no `external_components` reference
- 🔒 **Core team maintenance** — guaranteed API compatibility with ESPHome updates
- ✅ **Unit-tested codebase** — formal state machine, clean architecture
- 💾 **Minimal binary footprint** — ideal for constrained ESP8266 devices
- 🖥️ **RP2040 / BK72xx** — platform support beyond ESP32/ESP8266

> [!NOTE]
> Both projects use the same underlying CN105 protocol and are compatible with the same Mitsubishi units. You can switch between them at any time by changing your YAML configuration. Your heat pump doesn't care which firmware talks to it.

> [!TIP]
> The native ESPHome component is actively catching up — vane support ([#15653](https://github.com/esphome/esphome/pull/15653)), remote temperature ([#15558](https://github.com/esphome/esphome/pull/15558)), and Fahrenheit ([#15488](https://github.com/esphome/esphome/pull/15488)) are in progress. However, advanced diagnostics and energy sensors are not on its roadmap. Check the [ESPHome changelog](https://esphome.io/changelog/) for the latest status.

## Other Implementations

- [esphome-mitsubishiheatpump](https://github.com/geoffdavis/esphome-mitsubishiheatpump) - The original ESPHome project from which this one is forked.
- [gysmo38/mitsubishi2MQTT](https://github.com/gysmo38/mitsubishi2MQTT) - Direct MQTT controls, robust but with a less stable WiFi stack.
- ESPHome's built-in [Mitsubishi](https://github.com/esphome/esphome/blob/dev/esphome/components/mitsubishi/mitsubishi.h) climate component — Uses IR Remote commands, lacks bi-directional communication.
- ESPHome's native [`mitsubishi_cn105`](https://github.com/esphome/esphome/tree/dev/esphome/components/mitsubishi_cn105) component — CN105 UART support built into ESPHome core since 2026.4.0. See comparison above.

## Reference Documentation

Refer to these for further understanding:

- [ESPHome Custom Sensors](https://esphome.io/components/sensor/custom.html)
- [ESPHome Custom Climate Components](https://esphome.io/components/climate/custom.html)
- [ESPHome External Components](https://esphome.io/components/external_components.html)
- [ESPHome's Climate Component Source](https://github.com/esphome/esphome/tree/master/esphome/components/climate)

---

## Disclaimer

This project is not affiliated with, endorsed by, or associated with Mitsubishi Electric Corporation. "Mitsubishi Electric" and the three-diamond logo are registered trademarks of Mitsubishi Electric Corporation. The use of these trademarks in this project is for identification purposes only, to indicate compatibility with their products.
