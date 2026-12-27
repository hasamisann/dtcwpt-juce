#include "../util/SignalLab.h"
#include "../util/SpecAssertions.h"
#include "../util/TopologyFixtures.h"

#include <dtcwpt/dtcwpt_band_processor.h>
#include <dtcwpt/dtcwpt_complex_utils.h>
#include <dtcwpt/dtcwpt_processor.h>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using namespace dtcwpt_test;

namespace {

constexpr double kSampleRate = 48000.0;
constexpr int kPreparedBlockSize = 64;
constexpr double kTwoPi = 6.28318530717958647692;

static_assert(std::is_same_v<decltype(&dtcwpt::BandProcessor::processAllBands),
                             void (dtcwpt::BandProcessor::*)(const dtcwpt::BandData&)>,
              "processAllBands receives BandData as const");

class OrderAndEnergyBandProcessor : public dtcwpt::BandProcessor {
public:
    void prepare(double, int, int numBands, int) override {
        energies.assign(static_cast<std::size_t>(numBands), 0.0);
    }

    void reset() noexcept override {
        std::fill(energies.begin(), energies.end(), 0.0);
    }

    void processAllBands(const dtcwpt::BandData& data) override {
        if (static_cast<int>(data.inputStartSample) < warmupInputSample) {
            return;
        }
        for (int channel = 0; channel < data.numChannels; ++channel) {
            for (int band = 0; band < data.numBands; ++band) {
                const auto& view = data.bands[static_cast<std::size_t>(channel)][static_cast<std::size_t>(band)];
                double energy = 0.0;
                for (std::size_t index = 0; index < view.numSamples; ++index) {
                    energy += view.re[index] * view.re[index] + view.im[index] * view.im[index];
                }
                energies[static_cast<std::size_t>(band)] += energy;
            }
        }
    }

