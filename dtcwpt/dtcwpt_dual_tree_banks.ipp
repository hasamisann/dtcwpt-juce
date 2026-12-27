#include "dtcwpt_dual_tree_banks.h"

#include <juce_core/juce_core.h>
#include <algorithm>
#include <bit>
#include <cassert>
#include <functional>

namespace dtcwpt::detail {

namespace {

using CoefficientRefs = std::vector<std::reference_wrapper<const filters::FilterCoefficients>>;

// AnalysisNode and SynthesisNode are immovable, so a vector of them cannot grow by emplace_back().
// It is built in one step by the range constructor, which for forward iterators constructs each
// element in place from *first and needs no element move. This list is that range.
CoefficientRefs coefficientRefsFor(const std::vector<PlanNode>& nodes, bool imaginaryTree) {
    CoefficientRefs refs;
    refs.reserve(nodes.size());
    for (const auto& node : nodes) {
        refs.emplace_back(filterCoefficientsFor(node, imaginaryTree));
    }
    return refs;
}

} // namespace

void DualTreeAnalysisBank::prepare(const FilterBankPlan& plan, int maxBlockSize, int channelNum) {
    const auto& nodes = plan.nodes;
    const auto& bands = plan.bands;
    const auto& leafSubbandDelays = plan.leafSubbandDelays;
    const std::size_t numInternal = nodes.size();
    const std::size_t numBands = bands.size();

    const int nextMaxBlockSize = std::max(0, maxBlockSize);
    std::vector<PlanNode> nextLinks;
    std::vector<ChannelStorage> nextChannels;
    std::vector<DenseWorkItem> nextWorklist;

    if (numInternal != 0 && numBands != 0 && channelNum > 0 && maxBlockSize > 0) {
        nextLinks.assign(nodes.begin(), nodes.end());
        nextWorklist.resize(numInternal);
        nextChannels = std::vector<ChannelStorage>(static_cast<std::size_t>(channelNum));
        const auto reCoefficients = coefficientRefsFor(nextLinks, false);
        const auto imCoefficients = coefficientRefsFor(nextLinks, true);

        for (int channel = 0; channel < channelNum; ++channel) {
            auto& storage = nextChannels[static_cast<std::size_t>(channel)];
            storage.reNodes = std::vector<AnalysisNode>(reCoefficients.begin(), reCoefficients.end());
            storage.imNodes = std::vector<AnalysisNode>(imCoefficients.begin(), imCoefficients.end());

            storage.reDelays.reserve(numBands);
            storage.imDelays.reserve(numBands);
            storage.reSubbands.resize(numBands);
            storage.imSubbands.resize(numBands);
            storage.reCursors.assign(numBands, 0);
            storage.imCursors.assign(numBands, 0);

            for (std::size_t band = 0; band < numBands; ++band) {
                const auto stride = static_cast<std::size_t>(bands[band].stride());
                const auto maxSamplesForBand = static_cast<int>(
                    (static_cast<std::size_t>(maxBlockSize) + stride - 1) / stride + 1);
                const int subbandDelay = band < leafSubbandDelays.size()
                    ? leafSubbandDelays[band]
                    : 0;
                storage.reDelays.emplace_back(subbandDelay, maxSamplesForBand);
                storage.imDelays.emplace_back(subbandDelay, maxSamplesForBand);
                storage.reSubbands[band].assign(static_cast<std::size_t>(maxSamplesForBand), 0.0);
                storage.imSubbands[band].assign(static_cast<std::size_t>(maxSamplesForBand), 0.0);
            }
        }
    }

    maxBlockSize_ = nextMaxBlockSize;
    links_.swap(nextLinks);
    channels_.swap(nextChannels);
    worklist_.swap(nextWorklist);
}

void DualTreeAnalysisBank::runTree(std::vector<AnalysisNode>& nodes,
                                   std::vector<std::vector<double>>& subbands,
                                   std::vector<std::size_t>& cursors,
                                   const double* input,
                                   std::size_t numSamples) noexcept {
    if (links_.empty() || worklist_.empty()) {
        return;
    }

    for (std::size_t sample = 0; sample < numSamples; ++sample) {
        std::size_t head = 0;
        std::size_t tail = 0;
        worklist_[tail++] = DenseWorkItem{0, input[sample]};

        while (head < tail) {
            const DenseWorkItem item = worklist_[head++];
            AnalysisChildOutputs outputs{};
            const auto internalIndex = static_cast<std::size_t>(item.internalIndex);
            const bool emitted = nodes[internalIndex].processArrival(item.value, outputs);
            if (!emitted) {
                continue;
            }

            const auto& node = links_[internalIndex];
            if (node.lowpassIsBand) {
                const auto band = static_cast<std::size_t>(node.lowpassChildIndex);
                const std::size_t cursor = cursors[band];
                if (cursor >= subbands[band].size()) {
                    jassertfalse;
                    return;
                }
                subbands[band][cursor] = outputs.low;
                cursors[band] = cursor + 1;
            } else {
                assert(tail < worklist_.size());
                worklist_[tail++] = DenseWorkItem{node.lowpassChildIndex, outputs.low};
            }

            if (node.highpassIsBand) {
                const auto band = static_cast<std::size_t>(node.highpassChildIndex);
                const std::size_t cursor = cursors[band];
                if (cursor >= subbands[band].size()) {
                    jassertfalse;
                    return;
                }
                subbands[band][cursor] = outputs.high;
                cursors[band] = cursor + 1;
            } else {
                assert(tail < worklist_.size());
                worklist_[tail++] = DenseWorkItem{node.highpassChildIndex, outputs.high};
            }
        }
    }
}

void DualTreeAnalysisBank::processChannel(int channel, const double* input,
                                          std::size_t numSamples) noexcept {
    if (channel < 0 || channel >= static_cast<int>(channels_.size())) {
        return;
    }
    auto& storage = channels_[static_cast<std::size_t>(channel)];
    std::fill(storage.reCursors.begin(), storage.reCursors.end(), 0);
    std::fill(storage.imCursors.begin(), storage.imCursors.end(), 0);

    if (numSamples > static_cast<std::size_t>(maxBlockSize_)) {
        return;
    }

    runTree(storage.reNodes, storage.reSubbands, storage.reCursors, input, numSamples);
    runTree(storage.imNodes, storage.imSubbands, storage.imCursors, input, numSamples);

    const std::size_t numBands = storage.reCursors.size();
    for (std::size_t band = 0; band < numBands; ++band) {
        const std::size_t reLength = storage.reCursors[band];
        if (reLength > 0) {
            storage.reDelays[band].processInPlace(
                std::span<double>(storage.reSubbands[band].data(), reLength));
        }
        const std::size_t imLength = storage.imCursors[band];
        if (imLength > 0) {
            storage.imDelays[band].processInPlace(
                std::span<double>(storage.imSubbands[band].data(), imLength));
        }
    }
}

void DualTreeAnalysisBank::alignPhaseToStreamPosition(std::uint64_t streamPos) noexcept {
    for (auto& storage : channels_) {
        for (std::size_t index = 0; index < links_.size(); ++index) {
            const std::uint64_t unit = std::uint64_t{1}
                << static_cast<unsigned>(links_[index].cell.depth);
            const std::uint64_t arrivals = (streamPos + unit - 1) / unit;
            const bool skipNextArrival = (arrivals & 1U) != 0U;
            storage.reNodes[index].setParity(skipNextArrival);
            storage.imNodes[index].setParity(skipNextArrival);
        }
    }
}

void DualTreeAnalysisBank::reset() noexcept {
    for (auto& storage : channels_) {
        for (auto& node : storage.reNodes) {
            node.reset();
        }
        for (auto& node : storage.imNodes) {
            node.reset();
        }
        for (auto& delay : storage.reDelays) {
            delay.reset();
        }
        for (auto& delay : storage.imDelays) {
            delay.reset();
        }
        for (auto& band : storage.reSubbands) {
            std::fill(band.begin(), band.end(), 0.0);
        }
        for (auto& band : storage.imSubbands) {
            std::fill(band.begin(), band.end(), 0.0);
        }
        std::fill(storage.reCursors.begin(), storage.reCursors.end(), 0);
        std::fill(storage.imCursors.begin(), storage.imCursors.end(), 0);
    }
}

std::size_t DualTreeAnalysisBank::bandSampleCount(int channel, int band) const noexcept {
    if (channel < 0 || channel >= static_cast<int>(channels_.size())) {
        return 0;
    }
    const auto& cursors = channels_[static_cast<std::size_t>(channel)].reCursors;
    if (band < 0 || band >= static_cast<int>(cursors.size())) {
        return 0;
    }
    return cursors[static_cast<std::size_t>(band)];
}

double* DualTreeAnalysisBank::realBandData(int channel, int band) noexcept {
    if (channel < 0 || channel >= static_cast<int>(channels_.size())) {
        return nullptr;
    }
    auto& subbands = channels_[static_cast<std::size_t>(channel)].reSubbands;
    if (band < 0 || band >= static_cast<int>(subbands.size())) {
        return nullptr;
    }
    return subbands[static_cast<std::size_t>(band)].data();
}

double* DualTreeAnalysisBank::imagBandData(int channel, int band) noexcept {
    if (channel < 0 || channel >= static_cast<int>(channels_.size())) {
        return nullptr;
    }
    auto& subbands = channels_[static_cast<std::size_t>(channel)].imSubbands;
    if (band < 0 || band >= static_cast<int>(subbands.size())) {
        return nullptr;
    }
    return subbands[static_cast<std::size_t>(band)].data();
}

const double* DualTreeAnalysisBank::realBandData(int channel, int band) const noexcept {
    if (channel < 0 || channel >= static_cast<int>(channels_.size())) {
        return nullptr;
    }
    const auto& subbands = channels_[static_cast<std::size_t>(channel)].reSubbands;
    if (band < 0 || band >= static_cast<int>(subbands.size())) {
        return nullptr;
    }
    return subbands[static_cast<std::size_t>(band)].data();
}

const double* DualTreeAnalysisBank::imagBandData(int channel, int band) const noexcept {
    if (channel < 0 || channel >= static_cast<int>(channels_.size())) {
        return nullptr;
    }
    const auto& subbands = channels_[static_cast<std::size_t>(channel)].imSubbands;
    if (band < 0 || band >= static_cast<int>(subbands.size())) {
        return nullptr;
    }
    return subbands[static_cast<std::size_t>(band)].data();
}

void DualTreeSynthesisBank::prepare(const FilterBankPlan& plan, int channelNum) {
    const auto& nodes = plan.nodes;
    const std::size_t numInternal = nodes.size();
    const std::size_t numBands = plan.bands.size();

    int nextMaxSynthesisLevel = 0;
    std::vector<std::vector<SynthesisTickPlan>> nextLevelPlans;
    std::vector<ChannelStorage> nextChannels;

    if (numInternal != 0 && numBands != 0 && channelNum > 0) {
        for (const auto& node : nodes) {
            nextMaxSynthesisLevel = std::max(nextMaxSynthesisLevel, static_cast<int>(node.cell.depth));
        }
        nextLevelPlans.resize(static_cast<std::size_t>(nextMaxSynthesisLevel) + 1);
        for (std::size_t index = 0; index < numInternal; ++index) {
            const auto& node = nodes[index];
            SynthesisTickPlan tick;
            tick.internalIndex = static_cast<int>(index);
            tick.lowpassChildIndex = node.lowpassChildIndex;
            tick.highpassChildIndex = node.highpassChildIndex;
            tick.lowpassIsBand = node.lowpassIsBand;
            tick.highpassIsBand = node.highpassIsBand;
            nextLevelPlans[static_cast<std::size_t>(node.cell.depth)].push_back(tick);
        }

        nextChannels = std::vector<ChannelStorage>(static_cast<std::size_t>(channelNum));
        const auto reCoefficients = coefficientRefsFor(nodes, false);
        const auto imCoefficients = coefficientRefsFor(nodes, true);
        for (int channel = 0; channel < channelNum; ++channel) {
            auto& storage = nextChannels[static_cast<std::size_t>(channel)];
            storage.reNodes = std::vector<SynthesisNode>(reCoefficients.begin(), reCoefficients.end());
            storage.imNodes = std::vector<SynthesisNode>(imCoefficients.begin(), imCoefficients.end());
            storage.reNodeOutput.assign(numInternal, 0.0);
            storage.imNodeOutput.assign(numInternal, 0.0);
            storage.leafReadCursors.assign(numBands, 0);
        }
    }

    maxSynthesisLevel_ = nextMaxSynthesisLevel;
    levelPlans_.swap(nextLevelPlans);
    channels_.swap(nextChannels);
}

void DualTreeSynthesisBank::processChannelAndAverage(int channel,
                                                     const DualTreeAnalysisBank& mainBank,
                                                     double* output,
                                                     std::size_t numSamples,
                                                     std::uint64_t streamStart) noexcept {
    if (channel < 0 || channel >= static_cast<int>(channels_.size())
        || levelPlans_.empty() || output == nullptr) {
        return;
    }

    auto& storage = channels_[static_cast<std::size_t>(channel)];
    std::fill(storage.leafReadCursors.begin(), storage.leafReadCursors.end(), 0);

    auto takeLeaf = [&](int bandIndex, double& re, double& im) noexcept {
        const auto band = static_cast<std::size_t>(bandIndex);
        std::size_t& cursor = storage.leafReadCursors[band];
        if (cursor >= mainBank.bandSampleCount(channel, bandIndex)) {
            jassertfalse;
            re = im = 0.0;
            return;
        }
        re = mainBank.realBandData(channel, bandIndex)[cursor];
        im = mainBank.imagBandData(channel, bandIndex)[cursor];
        ++cursor;
    };

    for (std::size_t sample = 0; sample < numSamples; ++sample) {
        const std::uint64_t tick = streamStart + static_cast<std::uint64_t>(sample);
        const int topLevel = std::min(std::countr_zero(tick), maxSynthesisLevel_);

        for (int level = topLevel; level >= 0; --level) {
            const bool pushChildren = (tick & ((std::uint64_t{2} << static_cast<unsigned>(level)) - 1)) == 0;
            for (const auto& plan : levelPlans_[static_cast<std::size_t>(level)]) {
                double lowRe = 0.0;
                double lowIm = 0.0;
                double highRe = 0.0;
                double highIm = 0.0;

                if (pushChildren) {
                    if (plan.lowpassIsBand) {
                        takeLeaf(plan.lowpassChildIndex, lowRe, lowIm);
                    } else {
                        lowRe = storage.reNodeOutput[static_cast<std::size_t>(plan.lowpassChildIndex)];
                        lowIm = storage.imNodeOutput[static_cast<std::size_t>(plan.lowpassChildIndex)];
                    }

                    if (plan.highpassIsBand) {
                        takeLeaf(plan.highpassChildIndex, highRe, highIm);
                    } else {
                        highRe = storage.reNodeOutput[static_cast<std::size_t>(plan.highpassChildIndex)];
                        highIm = storage.imNodeOutput[static_cast<std::size_t>(plan.highpassChildIndex)];
                    }
                }

                const auto internalIndex = static_cast<std::size_t>(plan.internalIndex);
                storage.reNodeOutput[internalIndex] =
                    storage.reNodes[internalIndex].processTick(lowRe, highRe);
                storage.imNodeOutput[internalIndex] =
                    storage.imNodes[internalIndex].processTick(lowIm, highIm);
            }
        }

        output[sample] = (storage.reNodeOutput[0] + storage.imNodeOutput[0]) * 0.5;
    }
}

void DualTreeSynthesisBank::reset() noexcept {
    for (auto& storage : channels_) {
        for (auto& node : storage.reNodes) {
            node.reset();
        }
        for (auto& node : storage.imNodes) {
            node.reset();
        }
        std::fill(storage.reNodeOutput.begin(), storage.reNodeOutput.end(), 0.0);
        std::fill(storage.imNodeOutput.begin(), storage.imNodeOutput.end(), 0.0);
        std::fill(storage.leafReadCursors.begin(), storage.leafReadCursors.end(), 0);
    }
}

} // namespace dtcwpt::detail
