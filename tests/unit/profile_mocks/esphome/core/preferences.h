#pragma once

#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

namespace esphome {

struct ESPPreferenceObject {
    std::vector<uint8_t>* bytes = nullptr;
    template<typename T> bool load(T* record) {
        if (bytes->size() != sizeof(T)) return false;
        std::memcpy(record, bytes->data(), sizeof(T));
        return true;
    }
    template<typename T> bool save(const T* record) {
        bytes->resize(sizeof(T));
        std::memcpy(bytes->data(), record, sizeof(T));
        return true;
    }
};

struct TestPreferences {
    std::map<uint32_t, std::vector<uint8_t>> records;
    template<typename T> ESPPreferenceObject make_preference(uint32_t key) { return {&records[key]}; }
};

inline TestPreferences test_preferences;
inline auto* global_preferences = &test_preferences;

}  // namespace esphome
