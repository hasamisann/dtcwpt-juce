#include "../util/ReferenceAudio.h"
#include <random>
#include "../util/SignalLab.h"
#include "../util/SpecAssertions.h"
#include "../util/TopologyFixtures.h"

#include <dtcwpt/dtcwpt_band_processor.h>
#include <dtcwpt/dtcwpt_processor.h>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace dtcwpt_test;

namespace {

constexpr double kSampleRate = 48000.0;
constexpr int kPreparedBlockSize = 512;
constexpr double kReconstructionMseThresholdDb = -200.0;
constexpr double kImpulsePeakTolerance = 1.0e-10;
constexpr double kMaxAbsErrorTolerance = 1.0e-10;
constexpr double kTailZeroTolerance = 1.0e-13;
constexpr double kPreLatencySilenceTolerance = 1.0e-11;

struct TopologyCase {
    std::string name;
    TopologySpec config;
};

std::vector<TopologyCase> buildReconstructionTopologies() {
    std::vector<TopologyCase> cases;
    for (int depth : {1, 2, 3, 5, 8, 12}) {
        cases.push_back({"full packet depth " + std::to_string(depth),
                         dtcwpt::Topology::fullPacket(depth)});
    }
    for (int depth = 1; depth <= 12; ++depth) {
        cases.push_back({"octave band depth " + std::to_string(depth),
                         dtcwpt::Topology::octaveBand(depth)});
    }
    cases.push_back({"asymmetric mixed topology",
                     mixedDepthTopology()});
    for (unsigned int seed : {42U, 1337U, 2024U}) {
        const int maxDepth = seed == 42U ? 6 : (seed == 1337U ? 7 : 5);
        cases.push_back({"random mixed seed " + std::to_string(seed),
                         randomTopology(maxDepth, seed)});
    }
    return cases;
}

double maxAbsFinite(const std::vector<double>& samples) {
    double maximum = 0.0;
    for (double sample : samples) {
        if (!std::isfinite(sample)) {
            return std::numeric_limits<double>::infinity();
        }
        maximum = std::max(maximum, std::abs(sample));
    }
    return maximum;
}

std::vector<double> combinedSignalSequence(unsigned int seed, double startTone,
                                          double chirpStart, double chirpEnd, double dcValue,
                                          double nyquistAmplitude) {
    constexpr int segmentLength = 128;
    std::vector<double> sequence;
    auto append = [&](const std::vector<double>& segment) {
        sequence.insert(sequence.end(), segment.begin(), segment.end());
    };
    append(seededWhiteNoise(segmentLength, seed));
    append(multiToneSum(segmentLength, {startTone, startTone * 2.0 + 111.0, startTone * 3.5 + 777.0},
                        kSampleRate, 0.17, 0.0));
    append(exponentialChirp(segmentLength, chirpStart, chirpEnd, kSampleRate));
    append(constantDc(segmentLength, dcValue));
    append(nyquistAlternating(segmentLength, nyquistAmplitude));
    return sequence;
}

std::vector<double> paddedToProducedLength(const std::vector<double>& input,
                                           const std::vector<double>& output,
                                           int latency) {
    const std::size_t produced = output.size() > static_cast<std::size_t>(std::max(latency, 0))
        ? output.size() - static_cast<std::size_t>(latency) : 0;
    std::vector<double> padded = input;
    padded.resize(std::max(produced, padded.size()), 0.0);
    return padded;
}

void expectPreLatencySilence(const std::vector<std::vector<double>>& output,
                             int latency,
                             const juce::String& label) {
    const int limit = std::min(latency, output.empty() ? 0 : static_cast<int>(output.front().size()));
    for (std::size_t channel = 0; channel < output.size(); ++channel) {
        double maximum = 0.0;
        for (int index = 0; index < limit; ++index) {
            const double value = output[channel][static_cast<std::size_t>(index)];
            if (!std::isfinite(value)) {
                maximum = std::numeric_limits<double>::infinity();
                break;
            }
            maximum = std::max(maximum, std::abs(value));
        }
        expect(maximum < kPreLatencySilenceTolerance,
               label + ": channel " + juce::String(static_cast<int>(channel))
                   + " pre-latency silence max " + juce::String(maximum, 15));
    }
}

void expectImpulseChannel(const std::vector<double>& inputChannel,
                          const std::vector<double>& outputChannel,
                          int latency,
                          const std::vector<int>& impulseOffsets,
                          const juce::String& label) {
    for (int offset : impulseOffsets) {
        const int expectedIndex = offset + latency;
        expect(expectedIndex >= 0 && expectedIndex < static_cast<int>(outputChannel.size()),
               label + ": delayed impulse index in range");
        if (expectedIndex >= 0 && expectedIndex < static_cast<int>(outputChannel.size())) {
            expectWithinAbsoluteError(outputChannel[static_cast<std::size_t>(expectedIndex)],
                                      1.0, kImpulsePeakTolerance,
                                      label + ": delayed impulse value");
        }
    }
    if (impulseOffsets.size() == 1) {
        const PeakSample peak = peakIndexAndValue(outputChannel);
        expectEquals(peak.index, impulseOffsets.front() + latency,
                     label + ": peak index should equal offset + latency");
        expectWithinAbsoluteError(std::abs(peak.value), 1.0, kImpulsePeakTolerance,
                                  label + ": peak magnitude error");
    }
    const auto paddedInput = paddedToProducedLength(inputChannel, outputChannel, latency);
    const double mseDb = alignedMseDb(paddedInput, outputChannel, latency);
    expect(mseDb <= kReconstructionMseThresholdDb,
           label + ": impulse reconstruction MSE " + juce::String(mseDb, 3) + " dB");
    const double maxError = alignedMaxAbsError(paddedInput, outputChannel, latency);
    expect(maxError < kMaxAbsErrorTolerance,
           label + ": impulse reconstruction max error " + juce::String(maxError, 12));
}

void expectSignalChannel(const std::vector<double>& inputChannel,
                         const std::vector<double>& outputChannel,
                         int latency,
                         const juce::String& label) {
    const auto paddedInput = paddedToProducedLength(inputChannel, outputChannel, latency);
    const double mseDb = alignedMseDb(paddedInput, outputChannel, latency);
    expect(mseDb <= kReconstructionMseThresholdDb,
           label + ": reconstruction MSE " + juce::String(mseDb, 3) + " dB");
    const double maxError = alignedMaxAbsError(paddedInput, outputChannel, latency);
    expect(maxError < kMaxAbsErrorTolerance,
           label + ": reconstruction max error " + juce::String(maxError, 12));
}

std::vector<double> makeSignalChannel(int channelIndex) {
    if (channelIndex == 0) {
        return combinedSignalSequence(11U, 333.0, 120.0, 7000.0, 0.35, 0.5);
    }
    return combinedSignalSequence(999U, 750.0, 1900.0, 15000.0, -0.25, 0.4);
}

void verifyImpulseMode(dtcwpt::DTCWPTProcessor& processor, int channels, int latency,
                       const std::string& topologyName, const juce::String& modeName) {
    const std::vector<int> imp0{0};
    const std::vector<int> imp37{37};
    const std::vector<int> both{0, 37};
    const int extraSilent = latency + processor.getTailLengthSamples();

    if (channels == 1) {
        auto input = makeMultiChannelSignal(1, unitImpulse(101, 0));
        input[0][37] = 1.0;
        auto result = runStream(processor, input, {kPreparedBlockSize}, nullptr,
                                SidechainRouting::none, extraSilent);
        const juce::String label = juce::String(topologyName) + " mono two impulses " + modeName;
        expectPreLatencySilence(result.output, latency, label);
        expectImpulseChannel(input[0], result.output[0], latency, both, label);
    } else {
        auto input = zeroSignal(2, 101);
        input[0][0] = 1.0;
        input[1][37] = 1.0;
        auto result = runStream(processor, input, {kPreparedBlockSize}, nullptr,
                                SidechainRouting::none, extraSilent);
        expect(result.output.size() == 2, juce::String(topologyName) + ": stereo output channels");
        expectPreLatencySilence(result.output, latency,
                                juce::String(topologyName) + " stereo impulses " + modeName);
        expectImpulseChannel(input[0], result.output[0], latency, imp0,
                             juce::String(topologyName) + " stereo ch0 impulse " + modeName);
        expectImpulseChannel(input[1], result.output[1], latency, imp37,
                             juce::String(topologyName) + " stereo ch1 impulse " + modeName);
    }
}

void verifySignalMode(dtcwpt::DTCWPTProcessor& processor, int channels, int latency,
                      const std::string& topologyName, const juce::String& modeName) {
    const auto left = makeSignalChannel(0);
    const int extraSilent = latency + processor.getTailLengthSamples();
    if (channels == 1) {
        auto input = makeMultiChannelSignal(1, left);
        auto result = runStream(processor, input, {kPreparedBlockSize}, nullptr,
                                SidechainRouting::none, extraSilent);
        const juce::String label = juce::String(topologyName) + " mono signals " + modeName;
        expectPreLatencySilence(result.output, latency, label);
        expectSignalChannel(left, result.output[0], latency, label);
        return;
    }

    const auto right = makeSignalChannel(1);
    expect(left != right, juce::String(topologyName) + ": stereo input channels should differ");

    auto bleedInput = makeMultiChannelSignal(2, left);
    bleedInput[1].assign(left.size(), 0.0);
    auto bleedResult = runStream(processor, bleedInput, {kPreparedBlockSize}, nullptr,
                                 SidechainRouting::none, extraSilent);
    const juce::String bleedLabel = juce::String(topologyName) + " stereo left signal " + modeName;
    expectPreLatencySilence(bleedResult.output, latency, bleedLabel);
    expectSignalChannel(left, bleedResult.output[0], latency, bleedLabel);
    const double bleedMaximum = maxAbsFinite(bleedResult.output[1]);
    expect(bleedMaximum <= 1.0e-12,
           juce::String(topologyName) + ": zero cross-channel bleed, max " + juce::String(bleedMaximum, 12));

    auto stereoInput = MultiChannelSignal{left, right};
    auto stereoResult = runStream(processor, stereoInput, {kPreparedBlockSize}, nullptr,
                                  SidechainRouting::none, extraSilent);
    const juce::String stereoLabel = juce::String(topologyName) + " stereo signals " + modeName;
    expectPreLatencySilence(stereoResult.output, latency, stereoLabel);
    expectSignalChannel(left, stereoResult.output[0], latency, stereoLabel + " left");
    expectSignalChannel(right, stereoResult.output[1], latency, stereoLabel + " right");
    expect(maxAbsDifference(MultiChannelSignal{stereoResult.output[0]}, MultiChannelSignal{stereoResult.output[1]}) > 1.0e-3,
           juce::String(topologyName) + ": stereo output channels should differ");
}

void verifyTopologyReconstruction(const TopologyCase& topologyCase) {
    const bool extremeFullPacket = topologyCase.name == "full packet depth 12";
    for (int channels : {1, 2}) {
        for (bool identity : {false, true}) {
            if (extremeFullPacket && (channels != 1 || identity)) {
                continue;
            }
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, kPreparedBlockSize, topologyCase.config, channels);
            const int latency = processor.getLatency();
            expect(latency > 0, juce::String(topologyCase.name) + ": latency should be positive");

            if (identity) {
                processor.setBandProcessor(dtcwpt::makeLambdaProcessor([](int, double*, double*, size_t) {}));
            }
            processor.reset();
            const juce::String modeName = identity ? "identity" : "no processor";

            verifyImpulseMode(processor, channels, latency, topologyCase.name, modeName);
            processor.reset();
            verifySignalMode(processor, channels, latency, topologyCase.name, modeName);
        }
    }
}