    int warmupInputSample = 0;
    std::vector<double> energies;
};

std::unique_ptr<dtcwpt::DTCWPTProcessor> prepareProcessor(
    const TopologySpec& config,
    int channels,
    std::unique_ptr<dtcwpt::BandProcessor> bandProcessor = {}) {
    auto processor = std::make_unique<dtcwpt::DTCWPTProcessor>();
    if (bandProcessor) {
        processor->setBandProcessor(std::move(bandProcessor));
    }
    processor->prepareToPlay(kSampleRate, kPreparedBlockSize, config, channels);
    return processor;
}

void testFrequencyOrderRoutesBands() {
    const auto config = TopologySpec::fullPacket(3);

    dtcwpt::DTCWPTProcessor processor;
    auto accumulator = std::make_unique<OrderAndEnergyBandProcessor>();
    auto* observed = accumulator.get();
    observed->warmupInputSample = 1024;
    processor.setBandProcessor(std::move(accumulator));
    processor.prepareToPlay(kSampleRate, 1024, config, 1);

    constexpr int totalSamples = 4096;
    bool measuredAny = false;
    for (std::size_t bandIndex = 0; bandIndex < config.bands().size(); ++bandIndex) {
        const auto range = config.bands()[bandIndex].frequencyRange();
        const double frequency = 0.5 * (range.lo + range.hi) * kSampleRate * 0.5;
        const auto sine = singleSine(totalSamples, frequency, kSampleRate, 0.5, 0.0);
        processor.reset();
        auto signal = makeMultiChannelSignal(1, sine);
        runStream(processor, signal, {64});
        measuredAny = measuredAny || !observed->energies.empty();
        expect(observed->energies.size() == config.bands().size(),
               "energy buffer size matches band count");
        if (observed->energies.size() != config.bands().size()) {
            return;
        }
        const double ownEnergy = observed->energies[bandIndex];
        std::size_t maximumIndex = 0;
        for (std::size_t other = 0; other < observed->energies.size(); ++other) {
            if (observed->energies[other] > observed->energies[maximumIndex]) {
                maximumIndex = other;
            }
        }
        expect(maximumIndex == bandIndex,
               "index " + juce::String(static_cast<int>(bandIndex))
                   + " center " + juce::String(frequency, 1)
                   + " should have maximum energy at its band index");
        expect(ownEnergy > 0.0, "band energy positive");
    }
    expect(measuredAny, "band energy measurements ran");
}

void testLinearSuperpositionAndRotation() {
    const auto config = dtcwpt::Topology::fullPacket(3);
    const auto noise = seededWhiteNoise(512, 303U);
    const auto tone = multiToneSum(512, {440.0, 1500.0}, kSampleRate, 0.2, 0.25);
    std::vector<double> inputSignal(512, 0.0);
    for (std::size_t index = 0; index < inputSignal.size(); ++index) {
        inputSignal[index] = 0.4 * noise[index] + tone[index];
    }
    auto stereoInput = MultiChannelSignal{inputSignal, std::vector<double>(512, 0.0)};
    for (std::size_t index = 0; index < stereoInput[1].size(); ++index) {
        stereoInput[1][index] = 0.3 * noise[511 - index] - 0.5 * tone[index];
    }

    auto passthrough = prepareProcessor(config, 2,
        dtcwpt::makeLambdaProcessor([](int, double*, double*, size_t) {}));
    const auto reference = runStream(*passthrough, stereoInput, {kPreparedBlockSize}).output;

    constexpr double gain = 0.37;
    auto scaling = prepareProcessor(config, 2,
        dtcwpt::makeLambdaProcessor([](int, double* re, double* im, size_t numSamples) {
            for (size_t index = 0; index < numSamples; ++index) {
                re[index] *= gain;
                im[index] *= gain;
            }
        }));
    const auto scaledOutput = runStream(*scaling, stereoInput, {kPreparedBlockSize}).output;
    MultiChannelSignal expectedScaled(2, std::vector<double>(reference[0].size(), 0.0));
    for (std::size_t channel = 0; channel < reference.size(); ++channel) {
        for (std::size_t index = 0; index < reference[channel].size(); ++index) {
            expectedScaled[channel][index] = gain * reference[channel][index];
        }
    }
    expect(maxAbsDifference(expectedScaled, scaledOutput) <= 1.0e-12,
           "scaling every band scales reconstruction by gain");

    auto zeroing = prepareProcessor(config, 2,
        dtcwpt::makeLambdaProcessor([](int, double* re, double* im, size_t numSamples) {
            std::fill(re, re + numSamples, 0.0);
            std::fill(im, im + numSamples, 0.0);
        }));
    const auto zeroOutput = runStream(*zeroing, stereoInput, {kPreparedBlockSize}).output;
    double zeroMaximum = 0.0;
    for (const auto& channel : zeroOutput) {
        for (double sample : channel) {
            if (!std::isfinite(sample)) {
                zeroMaximum = std::numeric_limits<double>::infinity();
                break;
            }
            zeroMaximum = std::max(zeroMaximum, std::abs(sample));
        }
        if (!std::isfinite(zeroMaximum)) {
            break;
        }
    }
    expect(std::isfinite(zeroMaximum) && zeroMaximum <= 1.0e-15,
           "zeroing all bands yields silence, max " + juce::String(zeroMaximum, 15));

    struct RotationResult {
        double cosineCorrelation = 0.0;
        double sineCorrelation = 0.0;
        double energyRatio = 0.0;
    };

    auto measureRotation = [&](bool positiveQuarterTurn) {
        const auto targetRange = config.bands()[1].frequencyRange();
        const double frequency = 0.5 * (targetRange.lo + targetRange.hi) * kSampleRate * 0.5;
        constexpr int totalSamples = 2048;
        const auto sine = singleSine(totalSamples, frequency, kSampleRate, 0.5, 0.0);

        auto rotation = prepareProcessor(config, 1,
            dtcwpt::makeLambdaProcessor([positiveQuarterTurn](int, double* re, double* im, size_t numSamples) {
                for (size_t index = 0; index < numSamples; ++index) {
                    const double currentRe = re[index];
                    const double currentIm = im[index];
                    if (positiveQuarterTurn) {
                        re[index] = -currentIm;
                        im[index] = currentRe;
                    } else {
                        re[index] = currentIm;
                        im[index] = -currentRe;
                    }
                }
            }));
        const int latency = rotation->getLatency();
        auto rotatedResult = runStream(*rotation, makeMultiChannelSignal(1, sine), {kPreparedBlockSize},
                                       nullptr, SidechainRouting::none, latency);
        const auto& rotated = rotatedResult.output[0];
        expect(rotated.size() == sine.size() + static_cast<std::size_t>(latency),
               "rotated output length spans input plus latency");

        const int begin = latency + 512;
        const int end = latency + static_cast<int>(sine.size());
        double sumRotatedSquared = 0.0;
        double sumCosSquared = 0.0;
        double sumSinSquared = 0.0;
        double sumRotatedCos = 0.0;
        double sumRotatedSin = 0.0;
        for (int index = begin; index < end; ++index) {
            const int inputIndex = index - latency;
            const double angle = kTwoPi * frequency * static_cast<double>(inputIndex) / kSampleRate;
            const double referenceCos = 0.5 * std::cos(angle);
            const double referenceSin = 0.5 * std::sin(angle);
            const double value = rotated[static_cast<std::size_t>(index)];
            sumRotatedSquared += value * value;
            sumCosSquared += referenceCos * referenceCos;
            sumSinSquared += referenceSin * referenceSin;
            sumRotatedCos += value * referenceCos;
            sumRotatedSin += value * referenceSin;
        }
        RotationResult result;
        result.cosineCorrelation = sumRotatedCos / std::sqrt(sumRotatedSquared * sumCosSquared);
        result.sineCorrelation = sumRotatedSin / std::sqrt(sumRotatedSquared * sumSinSquared);
        result.energyRatio = sumRotatedSquared / sumCosSquared;
        return result;
    };

    const RotationResult plusQuarterTurn = measureRotation(true);
    const RotationResult minusQuarterTurn = measureRotation(false);
    expect(std::abs(plusQuarterTurn.cosineCorrelation) < 0.15,
           "positive 90-degree rotation residual cosine correlation "
               + juce::String(plusQuarterTurn.cosineCorrelation, 4));
    expect(std::abs(minusQuarterTurn.cosineCorrelation) < 0.15,
           "negative 90-degree rotation residual cosine correlation "
               + juce::String(minusQuarterTurn.cosineCorrelation, 4));
    expect(plusQuarterTurn.sineCorrelation > 0.95,
           "positive 90-degree rotation signed sine correlation "
               + juce::String(plusQuarterTurn.sineCorrelation, 4));
    expect(minusQuarterTurn.sineCorrelation < -0.95,
           "negative 90-degree rotation signed sine correlation "
               + juce::String(minusQuarterTurn.sineCorrelation, 4));
    expect(plusQuarterTurn.sineCorrelation * minusQuarterTurn.sineCorrelation < 0.0,
           "positive and negative rotations produce opposite signed quadrature correlation");
    expect(std::abs(plusQuarterTurn.energyRatio - 1.0) < 0.05,
           "positive 90-degree rotation output unit energy ratio "
               + juce::String(plusQuarterTurn.energyRatio, 5));
    expect(std::abs(minusQuarterTurn.energyRatio - 1.0) < 0.05,
           "negative 90-degree rotation output unit energy ratio "
               + juce::String(minusQuarterTurn.energyRatio, 5));
}

class PerBandCountingProcessor : public dtcwpt::BandProcessor {
public:
    void prepare(double, int, int, int) override {
    }

