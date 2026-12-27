#include "../util/SignalLab.h"
#include "../util/SpecAssertions.h"
#include "../util/TopologyFixtures.h"

#include <dtcwpt/dtcwpt_band_processor.h>
#include <dtcwpt/dtcwpt_processor.h>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace dtcwpt_test;

namespace {

constexpr double kSampleRate = 48000.0;
constexpr double kTwoPi = 6.28318530717958647692;

class EnergyAccumulator : public dtcwpt::BandProcessor {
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

class SingleBandZeroer : public dtcwpt::BandProcessor {
public:
    void prepare(double, int, int, int) override {
    }

    void reset() noexcept override {
    }

    void processBand(int bandIndex, double* re, double* im, size_t numSamples) override {
        if (bandIndex == zeroedBand) {
            std::fill(re, re + numSamples, 0.0);
            std::fill(im, im + numSamples, 0.0);
        }
    }

    int zeroedBand = -1;
};

class TargetBandCapture : public dtcwpt::BandProcessor {
public:
    void prepare(double, int, int numBands, int) override {
        bandCount = static_cast<std::size_t>(numBands);
    }

    void reset() noexcept override {
        real.clear();
        imag.clear();
    }

    void processAllBands(const dtcwpt::BandData& data) override {
        if (targetBand < 0 || targetBand >= data.numBands || data.numChannels < 1) {
            return;
        }
        const auto& view = data.bands[0][static_cast<std::size_t>(targetBand)];
        real.insert(real.end(), view.re, view.re + view.numSamples);
        imag.insert(imag.end(), view.im, view.im + view.numSamples);
    }

    int targetBand = -1;
    std::size_t bandCount = 0;
    std::vector<double> real;
    std::vector<double> imag;
};

class BandShiftCapture : public dtcwpt::BandProcessor {
public:
    void prepare(double, int, int numBands, int) override {
        bandCount = static_cast<std::size_t>(numBands);
    }

    void reset() noexcept override {
        real.clear();
        imag.clear();
        envelope.clear();
        realEnergy = 0.0;
        complexEnergy = 0.0;
    }

    void processAllBands(const dtcwpt::BandData& data) override {
        if (targetBand < 0 || targetBand >= data.numBands || data.numChannels < 1) {
            return;
        }
        const auto& view = data.bands[0][static_cast<std::size_t>(targetBand)];
        const std::uint64_t firstIndex = (data.inputStartSample + stride - 1) / stride;
        const std::size_t required = static_cast<std::size_t>(firstIndex) + view.numSamples;
        if (envelope.size() < required) {
            envelope.resize(required, 0.0);
        }
        for (std::size_t sample = 0; sample < view.numSamples; ++sample) {
            const double re = view.re[sample];
            const double im = view.im[sample];
            real.push_back(re);
            imag.push_back(im);
            realEnergy += re * re;
            complexEnergy += re * re + im * im;
            envelope[static_cast<std::size_t>(firstIndex) + sample] = std::hypot(re, im);
        }
    }

    int targetBand = -1;
    std::uint64_t stride = 1;
    std::size_t bandCount = 0;
    double realEnergy = 0.0;
    double complexEnergy = 0.0;
    std::vector<double> real;
    std::vector<double> imag;
    std::vector<double> envelope;
};

class TotalEnergyAccumulator : public dtcwpt::BandProcessor {
public:
    void prepare(double, int, int, int) override {
        realEnergy = 0.0;
        imagEnergy = 0.0;
    }

    void reset() noexcept override {
        realEnergy = 0.0;
        imagEnergy = 0.0;
    }

    void processAllBands(const dtcwpt::BandData& data) override {
        for (int channel = 0; channel < data.numChannels; ++channel) {
            for (int band = 0; band < data.numBands; ++band) {
                const auto& view = data.bands[static_cast<std::size_t>(channel)][static_cast<std::size_t>(band)];
                for (std::size_t index = 0; index < view.numSamples; ++index) {
                    realEnergy += view.re[index] * view.re[index];
                    imagEnergy += view.im[index] * view.im[index];
                }
            }
        }
    }

