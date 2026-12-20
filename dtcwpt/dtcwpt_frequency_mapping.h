#pragma once

#include <bit>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace dtcwpt {

struct NormalizedFrequencyRange {
    double lo = 0.0;
    double hi = 1.0;

    bool operator==(const NormalizedFrequencyRange& other) const noexcept {
        return std::bit_cast<std::uint64_t>(lo) == std::bit_cast<std::uint64_t>(other.lo)
            && std::bit_cast<std::uint64_t>(hi) == std::bit_cast<std::uint64_t>(other.hi);
    }
};

NormalizedFrequencyRange getNormalizedFrequencyRange(std::string_view path) noexcept;

std::uint64_t getFrequencyOrderIndex(std::string_view path) noexcept;

void sortPathsByFrequency(std::vector<std::string>& paths, bool descending = false);

} // namespace dtcwpt
