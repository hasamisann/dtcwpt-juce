#include "TopologyFixtures.h"

#include <random>
#include <stdexcept>
#include <utility>

namespace dtcwpt_test {

void BandMetadataBinding::bind(dtcwpt::BandData& data, std::vector<dtcwpt::BandDescriptor> bands) {
    descriptors = std::move(bands);
    data.descriptors = descriptors;
}

TopologySpec mixedDepthTopology() {
    return TopologySpec::fromBandDepths({4, 4, 3, 2, 3, 4, 5, 5, 2});
}

TopologySpec randomTopology(int maxDepth, unsigned seed) {
    if (maxDepth < 1 || maxDepth > TopologySpec::kMaxDepth) {
        throw std::invalid_argument("Invalid depth");
    }
    std::mt19937 rng(seed);
    std::bernoulli_distribution split(0.6);
    std::vector<int> depths;
    const auto visit = [&](auto& self, int depth) -> void {
        if (depth < maxDepth && (depth == 0 || split(rng))) {
            self(self, depth + 1);
            self(self, depth + 1);
        } else {
            depths.push_back(depth);
        }
    };
    do {
        depths.clear();
        visit(visit, 0);
    } while (maxDepth > 1 && depths.size() == 2);
    return TopologySpec::fromBandDepths(depths);
}

std::vector<int> bandDepths(const TopologySpec& topology) {
    std::vector<int> depths;
    for (auto band : topology.bands()) {
        depths.push_back(band.depth);
    }
    return depths;
}

bool isCompleteDyadicPartition(std::span<const int> depths, int maxDepth) {
    std::size_t cursor = 0;
    const auto consume = [&](auto& self, int depth) -> bool {
        if (cursor == depths.size() || depths[cursor] < depth || depths[cursor] > maxDepth) {
            return false;
        }
        if (depths[cursor] == depth) {
            ++cursor;
            return true;
        }
        return self(self, depth + 1) && self(self, depth + 1);
    };
    return consume(consume, 1) && consume(consume, 1) && cursor == depths.size();
}

int expectedBranchBits(dtcwpt::BandDescriptor band) {
    const int index = band.frequencyIndex;
    return index ^ (index >> 1);
}

}
