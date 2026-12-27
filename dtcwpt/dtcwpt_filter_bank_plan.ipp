#include "dtcwpt_filter_bank_plan.h"

#include <algorithm>
#include <cmath>

namespace dtcwpt::detail {

const filters::FilterCoefficients& filterCoefficientsFor(const PlanNode& node, bool imaginaryTree) noexcept {
    if (node.cell.depth == 0) {
        return imaginaryTree ? filters::CDF_IM : filters::CDF_RE;
    }
    // Shared filters preserve the Hilbert pair already formed in interior bands (Bayram & Selesnick, 2008, Fig. 6).
    if (node.cell.isLowestFrequencyBand() || node.cell.isHighestFrequencyBand()) {
        return imaginaryTree ? filters::QSHIFT14_IM : filters::QSHIFT14_RE;
    }
    return filters::PACKET;
}

namespace {

// computeDerivedMetrics takes each band's compensation delay from the real tree's path delay alone and divides
// it by the band's decimation factor 2^depth. These equalities make that exact for both trees: with equal
// low-pass and high-pass delays, equal delays in both trees, and one delay d shared by every filter set below
// the root, a band at depth D has the path delay d_root + d * (2^D - 2), so its distance to the latency
// d_root + d * (2^Dmax - 2) is d * (2^Dmax - 2^D), a multiple of 2^D.
static_assert(filters::CDF_RE.d0 == filters::CDF_IM.d0 && filters::CDF_RE.d0 == filters::CDF_RE.d1
              && filters::CDF_IM.d0 == filters::CDF_IM.d1);
static_assert(filters::QSHIFT14_RE.d0 == filters::QSHIFT14_IM.d0 && filters::QSHIFT14_RE.d0 == filters::QSHIFT14_RE.d1
              && filters::QSHIFT14_IM.d0 == filters::QSHIFT14_IM.d1);
static_assert(filters::PACKET.d0 == filters::QSHIFT14_RE.d0 && filters::PACKET.d0 == filters::PACKET.d1);

int lastNonZeroTap(std::span<const double> kernel) noexcept {
    for (std::size_t index = kernel.size(); index > 0; --index) {
        if (std::fpclassify(kernel[index - 1]) != FP_ZERO) {
            return static_cast<int>(index - 1);
        }
    }
    return 0;
}

struct TreePathMetrics {
    std::vector<int> pathDelays;
    std::vector<int> analysisEnds;
    std::vector<int> synthesisEnds;
};

TreePathMetrics computeTreePathMetrics(const FilterBankPlan& plan, bool imaginaryTree) {
    const auto& nodes = plan.nodes;
    const auto& bands = plan.bands;
    const std::size_t numInternal = nodes.size();
    const std::size_t numBands = bands.size();

    TreePathMetrics metrics;
    metrics.pathDelays.assign(numBands, 0);
    metrics.analysisEnds.assign(numBands, 0);
    metrics.synthesisEnds.assign(numBands, 0);

    std::vector<int> nodeDelays(numInternal, 0);
    std::vector<int> nodeAnalysisEnds(numInternal, 0);
    std::vector<int> nodeSynthesisEnds(numInternal, 0);

    for (std::size_t nodeIndex = 0; nodeIndex < numInternal; ++nodeIndex) {
        const auto& node = nodes[nodeIndex];
        const auto& coefs = filterCoefficientsFor(node, imaginaryTree);
        const int weight = node.cell.stride();

        auto propagateChild = [&](bool isLow) {
            const int childIndex = isLow ? node.lowpassChildIndex : node.highpassChildIndex;
            const bool isLeaf = isLow ? node.lowpassIsBand : node.highpassIsBand;
            const int edgeDelay = (isLow ? coefs.d0 : coefs.d1) * weight;
            const int analysisEnd = nodeAnalysisEnds[nodeIndex]
                + lastNonZeroTap(isLow ? coefs.h0 : coefs.h1) * weight;
            const int synthesisEnd = nodeSynthesisEnds[nodeIndex]
                + lastNonZeroTap(isLow ? coefs.g0 : coefs.g1) * weight;
            const int childDelay = nodeDelays[nodeIndex] + edgeDelay;

            if (childIndex < 0) {
                return;
            }
            if (isLeaf) {
                const auto band = static_cast<std::size_t>(childIndex);
                if (band < numBands) {
                    metrics.pathDelays[band] = childDelay;
                    metrics.analysisEnds[band] = analysisEnd;
                    metrics.synthesisEnds[band] = synthesisEnd;
                }
            } else {
                const auto internal = static_cast<std::size_t>(childIndex);
                if (internal < numInternal) {
                    nodeDelays[internal] = childDelay;
                    nodeAnalysisEnds[internal] = analysisEnd;
                    nodeSynthesisEnds[internal] = synthesisEnd;
                }
            }
        };

        propagateChild(true);
        propagateChild(false);
    }

    return metrics;
}

void computeDerivedMetrics(FilterBankPlan& plan) {
    const auto& bands = plan.bands;
    const std::size_t numBands = bands.size();
    const TreePathMetrics realMetrics = computeTreePathMetrics(plan, false);
    const TreePathMetrics imagMetrics = computeTreePathMetrics(plan, true);

    for (std::size_t band = 0; band < numBands; ++band) {
        plan.latency = std::max(plan.latency,
                                   std::max(realMetrics.pathDelays[band],
                                            imagMetrics.pathDelays[band]));
    }

    plan.leafSubbandDelays.resize(numBands);
    for (std::size_t band = 0; band < numBands; ++band) {
        const int rateFactor = bands[band].stride();
        // The static_asserts on the filter delays above make this division exact and valid for both trees.
        plan.leafSubbandDelays[band] = (plan.latency - realMetrics.pathDelays[band]) / rateFactor;
    }

    for (std::size_t band = 0; band < numBands; ++band) {
        // A band callback may move signal between the real and imaginary parts, which sends one tree's
        // analysis output through the other tree's synthesis. The two trees' kernels end at different
        // samples, so the tail takes the latest analysis end and the latest synthesis end separately.
        const int analysisEnd = std::max(realMetrics.analysisEnds[band], imagMetrics.analysisEnds[band]);
        const int synthesisEnd = std::max(realMetrics.synthesisEnds[band], imagMetrics.synthesisEnds[band]);
        const int bandDelaySamples = plan.leafSubbandDelays[band] * bands[band].stride();
        plan.tailLength = std::max(plan.tailLength,
                                   analysisEnd + synthesisEnd + bandDelaySamples - plan.latency);
    }
}

} // namespace

FilterBankPlan compileFilterBankPlan(const Topology& topology) {
    FilterBankPlan plan;
    const auto bands = topology.bands();
    plan.bands.assign(bands.begin(), bands.end());
    // A full binary tree has one fewer splitter than leaves, so appending children preserves references.
    plan.nodes.reserve(bands.size() - 1);
    std::vector<std::size_t> firstBands;
    firstBands.reserve(bands.size() - 1);
    plan.nodes.emplace_back();
    firstBands.push_back(0);
    for (std::size_t i = 0; i < plan.nodes.size(); ++i) {
        auto& node = plan.nodes[i];
        const auto lower = node.cell.lowerHalf();
        const auto upper = node.cell.upperHalf();
        const auto lowerFirst = firstBands[i];
        auto upperFirst = lowerFirst;
        while (lower.contains(bands[upperFirst])) {
            ++upperFirst;
        }

        // Decimation reverses spectral order in cells with odd frequency indices.
        const bool mirrored = (node.cell.frequencyIndex & 1) != 0;
        const auto connect = [&](bool useUpper, int& index, bool& isBand) {
            const auto cell = useUpper ? upper : lower;
            const auto first = useUpper ? upperFirst : lowerFirst;
            isBand = bands[first] == cell;
            if (isBand) {
                index = static_cast<int>(first);
            } else {
                index = static_cast<int>(plan.nodes.size());
                plan.nodes.push_back({cell});
                firstBands.push_back(first);
            }
        };
        connect(mirrored, node.lowpassChildIndex, node.lowpassIsBand);
        connect(!mirrored, node.highpassChildIndex, node.highpassIsBand);
    }
    computeDerivedMetrics(plan);
    return plan;
}

} // namespace dtcwpt::detail