int latencyFor(const TopologySpec& config, double sampleRate, int maxBlockSize,
               int channels) {
    dtcwpt::DTCWPTProcessor processor;
    processor.prepareToPlay(sampleRate, maxBlockSize, config, channels);
    return processor.getLatency();
}

int findLatency(const TopologySpec& config) {
    return latencyFor(config, kSampleRate, 64, 1);
}

void testReconstructionMseAcrossSampleRates() {
    struct RateTopology {
        std::string name;
        TopologySpec config;
    };
    const std::vector<RateTopology> topologies{
        {"full packet depth 3", dtcwpt::Topology::fullPacket(3)},
        {"octave band depth 6", dtcwpt::Topology::octaveBand(6)},
        {"asymmetric mixed topology", mixedDepthTopology()}
    };
    constexpr int inputSamples = 512;
    constexpr int blockSize = 64;
    for (double sampleRate : {44100.0, 48000.0, 96000.0}) {
        for (const auto& topology : topologies) {
            for (int channels : {1, 2}) {
                dtcwpt::DTCWPTProcessor processor;
                processor.prepareToPlay(sampleRate, blockSize, topology.config, channels);
                const int latency = processor.getLatency();
                const int tail = processor.getTailLengthSamples();
                MultiChannelSignal input(static_cast<std::size_t>(channels));
                for (int channel = 0; channel < channels; ++channel) {
                    const auto noise = seededWhiteNoise(inputSamples, 4101U + static_cast<unsigned int>(channel) * 17U);
                    const auto tone = singleSine(inputSamples, 333.0 + 111.0 * static_cast<double>(channel),
                                                 sampleRate, 0.25, 0.3 * static_cast<double>(channel));
                    auto& samples = input[static_cast<std::size_t>(channel)];
                    samples.resize(static_cast<std::size_t>(inputSamples), 0.0);
                    for (int index = 0; index < inputSamples; ++index) {
                        samples[static_cast<std::size_t>(index)] =
                            0.6 * noise[static_cast<std::size_t>(index)]
                            + tone[static_cast<std::size_t>(index)];
                    }
                }
                const auto result = runStream(processor, input, {37, blockSize}, nullptr,
                                              SidechainRouting::none, latency + tail);
                const juce::String label = juce::String(topology.name)
                    + " at " + juce::String(sampleRate, 1) + " Hz channels "
                    + juce::String(channels);
                expect(allSamplesFinite(result.output), label + ": output finite");
                expect(result.output.size() == static_cast<std::size_t>(channels),
                       label + ": output channel count");
                for (int channel = 0; channel < channels; ++channel) {
                    const auto c = static_cast<std::size_t>(channel);
                    expectSignalChannel(input[c], result.output[c], latency, label);
                }
            }
        }
    }
}

