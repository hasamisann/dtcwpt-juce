#include "../util/SignalLab.h"
#include "../util/SpecAssertions.h"
#include "../util/TopologyFixtures.h"

#include <dtcwpt/dtcwpt_band_processor.h>
#include <dtcwpt/dtcwpt_delay_buffer.h>
#include <dtcwpt/dtcwpt_processor.h>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <random>
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace dtcwpt_test;

namespace {

constexpr double kSampleRate = 48000.0;

class RotatingGainBandProcessor : public dtcwpt::BandProcessor {
public:
    void prepare(double, int, int numBands, int numChannels) override {
        numBands_ = numBands;
        numChannels_ = numChannels;
        const std::size_t count = static_cast<std::size_t>(numChannels * numBands);
        gains_.assign(count, 1.0);
        cosines_.assign(count, 1.0);
        sines_.assign(count, 0.0);
        for (int channel = 0; channel < numChannels; ++channel) {
            for (int band = 0; band < numBands; ++band) {
                const std::size_t index = static_cast<std::size_t>(channel * numBands + band);
                gains_[index] = 0.5 + 0.15 * static_cast<double>(channel) + 0.03 * static_cast<double>(band);
                const double angle = 0.07 * static_cast<double>(band + 1) + 0.11 * static_cast<double>(channel);
                cosines_[index] = std::cos(angle);
                sines_[index] = std::sin(angle);
            }
        }
    }

    void reset() noexcept override {
    }

    void processAllBands(const dtcwpt::BandData& data) override {
        for (int channel = 0; channel < data.numChannels; ++channel) {
            for (int band = 0; band < data.numBands; ++band) {
                const std::size_t index = static_cast<std::size_t>(channel * numBands_ + band);
                const double gain = gains_[index];
                const double cosine = cosines_[index];
                const double sine = sines_[index];
                auto& view = data.bands[static_cast<std::size_t>(channel)][static_cast<std::size_t>(band)];
                for (std::size_t sample = 0; sample < view.numSamples; ++sample) {
                    const double re = view.re[sample];
                    const double im = view.im[sample];
                    view.re[sample] = gain * (cosine * re - sine * im);
                    view.im[sample] = gain * (sine * re + cosine * im);
                }
            }
        }
        (void) numChannels_;
    }

private:
    int numBands_ = 0;
    int numChannels_ = 0;
    std::vector<double> gains_;
    std::vector<double> cosines_;
    std::vector<double> sines_;
};

MultiChannelSignal makeNonStationaryStereo(int totalSamples) {
    auto leftNoise = seededWhiteNoise(totalSamples, 77U);
    auto rightNoise = seededWhiteNoise(totalSamples, 181U);
    auto leftChirp = exponentialChirp(totalSamples, 120.0, 7000.0, kSampleRate, 0.3);
    auto rightChirp = exponentialChirp(totalSamples, 400.0, 11000.0, kSampleRate, 0.25);
    auto leftTone = multiToneSum(totalSamples, {440.0, 1320.0}, kSampleRate, 0.12, 0.1);
    auto rightTone = multiToneSum(totalSamples, {610.0, 2030.0}, kSampleRate, 0.15, 0.4);

    MultiChannelSignal signal(2, std::vector<double>(static_cast<std::size_t>(totalSamples), 0.0));
    for (int index = 0; index < totalSamples; ++index) {
        const double position = static_cast<double>(index) / static_cast<double>(totalSamples);
        const double leftEnvelope = 0.35 + 0.65 * std::sin(3.14159265358979323846 * position);
        const double rightEnvelope = 0.8 - 0.5 * std::cos(2.0 * 3.14159265358979323846 * position);
        const std::size_t sampleIndex = static_cast<std::size_t>(index);
        signal[0][sampleIndex] = leftEnvelope * (0.5 * leftNoise[sampleIndex] + leftChirp[sampleIndex] + leftTone[sampleIndex]);
        signal[1][sampleIndex] = rightEnvelope * (0.5 * rightNoise[sampleIndex] + rightChirp[sampleIndex] + rightTone[sampleIndex]);
    }
    return signal;
}

StreamRunResult runWithPattern(const TopologySpec& config,
                               int preparedMaxBlockSize,
                               const MultiChannelSignal& input,
                               const std::vector<int>& pattern,
                               bool withBandProcessor,
                               int extraSilentSamples = 0) {
    dtcwpt::DTCWPTProcessor processor;
    if (withBandProcessor) {
        processor.setBandProcessor(std::make_unique<RotatingGainBandProcessor>());
    }
    processor.prepareToPlay(kSampleRate, preparedMaxBlockSize, config, 2);
    return runStream(processor, input, pattern, nullptr,
                     SidechainRouting::none, extraSilentSamples);
}

std::vector<int> makeRandomPattern(unsigned int seed, int length, int maxBlockSize) {
    std::mt19937 generator(seed);
    std::uniform_int_distribution<int> distribution(1, maxBlockSize + 2);
    std::vector<int> pattern;
    pattern.reserve(static_cast<std::size_t>(length));
    for (int index = 0; index < length; ++index) {
        pattern.push_back(distribution(generator));
    }
    return pattern;
}

struct CallbackRecord {
    std::uint64_t inputStartSample = 0;
    std::size_t numInputSamples = 0;
    std::vector<std::size_t> bandSamples;
};

class CadenceRecordingBandProcessor : public dtcwpt::BandProcessor {
public:
    void prepare(double, int maxSamplesPerBand, int numBands, int numChannels) override {
        preparedMaxSamplesPerBand = maxSamplesPerBand;
        preparedNumBands = numBands;
        preparedNumChannels = numChannels;
    }