    void reset() noexcept override {
        bandIndices.clear();
        sampleCounts.clear();
    }

    void processBand(int bandIndex, double* re, double* im, size_t numSamples) override {
        bandIndices.push_back(bandIndex);
        sampleCounts.push_back(numSamples);
        const double gain = 0.5 + 0.1 * static_cast<double>(bandIndex);
        for (size_t index = 0; index < numSamples; ++index) {
            re[index] *= gain;
            im[index] *= gain;
        }
    }

    std::vector<int> bandIndices;
    std::vector<size_t> sampleCounts;
};

void testDefaultDelegationAndLambdaProcessor() {
    const auto config = dtcwpt::Topology::fullPacket(2);
    const auto input = makeMultiChannelSignal(2, seededWhiteNoise(128, 505U));

    dtcwpt::DTCWPTProcessor delegateProcessor;
    auto counting = std::make_unique<PerBandCountingProcessor>();
    auto* counted = counting.get();
    delegateProcessor.setBandProcessor(std::move(counting));
    delegateProcessor.prepareToPlay(kSampleRate, kPreparedBlockSize, config, 2);
    const auto delegatedOutput = runStream(delegateProcessor, input, {kPreparedBlockSize}).output;

    expectEquals(static_cast<int>(counted->bandIndices.size()), 16,
                 "default processAllBands calls processBand for each channel and band per callback");
    const std::vector<int> expectedIndices{0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3};
    expect(counted->bandIndices == expectedIndices,
           "default processAllBands iterates channels then bands in order");
    bool allBandSampleCountsMatch = true;
    for (size_t count : counted->sampleCounts) {
        allBandSampleCountsMatch = allBandSampleCountsMatch && count == 16;
    }
    expect(allBandSampleCountsMatch, "full depth-2 block gives 16 subband samples per band");

    auto referenceProcessor = prepareProcessor(config, 2,
        dtcwpt::makeLambdaProcessor([](int bandIndex, double* re, double* im, size_t numSamples) {
            const double gain = 0.5 + 0.1 * static_cast<double>(bandIndex);
            for (size_t index = 0; index < numSamples; ++index) {
                re[index] *= gain;
                im[index] *= gain;
            }
        }));
    const auto referenceOutput = runStream(*referenceProcessor, input, {kPreparedBlockSize}).output;
    expect(maxAbsDifference(delegatedOutput, referenceOutput) <= 1.0e-12,
           "default processBand delegation matches lambda processor output");

    dtcwpt::DTCWPTProcessor lambdaProcessor;
    std::vector<int> lambdaBands;
    std::vector<size_t> lambdaSamples;
    lambdaProcessor.setBandProcessor(dtcwpt::makeLambdaProcessor(
        [&lambdaBands, &lambdaSamples](int bandIndex, double* re, double* im, size_t numSamples) {
            lambdaBands.push_back(bandIndex);
            lambdaSamples.push_back(numSamples);
            for (size_t index = 0; index < numSamples; ++index) {
                re[index] *= 0.25;
                im[index] *= 0.25;
            }
        }));
    lambdaProcessor.prepareToPlay(kSampleRate, kPreparedBlockSize, config, 2);
    const auto lambdaOutput = runStream(lambdaProcessor, input, {kPreparedBlockSize}).output;

    expect(lambdaBands == expectedIndices,
           "makeLambdaProcessor invokes lambda for each band and channel in order");
    bool allLambdaSamplesMatch = !lambdaSamples.empty();
    for (size_t count : lambdaSamples) {
        allLambdaSamplesMatch = allLambdaSamplesMatch && count == 16;
    }
    expect(allLambdaSamplesMatch, "lambda receives subband sample counts per band and channel");

    auto passthroughProcessor = prepareProcessor(config, 2,
        dtcwpt::makeLambdaProcessor([](int, double*, double*, size_t) {}));
    const auto passthroughOutput = runStream(*passthroughProcessor, input, {kPreparedBlockSize}).output;
    MultiChannelSignal expectedScaled(2, std::vector<double>(passthroughOutput[0].size(), 0.0));
    for (std::size_t channel = 0; channel < passthroughOutput.size(); ++channel) {
        for (std::size_t index = 0; index < passthroughOutput[channel].size(); ++index) {
            expectedScaled[channel][index] = 0.25 * passthroughOutput[channel][index];
        }
    }
    expect(maxAbsDifference(expectedScaled, lambdaOutput) <= 1.0e-12,
           "lambda processor modifications affect reconstructed output");
}

void testMakeLambdaProcessorRejectsEmptyFunction() {
    bool threwInvalidArgument = false;
    try {
        auto processor = dtcwpt::makeLambdaProcessor(dtcwpt::BandProcessorFunc{});
    } catch (const std::invalid_argument&) {
        threwInvalidArgument = true;
    }
    expect(threwInvalidArgument, "empty function is rejected with std::invalid_argument");

    void (*nullCallback)(int, double*, double*, size_t) = nullptr;
    bool threwForNullPointer = false;
    try {
        auto processor = dtcwpt::makeLambdaProcessor(nullCallback);
    } catch (const std::invalid_argument&) {
        threwForNullPointer = true;
    }
    expect(threwForNullPointer, "null function pointer is rejected with std::invalid_argument");
}

class EventRecordingBandProcessor : public dtcwpt::BandProcessor {
public:
    EventRecordingBandProcessor(std::string nameIn, std::vector<std::string>* eventsIn)
        : name(std::move(nameIn))
        , events(eventsIn) {
    }