class FrequencyGain final : public dtcwpt::BandProcessor {
public:
    void prepare(double, int, int, int) override {}
    void reset() noexcept override {}
    void processAllBands(const dtcwpt::BandData& data) noexcept override {
        for (std::size_t i = 0; i < data.descriptors.size(); ++i) {
            auto& view = data.bands[0][i];
            const double gain = 1.0 - data.descriptors[i].frequencyRange().lo / 2.0;
            for (std::size_t n = 0; n < view.numSamples; ++n) {
                view.re[n] *= gain;
                view.im[n] *= gain;
            }
        }
    }
};

void verifyReferenceAudio(const TopologySpec& config, const std::array<double, 256>& reference) {
    std::mt19937 rng(1);
    std::vector<double> input(2048);
    for (auto& sample : input) {
        sample = static_cast<double>(rng()) / 2147483648.0 - 1.0;
    }
    dtcwpt::DTCWPTProcessor processor;
    processor.setBandProcessor(std::make_unique<FrequencyGain>());
    processor.prepareToPlay(48000.0, 256, config, 1);
    const auto result = runStream(processor, makeMultiChannelSignal(1, input), {256});
    double worst = 0.0;
    for (std::size_t i = 0; i < reference.size(); ++i) {
        const double actual = result.output.at(0).at(i + static_cast<std::size_t>(result.latency));
        expect(std::isfinite(actual), "weighted output is finite");
        worst = std::max(worst, std::abs(actual - reference[i]));
    }
    requireActiveUnitTest()->logMessage("Maximum weighted output error " + juce::String(worst, 16));
    expect(worst <= 1.0e-9, "maximum weighted output error " + juce::String(worst, 16));
}