    void reset() noexcept override {
        records.clear();
        zeroTotalCalls = 0;
        boundsViolations = 0;
        channelCountMismatches = 0;
        dimensionMismatches = 0;
    }

    void processAllBands(const dtcwpt::BandData& data) override {
        ++callCount;
        if (data.numChannels != preparedNumChannels || data.numBands != preparedNumBands) {
            ++dimensionMismatches;
        }
        CallbackRecord record;
        record.inputStartSample = data.inputStartSample;
        record.numInputSamples = data.numInputSamples;
        record.bandSamples.assign(static_cast<std::size_t>(data.numBands), 0);
        std::size_t totalSamples = 0;
        for (int band = 0; band < data.numBands; ++band) {
            const std::size_t firstCount = data.numChannels > 0
                ? data.bands[0][static_cast<std::size_t>(band)].numSamples : 0;
            record.bandSamples[static_cast<std::size_t>(band)] = firstCount;
            for (int channel = 0; channel < data.numChannels; ++channel) {
                const auto& view = data.bands[static_cast<std::size_t>(channel)][static_cast<std::size_t>(band)];
                totalSamples += view.numSamples;
                if (view.numSamples > static_cast<std::size_t>(preparedMaxSamplesPerBand)) {
                    ++boundsViolations;
                }
                if (view.numSamples != firstCount) {
                    ++channelCountMismatches;
                }
            }
        }
        if (totalSamples == 0) {
            ++zeroTotalCalls;
        }
        records.push_back(std::move(record));
    }

