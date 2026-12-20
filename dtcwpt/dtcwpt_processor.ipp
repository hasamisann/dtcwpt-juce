#include "dtcwpt_processor.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace dtcwpt {

namespace {

// computeTreePathMetrics handles per-branch delays while these checks guard the symmetric filter-pair invariant.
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

TreePathMetrics computeTreePathMetrics(const Topology& topology, bool imaginaryTree) {
    const auto nodes = topology.internalNodes();
    const auto bands = topology.bands();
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
        const auto& coefs = filterCoefficientsForBranch(node.branch, imaginaryTree);
        const int weight = int{1} << node.depth;

        auto propagateChild = [&](bool isLow) {
            const int childIndex = isLow ? node.lowChildIndex : node.highChildIndex;
            const bool isLeaf = isLow ? node.lowIsLeaf : node.highIsLeaf;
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

struct DerivedTopologyMetrics {
    int maxDelay = 0;
    int tailLength = 0;
    int maxSamplesPerBand = 0;
    std::vector<int> leafSubbandDelays;
};

DerivedTopologyMetrics computeDerivedMetrics(const Topology& topology, int maxBlockSize) {
    const auto bands = topology.bands();
    const std::size_t numBands = bands.size();
    const TreePathMetrics realMetrics = computeTreePathMetrics(topology, false);
    const TreePathMetrics imagMetrics = computeTreePathMetrics(topology, true);

    DerivedTopologyMetrics result;
    for (std::size_t band = 0; band < numBands; ++band) {
        result.maxDelay = std::max(result.maxDelay,
                                   std::max(realMetrics.pathDelays[band],
                                            imagMetrics.pathDelays[band]));
    }

    for (std::size_t band = 0; band < numBands; ++band) {
        const int rateFactor = int{1} << bands[band].depth;
        const int treeDelays[2] = {realMetrics.pathDelays[band], imagMetrics.pathDelays[band]};
        const TreePathMetrics* treeMetrics[2] = {&realMetrics, &imagMetrics};
        for (int tree = 0; tree < 2; ++tree) {
            const int bandDelaySamples =
                ((result.maxDelay - treeDelays[tree]) / rateFactor) * rateFactor;
            const int tail = treeMetrics[tree]->analysisEnds[band]
                + treeMetrics[tree]->synthesisEnds[band]
                + bandDelaySamples - result.maxDelay;
            result.tailLength = std::max(result.tailLength, tail);
        }
    }

    result.leafSubbandDelays.resize(numBands);
    for (std::size_t band = 0; band < numBands; ++band) {
        const int rateFactor = int{1} << bands[band].depth;
        result.leafSubbandDelays[band] = (result.maxDelay - realMetrics.pathDelays[band]) / rateFactor;
    }

    int minDepth = bands.front().depth;
    for (const auto& band : bands) {
        minDepth = std::min(minDepth, band.depth);
    }
    const auto unit = static_cast<std::size_t>(int{1} << minDepth);
    result.maxSamplesPerBand = static_cast<int>(
        (static_cast<std::size_t>(maxBlockSize) + unit - 1) / unit);
    return result;
}

struct PreparedProcessorState {
    Topology topology;
    DualTreeAnalysisBank mainBank;
    DualTreeAnalysisBank sidechainBank;
    DualTreeSynthesisBank synthesisBank;
    BandData cachedBandData;
    std::vector<double> silenceBuffer;
    std::vector<double> discardBuffer;
    int maxDelay = 0;
    int tailLength = 0;
    int maxSamplesPerBand = 0;
};

} // namespace

DTCWPTProcessor::DTCWPTProcessor() = default;

void DTCWPTProcessor::prepareToPlay(double sampleRate, int maxBlockSize,
                                    const Topology& topology, int channelNum) {
    if (!std::isfinite(sampleRate) || !(sampleRate > 0.0)) {
        throw std::invalid_argument("Sample rate must be finite and positive");
    }
    if (maxBlockSize <= 0) {
        throw std::invalid_argument("Block size must be positive");
    }
    if (channelNum <= 0) {
        throw std::invalid_argument("Channel count must be positive");
    }
    if (topology.empty()) {
        throw std::invalid_argument("Topology must not be empty");
    }

    PreparedProcessorState candidate;
    candidate.topology = topology;
    const DerivedTopologyMetrics metrics = computeDerivedMetrics(candidate.topology, maxBlockSize);
    candidate.maxDelay = metrics.maxDelay;
    candidate.tailLength = metrics.tailLength;
    candidate.maxSamplesPerBand = metrics.maxSamplesPerBand;

    candidate.mainBank.prepare(candidate.topology, maxBlockSize, channelNum,
                               std::span<const int>(metrics.leafSubbandDelays.data(),
                                                    metrics.leafSubbandDelays.size()));
    candidate.sidechainBank.prepare(candidate.topology, maxBlockSize, channelNum,
                                    std::span<const int>(metrics.leafSubbandDelays.data(),
                                                         metrics.leafSubbandDelays.size()));
    candidate.synthesisBank.prepare(candidate.topology, channelNum);

    candidate.silenceBuffer.assign(static_cast<std::size_t>(maxBlockSize), 0.0);
    candidate.discardBuffer.assign(static_cast<std::size_t>(maxBlockSize), 0.0);

    const auto numBands = static_cast<std::size_t>(candidate.topology.numBands());
    candidate.cachedBandData.bands.resize(static_cast<std::size_t>(channelNum));
    candidate.cachedBandData.sidechainBands.resize(static_cast<std::size_t>(channelNum));
    for (int channel = 0; channel < channelNum; ++channel) {
        candidate.cachedBandData.bands[static_cast<std::size_t>(channel)].resize(numBands);
        candidate.cachedBandData.sidechainBands[static_cast<std::size_t>(channel)].resize(numBands);
    }

    if (bandProcessor_) {
        bandProcessor_->prepare(sampleRate, candidate.maxSamplesPerBand,
                                candidate.topology.numBands(), channelNum);
    }

    sampleRate_ = sampleRate;
    maxBlockSize_ = maxBlockSize;
    channelNum_ = channelNum;
    topology_ = std::move(candidate.topology);
    mainBank_ = std::move(candidate.mainBank);
    sidechainBank_ = std::move(candidate.sidechainBank);
    synthesisBank_ = std::move(candidate.synthesisBank);
    cachedBandData_ = std::move(candidate.cachedBandData);
    silenceBuffer_ = std::move(candidate.silenceBuffer);
    discardBuffer_ = std::move(candidate.discardBuffer);
    maxDelay_ = candidate.maxDelay;
    tailLengthSamples_ = candidate.tailLength;
    maxSamplesPerBand_ = candidate.maxSamplesPerBand;
    streamPos_ = 0;
    scStreamPos_ = 0;
    prepared_ = true;

    if (bandProcessor_) {
        bandProcessor_->reset();
    }
}

void DTCWPTProcessor::setBandProcessor(std::unique_ptr<BandProcessor> processor) {
    if (processor == nullptr) {
        bandProcessor_ = std::move(processor);
        return;
    }
    if (prepared_) {
        processor->prepare(sampleRate_, maxSamplesPerBand_, topology_.numBands(), channelNum_);
        bandProcessor_ = std::move(processor);
        bandProcessor_->reset();
    } else {
        bandProcessor_ = std::move(processor);
    }
}

void DTCWPTProcessor::processBlock(juce::AudioBuffer<double>& buffer) noexcept {
    processBlockInternal(buffer, nullptr);
}

void DTCWPTProcessor::processBlock(juce::AudioBuffer<double>& buffer,
                                   const juce::AudioBuffer<double>* sidechain) noexcept {
    processBlockInternal(buffer, sidechain);
}

void DTCWPTProcessor::processBlockInternal(juce::AudioBuffer<double>& buffer,
                                           const juce::AudioBuffer<double>* sidechain) noexcept {
    const int numSamples = buffer.getNumSamples();
    if (!prepared_ || numSamples <= 0) {
        return;
    }
    const int hostChannels = std::min(buffer.getNumChannels(), channelNum_);
    const bool directSidechain = sidechain != nullptr
        && sidechain->getNumSamples() == numSamples
        && sidechain->getNumChannels() > 0;
    const int sidechainChannels = directSidechain ? sidechain->getNumChannels() : 0;

    const auto total = static_cast<std::size_t>(numSamples);
    const auto chunkLimit = static_cast<std::size_t>(maxBlockSize_);

    for (std::size_t offset = 0; offset < total; offset += chunkLimit) {
        const std::size_t chunk = std::min(chunkLimit, total - offset);

        for (int channel = 0; channel < channelNum_; ++channel) {
            const double* input = channel < hostChannels
                ? buffer.getReadPointer(channel) + offset
                : silenceBuffer_.data();
            mainBank_.processChannel(channel, input, chunk);
        }

        if (directSidechain) {
            if (scStreamPos_ != streamPos_) {
                sidechainBank_.alignPhaseToStreamPosition(streamPos_);
            }
            for (int channel = 0; channel < channelNum_; ++channel) {
                const int sourceChannel = std::min(channel, sidechainChannels - 1);
                const double* input = sidechain->getReadPointer(sourceChannel) + offset;
                sidechainBank_.processChannel(channel, input, chunk);
            }
            scStreamPos_ = streamPos_ + static_cast<std::uint64_t>(chunk);
        }

        cachedBandData_.inputStartSample = streamPos_;
        cachedBandData_.numInputSamples = chunk;
        const bool anyBandSamples = prepareBandData(directSidechain);
        if (bandProcessor_ && anyBandSamples) {
            try {
                bandProcessor_->processAllBands(cachedBandData_);
            } catch (...) {
                jassertfalse;
            }
        }

        for (int channel = 0; channel < channelNum_; ++channel) {
            double* output = channel < hostChannels
                ? buffer.getWritePointer(channel) + offset
                : discardBuffer_.data();
            synthesisBank_.processChannelAndAverage(channel, mainBank_, output, chunk, streamPos_);
        }

        streamPos_ += static_cast<std::uint64_t>(chunk);
    }
}

bool DTCWPTProcessor::prepareBandData(bool hasSidechain) noexcept {
    cachedBandData_.numChannels = channelNum_;
    cachedBandData_.numBands = topology_.numBands();
    cachedBandData_.hasSidechain = hasSidechain;
    cachedBandData_.descriptors = topology_.bands();

    bool anySamples = false;
    for (int channel = 0; channel < channelNum_; ++channel) {
        const auto c = static_cast<std::size_t>(channel);
        for (int band = 0; band < cachedBandData_.numBands; ++band) {
            const auto b = static_cast<std::size_t>(band);
            const std::size_t sampleCount = mainBank_.bandSampleCount(channel, band);
            auto& view = cachedBandData_.bands[c][b];
            view.re = mainBank_.realBandData(channel, band);
            view.im = mainBank_.imagBandData(channel, band);
            view.numSamples = sampleCount;
            anySamples = anySamples || sampleCount > 0;

            auto& sidechainView = cachedBandData_.sidechainBands[c][b];
            if (hasSidechain) {
                sidechainView.re = sidechainBank_.realBandData(channel, band);
                sidechainView.im = sidechainBank_.imagBandData(channel, band);
                sidechainView.numSamples = sidechainBank_.bandSampleCount(channel, band);
            } else {
                sidechainView = ChannelBandView{};
            }
        }
    }
    return anySamples;
}

void DTCWPTProcessor::reset() noexcept {
    if (!prepared_) {
        return;
    }
    mainBank_.reset();
    sidechainBank_.reset();
    synthesisBank_.reset();
    streamPos_ = 0;
    scStreamPos_ = 0;
    if (bandProcessor_) {
        bandProcessor_->reset();
    }
}

int DTCWPTProcessor::getLatency() const noexcept {
    return maxDelay_;
}

int DTCWPTProcessor::getTailLengthSamples() const noexcept {
    return tailLengthSamples_;
}

const Topology& DTCWPTProcessor::getTopology() const noexcept {
    return topology_;
}

std::vector<NormalizedFrequencyRange> DTCWPTProcessor::getDestinationFrequencyRanges() const {
    const auto bands = topology_.bands();
    std::vector<NormalizedFrequencyRange> ranges;
    ranges.reserve(bands.size());
    for (const auto& band : bands) {
        ranges.push_back(band.frequencyRange);
    }
    return ranges;
}

} // namespace dtcwpt
