#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace dtcwpt {

struct NormalizedFrequencyRange {
    double lo = 0.0;
    double hi = 0.0;

    // Dyadic endpoints are exactly representable in double precision.
    constexpr bool operator==(const NormalizedFrequencyRange& other) const noexcept {
        return std::equal_to<>{}(lo, other.lo) && std::equal_to<>{}(hi, other.hi);
    }
};

struct BandDescriptor {
    static constexpr int kMaxDepth = 12;

    std::uint16_t frequencyIndex = 0;
    std::uint8_t depth = 0;

    // Depth 0 is valid: the default-constructed {0, 0} is the unsplit root cell, which the filter bank plan
    // uses for its root node, so it cannot serve as an invalid sentinel. Topology bands have depth 1 to kMaxDepth.
    constexpr bool isValid() const noexcept {
        return depth <= kMaxDepth && frequencyIndex < (1u << depth);
    }

    constexpr int stride() const noexcept { return depth <= kMaxDepth ? (1 << depth) : 0; }

    constexpr NormalizedFrequencyRange frequencyRange() const noexcept {
        if (!isValid()) {
            return {0.0, 0.0};
        }
        const double slots = static_cast<double>(stride());
        return {static_cast<double>(frequencyIndex) / slots,
                static_cast<double>(frequencyIndex + 1) / slots};
    }

    constexpr bool isLowestFrequencyBand() const noexcept { return isValid() && frequencyIndex == 0; }
    constexpr bool isHighestFrequencyBand() const noexcept {
        return isValid() && static_cast<unsigned>(frequencyIndex) + 1u == (1u << depth);
    }

    // Only valid bands below kMaxDepth have representable children.
    constexpr BandDescriptor lowerHalf() const noexcept {
        if (!isValid() || depth >= kMaxDepth) {
            return {0, 255};
        }
        return {static_cast<std::uint16_t>(frequencyIndex * 2), static_cast<std::uint8_t>(depth + 1)};
    }
    constexpr BandDescriptor upperHalf() const noexcept {
        if (!isValid() || depth >= kMaxDepth) {
            return {0, 255};
        }
        return {static_cast<std::uint16_t>(frequencyIndex * 2 + 1), static_cast<std::uint8_t>(depth + 1)};
    }
    constexpr bool contains(BandDescriptor other) const noexcept {
        return isValid() && other.isValid() && other.depth >= depth
            && (other.frequencyIndex >> (other.depth - depth)) == frequencyIndex;
    }

    friend constexpr bool operator==(const BandDescriptor&, const BandDescriptor&) noexcept = default;
};

class Topology {
public:
    static constexpr int kMaxDepth = BandDescriptor::kMaxDepth;
    static constexpr int kMaxBands = 1 << kMaxDepth;

    Topology() noexcept = default;
    Topology(const Topology&) = default;
    Topology& operator=(const Topology& other) {
        Topology copy(other);
        *this = std::move(copy);
        return *this;
    }
    Topology(Topology&& other) noexcept : refinedBands_(std::move(other.refinedBands_)) {
        other.refinedBands_.clear();
    }
    Topology& operator=(Topology&& other) noexcept {
        // Clearing the source would also clear the destination when both are the same object, and an
        // empty band list stands for the default two-band topology.
        if (this != &other) {
            refinedBands_ = std::move(other.refinedBands_);
            other.refinedBands_.clear();
        }
        return *this;
    }

    static Topology fullPacket(int depth);
    static Topology octaveBand(int depth);
    static Topology fromBandDepths(std::span<const int> depthsLowToHigh);
    static Topology fromBandDepths(std::initializer_list<int> depthsLowToHigh);
    static std::optional<Topology> tryFromBandDepths(std::span<const int> depthsLowToHigh) noexcept;

    std::span<const BandDescriptor> bands() const noexcept;
    int numBands() const noexcept;
    int maxDepth() const noexcept;
    int minDepth() const noexcept;

    std::optional<Topology> withBandSplit(int bandIndex) const;
    std::optional<Topology> withBandsMerged(BandDescriptor target) const;

    friend bool operator==(const Topology& a, const Topology& b) noexcept {
        return a.refinedBands_ == b.refinedBands_;
    }

private:
    explicit Topology(std::vector<BandDescriptor> bands) noexcept;

    // Empty storage keeps default and moved-from objects valid without allocating.
    static constexpr std::array<BandDescriptor, 2> kHalfBands{{{0, 1}, {1, 1}}};
    std::vector<BandDescriptor> refinedBands_;
};

} // namespace dtcwpt