    void prepare(double, int, int, int) override {
        events->push_back(name + ":prepare");
    }

    void reset() noexcept override {
        events->push_back(name + ":reset");
    }

    void processAllBands(const dtcwpt::BandData& data) override {
        events->push_back(name + ":processAllBands");
        (void) data;
    }

    std::string name;
    std::vector<std::string>* events = nullptr;
};

class LifecycleBandProcessor : public dtcwpt::BandProcessor {
public:
    void prepare(double sampleRate, int maxSamplesPerBand, int numBands, int numChannels) override {
        ++prepareCount;
        lastSampleRate = sampleRate;
        lastMaxSamplesPerBand = maxSamplesPerBand;
        lastNumBands = numBands;
        lastNumChannels = numChannels;
    }

    void reset() noexcept override {
        ++resetCount;
    }

    void processAllBands(const dtcwpt::BandData& data) override {
        for (int channel = 0; channel < data.numChannels; ++channel) {
            for (int band = 0; band < data.numBands; ++band) {
                auto& view = data.bands[static_cast<std::size_t>(channel)][static_cast<std::size_t>(band)];
                std::fill(view.re, view.re + view.numSamples, 0.0);
                std::fill(view.im, view.im + view.numSamples, 0.0);
            }
        }
    }

    int prepareCount = 0;
    int resetCount = 0;
    double lastSampleRate = 0.0;
    int lastMaxSamplesPerBand = 0;
    int lastNumBands = 0;
    int lastNumChannels = 0;
};

void testRegistrationLifecycle() {
    const auto config = dtcwpt::Topology::octaveBand(2);
    constexpr int blockSize = 8;

    {
        dtcwpt::DTCWPTProcessor processor;
        auto lifecycle = std::make_unique<LifecycleBandProcessor>();
        auto* observed = lifecycle.get();
        processor.setBandProcessor(std::move(lifecycle));
        expectEquals(observed->prepareCount, 0,
                     "setBandProcessor before prepare does not prepare immediately");
        expectEquals(observed->resetCount, 0,
                     "setBandProcessor before prepare does not reset immediately");

        processor.prepareToPlay(kSampleRate, blockSize, config, 2);
        expectEquals(observed->prepareCount, 1, "prepareToPlay prepares pre-registered band processor");
        expectEquals(observed->resetCount, 1, "prepareToPlay resets pre-registered band processor");
        expectWithinAbsoluteError(observed->lastSampleRate, kSampleRate, 1.0e-12,
                                  "prepare receives sample rate");
        expectEquals(observed->lastMaxSamplesPerBand, 4, "prepare receives max samples per band");
        expectEquals(observed->lastNumBands, 3, "prepare receives band count");
        expectEquals(observed->lastNumChannels, 2, "prepare receives channel count");
    }

    {
        dtcwpt::DTCWPTProcessor processor;
        processor.prepareToPlay(kSampleRate, blockSize, config, 2);

        auto lifecycle = std::make_unique<LifecycleBandProcessor>();
        auto* observed = lifecycle.get();
        processor.setBandProcessor(std::move(lifecycle));
        expectEquals(observed->resetCount, 1, "setBandProcessor after prepare resets immediately");
        expectEquals(observed->prepareCount, 1, "setBandProcessor after prepare prepares immediately");
        expectWithinAbsoluteError(observed->lastSampleRate, kSampleRate, 1.0e-12,
                                  "late prepare receives sample rate");
        expectEquals(observed->lastMaxSamplesPerBand, 4, "late prepare receives max samples per band");
        expectEquals(observed->lastNumBands, 3, "late prepare receives band count");
        expectEquals(observed->lastNumChannels, 2, "late prepare receives channel count");

        auto input = makeMultiChannelSignal(2, seededWhiteNoise(64, 44U));
        const auto muted = runStream(processor, input, {blockSize}).output;
        double maximum = 0.0;
        for (const auto& channel : muted) {
            for (double sample : channel) {
                if (!std::isfinite(sample)) {
                    maximum = std::numeric_limits<double>::infinity();
                    break;
                }
                maximum = std::max(maximum, std::abs(sample));
            }
            if (!std::isfinite(maximum)) {
                break;
            }
        }
        expect(std::isfinite(maximum) && maximum <= 1.0e-15,
               "active band processor modifies reconstruction");

        processor.setBandProcessor(nullptr);
        processor.reset();
        const int latency = processor.getLatency();
        auto impulseInput = makeMultiChannelSignal(1, std::vector<double>{1.0});
        const auto impulseOutput = runStream(processor, impulseInput, {blockSize}, nullptr,
                                             SidechainRouting::none, latency).output;
        const auto peak = peakIndexAndValue(impulseOutput[0]);
        expectEquals(peak.index, latency, "passthrough restored after nullptr registration");
        expectWithinAbsoluteError(peak.value, 1.0, 1.0e-10,
                                  "passthrough peak restores after nullptr registration");
    }

    {
        dtcwpt::DTCWPTProcessor processor;
        processor.prepareToPlay(kSampleRate, blockSize, config, 2);
        std::vector<std::string> events;
        auto first = std::make_unique<EventRecordingBandProcessor>("A", &events);
        processor.setBandProcessor(std::move(first));
        auto input = makeMultiChannelSignal(2, seededWhiteNoise(blockSize, 45U));
        runStream(processor, input, {blockSize});
        expect(std::find(events.begin(), events.end(), std::string("A:processAllBands")) != events.end(),
               "registered band processor A receives callbacks before swap");

        events.clear();
        auto second = std::make_unique<EventRecordingBandProcessor>("B", &events);
        processor.setBandProcessor(std::move(second));
        runStream(processor, input, {blockSize});
        const std::vector<std::string> expectedEvents{
            "B:prepare", "B:reset", "B:processAllBands"
        };
        expect(events == expectedEvents,
               "prepared BandProcessor swap runs prepare, reset then processAllBands on B only");
        bool sawA = false;
        for (const auto& event : events) {
            sawA = sawA || event.rfind("A:", 0) == 0;
        }
        expect(!sawA, "swapped-out band processor A receives no further callbacks");
    }
}

struct ComplexCase {
    double re = 0.0;
    double im = 0.0;
};

void expectComplexRoundTrip(const std::vector<ComplexCase>& cases) {
    const std::size_t count = cases.size();
    std::vector<double> re(count, 0.0);
    std::vector<double> im(count, 0.0);
    for (std::size_t index = 0; index < count; ++index) {
        re[index] = cases[index].re;
        im[index] = cases[index].im;
    }

    std::vector<double> mag(count, 0.0);
    std::vector<double> phase(count, 0.0);
    std::vector<double> backRe(count, 0.0);
    std::vector<double> backIm(count, 0.0);
    dtcwpt::complexToMagPhase(re.data(), im.data(), mag.data(), phase.data(), count);
    dtcwpt::magPhaseToComplex(mag.data(), phase.data(), backRe.data(), backIm.data(), count);

    for (std::size_t index = 0; index < count; ++index) {
        const double expectedMag = std::hypot(cases[index].re, cases[index].im);
        const double expectedPhase = std::atan2(cases[index].im, cases[index].re);
        const double scale = std::max(1.0, expectedMag);
        expectWithinAbsoluteError(mag[index], expectedMag, 1.0e-12 * scale,
                                  "magnitude conversion");
        expectWithinAbsoluteError(phase[index], expectedPhase, 1.0e-12,
                                  "phase conversion");
        expectWithinAbsoluteError(backRe[index], cases[index].re, 1.0e-12 * scale,
                                  "out-of-place real round trip");
        expectWithinAbsoluteError(backIm[index], cases[index].im, 1.0e-12 * scale,
                                  "out-of-place imaginary round trip");
    }

    std::vector<double> phaseAliasedIm = im;
    std::vector<double> phaseAliasedMag(count, 0.0);
    dtcwpt::complexToMagPhase(re.data(), phaseAliasedIm.data(),
                              phaseAliasedMag.data(), phaseAliasedIm.data(), count);
    for (std::size_t index = 0; index < count; ++index) {
        expectWithinAbsoluteError(phaseAliasedMag[index], mag[index], 1.0e-12,
                                  "phase-aliased magnitude conversion");
        expectWithinAbsoluteError(phaseAliasedIm[index], phase[index], 1.0e-12,
                                  "phase-aliased phase conversion");
    }

    std::vector<double> fullyAliasedRe = re;
    std::vector<double> fullyAliasedIm = im;
    dtcwpt::complexToMagPhase(fullyAliasedRe.data(), fullyAliasedIm.data(),
                              fullyAliasedRe.data(), fullyAliasedIm.data(), count);
    for (std::size_t index = 0; index < count; ++index) {
        expect(juce::exactlyEqual(fullyAliasedRe[index], mag[index]),
               "fully in-place complexToMagPhase magnitude matches out-of-place");
        expect(juce::exactlyEqual(fullyAliasedIm[index], phase[index]),
               "fully in-place complexToMagPhase phase matches out-of-place");
    }
    dtcwpt::magPhaseToComplex(fullyAliasedRe.data(), fullyAliasedIm.data(),
                              fullyAliasedRe.data(), fullyAliasedIm.data(), count);
    for (std::size_t index = 0; index < count; ++index) {
        expect(juce::exactlyEqual(fullyAliasedRe[index], backRe[index]),
               "fully in-place round trip real matches out-of-place");
        expect(juce::exactlyEqual(fullyAliasedIm[index], backIm[index]),
               "fully in-place round trip imaginary matches out-of-place");
    }

    std::vector<double> inPlaceMag = mag;
    std::vector<double> inPlacePhase = phase;
    dtcwpt::magPhaseToComplex(inPlaceMag.data(), inPlacePhase.data(),
                              inPlaceMag.data(), inPlacePhase.data(), count);
    for (std::size_t index = 0; index < count; ++index) {
        const double scale = std::max(1.0, std::hypot(cases[index].re, cases[index].im));
        expectWithinAbsoluteError(inPlaceMag[index], cases[index].re, 1.0e-12 * scale,
                                  "in-place real round trip");
        expectWithinAbsoluteError(inPlacePhase[index], cases[index].im, 1.0e-12 * scale,
                                  "in-place imaginary round trip");
    }

    std::vector<double> crossMag = mag;
    std::vector<double> crossImOut(count, 0.0);
    dtcwpt::magPhaseToComplex(crossMag.data(), phase.data(),
                              crossMag.data(), crossImOut.data(), count);
    for (std::size_t index = 0; index < count; ++index) {
        const double scale = std::max(1.0, std::hypot(cases[index].re, cases[index].im));
        expectWithinAbsoluteError(crossMag[index], cases[index].re, 1.0e-12 * scale,
                                  "cross-aliased real round trip");
        expectWithinAbsoluteError(crossImOut[index], cases[index].im, 1.0e-12 * scale,
                                  "cross-aliased imaginary round trip");
    }

    std::vector<double> phaseAliasedOutput = phase;
    std::vector<double> independentRe(count, 0.0);
    dtcwpt::magPhaseToComplex(mag.data(), phaseAliasedOutput.data(),
                              independentRe.data(), phaseAliasedOutput.data(), count);
    for (std::size_t index = 0; index < count; ++index) {
        const double scale = std::max(1.0, std::hypot(cases[index].re, cases[index].im));
        expectWithinAbsoluteError(independentRe[index], cases[index].re, 1.0e-12 * scale,
                                  "phase-aliased real round trip");
        expectWithinAbsoluteError(phaseAliasedOutput[index], cases[index].im, 1.0e-12 * scale,
                                  "phase-aliased imaginary round trip");
    }
}

void testComplexUtilsConversions() {
    const std::vector<ComplexCase> cases{
        {3.0, 4.0},
        {-3.0, 4.0},
        {-3.0, -4.0},
        {3.0, -4.0},
        {5.0, 0.0},
        {0.0, -5.0},
        {-0.0, 0.0},
        {0.0, -0.0},
        {-0.0, -0.0},
        {-0.0, 2.0},
        {2.0, -0.0},
        {0.0, 0.0},
        {1.0e-15, 0.0},
        {0.0, -1.0e-15},
        {0.6e-15, 0.8e-15},
        {1.0e6, 0.0},
        {0.0, -1.0e6},
        {6.0e5, -8.0e5}
    };
    expectComplexRoundTrip(cases);

    dtcwpt::complexToMagPhase(nullptr, nullptr, nullptr, nullptr, 0);
    dtcwpt::magPhaseToComplex(nullptr, nullptr, nullptr, nullptr, 0);
    expect(true, "zero-length complex conversions accept null pointers");
}

void testComplexMagnitudeRange() {
    const std::vector<ComplexCase> supported{
        {1.0e150, 0.0},
        {0.0, -1.0e150},
        {0.6e150, -0.8e150},
        {1.0e-150, 0.0},
        {0.0, -1.0e-150},
        {0.6e-150, -0.8e-150}
    };
    for (const auto& value : supported) {
        double mag = 0.0;
        double phase = 0.0;
        double backRe = 0.0;
        double backIm = 0.0;
        dtcwpt::complexToMagPhase(&value.re, &value.im, &mag, &phase, 1);
        dtcwpt::magPhaseToComplex(&mag, &phase, &backRe, &backIm, 1);
        const double expectedMag = std::hypot(value.re, value.im);
        expectWithinAbsoluteError(mag, expectedMag, 1.0e-12 * expectedMag,
                                  "magnitude inside the supported range");
        expectWithinAbsoluteError(phase, std::atan2(value.im, value.re), 1.0e-12,
                                  "phase inside the supported range");
        expectWithinAbsoluteError(backRe, value.re, 1.0e-12 * expectedMag,
                                  "real round trip inside the supported range");
        expectWithinAbsoluteError(backIm, value.im, 1.0e-12 * expectedMag,
                                  "imaginary round trip inside the supported range");
    }

    const std::vector<ComplexCase> overflowing{
        {1.0e200, 0.0},
        {0.0, -1.0e200},
        {0.6e200, -0.8e200}
    };
    for (const auto& value : overflowing) {
        double mag = 0.0;
        double phase = 0.0;
        dtcwpt::complexToMagPhase(&value.re, &value.im, &mag, &phase, 1);
        expect(std::isinf(mag) && mag > 0.0,
               "magnitude above the supported range overflows to positive infinity");
        expectWithinAbsoluteError(phase, std::atan2(value.im, value.re), 1.0e-12,
                                  "phase above the supported magnitude range");
    }

    const std::vector<ComplexCase> underflowing{
        {1.0e-200, 0.0},
        {0.0, -1.0e-200},
        {0.6e-200, -0.8e-200}
    };
    for (const auto& value : underflowing) {
        double mag = 1.0;
        double phase = 0.0;
        dtcwpt::complexToMagPhase(&value.re, &value.im, &mag, &phase, 1);
        expect(juce::exactlyEqual(mag, 0.0),
               "magnitude below the supported range underflows to zero");
        expectWithinAbsoluteError(phase, std::atan2(value.im, value.re), 1.0e-12,
                                  "phase below the supported magnitude range");
    }
}

}

class CoreBandProcessorAndComplexTests : public juce::UnitTest {
public:
    CoreBandProcessorAndComplexTests()
        : juce::UnitTest("CoreBandProcessorAndComplexTests") {
    }

    void runTest() override {
        const dtcwpt_test::ScopedActiveUnitTest activeUnitTestScope(*this);
        beginTest("BandData band ordering matches ascending frequency");
        testFrequencyOrderRoutesBands();

        beginTest("Linear superposition, zeroing and 90-degree complex rotation");
        testLinearSuperpositionAndRotation();

        beginTest("Default processAllBands delegation and makeLambdaProcessor");
        testDefaultDelegationAndLambdaProcessor();

        beginTest("makeLambdaProcessor rejects an empty function");
        testMakeLambdaProcessorRejectsEmptyFunction();

        beginTest("BandProcessor registration lifecycle");
        testRegistrationLifecycle();

        beginTest("Complex magnitude/phase conversions out-of-place and in-place");
        testComplexUtilsConversions();

        beginTest("Complex magnitude conversion inside and outside the supported magnitude range");
        testComplexMagnitudeRange();
    }
};

static CoreBandProcessorAndComplexTests coreBandProcessorAndComplexTests;