    double realEnergy = 0.0;
    double imagEnergy = 0.0;
};

struct SelectivityTopology {
    std::string name;
    TopologySpec config;
};

std::vector<SelectivityTopology> buildSelectivityTopologies() {
    return {
        {"full packet depth 3", dtcwpt::Topology::fullPacket(3)},
        {"full packet depth 4", dtcwpt::Topology::fullPacket(4)},
        {"octave band depth 5", dtcwpt::Topology::octaveBand(5)},
        {"subdivided upper half", dtcwpt::Topology::fromBandDepths({1, 4, 4, 4, 4, 4, 4, 4, 4})}
    };
}

void testCenterResponses() {
    for (const auto& config : {TopologySpec::fullPacket(3), TopologySpec::fullPacket(5), mixedDepthTopology()}) {
        dtcwpt::DTCWPTProcessor processor;
        auto accumulator = std::make_unique<EnergyAccumulator>();
        auto* measured = accumulator.get();
        measured->warmupInputSample = 1024;
        processor.setBandProcessor(std::move(accumulator));
        processor.prepareToPlay(kSampleRate, 1024, config, 1);
        std::vector<std::vector<double>> responses;
        for (const auto cell : config.bands()) {
            processor.reset();
            const double center = (cell.frequencyIndex + 0.5) * kSampleRate / (2 << cell.depth);
            const auto tone = singleSine(4096, center, kSampleRate, 0.5, 0.0);
            runStream(processor, makeMultiChannelSignal(1, tone), {64});
            responses.push_back(measured->energies);
        }
        for (std::size_t band = 0; band < responses.size(); ++band) {
            for (std::size_t tone = 0; tone < responses.size(); ++tone) {
                if (tone + 1 < band || band + 1 < tone) {
                    expect(responses[band][band] > responses[tone][band], "center response exceeds distant tones");
                }
            }
        }
    }
}

void testPhysicalFilterBankSelectivity() {
    constexpr int warmup = 1024;
    constexpr int totalSamples = 4096;
    constexpr int maxBlockSize = 1024;
    constexpr double amplitude = 0.5;

    for (const auto& topology : buildSelectivityTopologies()) {
        const auto bands = topology.config.bands();
        dtcwpt::DTCWPTProcessor energyProcessor;
        auto accumulator = std::make_unique<EnergyAccumulator>();
        auto* accumulated = accumulator.get();
        accumulated->warmupInputSample = warmup;
        energyProcessor.setBandProcessor(std::move(accumulator));
        energyProcessor.prepareToPlay(kSampleRate, maxBlockSize, topology.config, 1);

        dtcwpt::DTCWPTProcessor zeroingProcessor;
        auto zeroer = std::make_unique<SingleBandZeroer>();
        auto* mutableZeroer = zeroer.get();
        zeroingProcessor.setBandProcessor(std::move(zeroer));
        zeroingProcessor.prepareToPlay(kSampleRate, maxBlockSize, topology.config, 1);
        const int latency = zeroingProcessor.getLatency();

        for (std::size_t bandIndex = 0; bandIndex < bands.size(); ++bandIndex) {
            const auto band = bands[bandIndex];
            const auto range = band.frequencyRange();
            const double centerNormalized = 0.5 * (range.lo + range.hi);
            const double centerFrequency = centerNormalized * kSampleRate * 0.5;
            const auto sine = singleSine(totalSamples, centerFrequency, kSampleRate, amplitude, 0.0);

            energyProcessor.reset();
            auto signal = makeMultiChannelSignal(1, sine);
            runStream(energyProcessor, signal, {64});
            const auto energies = accumulated->energies;
            expect(energies.size() == bands.size(),
                   topology.name + ": energy count matches band count");

            const double ownEnergy = energies[bandIndex];
            bool strictlyMaximumOutsideNeighbors = ownEnergy > 0.0;
            std::size_t maximumIndex = 0;
            for (std::size_t other = 0; other < energies.size(); ++other) {
                if (energies[other] > energies[maximumIndex]) {
                    maximumIndex = other;
                }
                const bool isNeighbor = other + 1 == bandIndex || other == bandIndex + 1;
                if (other != bandIndex && !isNeighbor && !(ownEnergy > energies[other])) {
                    strictlyMaximumOutsideNeighbors = false;
                }
            }
            const double maximumEnergy = energies[maximumIndex];
            const bool dominatesNearMaximum = ownEnergy >= 0.75 * maximumEnergy;
            if (!strictlyMaximumOutsideNeighbors || !dominatesNearMaximum) {
                juce::String detail;
                for (std::size_t other = 0; other < energies.size(); ++other) {
                    detail += juce::String(static_cast<int>(other)) + "="
                            + juce::String(energies[other], 6) + " ";
                }
                expect(false, juce::String(topology.name) + " band " + juce::String(static_cast<int>(bandIndex))
                              + " center " + juce::String(centerFrequency, 1)
                              + " should dominate subband energy: " + detail);
            } else {
                expect(true, topology.name + " band energy maximum");
            }

            mutableZeroer->zeroedBand = static_cast<int>(bandIndex);
            zeroingProcessor.reset();
            auto zeroInput = makeMultiChannelSignal(1, sine);
            auto zeroResult = runStream(zeroingProcessor, zeroInput, {64});
            const double residualRms = rmsInRange(zeroResult.output[0], warmup + latency, totalSamples);
            const double referenceRms = rmsInRange(sine, warmup, totalSamples - latency);
            const double attenuationDb = 20.0 * std::log10((referenceRms + 1.0e-30) / (residualRms + 1.0e-30));
            expect(attenuationDb > 5.0,
                   juce::String(topology.name) + " band " + juce::String(static_cast<int>(bandIndex))
                       + " zeroing attenuation " + juce::String(attenuationDb, 2) + " dB");
        }
    }
}

std::vector<double> makeAmplitudeModulatedBurst(int totalSamples, int centerSample, int halfWidth,
                                                double frequency, double sampleRate) {
    std::vector<double> samples(static_cast<std::size_t>(std::max(0, totalSamples)), 0.0);
    const int start = std::max(0, centerSample - halfWidth);
    const int end = std::min(totalSamples, centerSample + halfWidth);
    const int length = end - start;
    if (length <= 1) {
        return samples;
    }
    for (int index = start; index < end; ++index) {
        const double windowPosition = static_cast<double>(index - start)
            / static_cast<double>(length - 1);
        const double window = 0.5 - 0.5 * std::cos(kTwoPi * windowPosition);
        const double timeFromCenter = static_cast<double>(index - centerSample) / sampleRate;
        samples[static_cast<std::size_t>(index)] =
            0.5 * window * std::cos(kTwoPi * frequency * timeFromCenter);
    }
    return samples;
}

void testPerBandShiftInvarianceOfLocalizedBurst() {
    struct BurstTopology {
        std::string name;
        TopologySpec config;
        int depth;
    };
    const std::vector<BurstTopology> topologies{
        {"full packet depth 3", TopologySpec::fullPacket(3), 3},
        {"octave band depth 6", TopologySpec::octaveBand(6), 6}
    };
    for (const auto& topology : topologies) {
        const auto& config = topology.config;
        for (std::size_t bandIndex = 0; bandIndex < config.bands().size(); ++bandIndex) {
            const auto band = config.bands()[bandIndex];
            const auto range = band.frequencyRange();
            const double centerFrequency = 0.5 * (range.lo + range.hi) * kSampleRate * 0.5;
            const int stride = band.stride();
            const int halfWidth = stride * 16;
            const int totalSamples = topology.depth <= 3 ? 2048 : 4096;
            const int centerSample = halfWidth + 80;
            const juce::String label = juce::String(topology.name) + " band " + juce::String(static_cast<int>(bandIndex))
                + " stride " + juce::String(stride);
            double minComplexDb = std::numeric_limits<double>::infinity();
            double maxComplexDb = -std::numeric_limits<double>::infinity();
            double minRealDb = std::numeric_limits<double>::infinity();
            double maxRealDb = -std::numeric_limits<double>::infinity();
            std::vector<std::vector<double>> envelopes;
            envelopes.reserve(static_cast<std::size_t>(stride));

            for (int shift = 0; shift < stride; ++shift) {
                const auto burst = makeAmplitudeModulatedBurst(totalSamples, centerSample + shift,
                                                               halfWidth, centerFrequency, kSampleRate);
                dtcwpt::DTCWPTProcessor processor;
                auto capture = std::make_unique<BandShiftCapture>();
                auto* captured = capture.get();
                captured->targetBand = static_cast<int>(bandIndex);
                captured->stride = static_cast<std::uint64_t>(stride);
                processor.setBandProcessor(std::move(capture));
                processor.prepareToPlay(kSampleRate, 256, config, 1);
                runStream(processor, makeMultiChannelSignal(1, burst), {256});
                expect(captured->complexEnergy > 0.0, label + ": complex burst energy positive");
                expect(captured->realEnergy > 0.0, label + ": real burst energy positive");
                if (!(captured->complexEnergy > 0.0) || !(captured->realEnergy > 0.0)) {
                    return;
                }
                const double complexDb = 10.0 * std::log10(captured->complexEnergy + 1.0e-30);
                const double realDb = 10.0 * std::log10(captured->realEnergy + 1.0e-30);
                minComplexDb = std::min(minComplexDb, complexDb);
                maxComplexDb = std::max(maxComplexDb, complexDb);
                minRealDb = std::min(minRealDb, realDb);
                maxRealDb = std::max(maxRealDb, realDb);
                for (double value : captured->envelope) {
                    expect(std::isfinite(value), label + ": envelope finite");
                    if (!std::isfinite(value)) {
                        return;
                    }
                }
                envelopes.push_back(captured->envelope);
            }

            const double complexVariationDb = maxComplexDb - minComplexDb;
            const double realVariationDb = maxRealDb - minRealDb;
            expect(complexVariationDb < 0.005,
                   label + ": per-band complex energy shift variation "
                       + juce::String(complexVariationDb, 6) + " dB");
            expect(realVariationDb > 1.0e-6,
                   label + ": per-band single-tree energy shift variation "
                       + juce::String(realVariationDb, 6) + " dB");
            expect(complexVariationDb < 0.5 * realVariationDb,
                   label + ": complex energy variation much smaller than single-tree variation complex "
                       + juce::String(complexVariationDb, 6) + " dB real "
                       + juce::String(realVariationDb, 6) + " dB");

            const std::size_t envelopeSize = envelopes.empty() ? 0 : envelopes.front().size();
            expect(envelopeSize >= 2, label + ": envelope has input-time-aligned samples");
            for (const auto& envelope : envelopes) {
                expect(envelope.size() == envelopeSize,
                       label + ": envelope length matches across shifts");
            }
            if (envelopeSize >= 2) {
                const std::size_t smoothedSize = envelopeSize / 2;
                std::vector<std::vector<double>> smoothed;
                smoothed.reserve(envelopes.size());
                double peakSmoothed = 0.0;
                for (const auto& envelope : envelopes) {
                    if (envelope.size() != envelopeSize) {
                        return;
                    }
                    std::vector<double> values(smoothedSize, 0.0);
                    for (std::size_t block = 0; block < smoothedSize; ++block) {
                        const double first = envelope[block * 2];
                        const double second = envelope[block * 2 + 1];
                        values[block] = std::sqrt(0.5 * (first * first + second * second));
                        peakSmoothed = std::max(peakSmoothed, values[block]);
                    }
                    smoothed.push_back(std::move(values));
                }
                expect(peakSmoothed > 0.0, label + ": complex envelope peak positive");
                double maxSmoothedRange = 0.0;
                for (std::size_t block = 0; block < smoothedSize; ++block) {
                    double minValue = std::numeric_limits<double>::infinity();
                    double maxValue = 0.0;
                    for (const auto& values : smoothed) {
                        minValue = std::min(minValue, values[block]);
                        maxValue = std::max(maxValue, values[block]);
                    }
                    maxSmoothedRange = std::max(maxSmoothedRange, maxValue - minValue);
                }
                const double relativeEnvelopeRange = maxSmoothedRange / (peakSmoothed + 1.0e-30);
                expect(relativeEnvelopeRange < 0.2,
                       label + ": input-time-aligned complex envelope shift variation "
                           + juce::String(relativeEnvelopeRange, 6));
            }
        }
    }
}

void testInteriorBandEnvelopeRipple() {
    constexpr int blockSize = 256;
    constexpr int toneSamples = 32768;
    juce::AudioBuffer<double> buffer(1, blockSize);
    for (int depth = 2; depth <= 6; ++depth) {
        const auto topology = TopologySpec::fullPacket(depth);
        const auto bandSamples = static_cast<std::size_t>(toneSamples >> depth);
        dtcwpt::DTCWPTProcessor processor;
        auto capture = std::make_unique<TargetBandCapture>();
        auto* captured = capture.get();
        captured->real.reserve(bandSamples);
        captured->imag.reserve(bandSamples);
        processor.setBandProcessor(std::move(capture));
        processor.prepareToPlay(kSampleRate, blockSize, topology, 1);

        double worstDb = 0.0;
        for (int band = 1; band < topology.numBands() - 1; ++band) {
            captured->targetBand = band;
            const auto range = topology.bands()[static_cast<std::size_t>(band)].frequencyRange();
            for (double position : {0.25, 0.5137, 0.75}) {
                processor.reset();
                const double omega = 0.5 * kTwoPi * (range.lo + position * (range.hi - range.lo));
                for (int offset = 0; offset < toneSamples; offset += blockSize) {
                    auto* samples = buffer.getWritePointer(0);
                    for (int i = 0; i < blockSize; ++i) {
                        samples[i] = std::sin(omega * (offset + i));
                    }
                    processor.processBlock(buffer);
                }

                const auto label = "depth " + juce::String(depth) + " band " + juce::String(band)
                                 + " position " + juce::String(position, 4);
                expect(captured->real.size() == bandSamples && captured->imag.size() == bandSamples, label);
                double minimum = std::numeric_limits<double>::infinity();
                double maximum = 0.0;
                for (std::size_t i = bandSamples / 2; i < bandSamples; ++i) {
                    const double magnitude = std::hypot(captured->real.at(i), captured->imag.at(i));
                    if (!std::isfinite(magnitude)) {
                        minimum = 0.0;
                        break;
                    }
                    minimum = std::min(minimum, magnitude);
                    maximum = std::max(maximum, magnitude);
                }
                const double rippleDb = minimum > 0.0 ? 20.0 * std::log10(maximum / minimum)
                                                      : std::numeric_limits<double>::infinity();
                expect(rippleDb <= 0.5, label + " ripple " + juce::String(rippleDb, 6) + " dB");
                worstDb = std::max(worstDb, rippleDb);
            }
        }
        requireActiveUnitTest()->logMessage("Depth " + juce::String(depth) + " maximum envelope ripple "
                                            + juce::String(worstDb, 6) + " dB");
    }
}

void testAnalyticShiftInvarianceAndEnvelopeSmoothness() {
    struct ShiftTopology {
        std::string name;
        TopologySpec config;
        int depth;
    };
    const std::vector<ShiftTopology> topologies{
        {"full packet depth 3", TopologySpec::fullPacket(3), 3},
        {"full packet depth 4", TopologySpec::fullPacket(4), 4},
        {"octave band depth 6", TopologySpec::octaveBand(6), 6}
    };

    constexpr int totalSamples = 4096;
    constexpr int impulseOffset = 512;
    for (const auto& topology : topologies) {
        const auto& config = topology.config;
        const int shiftCount = 1 << topology.depth;
        double minComplexDb = std::numeric_limits<double>::infinity();
        double maxComplexDb = -std::numeric_limits<double>::infinity();
        double minRealDb = std::numeric_limits<double>::infinity();
        double maxRealDb = -std::numeric_limits<double>::infinity();

        for (int shift = 0; shift < shiftCount; ++shift) {
            dtcwpt::DTCWPTProcessor processor;
            auto accumulator = std::make_unique<TotalEnergyAccumulator>();
            auto* observed = accumulator.get();
            processor.setBandProcessor(std::move(accumulator));
            processor.prepareToPlay(kSampleRate, 256, config, 1);
            auto input = makeMultiChannelSignal(1, unitImpulse(totalSamples, impulseOffset + shift));
            runStream(processor, input, {256});
            expect(observed->realEnergy > 0.0, topology.name + ": single-tree energy positive");
            expect(observed->imagEnergy > 0.0, topology.name + ": quadrature-tree energy positive");
            const double complexDb = 10.0 * std::log10(observed->realEnergy + observed->imagEnergy + 1.0e-30);
            const double realDb = 10.0 * std::log10(observed->realEnergy + 1.0e-30);
            minComplexDb = std::min(minComplexDb, complexDb);
            maxComplexDb = std::max(maxComplexDb, complexDb);
            minRealDb = std::min(minRealDb, realDb);
            maxRealDb = std::max(maxRealDb, realDb);
        }

        const double complexVariationDb = maxComplexDb - minComplexDb;
        const double realVariationDb = maxRealDb - minRealDb;
        expect(complexVariationDb < 0.05,
               juce::String(topology.name) + ": complex subband energy shift variation "
                   + juce::String(complexVariationDb, 6) + " dB");
        expect(realVariationDb > 0.4,
               juce::String(topology.name) + ": single-tree energy shift variation "
                   + juce::String(realVariationDb, 6) + " dB");
    }

    const auto config = dtcwpt::Topology::fullPacket(3);
    constexpr int targetIndex = 3;
    const auto range = config.bands()[targetIndex].frequencyRange();
    const double frequency = 0.5 * (range.lo + range.hi) * kSampleRate * 0.5;
    constexpr int toneSamples = 4096 * 2;

    dtcwpt::DTCWPTProcessor processor;
    auto capture = std::make_unique<TargetBandCapture>();
    auto* captured = capture.get();
    captured->targetBand = targetIndex;
    processor.setBandProcessor(std::move(capture));
    processor.prepareToPlay(kSampleRate, 512, config, 1);
    const auto tone = singleSine(toneSamples, frequency, kSampleRate, 0.8, 0.0);
    runStream(processor, makeMultiChannelSignal(1, tone), {512});

    expect(captured->real.size() == captured->imag.size(), "envelope capture lengths match");
    expect(captured->real.size() >= 128, "envelope capture has interior samples");
    if (captured->real.size() < 128) {
        return;
    }
    const std::size_t start = captured->real.size() / 2;
    double meanEnvelope = 0.0;
    double minimumEnvelope = std::numeric_limits<double>::infinity();
    double maximumEnvelope = 0.0;
    double maxAdjacentDelta = 0.0;
    double previousEnvelope = 0.0;
    bool hasPrevious = false;
    for (std::size_t index = start; index < captured->real.size(); ++index) {
        const double envelope = std::hypot(captured->real[index], captured->imag[index]);
        expect(std::isfinite(envelope), "complex envelope is finite");
        meanEnvelope += envelope;
        minimumEnvelope = std::min(minimumEnvelope, envelope);
        maximumEnvelope = std::max(maximumEnvelope, envelope);
        if (hasPrevious) {
            maxAdjacentDelta = std::max(maxAdjacentDelta, std::abs(envelope - previousEnvelope));
        }
        previousEnvelope = envelope;
        hasPrevious = true;
    }
    meanEnvelope /= static_cast<double>(captured->real.size() - start);
    expect(meanEnvelope > 0.0, "complex envelope mean positive");
    expect(maxAdjacentDelta <= 0.02 * meanEnvelope,
           "complex envelope point-to-point smoothness delta "
               + juce::String(maxAdjacentDelta / meanEnvelope, 6));
    expect(maximumEnvelope - minimumEnvelope <= 0.05 * meanEnvelope,
           "complex envelope interior range "
               + juce::String((maximumEnvelope - minimumEnvelope) / meanEnvelope, 6));
}

}

class CoreFrequencyAndAnalyticSignalTests : public juce::UnitTest {
public:
    CoreFrequencyAndAnalyticSignalTests()
        : juce::UnitTest("CoreFrequencyAndAnalyticSignalTests") {
    }

    void runTest() override {
        const dtcwpt_test::ScopedActiveUnitTest activeUnitTestScope(*this);
        beginTest("Each band responds most strongly to its own center outside adjacent centers");
        testCenterResponses();

        beginTest("Physical filter bank selectivity and zero-band attenuation");
        testPhysicalFilterBankSelectivity();

        beginTest("Analytic Hilbert pair shift invariance and envelope smoothness");
        testAnalyticShiftInvarianceAndEnvelopeSmoothness();

        beginTest("Interior full-packet bands have at most 0.5 dB of steady-state complex envelope ripple");
        testInteriorBandEnvelopeRipple();

        beginTest("Per-band complex energy and input-time-aligned envelope shift invariance");
        testPerBandShiftInvarianceOfLocalizedBurst();
    }
};

static CoreFrequencyAndAnalyticSignalTests coreFrequencyAndAnalyticSignalTests;