void testTailContractForTopology(const TopologyCase& topologyCase) {
    const auto bands = topologyCase.config.bands();
    std::size_t deepestIndex = 0;
    std::size_t deepestLength = 0;
    for (std::size_t index = 0; index < bands.size(); ++index) {
        if (bands[index].depth > deepestLength) {
            deepestLength = bands[index].depth;
            deepestIndex = index;
        }
    }
    const int zeroedBand = static_cast<int>(deepestIndex);

    dtcwpt::DTCWPTProcessor processor;
    processor.setBandProcessor(dtcwpt::makeLambdaProcessor(
        [zeroedBand](int bandIndex, double* re, double* im, size_t numSamples) {
            if (bandIndex == zeroedBand) {
                std::fill(re, re + numSamples, 0.0);
                std::fill(im, im + numSamples, 0.0);
            }
        }));
    processor.prepareToPlay(kSampleRate, kPreparedBlockSize, topologyCase.config, 1);

    const int latency = processor.getLatency();
    const int tail = processor.getTailLengthSamples();
    expect(tail > 0, juce::String(topologyCase.name) + ": tail length should be positive after prepare");
    expect(latency > 0, juce::String(topologyCase.name) + ": latency should be positive");

    auto input = makeMultiChannelSignal(1, std::vector<double>{1.0});
    const int extraSilent = latency + tail + 64;
    auto result = runStream(processor, input, {kPreparedBlockSize}, nullptr,
                            SidechainRouting::none, extraSilent);

    const auto& output = result.output[0];
    const int lastAllowed = latency + tail;
    expect(allSamplesFinite(output), juce::String(topologyCase.name) + ": tail output finite");
    for (int index = lastAllowed + 1; index < static_cast<int>(output.size()); ++index) {
        const double value = output[static_cast<std::size_t>(index)];
        if (!std::isfinite(value)) {
            expect(false, juce::String(topologyCase.name) + ": non-finite sample in tail at sample "
                              + juce::String(index));
            break;
        }
        if (std::abs(value) > kTailZeroTolerance) {
            expect(false, juce::String(topologyCase.name)
                          + ": response exceeds latency + tail at sample " + juce::String(index));
            break;
        }
    }
    int lastSignificant = -1;
    for (int index = 0; index < static_cast<int>(output.size()); ++index) {
        const double value = output[static_cast<std::size_t>(index)];
        if (!std::isfinite(value)) {
            expect(false, juce::String(topologyCase.name) + ": non-finite sample at sample "
                              + juce::String(index));
            break;
        }
        if (std::abs(value) > kTailZeroTolerance) {
            lastSignificant = index;
        }
    }
    expect(lastSignificant <= lastAllowed,
           juce::String(topologyCase.name) + ": last non-zero sample within latency + tail");
    expect(lastSignificant > latency,
           juce::String(topologyCase.name) + ": zeroing a band should expose ring-out beyond latency");
}

