#pragma once
#include <cstdint>

namespace aiwatch {
enum class LocationStatus : std::uint8_t { Locating, Ready, Failed, Stale };
struct LocationSnapshot {
    char city[64]{};
    char region[64]{};
    char country_code[8]{};
    char updated_at[32]{};
    char source[24]{};
    LocationStatus status{LocationStatus::Locating};
    bool has_data{};
};
} // namespace aiwatch
