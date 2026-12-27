#include "../util/AllocationTracker.h"
#include "../util/SignalLab.h"
#include "../util/SpecAssertions.h"
#include "../util/TopologyFixtures.h"

#include <dtcwpt/dtcwpt_analysis_node.h>
#include <dtcwpt/dtcwpt_band_processor.h>
#include <dtcwpt/dtcwpt_delay_buffer.h>
#include <dtcwpt/dtcwpt_processor.h>
#include <dtcwpt/dtcwpt_stateful_filter.h>
#include <dtcwpt/dtcwpt_synthesis_node.h>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using namespace dtcwpt_test;

namespace {

constexpr double kSampleRate = 48000.0;
constexpr int kPreparedBlockSize = 64;

template <typename T>
constexpr bool isNeitherCopyableNorMovable = !std::is_copy_constructible_v<T>
                                          && !std::is_copy_assignable_v<T>
                                          && !std::is_move_constructible_v<T>
                                          && !std::is_move_assignable_v<T>;

static_assert(std::is_default_constructible_v<dtcwpt::detail::DelayBuffer>);
static_assert(!std::is_copy_constructible_v<dtcwpt::detail::DelayBuffer>,
              "DelayBuffer must not be copy constructible");
static_assert(!std::is_copy_assignable_v<dtcwpt::detail::DelayBuffer>,
              "DelayBuffer must not be copy assignable");
static_assert(std::is_nothrow_move_constructible_v<dtcwpt::detail::DelayBuffer>,
              "DelayBuffer move construction must be noexcept");
static_assert(std::is_nothrow_move_assignable_v<dtcwpt::detail::DelayBuffer>,
              "DelayBuffer move assignment must be noexcept");
static_assert(isNeitherCopyableNorMovable<dtcwpt::detail::StatefulFilter>,
              "StatefulFilter must be neither copyable nor movable");
static_assert(isNeitherCopyableNorMovable<dtcwpt::detail::AnalysisNode>,
              "AnalysisNode must be neither copyable nor movable");
static_assert(isNeitherCopyableNorMovable<dtcwpt::detail::SynthesisNode>,
              "SynthesisNode must be neither copyable nor movable");
static_assert(noexcept(std::declval<dtcwpt::BandProcessor&>().reset()));
static_assert(noexcept(std::declval<dtcwpt::DTCWPTProcessor&>().processBlock(
                  std::declval<juce::AudioBuffer<double>&>())),
              "processBlock(buffer) must be noexcept");
static_assert(noexcept(std::declval<dtcwpt::DTCWPTProcessor&>().processBlock(
                  std::declval<juce::AudioBuffer<double>&>(),
                  static_cast<const juce::AudioBuffer<double>*>(nullptr))),
              "processBlock(buffer, sidechain) must be noexcept");

enum class BandPrepareFailure {
    none,
    runtimeError,
    badAlloc
};

class StatefulGainBandProcessor : public dtcwpt::BandProcessor {
public:
    explicit StatefulGainBandProcessor(BandPrepareFailure failureIn = BandPrepareFailure::none)
        : failure(failureIn) {
    }

    void prepare(double, int, int, int) override {
        if (failure == BandPrepareFailure::runtimeError) {
            throw std::runtime_error("band processor prepare failure");
        }
        if (failure == BandPrepareFailure::badAlloc) {
            throw std::bad_alloc();
        }
        stateValue = 0.75;
        ++prepareCount;
    }

    void reset() noexcept override {
        stateValue = 0.75;
        ++resetCount;
    }

    void processAllBands(const dtcwpt::BandData& data) override {
        ++processCount;
        for (int channel = 0; channel < data.numChannels; ++channel) {
            for (int band = 0; band < data.numBands; ++band) {
                auto& view = data.bands[static_cast<std::size_t>(channel)][static_cast<std::size_t>(band)];
                for (std::size_t index = 0; index < view.numSamples; ++index) {
                    stateValue = 0.9 * stateValue + 0.1 * std::abs(view.re[index]);
                    const double gain = 0.5 + 0.1 * stateValue;
                    view.re[index] *= gain;
                    view.im[index] *= gain;
                }
            }
        }
    }

    BandPrepareFailure failure = BandPrepareFailure::none;
    double stateValue = 0.75;
    int prepareCount = 0;
    int resetCount = 0;
    int processCount = 0;
};

class StatefulMixBandProcessor : public dtcwpt::BandProcessor {
public:
    void prepare(double, int, int numBands, int numChannels) override {
        numBands_ = static_cast<std::size_t>(numBands);
        numChannels_ = static_cast<std::size_t>(numChannels);
        envelope_.assign(numBands_ * numChannels_, 0.0);
    }

    void reset() noexcept override {
        std::fill(envelope_.begin(), envelope_.end(), 0.0);
        ++resetCount;
    }

    void processAllBands(const dtcwpt::BandData& data) override {
        for (int channel = 0; channel < data.numChannels; ++channel) {
            for (int band = 0; band < data.numBands; ++band) {
                auto& view = data.bands[static_cast<std::size_t>(channel)][static_cast<std::size_t>(band)];
                const dtcwpt::ChannelBandView* sidechainView = data.hasSidechain
                    ? &data.sidechainBands[static_cast<std::size_t>(channel)][static_cast<std::size_t>(band)]
                    : nullptr;
                auto& envelope = envelope_[static_cast<std::size_t>(channel) * numBands_
                                         + static_cast<std::size_t>(band)];
                for (std::size_t index = 0; index < view.numSamples; ++index) {
                    envelope = 0.98 * envelope + 0.02 * std::hypot(view.re[index], view.im[index]);
                    const double gain = 1.0 / (1.0 + 4.0 * envelope);
                    const double sidechainRe = (sidechainView != nullptr && index < sidechainView->numSamples)
                        ? sidechainView->re[index] : 0.0;
                    const double sidechainIm = (sidechainView != nullptr && index < sidechainView->numSamples)
                        ? sidechainView->im[index] : 0.0;
                    view.re[index] = view.re[index] * gain + 0.5 * sidechainRe;
                    view.im[index] = view.im[index] * gain + 0.5 * sidechainIm;
                }
            }
        }
    }