int quadratureRotationRingOut(const TopologySpec& topology, int rotatedBand, int impulseOffset) {
    dtcwpt::DTCWPTProcessor processor;
    processor.setBandProcessor(dtcwpt::makeLambdaProcessor(
        [rotatedBand](int bandIndex, double* re, double* im, size_t numSamples) {
            if (bandIndex != rotatedBand) {
                return;
            }
            for (size_t index = 0; index < numSamples; ++index) {
                const double real = re[index];
                re[index] = -im[index];
                im[index] = real;
            }
        }));
    processor.prepareToPlay(kSampleRate, kPreparedBlockSize, topology, 1);

    const int latency = processor.getLatency();
    const int tail = processor.getTailLengthSamples();
    auto input = makeMultiChannelSignal(1, unitImpulse(impulseOffset + 1, impulseOffset));
    auto result = runStream(processor, input, {kPreparedBlockSize}, nullptr,
                            SidechainRouting::none, latency + tail + 64);

    const auto& output = result.output[0];
    int lastSignificant = -1;
    for (int index = 0; index < static_cast<int>(output.size()); ++index) {
        if (!(std::abs(output[static_cast<std::size_t>(index)]) <= kTailZeroTolerance)) {
            lastSignificant = index;
        }
    }
    return lastSignificant - impulseOffset;
}

