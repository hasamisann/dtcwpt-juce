#pragma once

#include <dtcwpt/dtcwpt_band_processor.h>

#include <string>
#include <vector>

namespace dtcwpt_test {

using TopologySpec = dtcwpt::Topology;

struct NamedTopology {
    std::string name;
    TopologySpec config;
};

struct BandMetadataBinding {
    std::vector<dtcwpt::BandDescriptor> descriptors;
    void bind(dtcwpt::BandData& data, std::vector<dtcwpt::BandDescriptor> bands);
};

TopologySpec mixedDepthTopology();
TopologySpec randomTopology(int maxDepth, unsigned seed);
std::vector<int> bandDepths(const TopologySpec& topology);
bool isCompleteDyadicPartition(std::span<const int> depths, int maxDepth);
int expectedBranchBits(dtcwpt::BandDescriptor band);

}