    int resetCount = 0;

private:
    std::size_t numBands_ = 0;
    std::size_t numChannels_ = 0;
    std::vector<double> envelope_;
};

double maxAbsValue(const std::vector<double>& samples) {
    double maximum = 0.0;
    for (double sample : samples) {
        if (!std::isfinite(sample)) {
            return std::numeric_limits<double>::infinity();
        }
        maximum = std::max(maximum, std::abs(sample));
    }
    return maximum;
}

void testAllocationCounterPositiveControls() {
    {
        static volatile void* sink = nullptr;
        dtcwpt_test::AllocationCounter counter;
        {
            dtcwpt_test::AllocationScope scope(counter);
            void* memory = ::operator new(64);
            sink = memory;
            ::operator delete(memory);
        }
        expect(sink != nullptr, "new returns a non-null allocation");
        expect(counter.getAllocationCount() >= 1, "new increments allocation count");
        expect(counter.getDeallocationCount() >= 1, "delete increments deallocation count");
    }

    {
        struct alignas(64) OverAlignedPayload {
            double values[8] = {};
        };
        static volatile void* alignedSink = nullptr;
        dtcwpt_test::AllocationCounter counter;
        {
            dtcwpt_test::AllocationScope scope(counter);
            void* memory = ::operator new(sizeof(OverAlignedPayload), std::align_val_t{alignof(OverAlignedPayload)});
            alignedSink = memory;
            ::operator delete(memory, std::align_val_t{alignof(OverAlignedPayload)});
        }
        expect(alignedSink != nullptr, "over-aligned new returns a non-null allocation");
        expect(counter.getAllocationCount() >= 1, "over-aligned new increments allocation count");
        expect(counter.getDeallocationCount() >= 1, "over-aligned delete increments deallocation count");
    }

    if (tracksLibcAllocations()) {
        {
            dtcwpt_test::AllocationCounter counter;
            bool allocated = false;
            bool resized = false;
            {
                dtcwpt_test::AllocationScope scope(counter);
                juce::HeapBlock<double> block;
                block.allocate(16, false);
                double* volatile address = block.getData();
                allocated = address != nullptr;
                block.realloc(32);
                address = block.getData();
                resized = address != nullptr;
                block.free();
            }
            expect(allocated && resized, "HeapBlock returns storage after allocation and resizing");
            expect(counter.getAllocationCount() >= 2,
                   "HeapBlock malloc and realloc increment libc allocation count");
            expect(counter.getDeallocationCount() >= 2,
                   "HeapBlock realloc and free increment libc deallocation count");
        }

        {
            dtcwpt_test::AllocationCounter counter;
            {
                dtcwpt_test::AllocationScope scope(counter);
                juce::AudioBuffer<double> buffer;
                buffer.setSize(2, 128);
                buffer.setSize(0, 0);
            }
            expect(counter.getAllocationCount() >= 1,
                   "AudioBuffer setSize increments libc allocation count");
            expect(counter.getDeallocationCount() >= 1,
                   "AudioBuffer setSize release increments libc deallocation count");
        }

        {
            dtcwpt_test::AllocationCounter counter;
            void* volatile original = std::malloc(64);
            void* volatile resized = original;
            volatile std::size_t unsatisfiableSize = std::numeric_limits<std::size_t>::max() / 2;
            {
                dtcwpt_test::AllocationScope scope(counter);
                resized = std::realloc(original, unsatisfiableSize);
            }
            expect(original != nullptr && resized == nullptr, "unsatisfiable realloc returns null");
            expectEquals(counter.getAllocationCount(), static_cast<std::size_t>(1),
                         "failed realloc counts as one allocation attempt");
            expectEquals(counter.getDeallocationCount(), static_cast<std::size_t>(0),
                         "failed realloc does not count as a deallocation");
            std::free(original);
        }

#if defined(DTCWPT_WRAP_LIBC_ALLOC)
        {
            dtcwpt_test::AllocationCounter counter;
            void* volatile memory = nullptr;
            volatile std::size_t alignmentThatIsNotAPowerOfTwo = 3 * sizeof(void*);
            volatile int status = 0;
            {
                dtcwpt_test::AllocationScope scope(counter);
                void* rejected = nullptr;
                status = posix_memalign(&rejected, alignmentThatIsNotAPowerOfTwo, 64);
                memory = rejected;
            }
            expect(status == EINVAL && memory == nullptr, "posix_memalign rejects an alignment that is not a power of two");
            expectEquals(counter.getAllocationCount(), static_cast<std::size_t>(1),
                         "failed posix_memalign counts as one allocation attempt");
            expectEquals(counter.getDeallocationCount(), static_cast<std::size_t>(0),
                         "failed posix_memalign does not count as a deallocation");
        }

        {
            dtcwpt_test::AllocationCounter counter;
            void* volatile memory = nullptr;
            volatile std::size_t alignment = 64;
            volatile std::size_t unsatisfiableSize = std::numeric_limits<std::size_t>::max() / 2 + 1;
            {
                dtcwpt_test::AllocationScope scope(counter);
                memory = std::aligned_alloc(alignment, unsatisfiableSize);
            }
            expect(memory == nullptr, "unsatisfiable aligned_alloc returns null");
            expectEquals(counter.getAllocationCount(), static_cast<std::size_t>(1),
                         "failed aligned_alloc counts as one allocation attempt");
            expectEquals(counter.getDeallocationCount(), static_cast<std::size_t>(0),
                         "failed aligned_alloc does not count as a deallocation");
        }
#endif
    }
}

void testUnpreparedProcessorSafety() {
    dtcwpt::DTCWPTProcessor processor;
    expectEquals(processor.getLatency(), 0, "unprepared latency");
    expectEquals(processor.getTailLengthSamples(), 0, "unprepared tail length");
    expect(processor.getTopology() == TopologySpec{}, "unprepared topology has two halves");

    juce::AudioBuffer<double> main(2, 32);
    for (int channel = 0; channel < 2; ++channel) {
        for (int sample = 0; sample < 32; ++sample) {
            main.setSample(channel, sample, 0.25 + 0.01 * static_cast<double>(sample));
        }
    }
    juce::AudioBuffer<double> sidechain(2, 32);
    sidechain.clear();
    juce::AudioBuffer<double> zero(2, 0);

    bool threw = false;
    try {
        processor.processBlock(main, &sidechain);
        processor.processBlock(main, static_cast<const juce::AudioBuffer<double>*>(nullptr));
        processor.processBlock(zero);
        processor.reset();
        (void) processor.getLatency();
        (void) processor.getTailLengthSamples();
        (void) processor.getTopology();
    } catch (...) {
        threw = true;
    }
    expect(!threw, "unprepared processor calls never throw");
    expectWithinAbsoluteError(main.getSample(0, 0), 0.25, 0.0, "unprepared process leaves buffer untouched");
    expectWithinAbsoluteError(main.getSample(1, 31), 0.25 + 0.01 * 31.0, 0.0,
                              "unprepared process leaves second channel untouched");
}

void testZeroDelayBufferHoldsNoRing() {
    using dtcwpt::detail::DelayBuffer;

    for (int blockSize : {1, 64, 4096}) {
        std::optional<DelayBuffer> delay;
        const std::size_t allocations = countAllocationsDuring([&] {
            delay.emplace(0, blockSize);
        });
        expectEquals(allocations, static_cast<std::size_t>(0),
                     "constructing a zero-sample delay performs zero heap allocations");

        const auto input = seededWhiteNoise(300, 6101U);
        auto samples = input;
        std::size_t cursor = 0;
        for (std::size_t length : {std::size_t{16}, std::size_t{1}, std::size_t{130}, std::size_t{53}}) {
            delay->processInPlace(std::span<double>(samples).subspan(cursor, length));
            cursor += length;
        }
        delay->reset();
        DelayBuffer moved(std::move(*delay));
        moved.processInPlace(std::span<double>(samples).subspan(cursor, 60));
        cursor += 60;
        *delay = std::move(moved);
        delay->processInPlace(std::span<double>(samples).subspan(cursor));
        expect(samples == input,
               "a zero-sample delay passes spans through unchanged across reset and moves");
    }

    {
        std::optional<DelayBuffer> delay;
        const std::size_t allocations = countAllocationsDuring([&] {
            delay.emplace(1, 64);
        });
        expect(allocations >= 1, "constructing a one-sample delay allocates its ring");
        std::vector<double> samples{1.0, 2.0, 3.0};
        delay->processInPlace(samples);
        expect(samples == std::vector<double>{0.0, 1.0, 2.0},
               "a one-sample delay still delays by one sample");
    }

    for (int invalidSize : {0, -1}) {
        bool rejected = false;
        try {
            DelayBuffer invalid(0, invalidSize);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        expect(rejected, "a zero-sample delay rejects a non-positive block size");
    }

    bool rejectedNegativeDelay = false;
    try {
        DelayBuffer invalid(-1, 64);
    } catch (const std::invalid_argument&) {
        rejectedNegativeDelay = true;
    }
    expect(rejectedNegativeDelay, "a negative delay is rejected");
}

void testAnalysisBankAllocatesDelayRingsOnlyForDelayedBands() {
    constexpr int blockSize = 64;
    constexpr int numChannels = 2;
    const auto zeroDelayPlan = dtcwpt::detail::compileFilterBankPlan(TopologySpec::fullPacket(4));
    expect(!zeroDelayPlan.leafSubbandDelays.empty()
               && std::all_of(zeroDelayPlan.leafSubbandDelays.begin(), zeroDelayPlan.leafSubbandDelays.end(),
                              [](int delay) { return delay == 0; }),
           "every band of a full packet has a zero subband delay");
    auto delayedPlan = zeroDelayPlan;
    std::fill(delayedPlan.leafSubbandDelays.begin(), delayedPlan.leafSubbandDelays.end(), 1);

    dtcwpt::detail::DualTreeAnalysisBank zeroDelayBank;
    const std::size_t zeroDelayAllocations = countAllocationsDuring([&] {
        zeroDelayBank.prepare(zeroDelayPlan, blockSize, numChannels);
    });
    dtcwpt::detail::DualTreeAnalysisBank delayedBank;
    const std::size_t delayedAllocations = countAllocationsDuring([&] {
        delayedBank.prepare(delayedPlan, blockSize, numChannels);
    });

    const std::size_t delayLines = 2 * zeroDelayPlan.bands.size() * static_cast<std::size_t>(numChannels);
    expectEquals(delayedAllocations - zeroDelayAllocations, delayLines,
                 "a full packet analysis bank allocates one block fewer per delay line than a delayed plan");
}

void testResetContract() {
    const auto config = dtcwpt::Topology::fullPacket(3);
    {
        dtcwpt::DTCWPTProcessor processor;
        processor.prepareToPlay(kSampleRate, kPreparedBlockSize, config, 1);
        const auto noise = seededWhiteNoise(512, 77U);
        auto loud = makeMultiChannelSignal(1, noise);
        auto silence = zeroSignal(1, 64);

        runStream(processor, loud, {64});
        const auto withoutReset = runStream(processor, silence, {64}).output;
        expect(maxAbsValue(withoutReset[0]) > 1.0e-6,
               "without reset silence exposes non-zero filter tail");

        runStream(processor, loud, {64});
        processor.reset();
        const auto withReset = runStream(processor, silence, {64}).output;
        expectEquals(maxAbsValue(withReset[0]), 0.0,
                     "with reset silence is exactly zero immediately");
    }

    {
        const auto stereoConfig = dtcwpt::Topology::fullPacket(3);
        auto stateful = std::make_unique<StatefulMixBandProcessor>();
        auto* statefulObserved = stateful.get();
        dtcwpt::DTCWPTProcessor firstProcessor;
        firstProcessor.setBandProcessor(std::move(stateful));
        firstProcessor.prepareToPlay(kSampleRate, kPreparedBlockSize, stereoConfig, 2);

        const auto firstMain = MultiChannelSignal{
            seededWhiteNoise(128, 101U),
            seededWhiteNoise(128, 102U)
        };
        const auto firstSidechain = MultiChannelSignal{
            seededWhiteNoise(128, 201U),
            seededWhiteNoise(128, 202U)
        };
        runStream(firstProcessor, firstMain, {32, 64, 32}, &firstSidechain, SidechainRouting::direct);

        const int resetsBefore = statefulObserved->resetCount;
        firstProcessor.reset();
        expectEquals(statefulObserved->resetCount, resetsBefore + 1,
                     "reset calls BandProcessor::reset");

        const auto secondMain = MultiChannelSignal{
            seededWhiteNoise(117, 301U),
            seededWhiteNoise(117, 302U)
        };
        const auto secondSidechain = MultiChannelSignal{
            seededWhiteNoise(117, 401U),
            seededWhiteNoise(117, 402U)
        };
        const auto afterReset = runStream(firstProcessor, secondMain, {17, 64, 36}, &secondSidechain,
                                          SidechainRouting::direct).output;

        auto freshStateful = std::make_unique<StatefulMixBandProcessor>();
        dtcwpt::DTCWPTProcessor freshProcessor;
        freshProcessor.setBandProcessor(std::move(freshStateful));
        freshProcessor.prepareToPlay(kSampleRate, kPreparedBlockSize, stereoConfig, 2);
        const auto freshOutput = runStream(freshProcessor, secondMain, {17, 64, 36}, &secondSidechain,
                                           SidechainRouting::direct).output;
        expect(juce::exactlyEqual(maxAbsDifference(afterReset, freshOutput), 0.0),
               "reset output is bit-identical to a fresh engine with sidechain and stateful processor");
    }

    {
        dtcwpt::DTCWPTProcessor processor;
        processor.setBandProcessor(std::make_unique<StatefulMixBandProcessor>());
        processor.prepareToPlay(kSampleRate, kPreparedBlockSize, config, 2);
        auto input = makeMultiChannelSignal(2, seededWhiteNoise(128, 501U));
        runStream(processor, input, {64});

        dtcwpt_test::AllocationCounter counter;
        {
            dtcwpt_test::AllocationScope scope(counter);
            processor.reset();
        }
        expectEquals(counter.getAllocationCount(), static_cast<std::size_t>(0),
                     "reset performs zero heap allocations");
        expectEquals(counter.getDeallocationCount(), static_cast<std::size_t>(0),
                     "reset performs zero heap deallocations");
        expectEquals(counter.getTotalHeapOperations(), static_cast<std::size_t>(0),
                     "reset performs zero total heap operations");
    }
}

void testReprepareContract() {
    const auto depthEightFull = dtcwpt::Topology::fullPacket(8);
    const auto depthFourOctave = dtcwpt::Topology::octaveBand(4);
    const auto asymmetric = mixedDepthTopology();

    dtcwpt::DTCWPTProcessor processor;
    processor.prepareToPlay(44100.0, 256, depthEightFull, 2);
    auto initialInput = MultiChannelSignal{
        seededWhiteNoise(512, 601U),
        seededWhiteNoise(512, 602U)
    };
    runStream(processor, initialInput, {128});

    struct ReprepareStep {
        double sampleRate;
        int blockSize;
        int channels;
        TopologySpec config;
        juce::String name;
    };
    const std::vector<ReprepareStep> steps{
        {48000.0, 64, 1, depthFourOctave, "depth-4 octave-band mono"},
        {96000.0, 128, 2, asymmetric, "asymmetric mixed stereo"}
    };

    for (const auto& step : steps) {
        processor.prepareToPlay(step.sampleRate, step.blockSize, step.config, step.channels);

        dtcwpt::DTCWPTProcessor reference;
        reference.prepareToPlay(step.sampleRate, step.blockSize, step.config, step.channels);
        expectEquals(processor.getLatency(), reference.getLatency(),
                     step.name + ": latency matches fresh prepare");
        expectEquals(processor.getTailLengthSamples(), reference.getTailLengthSamples(),
                     step.name + ": tail length matches fresh prepare");
        expect(processor.getTopology() == reference.getTopology(),
               step.name + ": frequency ranges match fresh prepare");

        const int latency = processor.getLatency();
        const int tail = processor.getTailLengthSamples();
        const int extraSilent = latency + tail;
        constexpr int inputSamples = 1024;
        MultiChannelSignal input = step.channels == 1
            ? MultiChannelSignal{seededWhiteNoise(inputSamples, 701U)}
            : MultiChannelSignal{seededWhiteNoise(inputSamples, 702U), seededWhiteNoise(inputSamples, 703U)};
        const auto subjectOutput = runStream(processor, input, {37, 64, 92}, nullptr,
                                             SidechainRouting::none, extraSilent).output;
        const auto referenceOutput = runStream(reference, input, {37, 64, 92}, nullptr,
                                               SidechainRouting::none, extraSilent).output;
        expect(maxAbsDifference(subjectOutput, referenceOutput) <= 1.0e-12,
               step.name + ": re-prepared output matches fresh reference without stale state");
        expect(allSamplesFinite(subjectOutput), step.name + ": output finite");
        expect(latency > 0, step.name + ": positive latency");

        const int totalSamples = inputSamples + extraSilent;
        expect(subjectOutput.size() == static_cast<std::size_t>(step.channels),
               step.name + ": channel count matches prepared output");
        if (subjectOutput.size() == static_cast<std::size_t>(step.channels)) {
            expect(subjectOutput.front().size() == static_cast<std::size_t>(totalSamples),
                   step.name + ": output covers input plus trailing silence");
            MultiChannelSignal postSubject(static_cast<std::size_t>(step.channels));
            MultiChannelSignal postReference(static_cast<std::size_t>(step.channels));
            const std::size_t postLength = totalSamples > latency
                ? static_cast<std::size_t>(totalSamples - latency) : 0;
            for (int channel = 0; channel < step.channels; ++channel) {
                const auto c = static_cast<std::size_t>(channel);
                postSubject[c].assign(subjectOutput[c].begin() + latency, subjectOutput[c].end());
                postReference[c].assign(referenceOutput[c].begin() + latency, referenceOutput[c].end());
                expect(postSubject[c].size() == postLength,
                       step.name + ": post-latency span has expected length");
                const std::vector<double> inputSpan(subjectOutput[c].begin() + latency,
                                                    subjectOutput[c].begin() + latency + inputSamples);
                expect(maxAbsValue(inputSpan) > 0.1,
                       step.name + ": reconstructed input span is non-zero");
            }
            expect(maxAbsDifference(postSubject, postReference) <= 1.0e-12,
                   step.name + ": full post-latency output matches fresh reference");
        }
    }

    {
        const auto config = dtcwpt::Topology::fullPacket(2);
        const auto monoInput = makeMultiChannelSignal(1, seededWhiteNoise(128, 801U));

        dtcwpt::DTCWPTProcessor stereoPrepared;
        stereoPrepared.prepareToPlay(kSampleRate, kPreparedBlockSize, config, 2);
        const auto fewerChannelsOutput = runStream(stereoPrepared, monoInput, {64}).output;
        dtcwpt::DTCWPTProcessor monoReference;
        monoReference.prepareToPlay(kSampleRate, kPreparedBlockSize, config, 1);
        const auto monoReferenceOutput = runStream(monoReference, monoInput, {64}).output;
        expect(maxAbsDifference(fewerChannelsOutput, monoReferenceOutput) <= 1.0e-12,
               "host buffer with fewer channels than prepared channelNum processes cleanly");
    }

    {
        const auto config = dtcwpt::Topology::fullPacket(2);
        const auto left = seededWhiteNoise(128, 811U);
        const auto right = seededWhiteNoise(128, 812U);
        const auto extra = seededWhiteNoise(128, 813U);
        MultiChannelSignal threeChannelInput{left, right, extra};

        dtcwpt::DTCWPTProcessor stereoPrepared;
        stereoPrepared.prepareToPlay(kSampleRate, kPreparedBlockSize, config, 2);
        const auto threeChannelOutput = runStream(stereoPrepared, threeChannelInput, {64}).output;
        dtcwpt::DTCWPTProcessor stereoReference;
        stereoReference.prepareToPlay(kSampleRate, kPreparedBlockSize, config, 2);
        const auto stereoReferenceOutput = runStream(stereoReference, MultiChannelSignal{left, right}, {64}).output;
        expect(threeChannelOutput.size() == 3, "host buffer keeps extra channel count");
        expect(maxAbsDifference(MultiChannelSignal{threeChannelOutput[0], threeChannelOutput[1]},
                                stereoReferenceOutput) <= 1.0e-12,
               "extra host channels do not affect processed channels");
        expect(maxAbsDifference(MultiChannelSignal{threeChannelOutput[2]}, MultiChannelSignal{extra}) <= 1.0e-15,
               "extra host channel stays untouched");
    }

    {
        const auto config = dtcwpt::Topology::fullPacket(2);
        const auto left = seededWhiteNoise(128, 821U);
        const auto right = seededWhiteNoise(128, 822U);
        MultiChannelSignal twoChannelInput{left, right};

        dtcwpt::DTCWPTProcessor monoPrepared;
        monoPrepared.prepareToPlay(kSampleRate, kPreparedBlockSize, config, 1);
        const auto twoChannelOutput = runStream(monoPrepared, twoChannelInput, {64}).output;
        dtcwpt::DTCWPTProcessor monoReference;
        monoReference.prepareToPlay(kSampleRate, kPreparedBlockSize, config, 1);
        const auto monoReferenceOutput = runStream(monoReference, MultiChannelSignal{left}, {64}).output;
        expect(twoChannelOutput.size() == 2, "host buffer keeps channels beyond prepared channelNum");
        expect(maxAbsDifference(MultiChannelSignal{twoChannelOutput[0]}, monoReferenceOutput) <= 1.0e-12,
               "second host channel does not affect mono processing");
        expect(maxAbsDifference(MultiChannelSignal{twoChannelOutput[1]}, MultiChannelSignal{right}) <= 1.0e-15,
               "extra host channel stays untouched for mono processor");
    }
}

void testStrongExceptionSafetyInvalidArguments() {
    const auto config = dtcwpt::Topology::fullPacket(3);
    dtcwpt::DTCWPTProcessor subject;
    dtcwpt::DTCWPTProcessor control;
    subject.prepareToPlay(kSampleRate, kPreparedBlockSize, config, 2);
    control.prepareToPlay(kSampleRate, kPreparedBlockSize, config, 2);

    const int baselineLatency = subject.getLatency();
    const int baselineTail = subject.getTailLengthSamples();
    const auto baselineTopology = subject.getTopology();

    auto initialInput = MultiChannelSignal{
        seededWhiteNoise(64, 901U),
        seededWhiteNoise(64, 902U)
    };
    const auto initialSubject = runStream(subject, initialInput, {37}).output;
    const auto initialControl = runStream(control, initialInput, {37}).output;
    expect(maxAbsDifference(initialSubject, initialControl) <= 1.0e-12,
           "subject and control start aligned");

    const std::vector<double> invalidSampleRates{
        0.0, -48000.0, std::numeric_limits<double>::quiet_NaN(),
        std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()
    };
    const std::vector<int> invalidBlockSizes{0, -64};
    const std::vector<int> invalidChannels{0, -1};

    auto rejectAndVerify = [&](const std::function<void()>& action, const juce::String& label) {
        bool threwInvalidArgument = false;
        try {
            action();
        } catch (const std::invalid_argument&) {
            threwInvalidArgument = true;
        } catch (...) {
        }
        expect(threwInvalidArgument, label + " throws std::invalid_argument");
        expectEquals(subject.getLatency(), baselineLatency, label + ": latency unchanged");
        expectEquals(subject.getTailLengthSamples(), baselineTail, label + ": tail unchanged");
        expect(subject.getTopology() == baselineTopology,
               label + ": frequency ranges unchanged");

        auto continuation = MultiChannelSignal{
            seededWhiteNoise(37, 1000U + static_cast<unsigned int>(baselineLatency)),
            seededWhiteNoise(37, 2000U)
        };
        const auto subjectOutput = runStream(subject, continuation, {13, 24}).output;
        const auto controlOutput = runStream(control, continuation, {13, 24}).output;
        expect(maxAbsDifference(subjectOutput, controlOutput) <= 1.0e-12,
               label + ": ongoing streaming reconstruction remains uncorrupted");
    };

    for (double sampleRate : invalidSampleRates) {
        rejectAndVerify([&]() {
            subject.prepareToPlay(sampleRate, kPreparedBlockSize, config, 2);
        }, "invalid sample rate");
    }
    for (int blockSize : invalidBlockSizes) {
        rejectAndVerify([&]() {
            subject.prepareToPlay(kSampleRate, blockSize, config, 2);
        }, "invalid block size");
    }
    for (int channels : invalidChannels) {
        rejectAndVerify([&]() {
            subject.prepareToPlay(kSampleRate, kPreparedBlockSize, config, channels);
        }, "invalid channel count");
    }

    subject.reset();
    const auto impulseInput = makeMultiChannelSignal(1, std::vector<double>{1.0});
    const auto impulseOutput = runStream(subject, impulseInput, {kPreparedBlockSize}, nullptr,
                                         SidechainRouting::none, baselineLatency).output;
    const auto impulsePeak = peakIndexAndValue(impulseOutput[0]);
    expectEquals(impulsePeak.index, baselineLatency, "subject still reconstructs after failed prepares");
    expectWithinAbsoluteError(impulsePeak.value, 1.0, 1.0e-10,
                              "subject impulse peak after failed prepares");
}

void testStrongExceptionSafetyAllocationFailures() {
    const auto topologyA = dtcwpt::Topology::octaveBand(5);
    const auto topologyB = dtcwpt::Topology::fullPacket(4);
    constexpr double targetSampleRate = 44100.0;
    constexpr int targetBlockSize = 128;
    constexpr int warmupSamples = 640;
    constexpr int continuationSamples = 640;

    dtcwpt::DTCWPTProcessor probe;
    const std::size_t allocationCount = countAllocationsDuring([&]() {
        probe.prepareToPlay(targetSampleRate, targetBlockSize, topologyB, 1);
    });
    expect(allocationCount > 0, "prepareToPlay allocates a non-zero number of times");

    const auto warmupInput = MultiChannelSignal{
        seededWhiteNoise(warmupSamples, 1201U),
        seededWhiteNoise(warmupSamples, 1202U)
    };
    const auto continuationInput = MultiChannelSignal{
        seededWhiteNoise(continuationSamples, 1301U),
        seededWhiteNoise(continuationSamples, 1302U)
    };

    dtcwpt::DTCWPTProcessor latencyProbe;
    latencyProbe.prepareToPlay(kSampleRate, kPreparedBlockSize, topologyA, 2);
    const int expectedLatency = latencyProbe.getLatency();
    expectEquals(expectedLatency, 398, "depth-5 octave band latency reference");
    expect(warmupSamples >= expectedLatency + 242,
           "warmup exceeds filter latency and tail");

    int failureIndicesTested = 0;
    bool sweepStopped = false;
    constexpr std::size_t maxSweepTargets = 100000;
    for (std::size_t target = 1; target <= maxSweepTargets; ++target) {
        dtcwpt::DTCWPTProcessor subject;
        dtcwpt::DTCWPTProcessor control;
        subject.prepareToPlay(kSampleRate, kPreparedBlockSize, topologyA, 2);
        control.prepareToPlay(kSampleRate, kPreparedBlockSize, topologyA, 2);
        expectEquals(subject.getLatency(), expectedLatency, "subject prepared latency");
        (void)runStream(subject, warmupInput, {kPreparedBlockSize});
        (void)runStream(control, warmupInput, {kPreparedBlockSize});

        const int baselineLatency = subject.getLatency();
        const int baselineTail = subject.getTailLengthSamples();
        const auto baselineTopology = subject.getTopology();

        bool threwBadAlloc = false;
        bool threwOther = false;
        bool injectorFired = false;
        {
            dtcwpt_test::ScopedAllocationFailureInjector injector(target);
            try {
                subject.prepareToPlay(targetSampleRate, targetBlockSize, topologyB, 1);
            } catch (const std::bad_alloc&) {
                threwBadAlloc = true;
            } catch (...) {
                threwOther = true;
            }
            injectorFired = injector.hasFailed();
        }
        if (!injectorFired) {
            sweepStopped = true;
            break;
        }
        ++failureIndicesTested;
        expect(threwBadAlloc, "prepareToPlay throws std::bad_alloc at failure index "
                              + juce::String(static_cast<int>(target)));
        expect(!threwOther, "prepareToPlay throws only std::bad_alloc at failure index "
                            + juce::String(static_cast<int>(target)));

        expectEquals(subject.getLatency(), baselineLatency,
                     "latency unchanged after allocation failure");
        expectEquals(subject.getTailLengthSamples(), baselineTail,
                     "tail unchanged after allocation failure");
        expect(subject.getTopology() == baselineTopology,
               "frequency ranges unchanged after allocation failure");

        const auto subjectOutput = runStream(subject, continuationInput, {17, 31, 64, 150}).output;
        const auto controlOutput = runStream(control, continuationInput, {17, 31, 64, 150}).output;
        const double difference = maxAbsDifference(subjectOutput, controlOutput);
        expect(difference <= 1.0e-12,
               "warmed processor continues streaming identically after allocation failure index "
                   + juce::String(static_cast<int>(target))
                   + " max difference " + juce::String(difference, 15));
        expect(allSamplesFinite(subjectOutput),
               "continued streaming output finite after allocation failure");
    }
    expect(sweepStopped, "allocation failure sweep reaches a non-firing index");
    expect(failureIndicesTested > 0, "allocation failure sweep exercises failing indices");
}

void testStrongExceptionSafetyBandProcessorPrepareFailures() {
    const auto topologyA = dtcwpt::Topology::octaveBand(4);
    const auto topologyB = dtcwpt::Topology::fullPacket(3);
    constexpr int warmupSamples = 320;
    constexpr int continuationSamples = 640;
    const auto warmupInput = MultiChannelSignal{
        seededWhiteNoise(warmupSamples, 1401U),
        seededWhiteNoise(warmupSamples, 1402U)
    };
    const auto continuationInput = MultiChannelSignal{
        seededWhiteNoise(continuationSamples, 1501U),
        seededWhiteNoise(continuationSamples, 1502U)
    };

    for (BandPrepareFailure mode : {BandPrepareFailure::runtimeError, BandPrepareFailure::badAlloc}) {
        const juce::String modeName = mode == BandPrepareFailure::runtimeError ? "runtime_error" : "bad_alloc";
        dtcwpt::DTCWPTProcessor subject;
        dtcwpt::DTCWPTProcessor control;
        auto subjectBand = std::make_unique<StatefulGainBandProcessor>();
        auto controlBand = std::make_unique<StatefulGainBandProcessor>();
        auto* subjectObserved = subjectBand.get();
        auto* controlObserved = controlBand.get();
        subject.setBandProcessor(std::move(subjectBand));
        control.setBandProcessor(std::move(controlBand));
        subject.prepareToPlay(kSampleRate, kPreparedBlockSize, topologyA, 2);
        control.prepareToPlay(kSampleRate, kPreparedBlockSize, topologyA, 2);
        (void) runStream(subject, warmupInput, {kPreparedBlockSize});
        (void) runStream(control, warmupInput, {kPreparedBlockSize});

        const auto baselineTopology = subject.getTopology();
        const int baselineLatency = subject.getLatency();
        const int baselineTail = subject.getTailLengthSamples();
        const double baselineState = subjectObserved->stateValue;
        const int baselineProcessCount = subjectObserved->processCount;
        expect(juce::exactlyEqual(subjectObserved->stateValue, controlObserved->stateValue),
               modeName + ": subject and control start with identical band state");

        subjectObserved->failure = mode;
        bool threwExpected = false;
        bool threwOther = false;
        try {
            subject.prepareToPlay(44100.0, 128, topologyB, 1);
        } catch (const std::runtime_error&) {
            threwExpected = mode == BandPrepareFailure::runtimeError;
        } catch (const std::bad_alloc&) {
            threwExpected = mode == BandPrepareFailure::badAlloc;
        } catch (...) {
            threwOther = true;
        }
        expect(threwExpected, modeName + ": second prepareToPlay throws expected exception");
        expect(!threwOther, modeName + ": second prepareToPlay throws only expected exception");
        expect(subject.getTopology() == baselineTopology, modeName + ": topology unchanged");
        expect(subject.getTopology() == control.getTopology(), modeName + ": topology matches control");
        expectEquals(subject.getLatency(), baselineLatency, modeName + ": latency unchanged");
        expectEquals(subject.getTailLengthSamples(), baselineTail, modeName + ": tail unchanged");
        expectEquals(subjectObserved->prepareCount, 1, modeName + ": prepare count unchanged");
        expectEquals(subjectObserved->resetCount, 1, modeName + ": reset count unchanged");
        expectEquals(subjectObserved->processCount, baselineProcessCount,
                     modeName + ": process count unchanged by failed prepare");
        expect(juce::exactlyEqual(subjectObserved->stateValue, baselineState),
               modeName + ": band processor state unchanged after failed prepare");

        subjectObserved->failure = BandPrepareFailure::none;
        const auto subjectOutput = runStream(subject, continuationInput, {13, 29, 64, 150}).output;
        const auto controlOutput = runStream(control, continuationInput, {13, 29, 64, 150}).output;
        const double difference = maxAbsDifference(subjectOutput, controlOutput);
        expect(juce::exactlyEqual(difference, 0.0),
               modeName + ": continued audio bit-identical to control max difference "
                   + juce::String(difference, 15));
        expect(allSamplesFinite(subjectOutput), modeName + ": continued audio finite");
        expect(subjectObserved->processCount > baselineProcessCount,
               modeName + ": registered band processor remains active");
        expectEquals(subjectObserved->processCount, controlObserved->processCount,
                     modeName + ": registered band processor callback count matches control");
        expect(juce::exactlyEqual(subjectObserved->stateValue, controlObserved->stateValue),
               modeName + ": band processor state matches control after continuation");
    }

    for (BandPrepareFailure mode : {BandPrepareFailure::runtimeError, BandPrepareFailure::badAlloc}) {
        const juce::String modeName = mode == BandPrepareFailure::runtimeError ? "runtime_error" : "bad_alloc";
        dtcwpt::DTCWPTProcessor subject;
        dtcwpt::DTCWPTProcessor control;
        auto subjectBand = std::make_unique<StatefulGainBandProcessor>();
        auto controlBand = std::make_unique<StatefulGainBandProcessor>();
        auto* subjectObserved = subjectBand.get();
        auto* controlObserved = controlBand.get();
        subject.setBandProcessor(std::move(subjectBand));
        control.setBandProcessor(std::move(controlBand));
        subject.prepareToPlay(kSampleRate, kPreparedBlockSize, topologyA, 2);
        control.prepareToPlay(kSampleRate, kPreparedBlockSize, topologyA, 2);
        (void) runStream(subject, warmupInput, {kPreparedBlockSize});
        (void) runStream(control, warmupInput, {kPreparedBlockSize});

        const auto baselineTopology = subject.getTopology();
        const int baselineLatency = subject.getLatency();
        const int baselineTail = subject.getTailLengthSamples();
        const double baselineState = subjectObserved->stateValue;
        const int baselineProcessCount = subjectObserved->processCount;

        bool threwExpected = false;
        bool threwOther = false;
        try {
            subject.setBandProcessor(std::make_unique<StatefulGainBandProcessor>(mode));
        } catch (const std::runtime_error&) {
            threwExpected = mode == BandPrepareFailure::runtimeError;
        } catch (const std::bad_alloc&) {
            threwExpected = mode == BandPrepareFailure::badAlloc;
        } catch (...) {
            threwOther = true;
        }
        expect(threwExpected, modeName + ": setBandProcessor throws expected exception");
        expect(!threwOther, modeName + ": setBandProcessor throws only expected exception");
        expect(subject.getTopology() == baselineTopology, modeName + ": setBandProcessor keeps topology");
        expectEquals(subject.getLatency(), baselineLatency, modeName + ": setBandProcessor keeps latency");
        expectEquals(subject.getTailLengthSamples(), baselineTail, modeName + ": setBandProcessor keeps tail");
        expectEquals(subjectObserved->prepareCount, 1, modeName + ": old processor prepare count unchanged");
        expectEquals(subjectObserved->resetCount, 1, modeName + ": old processor reset count unchanged");
        expectEquals(subjectObserved->processCount, baselineProcessCount,
                     modeName + ": old processor process count unchanged by failed swap");
        expect(juce::exactlyEqual(subjectObserved->stateValue, baselineState),
               modeName + ": old processor state unchanged after failed swap");

        const auto subjectOutput = runStream(subject, continuationInput, {13, 29, 64, 150}).output;
        const auto controlOutput = runStream(control, continuationInput, {13, 29, 64, 150}).output;
        const double difference = maxAbsDifference(subjectOutput, controlOutput);
        expect(juce::exactlyEqual(difference, 0.0),
               modeName + ": old band processor output bit-identical to control max difference "
                   + juce::String(difference, 15));
        expect(subjectObserved->processCount > baselineProcessCount,
               modeName + ": old band processor remains active after failed swap");
        expectEquals(subjectObserved->processCount, controlObserved->processCount,
                     modeName + ": old band processor callback count matches control");
        expect(juce::exactlyEqual(subjectObserved->stateValue, controlObserved->stateValue),
               modeName + ": old band processor state matches control after continuation");
    }
}

void testStrongExceptionSafetyBankPrepare() {
    auto planA = dtcwpt::detail::compileFilterBankPlan(TopologySpec::octaveBand(3));
    const auto planB = dtcwpt::detail::compileFilterBankPlan(TopologySpec::fullPacket(4));
    constexpr int blockSize = 64;
    constexpr int numChannels = 2;
    planA.leafSubbandDelays = {1, 0, 2, 1};
    auto invalidPlan = planA;
    invalidPlan.leafSubbandDelays.back() = -1;
    const auto warmup = seededWhiteNoise(128, 3101U);
    const auto continuation = seededWhiteNoise(96, 3102U);

    for (int invalidSize : {0, -1}) {
        bool rejected = false;
        try {
            dtcwpt::detail::DelayBuffer invalid(1, invalidSize);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        expect(rejected, "delay buffer rejects non-positive block size");
    }
    std::size_t analysisAllocations = 0;
    {
        dtcwpt::detail::DualTreeAnalysisBank probe;
        probe.prepare(planA, blockSize, numChannels);
        analysisAllocations = countAllocationsDuring([&] {
            probe.prepare(planB, blockSize, 1);
        });
    }
    expect(analysisAllocations > 0, "analysis bank prepare allocates at least once");
    const std::array<std::size_t, 3> analysisTargets{
        1,
        std::max<std::size_t>(1, analysisAllocations / 2),
        analysisAllocations
    };
    for (std::size_t target : analysisTargets) {
        dtcwpt::detail::DualTreeAnalysisBank subject;
        dtcwpt::detail::DualTreeAnalysisBank control;
        subject.prepare(planA, blockSize, numChannels);
        control.prepare(planA, blockSize, numChannels);
        subject.processChannel(0, warmup.data(), 64);
        control.processChannel(0, warmup.data(), 64);
        subject.processChannel(1, warmup.data() + 64, 64);
        control.processChannel(1, warmup.data() + 64, 64);

        bool rejected = false;
        try {
            subject.prepare(invalidPlan, blockSize, numChannels);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        expect(rejected, "negative leaf delay rejected before changing warmed analysis bank");
        bool threwBadAlloc = false;
        bool threwOther = false;
        bool injectorFired = false;
        {
            ScopedAllocationFailureInjector injector(target);
            try {
                subject.prepare(planB, blockSize, 1);
            } catch (const std::bad_alloc&) {
                threwBadAlloc = true;
            } catch (...) {
                threwOther = true;
            }
            injectorFired = injector.hasFailed();
        }
        expect(injectorFired, "analysis bank allocation injector fires");
        expect(threwBadAlloc && !threwOther, "analysis bank prepare throws std::bad_alloc");

        subject.processChannel(0, continuation.data(), 64);
        control.processChannel(0, continuation.data(), 64);
        bool match = true;
        for (int channel = 0; channel < numChannels; ++channel) {
            for (int band = 0; band < 4; ++band) {
                const auto subjectCount = subject.bandSampleCount(channel, band);
                const auto controlCount = control.bandSampleCount(channel, band);
                if (subjectCount != controlCount) {
                    match = false;
                    continue;
                }
                const double* const subjectRe = subject.realBandData(channel, band);
                const double* const controlRe = control.realBandData(channel, band);
                const double* const subjectIm = subject.imagBandData(channel, band);
                const double* const controlIm = control.imagBandData(channel, band);
                if (subjectRe == nullptr || controlRe == nullptr
                    || subjectIm == nullptr || controlIm == nullptr) {
                    match = false;
                    continue;
                }
                for (std::size_t index = 0; index < subjectCount; ++index) {
                    if (!juce::exactlyEqual(subjectRe[index], controlRe[index])
                        || !juce::exactlyEqual(subjectIm[index], controlIm[index])) {
                        match = false;
                    }
                }
            }
        }
        expect(match, "analysis bank keeps previous prepared state after failed prepare");
    }

    std::size_t synthesisAllocations = 0;
    {
        dtcwpt::detail::DualTreeSynthesisBank probe;
        probe.prepare(planA, numChannels);
        synthesisAllocations = countAllocationsDuring([&] {
            probe.prepare(planB, 1);
        });
    }
    expect(synthesisAllocations > 0, "synthesis bank prepare allocates at least once");
    const std::array<std::size_t, 3> synthesisTargets{
        1,
        std::max<std::size_t>(1, synthesisAllocations / 2),
        synthesisAllocations
    };
    for (std::size_t target : synthesisTargets) {
        dtcwpt::detail::DualTreeAnalysisBank analysis;
        analysis.prepare(planA, blockSize, 1);
        dtcwpt::detail::DualTreeSynthesisBank subject;
        dtcwpt::detail::DualTreeSynthesisBank control;
        subject.prepare(planA, 1);
        control.prepare(planA, 1);

        std::array<double, 64> warmupSubject{};
        std::array<double, 64> warmupControl{};
        analysis.processChannel(0, warmup.data(), 64);
        subject.processChannelAndAverage(0, analysis, warmupSubject.data(), 64, 0);
        control.processChannelAndAverage(0, analysis, warmupControl.data(), 64, 0);
        bool warmupMatch = true;
        for (std::size_t index = 0; index < warmupSubject.size(); ++index) {
            if (!juce::exactlyEqual(warmupSubject[index], warmupControl[index])) {
                warmupMatch = false;
            }
        }
        expect(warmupMatch, "synthesis bank warmup matches control before failure");

        bool threwBadAlloc = false;
        bool threwOther = false;
        bool injectorFired = false;
        {
            ScopedAllocationFailureInjector injector(target);
            try {
                subject.prepare(planB, 1);
            } catch (const std::bad_alloc&) {
                threwBadAlloc = true;
            } catch (...) {
                threwOther = true;
            }
            injectorFired = injector.hasFailed();
        }
        expect(injectorFired, "synthesis bank allocation injector fires");
        expect(threwBadAlloc && !threwOther, "synthesis bank prepare throws std::bad_alloc");

        std::array<double, 64> continuationSubject{};
        std::array<double, 64> continuationControl{};
        analysis.processChannel(0, continuation.data(), 64);
        subject.processChannelAndAverage(0, analysis, continuationSubject.data(), 64, 64);
        control.processChannelAndAverage(0, analysis, continuationControl.data(), 64, 64);
        bool match = true;
        double peak = 0.0;
        for (std::size_t index = 0; index < continuationSubject.size(); ++index) {
            if (!juce::exactlyEqual(continuationSubject[index], continuationControl[index])) {
                match = false;
            }
            peak = std::max(peak, std::abs(continuationControl[index]));
        }
        expect(match, "synthesis bank keeps previous prepared state after failed prepare");
        expect(peak > 0.0, "synthesis bank continues producing non-zero output after failed prepare");
    }
}

void testRealtimeAllocationAndNoexcept() {
    const auto config = dtcwpt::Topology::fullPacket(4);
    constexpr int oversizedLength = 4 * kPreparedBlockSize + 13;
    juce::AudioBuffer<double> normal(2, kPreparedBlockSize);
    juce::AudioBuffer<double> zero(2, 0);
    juce::AudioBuffer<double> one(2, 1);
    juce::AudioBuffer<double> prime(2, 13);
    juce::AudioBuffer<double> oversized(2, oversizedLength);
    juce::AudioBuffer<double> sidechainNormal(2, kPreparedBlockSize);
    juce::AudioBuffer<double> sidechainZero(2, 0);
    juce::AudioBuffer<double> sidechainPrime(2, 13);
    juce::AudioBuffer<double> sidechainOversized(2, oversizedLength);
    juce::AudioBuffer<double> sidechainMono(1, kPreparedBlockSize);
    juce::AudioBuffer<double> sidechainMismatchedLength(2, 13);
    juce::AudioBuffer<double> mainMono(1, kPreparedBlockSize);
    juce::AudioBuffer<double> mainThreeChannels(3, kPreparedBlockSize);

    for (auto* buffer : {&normal, &one, &prime, &oversized, &sidechainNormal, &sidechainPrime, &sidechainOversized,
                         &sidechainMono, &sidechainMismatchedLength, &mainMono, &mainThreeChannels}) {
        buffer->clear();
        for (int channel = 0; channel < buffer->getNumChannels(); ++channel) {
            const int samples = buffer->getNumSamples();
            for (int index = 0; index < samples; ++index) {
                const double value = 0.2 * std::sin(0.11 * static_cast<double>(index + channel * 17));
                buffer->setSample(channel, index, value);
            }
        }
    }

    {
        dtcwpt::DTCWPTProcessor plain;
        plain.setBandProcessor(nullptr);
        plain.prepareToPlay(kSampleRate, kPreparedBlockSize, config, 2);

        dtcwpt_test::AllocationCounter counter;
        {
            dtcwpt_test::AllocationScope scope(counter);
            plain.processBlock(normal);
            plain.processBlock(zero);
            plain.processBlock(one);
            plain.processBlock(prime);
            plain.processBlock(oversized);
            plain.processBlock(normal, &sidechainNormal);
            plain.processBlock(normal, &sidechainNormal);
            plain.processBlock(prime, &sidechainPrime);
            plain.processBlock(oversized, &sidechainOversized);
            plain.processBlock(zero, &sidechainZero);
            plain.reset();
        }
        expectEquals(counter.getAllocationCount(), static_cast<std::size_t>(0),
                     "processBlock without BandProcessor performs zero allocations");
        expectEquals(counter.getDeallocationCount(), static_cast<std::size_t>(0),
                     "processBlock without BandProcessor performs zero deallocations");
        expectEquals(counter.getTotalHeapOperations(), static_cast<std::size_t>(0),
                     "processBlock without BandProcessor performs zero heap operations including reset");
    }

    {
        dtcwpt::DTCWPTProcessor processor;
        processor.setBandProcessor(dtcwpt::makeLambdaProcessor([](int, double* re, double* im, size_t numSamples) {
            for (size_t index = 0; index < numSamples; ++index) {
                re[index] *= 0.5;
                im[index] *= 0.5;
            }
        }));
        processor.prepareToPlay(kSampleRate, kPreparedBlockSize, config, 2);

        dtcwpt_test::AllocationCounter counter;
        {
            dtcwpt_test::AllocationScope scope(counter);
            processor.processBlock(normal);
            processor.processBlock(zero);
            processor.processBlock(one);
            processor.processBlock(prime);
            processor.processBlock(oversized);
            processor.processBlock(mainMono);
            processor.processBlock(mainThreeChannels);
            processor.processBlock(normal, &sidechainNormal);
            processor.processBlock(normal, &sidechainNormal);
            processor.processBlock(normal, &sidechainMono);
            processor.processBlock(normal, &sidechainMismatchedLength);
            processor.processBlock(prime, &sidechainPrime);
            processor.processBlock(oversized, &sidechainOversized);
            processor.processBlock(zero, &sidechainZero);
            processor.processBlock(zero, &sidechainZero);
            processor.reset();
        }
        expectEquals(counter.getAllocationCount(), static_cast<std::size_t>(0),
                     "processBlock with sidechain performs zero allocations for all block forms");
        expectEquals(counter.getDeallocationCount(), static_cast<std::size_t>(0),
                     "processBlock with sidechain performs zero deallocations for all block forms");
        expectEquals(counter.getTotalHeapOperations(), static_cast<std::size_t>(0),
                     "processBlock with sidechain performs zero heap operations for all block forms");
    }
}

void testDenormalsDisabledDuringProcessBlock() {
    juce::FloatVectorOperations::disableDenormalisedNumberSupport(false);
    expect(!juce::FloatVectorOperations::areDenormalsDisabled(),
           "denormals are enabled before processBlock");

    bool callbackRan = false;
    bool disabledInsideCallback = false;
    dtcwpt::DTCWPTProcessor processor;
    processor.setBandProcessor(dtcwpt::makeLambdaProcessor(
        [&](int, double*, double*, std::size_t) {
            callbackRan = true;
            disabledInsideCallback = juce::FloatVectorOperations::areDenormalsDisabled();
        }));
    processor.prepareToPlay(kSampleRate, kPreparedBlockSize, dtcwpt::Topology::fullPacket(3), 1);

    juce::AudioBuffer<double> buffer(1, kPreparedBlockSize);
    buffer.clear();
    processor.processBlock(buffer);

    expect(callbackRan, "band callback ran");
    expect(disabledInsideCallback, "denormals are disabled while band callbacks run");
    expect(!juce::FloatVectorOperations::areDenormalsDisabled(),
           "processBlock restores the caller's denormal mode");

    dtcwpt::DTCWPTProcessor unprepared;
    unprepared.processBlock(buffer);
    expect(!juce::FloatVectorOperations::areDenormalsDisabled(),
           "unprepared processBlock leaves the caller's denormal mode unchanged");
}

}

class CoreLifecycleAndRealtimeSafetyTests : public juce::UnitTest {
public:
    CoreLifecycleAndRealtimeSafetyTests()
        : juce::UnitTest("CoreLifecycleAndRealtimeSafetyTests") {
    }

    void runTest() override {
        const dtcwpt_test::ScopedActiveUnitTest activeUnitTestScope(*this);
        beginTest("AllocationCounter positive controls track new, aligned new and libc allocations");
        testAllocationCounterPositiveControls();

        beginTest("Unprepared processor calls are safe");
        testUnpreparedProcessorSafety();

        beginTest("Zero-sample DelayBuffer holds no ring and passes samples through");
        testZeroDelayBufferHoldsNoRing();

        beginTest("Analysis bank allocates delay rings only for bands with a non-zero delay");
        testAnalysisBankAllocatesDelayRingsOnlyForDelayedBands();

        beginTest("reset clears stream state without allocation and restarts fresh");
        testResetContract();

        beginTest("Re-prepare switches topology, format and host channel layout cleanly");
        testReprepareContract();

        beginTest("Failed re-prepare with std::invalid_argument leaves prior state intact");
        testStrongExceptionSafetyInvalidArguments();

        beginTest("Failed re-prepare allocations leave prior state intact");
        testStrongExceptionSafetyAllocationFailures();

        beginTest("Failed band processor prepare and swap leave prior engine and band state intact");
        testStrongExceptionSafetyBandProcessorPrepareFailures();

        beginTest("Failed analysis and synthesis bank prepare keep prior state intact");
        testStrongExceptionSafetyBankPrepare();

        beginTest("Realtime entry points are noexcept and allocation-free");
        testRealtimeAllocationAndNoexcept();

        beginTest("processBlock disables denormal arithmetic for its duration");
        testDenormalsDisabledDuringProcessBlock();
    }
};

static CoreLifecycleAndRealtimeSafetyTests coreLifecycleAndRealtimeSafetyTests;
