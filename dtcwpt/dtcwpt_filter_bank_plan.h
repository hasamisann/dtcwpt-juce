#pragma once

#include "dtcwpt_filter_coeffs.h"
#include "dtcwpt_topology.h"

namespace dtcwpt::detail {

struct PlanNode {
    BandDescriptor cell;
    int lowpassChildIndex = -1;
    int highpassChildIndex = -1;
    bool lowpassIsBand = false;
    bool highpassIsBand = false;

    bool operator==(const PlanNode&) const noexcept = default;
};

struct FilterBankPlan {
    std::vector<PlanNode> nodes;
    std::vector<BandDescriptor> bands;
    std::vector<int> leafSubbandDelays;
    int latency = 0;
    int tailLength = 0;
};

FilterBankPlan compileFilterBankPlan(const Topology& topology);

const filters::FilterCoefficients& filterCoefficientsFor(const PlanNode& node, bool imaginaryTree) noexcept;

} // namespace dtcwpt::detail