void testTailCoversQuadratureRotation() {
    const std::vector<TopologyCase> cases{
        {"full packet depth 1", dtcwpt::Topology::fullPacket(1)},
        {"full packet depth 3", dtcwpt::Topology::fullPacket(3)},
        {"octave band depth 4", dtcwpt::Topology::octaveBand(4)},
        {"asymmetric mixed topology", mixedDepthTopology()}
    };
    for (const auto& topologyCase : cases) {
        dtcwpt::DTCWPTProcessor probe;
        probe.prepareToPlay(kSampleRate, kPreparedBlockSize, topologyCase.config, 1);
        const int bound = probe.getLatency() + probe.getTailLengthSamples();
        const int offsets = std::min(1 << topologyCase.config.maxDepth(), 8);

        int worst = -1;
        for (int band = 0; band < topologyCase.config.numBands(); ++band) {
            for (int offset = 0; offset < offsets; ++offset) {
                worst = std::max(worst, quadratureRotationRingOut(topologyCase.config, band, offset));
            }
        }
        expect(worst <= bound,
               juce::String(topologyCase.name) + ": rotated-band ring-out " + juce::String(worst)
                   + " stays within latency + tail " + juce::String(bound));
        expect(worst > probe.getLatency(),
               juce::String(topologyCase.name) + ": rotating a band exposes ring-out beyond latency");
    }

    dtcwpt::DTCWPTProcessor twoBand;
    twoBand.prepareToPlay(kSampleRate, kPreparedBlockSize, dtcwpt::Topology::fullPacket(1), 1);
    int twoBandWorst = -1;
    for (int band = 0; band < 2; ++band) {
        for (int offset = 0; offset < 2; ++offset) {
            twoBandWorst = std::max(twoBandWorst,
                                    quadratureRotationRingOut(dtcwpt::Topology::fullPacket(1), band, offset));
        }
    }
    expectEquals(twoBandWorst, twoBand.getLatency() + twoBand.getTailLengthSamples(),
                 "two-band rotated ring-out reaches latency + tail exactly");
}

void testTailLengthReferenceBounds() {
    struct TailReferenceCase {
        std::string name;
        TopologySpec config;
        int expectedLatency;
        int expectedTail;
    };
    const std::vector<TailReferenceCase> cases{
        {"full packet depth 1", dtcwpt::Topology::fullPacket(1), 8, 8},
        {"full packet depth 3", dtcwpt::Topology::fullPacket(3), 86, 86},
        {"octave band depth 8", dtcwpt::Topology::octaveBand(8), 3310, 3310},
        {"octave band depth 12", dtcwpt::Topology::octaveBand(12), 53230, 53230},
        {"asymmetric mixed topology", mixedDepthTopology(), 398, 398}
    };
    for (const auto& reference : cases) {
        dtcwpt::DTCWPTProcessor processor;
        processor.prepareToPlay(kSampleRate, 64, reference.config, 1);
        expectEquals(processor.getLatency(), reference.expectedLatency,
                     reference.name + ": latency reference value");
        expectEquals(processor.getTailLengthSamples(), reference.expectedTail,
                     reference.name + ": tail length reference value");
        expect(processor.getTailLengthSamples() >= 4,
               reference.name + ": tail covers measured impulse support");
        expect(processor.getTailLengthSamples() <= reference.expectedTail,
               reference.name + ": tail length upper bound");
    }
}

