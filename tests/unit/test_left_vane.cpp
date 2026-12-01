/// test_left_vane.cpp: Independent LEFT vertical vane SET frame (subtype 0x33).
/// Deps: heatpump_profile_protocol.h (production HeatPumpProtocol::encode_left_vane)
///
/// The left vane is written through its own frame, never echoed back by the unit.
/// Expected bytes below are written out as literals (captured on a real
/// MSZ-FS18NA, ESPHome 2026.11.1) and are NOT recomputed with the production
/// checksum helper, so a regression in encode_left_vane() or the checksum is caught.
#include <gtest/gtest.h>
#include <cstring>
#include "heatpump_profile_protocol.h"
#include "cn105_types.h"

using esphome::cn105::HeatPumpProtocol;

namespace {

// Full 22-byte frames for each of the seven positions, in LEFT_VANE_MAP order:
// AUTO, ↑↑, ↑, —, ↓, ↓↓, SWING. Layout: FC 41 01 30 10 | 33 02 00 00 <pos>
// 00×10 41 | <checksum>. The position byte sits at offset 9, the command-origin
// marker 0x41 at offset 20, the checksum at offset 21.
const uint8_t EXPECTED[7][22] = {
    {0xFC,0x41,0x01,0x30,0x10, 0x33,0x02,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x41,0x08}, // AUTO
    {0xFC,0x41,0x01,0x30,0x10, 0x33,0x02,0x00,0x00,0x01, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x41,0x07}, // ↑↑
    {0xFC,0x41,0x01,0x30,0x10, 0x33,0x02,0x00,0x00,0x02, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x41,0x06}, // ↑
    {0xFC,0x41,0x01,0x30,0x10, 0x33,0x02,0x00,0x00,0x03, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x41,0x05}, // —
    {0xFC,0x41,0x01,0x30,0x10, 0x33,0x02,0x00,0x00,0x04, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x41,0x04}, // ↓
    {0xFC,0x41,0x01,0x30,0x10, 0x33,0x02,0x00,0x00,0x05, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x41,0x03}, // ↓↓
    {0xFC,0x41,0x01,0x30,0x10, 0x33,0x02,0x00,0x00,0x07, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x41,0x01}, // SWING
};

}  // namespace

TEST(LeftVane, EncodesAllSevenPositions) {
    for (int i = 0; i < 7; i++) {
        uint8_t packet[PACKET_LEN] = {};
        ASSERT_TRUE(HeatPumpProtocol::encode_left_vane(packet, LEFT_VANE_MAP[i]))
            << "position index " << i;
        EXPECT_EQ(0, std::memcmp(packet, EXPECTED[i], PACKET_LEN))
            << "frame mismatch for LEFT_VANE_MAP[" << i << "] = " << LEFT_VANE_MAP[i];
    }
}

TEST(LeftVane, ChecksumIsLastByte) {
    // Guard specifically the trailing checksum for every position.
    const uint8_t expected_ck[7] = {0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x01};
    for (int i = 0; i < 7; i++) {
        uint8_t packet[PACKET_LEN] = {};
        ASSERT_TRUE(HeatPumpProtocol::encode_left_vane(packet, LEFT_VANE_MAP[i]));
        EXPECT_EQ(expected_ck[i], packet[21]) << "checksum for index " << i;
    }
}

TEST(LeftVane, RejectsUnknownSetting) {
    uint8_t packet[PACKET_LEN];
    std::memset(packet, 0xAB, PACKET_LEN);  // sentinel: must stay untouched
    EXPECT_FALSE(HeatPumpProtocol::encode_left_vane(packet, "NOT_A_VANE"));
    for (int i = 0; i < PACKET_LEN; i++) {
        EXPECT_EQ(0xAB, packet[i]) << "buffer modified at offset " << i;
    }
}

TEST(LeftVane, IndexLookup) {
    EXPECT_EQ(0, HeatPumpProtocol::left_vane_index(LEFT_VANE_MAP[0]));  // AUTO
    EXPECT_EQ(6, HeatPumpProtocol::left_vane_index(LEFT_VANE_MAP[6]));  // SWING
    EXPECT_EQ(-1, HeatPumpProtocol::left_vane_index("bogus"));
    EXPECT_EQ(-1, HeatPumpProtocol::left_vane_index(""));
}

TEST(LeftVane, HonoursDeviceId) {
    // The profile id is placed at offset 3; default is 0x30 (units tested so far).
    uint8_t packet[PACKET_LEN] = {};
    ASSERT_TRUE(HeatPumpProtocol::encode_left_vane(packet, LEFT_VANE_MAP[1], 0x31));
    EXPECT_EQ(0x31, packet[3]);
    // Checksum must follow the changed id (0x30 → 0x31 lowers the sum by 1).
    EXPECT_EQ(0x06, packet[21]);
}
