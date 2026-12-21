#include "dtcwpt_topology.h"

#include <algorithm>
#include <stdexcept>

namespace dtcwpt {

namespace {

void validateDepth(int depth) {
    if (depth < 1 || depth > Topology::kMaxDepth) {
        throw std::invalid_argument("Topology depth outside supported range");
    }
}

std::optional<std::vector<BandDescriptor>> partitionBands(std::span<const int> depths) {
    if (depths.size() < 2 || depths.size() > Topology::kMaxBands) {
        return std::nullopt;
    }
    std::vector<BandDescriptor> bands;
    bands.reserve(depths.size());
    // Integer slots on the finest grid make coverage and alignment exact.
    int position = 0;
    for (int depth : depths) {
        if (depth < 1 || depth > Topology::kMaxDepth || position >= Topology::kMaxBands) {
            return std::nullopt;
        }
        const int width = Topology::kMaxBands >> depth;
        if (position % width != 0) {
            return std::nullopt;
        }
        bands.push_back({static_cast<std::uint16_t>(position / width), static_cast<std::uint8_t>(depth)});
        position += width;
    }
    if (position != Topology::kMaxBands) {
        return std::nullopt;
    }
    return bands;
}

} // namespace

Topology::Topology(std::vector<BandDescriptor> bands) noexcept {
    if (bands.size() > 2) {
        refinedBands_ = std::move(bands);
    }
}

Topology Topology::fullPacket(int depth) {
    validateDepth(depth);
    std::vector<BandDescriptor> bands;
    bands.reserve(std::size_t{1} << depth);
    for (int index = 0; index < (1 << depth); ++index) {
        bands.push_back({static_cast<std::uint16_t>(index), static_cast<std::uint8_t>(depth)});
    }
    return Topology(std::move(bands));
}

Topology Topology::octaveBand(int depth) {
    validateDepth(depth);
    std::vector<BandDescriptor> bands;
    bands.reserve(static_cast<std::size_t>(depth + 1));
    bands.push_back({0, static_cast<std::uint8_t>(depth)});
    for (int d = depth; d > 0; --d) {
        bands.push_back({1, static_cast<std::uint8_t>(d)});
    }
    return Topology(std::move(bands));
}

Topology Topology::fromBandDepths(std::span<const int> depthsLowToHigh) {
    auto bands = partitionBands(depthsLowToHigh);
    if (!bands) {
        throw std::invalid_argument("Band depths must form a complete dyadic partition");
    }
    return Topology(std::move(*bands));
}

Topology Topology::fromBandDepths(std::initializer_list<int> depthsLowToHigh) {
    return fromBandDepths(std::span<const int>(depthsLowToHigh));
}

std::optional<Topology> Topology::tryFromBandDepths(std::span<const int> depthsLowToHigh) noexcept {
    try {
        if (auto bands = partitionBands(depthsLowToHigh)) {
            return Topology(std::move(*bands));
        }
    } catch (const std::bad_alloc&) {
        return std::nullopt;
    }
    return std::nullopt;
}

std::span<const BandDescriptor> Topology::bands() const noexcept {
    if (refinedBands_.empty()) {
        return kHalfBands;
    }
    return refinedBands_;
}

int Topology::numBands() const noexcept {
    return static_cast<int>(bands().size());
}

int Topology::maxDepth() const noexcept {
    return std::ranges::max(bands(), {}, &BandDescriptor::depth).depth;
}

int Topology::minDepth() const noexcept {
    return std::ranges::min(bands(), {}, &BandDescriptor::depth).depth;
}

std::optional<Topology> Topology::withBandSplit(int bandIndex) const {
    if (bandIndex < 0 || bandIndex >= numBands()) {
        return std::nullopt;
    }
    const auto source = bands();
    const auto selected = source.begin() + bandIndex;
    if (selected->depth == kMaxDepth) {
        return std::nullopt;
    }
    std::vector<BandDescriptor> result;
    result.reserve(source.size() + 1);
    result.insert(result.end(), source.begin(), selected);
    result.push_back(selected->lowerHalf());
    result.push_back(selected->upperHalf());
    result.insert(result.end(), selected + 1, source.end());
    return Topology(std::move(result));
}

std::optional<Topology> Topology::withBandsMerged(BandDescriptor target) const {
    if (target.depth == 0 || target.depth >= kMaxDepth) {
        return std::nullopt;
    }
    const auto source = bands();
    const auto inside = [target](BandDescriptor band) { return target.contains(band); };
    const auto first = std::find_if(source.begin(), source.end(), inside);
    if (first == source.end() || *first == target) {
        return std::nullopt;
    }
    const auto last = std::find_if_not(first, source.end(), inside);
    std::vector<BandDescriptor> result;
    result.reserve(source.size() - static_cast<std::size_t>(last - first) + 1);
    result.insert(result.end(), source.begin(), first);
    result.push_back(target);
    result.insert(result.end(), last, source.end());
    return Topology(std::move(result));
}

} // namespace dtcwpt