void testSignalLabErrorMetrics() {
    const double nanValue = std::numeric_limits<double>::quiet_NaN();
    const double infValue = std::numeric_limits<double>::infinity();
    const MultiChannelSignal clean1{{0.0, 0.0, 0.0}};
    expect(std::isinf(maxAbsDifference(MultiChannelSignal{}, clean1)),
           "empty first signal gives infinite difference");
    expect(std::isinf(maxAbsDifference(clean1, MultiChannelSignal{})),
           "empty second signal gives infinite difference");
    expect(std::isinf(maxAbsDifference(MultiChannelSignal{{0.0, 0.0}}, MultiChannelSignal{{0.0}})),
           "mismatched sample counts give infinite difference");
    expect(std::isinf(maxAbsDifference(MultiChannelSignal{{0.0, 0.0}, {0.0, 0.0}}, clean1)),
           "mismatched channel counts give infinite difference");
    expect(std::isinf(maxAbsDifference(MultiChannelSignal{{nanValue}}, MultiChannelSignal{{0.0}})),
           "NaN in first signal gives infinite difference");
    expect(std::isinf(maxAbsDifference(MultiChannelSignal{{0.0}}, MultiChannelSignal{{infValue}})),
           "Inf in second signal gives infinite difference");
    expect(std::isinf(maxAbsDifference(MultiChannelSignal{{0.0}}, MultiChannelSignal{{0.0}})) == false,
           "finite identical signals have finite difference");

    const std::vector<double> input{1.0, 2.0, 3.0};
    const std::vector<double> output{0.0, 1.0, 2.0, 3.0};
    expect(std::isinf(alignedMaxAbsError(input, output, 1)) == false,
           "finite aligned max error stays finite");
    expect(std::isinf(alignedMaxAbsError(input, output, 5)),
           "too-short output gives infinite aligned max error");
    expect(std::isinf(alignedMaxAbsError({}, output, 0)),
           "empty input gives infinite aligned max error");
    std::vector<double> nanInput = input;
    nanInput[1] = nanValue;
    expect(std::isinf(alignedMaxAbsError(nanInput, output, 1)),
           "NaN input gives infinite aligned max error");
    std::vector<double> infOutput = output;
    infOutput[3] = infValue;
    expect(std::isinf(alignedMaxAbsError(input, infOutput, 1)),
           "Inf output gives infinite aligned max error");
    expect(std::isinf(alignedMseDb(nanInput, output, 1)),
           "NaN input gives infinite aligned MSE");
    expect(std::isinf(alignedMseDb(input, infOutput, 1)),
           "Inf output gives infinite aligned MSE");
    expect(std::isinf(alignedMseDb(input, output, 5)),
           "too-short output gives infinite aligned MSE");
    expect(std::isinf(alignedMseDb({}, output, 0)),
           "empty input gives infinite aligned MSE");
    expect(std::isinf(rmsInRange(std::vector<double>{0.0, nanValue, 0.0}, 0, 3)),
           "NaN range gives infinite RMS");

    dtcwpt::DTCWPTProcessor processor;
    processor.prepareToPlay(kSampleRate, 64, dtcwpt::Topology{}, 1);
    const auto signal = makeMultiChannelSignal(1, std::vector<double>(16, 0.0));
    bool threwInvalidArgument = false;
    try {
        runStream(processor, signal, {0, -1, 0});
    } catch (const std::invalid_argument&) {
        threwInvalidArgument = true;
    } catch (...) {
    }
    expect(threwInvalidArgument, "runStream rejects block patterns without positive lengths");
}

