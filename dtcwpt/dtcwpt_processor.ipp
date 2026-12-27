#include "dtcwpt_processor.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace dtcwpt {

namespace {

struct PreparedProcessorState {
    Topology topology;
    detail::DualTreeAnalysisBank mainBank;
    detail::DualTreeAnalysisBank sidechainBank;
    detail::DualTreeSynthesisBank synthesisBank;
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

    PreparedProcessorState candidate;
    candidate.topology = topology;
    const auto plan = detail::compileFilterBankPlan(topology);
    candidate.maxDelay = plan.latency;
    candidate.tailLength = plan.tailLength;
    const auto unit = std::size_t{1} << topology.minDepth();
    candidate.maxSamplesPerBand = static_cast<int>(
        (static_cast<std::size_t>(maxBlockSize) + unit - 1) / unit);

    candidate.mainBank.prepare(plan, maxBlockSize, channelNum);
    candidate.sidechainBank.prepare(plan, maxBlockSize, channelNum);
    candidate.synthesisBank.prepare(plan, channelNum);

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
    sidechainBankRunning_ = false;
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
    // Denormal values, such as an input decaying toward silence, make each arithmetic operation many
    // times slower: a 1e-310 input took about ten times longer per block than a normal-range input.
    // The guard also covers band callbacks and restores the caller's floating-point mode on return.
    const juce::ScopedNoDenormals noDenormals;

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

        if (directSidechain && !sidechainBankRunning_) {
            // Until its first block the sidechain bank holds only silence, so setting its decimation
            // phase here equals having analysed silence from stream position zero, without the cost.
            sidechainBank_.alignPhaseToStreamPosition(streamPos_);
            sidechainBankRunning_ = true;
        }
        if (sidechainBankRunning_) {
            // A block without a usable sidechain is analysed as silence. Freezing the bank instead
            // would hand the pre-gap signal back to the callback when the sidechain returns.
            for (int channel = 0; channel < channelNum_; ++channel) {
                const double* input = directSidechain
                    ? sidechain->getReadPointer(std::min(channel, sidechainChannels - 1)) + offset
                    : silenceBuffer_.data();
                sidechainBank_.processChannel(channel, input, chunk);
            }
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
    // A sidechain bank that is not running has processed nothing since prepareToPlay() or the last
    // reset(), so it is already in the reset state. Hosts may call reset() on the processing thread,
    // and clearing a bank takes time proportional to its node and band count.
    if (sidechainBankRunning_) {
        sidechainBank_.reset();
    }
    synthesisBank_.reset();
    streamPos_ = 0;
    sidechainBankRunning_ = false;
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

} // namespace dtcwpt
