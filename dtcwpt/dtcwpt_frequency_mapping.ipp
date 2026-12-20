#include "dtcwpt_frequency_mapping.h"

#include <algorithm>
#include <cmath>

namespace dtcwpt {

namespace {

struct FrequencyWalk {
    std::uint64_t index = 0;
    int depth = 0;
    bool mirrored = false;

    void step(bool isHigh) noexcept {
        index = (index << 1) | ((isHigh != mirrored) ? 1u : 0u);
        if (isHigh) {
            mirrored = !mirrored;
        }
        ++depth;
    }

    NormalizedFrequencyRange range() const noexcept {
        const double width = std::ldexp(1.0, -depth);
        const double lo = static_cast<double>(index) * width;
        return { lo, lo + width };
    }
};

FrequencyWalk walkPath(std::string_view path) noexcept {
    FrequencyWalk walk;
    for (const char ch : path) {
        walk.step(ch != 'L');
    }
    return walk;
}

} // namespace

NormalizedFrequencyRange getNormalizedFrequencyRange(std::string_view path) noexcept {
    return walkPath(path).range();
}

std::uint64_t getFrequencyOrderIndex(std::string_view path) noexcept {
    return walkPath(path).index;
}

void sortPathsByFrequency(std::vector<std::string>& paths, bool descending) {
    std::stable_sort(paths.begin(), paths.end(),
                     [descending](const std::string& a, const std::string& b) {
                         const double loA = getNormalizedFrequencyRange(a).lo;
                         const double loB = getNormalizedFrequencyRange(b).lo;
                         return descending ? (loA > loB) : (loA < loB);
                     });
}

} // namespace dtcwpt
