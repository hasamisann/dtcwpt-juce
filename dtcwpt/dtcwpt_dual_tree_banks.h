#pragma once

#include "dtcwpt_analysis_node.h"
#include "dtcwpt_delay_buffer.h"
#include "dtcwpt_filter_coeffs.h"
#include "dtcwpt_synthesis_node.h"
#include "dtcwpt_topology.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace dtcwpt {

inline const filters::FilterCoefficients& filterCoefficientsForBranch(BranchKind branch,
                                                                       bool imaginaryTree) noexcept {
    switch (branch) {
        case BranchKind::root:
            return imaginaryTree ? filters::CDF_IM : filters::CDF_RE;
        case BranchKind::highChild:
            return filters::PACKET;
        case BranchKind::lowChild:
            return imaginaryTree ? filters::QSHIFT14_IM : filters::QSHIFT14_RE;
    }
    return imaginaryTree ? filters::CDF_IM : filters::CDF_RE;
}

class DualTreeAnalysisBank {
public:
    struct DenseWorkItem {
        int internalIndex = 0;
        double value = 0.0;
    };

    DualTreeAnalysisBank() = default;
    DualTreeAnalysisBank(const DualTreeAnalysisBank&) = delete;
    DualTreeAnalysisBank& operator=(const DualTreeAnalysisBank&) = delete;
    DualTreeAnalysisBank(DualTreeAnalysisBank&&) noexcept = default;
    DualTreeAnalysisBank& operator=(DualTreeAnalysisBank&&) noexcept = default;

    void prepare(const Topology& topology, int maxBlockSize, int channelNum,
                 std::span<const int> leafSubbandDelays);

    void processChannel(int channel, const double* input, std::size_t numSamples) noexcept;

    void alignPhaseToStreamPosition(std::uint64_t streamPos) noexcept;

    void reset() noexcept;

    std::size_t bandSampleCount(int channel, int band) const noexcept;
    double* realBandData(int channel, int band) noexcept;
    double* imagBandData(int channel, int band) noexcept;
    const double* realBandData(int channel, int band) const noexcept;
    const double* imagBandData(int channel, int band) const noexcept;

private:
    struct ChannelStorage {
        std::vector<AnalysisNode> reNodes;
        std::vector<AnalysisNode> imNodes;
        std::vector<DelayBuffer> reDelays;
        std::vector<DelayBuffer> imDelays;
        std::vector<std::vector<double>> reSubbands;
        std::vector<std::vector<double>> imSubbands;
        std::vector<std::size_t> reCursors;
        std::vector<std::size_t> imCursors;
    };

    void runTree(std::vector<AnalysisNode>& nodes,
                 std::vector<std::vector<double>>& subbands,
                 std::vector<std::size_t>& cursors,
                 const double* input,
                 std::size_t numSamples) noexcept;

    int maxBlockSize_ = 0;
    std::vector<InternalNode> links_;
    std::vector<ChannelStorage> channels_;
    std::vector<DenseWorkItem> worklist_;
};

class DualTreeSynthesisBank {
public:
    struct SynthesisTickPlan {
        int internalIndex = -1;
        int lowChildIndex = -1;
        int highChildIndex = -1;
        bool lowIsLeaf = false;
        bool highIsLeaf = false;
    };

    DualTreeSynthesisBank() = default;
    DualTreeSynthesisBank(const DualTreeSynthesisBank&) = delete;
    DualTreeSynthesisBank& operator=(const DualTreeSynthesisBank&) = delete;
    DualTreeSynthesisBank(DualTreeSynthesisBank&&) noexcept = default;
    DualTreeSynthesisBank& operator=(DualTreeSynthesisBank&&) noexcept = default;

    void prepare(const Topology& topology, int channelNum);

    void processChannelAndAverage(int channel,
                                  const DualTreeAnalysisBank& mainBank,
                                  double* output,
                                  std::size_t numSamples,
                                  std::uint64_t streamStart) noexcept;

    void reset() noexcept;

private:
    struct ChannelStorage {
        std::vector<SynthesisNode> reNodes;
        std::vector<SynthesisNode> imNodes;
        std::vector<double> reNodeOutput;
        std::vector<double> imNodeOutput;
        std::vector<std::size_t> leafReadCursors;
    };

    int maxSynthesisLevel_ = 0;
    std::vector<std::vector<SynthesisTickPlan>> levelPlans_;
    std::vector<ChannelStorage> channels_;
};

} // namespace dtcwpt