void testLatencyValuesAndInvariance() {
    dtcwpt::DTCWPTProcessor unprepared;
    expectEquals(unprepared.getTailLengthSamples(), 0, "fresh processor tail length");

    const auto depthOne = dtcwpt::Topology{};
    expectEquals(findLatency(depthOne), 8, "depth-1 full packet filter-path latency");

    const auto octaveSix = dtcwpt::Topology::octaveBand(6);
    expectEquals(findLatency(octaveSix), 814, "6-stage octave band filter-path latency");

    const auto octaveTwelve = dtcwpt::Topology::octaveBand(12);
    expectEquals(findLatency(octaveTwelve), 53230, "12-stage octave band filter-path latency");

    const auto fullEight = dtcwpt::Topology::fullPacket(8);
    expectEquals(findLatency(fullEight), 3310, "depth-8 full packet filter-path latency");
    expectEquals(findLatency(dtcwpt::Topology::fullPacket(12)), 53230,
                 "depth-12 full packet filter-path latency");

    const auto asymmetric = mixedDepthTopology();
    const int reference = findLatency(asymmetric);
    for (double sampleRate : {44100.0, 96000.0}) {
        expectEquals(latencyFor(asymmetric, sampleRate, 64, 1), reference,
                     "latency invariant to sample rate");
    }
    for (int blockSize : {1, 7, 512, 4096}) {
        expectEquals(latencyFor(asymmetric, kSampleRate, blockSize, 1), reference,
                     "latency invariant to max block size");
    }
    expectEquals(latencyFor(asymmetric, kSampleRate, 64, 2), reference,
                 "latency invariant to channel count");

}

class InertUnitTest : public juce::UnitTest {
public:
    InertUnitTest()
        : juce::UnitTest("InertUnitTest") {
    }

    void runTest() override {
    }
};

void testScopedActiveUnitTestRestoresPreviousTest(juce::UnitTest& outerTest) {
    InertUnitTest innerTest;
    juce::UnitTest* activeInsideScope = nullptr;
    {
        const dtcwpt_test::ScopedActiveUnitTest innerScope(innerTest);
        activeInsideScope = requireActiveUnitTest();
    }
    juce::UnitTest* const activeAfterScope = requireActiveUnitTest();
    outerTest.expect(activeInsideScope == &innerTest, "the scoped test is active inside the scope");
    outerTest.expect(activeAfterScope == &outerTest, "the previous test is active again after the scope");
}

}

class CoreReconstructionAndLatencyTests : public juce::UnitTest {
public:
    CoreReconstructionAndLatencyTests()
        : juce::UnitTest("CoreReconstructionAndLatencyTests") {
    }

    void runTest() override {
        const dtcwpt_test::ScopedActiveUnitTest activeUnitTestScope(*this);
        beginTest("ScopedActiveUnitTest routes the free assertions to its test and restores the previous test");
        testScopedActiveUnitTestRestoresPreviousTest(*this);

        beginTest("SignalLab error metrics reject NaN, Inf, empty and mismatched inputs");
        testSignalLabErrorMetrics();

        beginTest("Impulse and deterministic signals reconstruct delayed by latency across topology families");
        {
            const auto cases = buildReconstructionTopologies();
            for (const auto& topologyCase : cases) {
                expect(isCompleteDyadicPartition(bandDepths(topologyCase.config), 12),
                       juce::String(topologyCase.name) + ": fixture valid");
                verifyTopologyReconstruction(topologyCase);
            }
        }

        beginTest("Full delayed reconstruction MSE stays below -200 dB at 44.1, 48 and 96 kHz");
        testReconstructionMseAcrossSampleRates();

        beginTest("SPEC-204 Frequency-weighted audio matches reference samples");
        verifyReferenceAudio(TopologySpec::fullPacket(3), fullPacket3Reference);
        verifyReferenceAudio(mixedDepthTopology(), mixedReference);
        verifyReferenceAudio(TopologySpec::octaveBand(6), octaveBand6Reference);

        beginTest("getLatency is invariant to runtime settings");
        testLatencyValuesAndInvariance();

        beginTest("getTailLengthSamples has tight reference values and bounds ring-out");
        testTailLengthReferenceBounds();
        testTailContractForTopology({"full packet depth 3", dtcwpt::Topology::fullPacket(3)});
        testTailContractForTopology({"octave band depth 3", dtcwpt::Topology::octaveBand(3)});
        testTailContractForTopology({"octave band depth 6", dtcwpt::Topology::octaveBand(6)});
        testTailContractForTopology({"asymmetric mixed topology", mixedDepthTopology()});

        beginTest("getTailLengthSamples bounds ring-out when a band callback mixes real and imaginary parts");
        testTailCoversQuadratureRotation();
    }
};

static CoreReconstructionAndLatencyTests coreReconstructionAndLatencyTests;