    int preparedMaxSamplesPerBand = 0;
    int preparedNumBands = 0;
    int preparedNumChannels = 0;
    int callCount = 0;
    int zeroTotalCalls = 0;
    int boundsViolations = 0;
    int channelCountMismatches = 0;
    int dimensionMismatches = 0;
    std::vector<CallbackRecord> records;
};

void expectStreamingCadenceInvariants(const CadenceRecordingBandProcessor& recorded,
                                      std::span<const dtcwpt::BandDescriptor> bands,
                                      int maxBlockSize,
                                      std::uint64_t totalSamples,
                                      const juce::String& label) {
    expect(!recorded.records.empty(), label + ": callbacks occurred");
    if (recorded.records.empty()) {
        return;
    }
    expectEquals(recorded.records.front().inputStartSample, std::uint64_t{0},
                 label + ": first callback inputStartSample starts at zero");
    std::uint64_t previousEnd = 0;
    for (const auto& record : recorded.records) {
        const std::uint64_t start = record.inputStartSample;
        expect(record.numInputSamples > 0
                   && record.numInputSamples <= static_cast<std::size_t>(maxBlockSize),
               label + ": raw callback input chunk positive and bounded by maxBlockSize");
        expect(start >= previousEnd,
               label + ": callback inputStartSample does not overlap previous callback");
        const std::uint64_t end = start + static_cast<std::uint64_t>(record.numInputSamples);
        expect(end <= totalSamples,
               label + ": callback input interval stays within total stream");
        expectEquals(record.bandSamples.size(), bands.size(),
                     label + ": callback band count matches topology");
        for (std::size_t band = 0; band < record.bandSamples.size() && band < bands.size(); ++band) {
            const std::uint64_t stride = std::uint64_t{1} << bands[band].depth;
            const std::uint64_t firstCeil = (start + stride - 1) / stride;
            const std::uint64_t endCeil = (end + stride - 1) / stride;
            const std::uint64_t expectedBandSamples = endCeil - firstCeil;
            expectEquals(record.bandSamples[band], static_cast<std::size_t>(expectedBandSamples),
                         label + ": bandSamples matches ceil arrival formula for band "
                             + juce::String(static_cast<int>(band)));
            const std::uint64_t gapStartCeil = (previousEnd + stride - 1) / stride;
            const std::uint64_t gapEndCeil = start >= previousEnd
                ? (start + stride - 1) / stride : gapStartCeil;
            expectEquals(gapEndCeil - gapStartCeil, std::uint64_t{0},
                         label + ": skipped gap has zero arrivals for band "
                             + juce::String(static_cast<int>(band)));
            expect(record.bandSamples[band] <= static_cast<std::size_t>(recorded.preparedMaxSamplesPerBand),
                   label + ": bandSamples within prepared maximum");
        }
        previousEnd = end;
    }
    for (std::size_t band = 0; band < bands.size(); ++band) {
        const std::uint64_t stride = std::uint64_t{1} << bands[band].depth;
        const std::uint64_t trailingStartCeil = (previousEnd + stride - 1) / stride;
        const std::uint64_t trailingEndCeil = (totalSamples + stride - 1) / stride;
        expectEquals(trailingEndCeil - trailingStartCeil, std::uint64_t{0},
                     label + ": trailing span has zero arrivals for band "
                         + juce::String(static_cast<int>(band)));
    }
}

void testBlockPartitionInvariance() {
    struct PartitionTopology {
        std::string name;
        TopologySpec config;
    };
    const std::vector<PartitionTopology> topologies{
        {"full packet depth 3", dtcwpt::Topology::fullPacket(3)},
        {"full packet depth 5", dtcwpt::Topology::fullPacket(5)},
        {"octave band depth 8", dtcwpt::Topology::octaveBand(8)},
        {"asymmetric mixed topology", mixedDepthTopology()},
        {"random mixed seed 1337", randomTopology(7, 1337U)}
    };

    bool observedBandProcessorDifference = false;
    for (const auto& topology : topologies) {
        dtcwpt::DTCWPTProcessor probe;
        probe.prepareToPlay(kSampleRate, 64, topology.config, 2);
        const int latency = probe.getLatency();
        const int tail = probe.getTailLengthSamples();
        const int signalSamples = 2 * latency + 512;
        const auto input = makeNonStationaryStereo(signalSamples);
        expect(input[0] != input[1], topology.name + ": non-stationary stereo channels differ");
        expect(signalSamples >= 2 * latency + 512,
               topology.name + ": signal length covers latency and margin");

        for (int maxBlockSize : {63, 64, 65}) {
            const std::vector<std::vector<int>> patterns{
                {1},
                {7},
                {19},
                {maxBlockSize},
                {63, 64, 65},
                {0, 1, 3, 17, 64, 0, 129, 512},
                {maxBlockSize + 1, 300, 1024, 2, 257},
                makeRandomPattern(900U + static_cast<unsigned int>(maxBlockSize), 17, maxBlockSize)
            };

            for (bool withBandProcessor : {false, true}) {
                const juce::String modeName = juce::String(topology.name) + (withBandProcessor
                    ? " rotating gain maxBlock " : " passthrough maxBlock ")
                    + juce::String(maxBlockSize);
                const auto reference = runWithPattern(topology.config, maxBlockSize, input,
                                                      {maxBlockSize}, withBandProcessor, tail).output;
                expect(allSamplesFinite(reference), modeName + ": reference output finite");

                for (std::size_t patternIndex = 0; patternIndex < patterns.size(); ++patternIndex) {
                    const auto& pattern = patterns[patternIndex];
                    const auto result = runWithPattern(topology.config, maxBlockSize, input,
                                                       pattern, withBandProcessor, tail);
                    const auto& output = result.output;
                    expect(allSamplesFinite(output), modeName + ": partition output finite");
                    const double difference = maxAbsDifference(reference, output);
                    expect(difference <= 1.0e-12,
                           modeName + ": partition " + juce::String(static_cast<int>(patternIndex))
                               + " max difference " + juce::String(difference, 15));
                    if (pattern == std::vector<int>{0, 1, 3, 17, 64, 0, 129, 512}) {
                        expect(result.zeroBlockCalls > 0,
                               modeName + ": zero-length pattern blocks invoked processBlock");
                    }
                }

                if (!withBandProcessor && maxBlockSize == 64 && topology.name == "full packet depth 3") {
                    const auto rotated = runWithPattern(topology.config, maxBlockSize, input,
                                                        {maxBlockSize}, true, tail).output;
                    observedBandProcessorDifference =
                        maxAbsDifference(reference, rotated) > 1.0e-4;
                }
            }
        }
    }
    expect(observedBandProcessorDifference,
           "non-trivial band processor changes reconstructed output");
}

void testBandProcessorInvocationCadence() {
    const auto depthThree = TopologySpec::fullPacket(3);
    constexpr int maxBlockSize = 64;
    const int alignedTotal = 280;
    const std::vector<int> alignedPattern{64, 16, 72, 128};

    {
        dtcwpt::DTCWPTProcessor processor;
        auto recorder = std::make_unique<CadenceRecordingBandProcessor>();
        auto* recorded = recorder.get();
        processor.setBandProcessor(std::move(recorder));
        processor.prepareToPlay(kSampleRate, maxBlockSize, depthThree, 2);

        expectEquals(recorded->preparedMaxSamplesPerBand, 8,
                     "depth-3 full packet max samples per band");
        expectEquals(recorded->preparedNumBands, 8, "prepared band count");
        expectEquals(recorded->preparedNumChannels, 2, "prepared channel count");

        auto input = makeMultiChannelSignal(2, seededWhiteNoise(alignedTotal, 9U));
        runStream(processor, input, alignedPattern);

        expect(recorded->zeroTotalCalls == 0, "no callback with zero total subband samples");
        expect(recorded->boundsViolations == 0, "all band views within maxSamplesPerBand");
        expect(recorded->channelCountMismatches == 0, "all channels have identical per-band sample counts");
        expect(recorded->dimensionMismatches == 0, "BandData dimensions match prepare");
        expectStreamingCadenceInvariants(*recorded, depthThree.bands(), maxBlockSize,
                                         static_cast<std::uint64_t>(alignedTotal),
                                         "aligned cadence");

        processor.reset();
        expect(recorded->records.empty(), "reset clears recorder state");
        auto resetInput = makeMultiChannelSignal(2, seededWhiteNoise(32, 15U));
        runStream(processor, resetInput, {64});
        expectEquals(static_cast<int>(recorded->records.size()), 1, "single callback after reset");
        if (!recorded->records.empty()) {
            expectEquals(static_cast<int>(recorded->records.front().inputStartSample), 0,
                         "inputStartSample restarts at zero after reset");
            expectEquals(static_cast<int>(recorded->records.front().numInputSamples), 32,
                         "numInputSamples after reset matches chunk");
        }
    }

    {
        const std::vector<int> irregularPattern{0, 1, 3, 17, 64, 0, 128, 512};
        const int total = 300;
        dtcwpt::DTCWPTProcessor processor;
        auto recorder = std::make_unique<CadenceRecordingBandProcessor>();
        auto* recorded = recorder.get();
        processor.setBandProcessor(std::move(recorder));
        processor.prepareToPlay(kSampleRate, maxBlockSize, depthThree, 2);

        auto input = makeMultiChannelSignal(2, seededWhiteNoise(total, 21U));
        const auto irregularResult = runStream(processor, input, irregularPattern);
        expect(irregularResult.zeroBlockCalls > 0,
               "irregular pattern executes zero-length processBlock calls");

        expect(recorded->zeroTotalCalls == 0,
               "irregular and zero-sample blocks never invoke processor with zero subband samples");
        expect(recorded->boundsViolations == 0, "irregular blocks respect maxSamplesPerBand");
        expect(recorded->channelCountMismatches == 0, "irregular blocks keep channel counts equal");
        expect(recorded->dimensionMismatches == 0, "irregular blocks keep BandData dimensions");
        expectStreamingCadenceInvariants(*recorded, depthThree.bands(), maxBlockSize,
                                         static_cast<std::uint64_t>(total),
                                         "irregular cadence");
    }

    {
        const auto mixedConfig = TopologySpec::octaveBand(2);
        dtcwpt::DTCWPTProcessor processor;
        auto recorder = std::make_unique<CadenceRecordingBandProcessor>();
        auto* recorded = recorder.get();
        processor.setBandProcessor(std::move(recorder));
        processor.prepareToPlay(kSampleRate, 8, mixedConfig, 2);
        expectEquals(recorded->preparedMaxSamplesPerBand, 4,
                     "mixed-depth topology maxSamplesPerBand is ceil(maxBlock / 2^minDepth)");
        const int mixedTotal = 29;
        auto input = makeMultiChannelSignal(2, seededWhiteNoise(mixedTotal, 33U));
        runStream(processor, input, {5, 11, 3});
        expect(recorded->zeroTotalCalls == 0, "mixed cadence has no zero-total callbacks");
        expect(recorded->boundsViolations == 0, "mixed cadence respects maxSamplesPerBand");
        expectStreamingCadenceInvariants(*recorded, mixedConfig.bands(), 8,
                                         static_cast<std::uint64_t>(mixedTotal),
                                         "mixed-depth cadence");
    }

    {
        const std::vector<int> withZeros{0, 1, 3, 17, 64, 0, 129, 512};
        const std::vector<int> withoutZeros{1, 3, 17, 64, 129, 512};
        auto input = makeMultiChannelSignal(2, seededWhiteNoise(600, 51U));
        dtcwpt::DTCWPTProcessor zeroProcessor;
        zeroProcessor.prepareToPlay(kSampleRate, maxBlockSize, depthThree, 2);
        const auto zeroResult = runStream(zeroProcessor, input, withZeros);
        dtcwpt::DTCWPTProcessor plainProcessor;
        plainProcessor.prepareToPlay(kSampleRate, maxBlockSize, depthThree, 2);
        const auto plainResult = runStream(plainProcessor, input, withoutZeros);
        expect(zeroResult.zeroBlockCalls > 0,
               "zero-length pattern blocks execute processBlock with zero samples");
        const double difference = maxAbsDifference(zeroResult.output, plainResult.output);
        expect(difference <= 1.0e-12,
               "zero-length blocks match pattern without zeros max difference "
                   + juce::String(difference, 15));
    }
}

std::vector<double> delayedCopy(const std::vector<double>& input, int delaySamples) {
    std::vector<double> expected(input.size(), 0.0);
    for (auto index = static_cast<std::size_t>(delaySamples); index < input.size(); ++index) {
        expected[index] = input[index - static_cast<std::size_t>(delaySamples)];
    }
    return expected;
}

std::vector<double> delayInSpans(dtcwpt::detail::DelayBuffer& delay, const std::vector<double>& input,
                                 const std::vector<int>& spanLengths) {
    auto output = input;
    std::size_t cursor = 0;
    for (int length : spanLengths) {
        const auto count = std::min(static_cast<std::size_t>(length), output.size() - cursor);
        delay.processInPlace(std::span<double>(output).subspan(cursor, count));
        cursor += count;
    }
    return output;
}

void testDelayBufferSpanLengthInvariance() {
    {
        dtcwpt::detail::DelayBuffer delay(2, 1);
        std::vector<double> samples{1.0, 2.0, 3.0};
        delay.processInPlace(samples);
        expect(samples == std::vector<double>{0.0, 0.0, 1.0},
               "three samples in one span through a two-sample delay prepared for one-sample blocks");
    }

    {
        const auto input = seededWhiteNoise(80, 4242U);
        dtcwpt::detail::DelayBuffer delay(5, 4);
        const auto output = delayInSpans(delay, input, {16, 13, 1, 12, 16, 7, 15});
        expect(output == delayedCopy(input, 5),
               "spans up to four times the prepared block size are delayed by five samples");
    }

    {
        const auto input = seededWhiteNoise(400, 4243U);
        dtcwpt::detail::DelayBuffer delay(5, 4);
        const auto output = delayInSpans(delay, input, {100, 3, 257, 40});
        expect(output == delayedCopy(input, 5),
               "spans longer than the internal ring are delayed by five samples");
    }
}

struct DelayStreamCase {
    std::vector<double> warmup;
    std::vector<double> continuation;
    std::vector<double> expectedContinuation;
};

DelayStreamCase makeDelayStreamCase(int delaySamples, std::uint32_t seed) {
    const auto stream = seededWhiteNoise(96, seed);
    constexpr std::size_t warmupLength = 37;
    const auto expected = delayedCopy(stream, delaySamples);
    const auto split = static_cast<std::ptrdiff_t>(warmupLength);
    return {std::vector<double>(stream.begin(), stream.begin() + split),
            std::vector<double>(stream.begin() + split, stream.end()),
            std::vector<double>(expected.begin() + split, expected.end())};
}

void testDelayBufferMoveKeepsStreamHistory() {
    {
        const auto stream = makeDelayStreamCase(5, 4301U);
        dtcwpt::detail::DelayBuffer source(5, 4);
        dtcwpt::detail::DelayBuffer control(5, 4);
        delayInSpans(source, stream.warmup, {37});
        delayInSpans(control, stream.warmup, {37});

        dtcwpt::detail::DelayBuffer destination(std::move(source));
        const auto moved = delayInSpans(destination, stream.continuation, {7, 20, 32});
        const auto unmoved = delayInSpans(control, stream.continuation, {7, 20, 32});
        expect(moved == unmoved && moved == stream.expectedContinuation,
               "a move-constructed delay continues the five-sample delayed stream of its source");

        const auto passed = delayInSpans(source, stream.continuation, {7, 20, 32});
        expect(passed == stream.continuation,
               "a delay that was the source of a move construction passes spans through unchanged");
    }

    {
        const auto stream = makeDelayStreamCase(5, 4302U);
        dtcwpt::detail::DelayBuffer source(5, 4);
        dtcwpt::detail::DelayBuffer control(5, 4);
        dtcwpt::detail::DelayBuffer destination(3, 64);
        delayInSpans(source, stream.warmup, {37});
        delayInSpans(control, stream.warmup, {37});
        delayInSpans(destination, seededWhiteNoise(50, 4303U), {50});

        destination = std::move(source);
        const auto moved = delayInSpans(destination, stream.continuation, {7, 20, 32});
        const auto unmoved = delayInSpans(control, stream.continuation, {7, 20, 32});
        expect(moved == unmoved && moved == stream.expectedContinuation,
               "a delay move-assigned over a larger three-sample delay continues the five-sample stream");

        const auto passed = delayInSpans(source, stream.continuation, {7, 20, 32});
        expect(passed == stream.continuation,
               "a delay that was the source of a move assignment passes spans through unchanged");
    }

    {
        const auto stream = makeDelayStreamCase(40, 4304U);
        dtcwpt::detail::DelayBuffer source(40, 64);
        dtcwpt::detail::DelayBuffer destination(2, 1);
        delayInSpans(source, stream.warmup, {37});
        delayInSpans(destination, seededWhiteNoise(9, 4305U), {9});

        destination = std::move(source);
        const auto moved = delayInSpans(destination, stream.continuation, {59});
        expect(moved == stream.expectedContinuation,
               "a delay move-assigned over a smaller two-sample delay continues the forty-sample stream");
    }

    {
        const auto stream = makeDelayStreamCase(5, 4306U);
        dtcwpt::detail::DelayBuffer delay(5, 4);
        delayInSpans(delay, stream.warmup, {37});

        auto& alias = delay;
        delay = std::move(alias);
        const auto output = delayInSpans(delay, stream.continuation, {7, 20, 32});
        expect(output == stream.expectedContinuation,
               "a delay move-assigned to itself continues the five-sample delayed stream");
    }
}

}

class CoreStreamingInvarianceTests : public juce::UnitTest {
public:
    CoreStreamingInvarianceTests()
        : juce::UnitTest("CoreStreamingInvarianceTests") {
    }

    void runTest() override {
        const dtcwpt_test::ScopedActiveUnitTest activeUnitTestScope(*this);
        beginTest("Output is sample-for-sample invariant to host block partitioning");
        testBlockPartitionInvariance();

        beginTest("BandProcessor invocation cadence, bounds and chunk metadata");
        testBandProcessorInvocationCadence();

        beginTest("DelayBuffer delays spans of any length by the configured sample count");
        testDelayBufferSpanLengthInvariance();

        beginTest("DelayBuffer move keeps the stream history and leaves a pass-through source");
        testDelayBufferMoveKeepsStreamHistory();
    }
};

static CoreStreamingInvarianceTests coreStreamingInvarianceTests;
