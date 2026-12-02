/// test_arduino_macros.cpp — the component's headers survive the Arduino core's macros.
///
/// Arduino.h defines these names as macros, on ESP8266 among them EXTERNAL and DEFAULT.
/// An enumerator or variable with one of these names compiles everywhere else, this
/// suite included, and breaks the ESP8266 firmware build.
#include <gtest/gtest.h>

#define HIGH 0x1
#define LOW 0x0
#define INPUT 0x00
#define OUTPUT 0x01
#define CHANGE 0x03
#define FALLING 0x02
#define RISING 0x01
#define DEFAULT 1
#define EXTERNAL 0
#define SERIAL 0x0
#define DISPLAY 0x1
#define LSBFIRST 0
#define MSBFIRST 1

#include "heat_cool_controller.h"
#include "heatpump_profile_protocol.h"

TEST(ArduinoMacros, ComponentHeadersCompileWithThem) {
    EXPECT_STREQ(cn105_protocol::heat_cool_mode_name(cn105_protocol::HeatCoolDrive::HEAT), "HEAT");
}
