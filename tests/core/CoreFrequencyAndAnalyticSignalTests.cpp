#include "../util/SignalLab.h"
#include "../util/SpecAssertions.h"
#include "../util/TopologyFixtures.h"

#include <dtcwpt/dtcwpt_band_processor.h>
#include <dtcwpt/dtcwpt_frequency_mapping.h>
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

std::string grayCodePath(int depth, std::uint32_t index) {
    const std::uint32_t gray = index ^ (index >> 1);
    std::string path;
    path.reserve(static_cast<std::size_t>(depth));
    for (int bit = depth - 1; bit >= 0; --bit) {
        path.push_back(((gray >> bit) & 1U) != 0U ? 'H' : 'L');
    }
    return path;
}

std::uint32_t grayDecodeIndex(const std::string& path) {
    std::uint32_t previousBit = 0;
    std::uint32_t binary = 0;
    for (char character : path) {
        const std::uint32_t grayBit = character == 'H' ? 1U : 0U;
        const std::uint32_t decodedBit = previousBit ^ grayBit;
        binary = (binary << 1U) | decodedBit;
        previousBit = decodedBit;
    }
    return binary;
}

double oracleLowerEdge(const std::string& path) {
    const std::uint32_t index = grayDecodeIndex(path);
    return static_cast<double>(index) / std::ldexp(1.0, static_cast<int>(path.size()));
}

class EnergyAccumulator : public dtcwpt::BandProcessor {
public:
    void prepare(double, int, int numBands, int) override {
        energies.assign(static_cast<std::size_t>(numBands), 0.0);
    }

    void reset() noexcept override {
        std::fill(energies.begin(), energies.end(), 0.0);
    }

    void processAllBands(dtcwpt::BandData& data) override {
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

    void processAllBands(dtcwpt::BandData& data) override {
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

    void processAllBands(dtcwpt::BandData& data) override {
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

    void processAllBands(dtcwpt::BandData& data) override {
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

void testGrayCodeOracle() {
    for (int depth = 1; depth <= 8; ++depth) {
        const std::uint32_t count = std::uint32_t{1} << static_cast<std::uint32_t>(depth);
        for (std::uint32_t index = 0; index < count; ++index) {
            const std::string path = grayCodePath(depth, index);
            const double width = std::ldexp(1.0, -depth);
            const double expectedLo = static_cast<double>(index) * width;
            const double expectedHi = expectedLo + width;
            const auto range = dtcwpt::getNormalizedFrequencyRange(path);
            expectWithinAbsoluteError(range.lo, expectedLo, 1.0e-15,
                                      "Gray oracle lower edge depth " + juce::String(depth)
                                          + " index " + juce::String(static_cast<int>(index)));
            expectWithinAbsoluteError(range.hi, expectedHi, 1.0e-15,
                                      "Gray oracle upper edge depth " + juce::String(depth)
                                          + " index " + juce::String(static_cast<int>(index)));
            expectEquals(dtcwpt::getFrequencyOrderIndex(path), static_cast<std::uint64_t>(index),
                         "Gray oracle order index depth " + juce::String(depth)
                             + " index " + juce::String(static_cast<int>(index)));
        }
    }

    for (int depth = 9; depth <= 12; ++depth) {
        const std::uint32_t count = std::uint32_t{1} << static_cast<std::uint32_t>(depth);
        const std::uint32_t half = count / 2U;
        const std::vector<std::uint32_t> indices{
            0U, 1U, 2U, 3U,
            half - 1U, half, half + 1U,
            count / 3U, (2U * count) / 3U,
            count - 4U, count - 3U, count - 2U, count - 1U
        };
        for (std::uint32_t index : indices) {
            const std::string path = grayCodePath(depth, index);
            const double width = std::ldexp(1.0, -depth);
            const double expectedLo = static_cast<double>(index) * width;
            const double expectedHi = expectedLo + width;
            const auto range = dtcwpt::getNormalizedFrequencyRange(path);
            expectWithinAbsoluteError(range.lo, expectedLo, 1.0e-15,
                                      "sampled Gray oracle lower edge depth " + juce::String(depth));
            expectWithinAbsoluteError(range.hi, expectedHi, 1.0e-15,
                                      "sampled Gray oracle upper edge depth " + juce::String(depth));
            expectEquals(dtcwpt::getFrequencyOrderIndex(path), static_cast<std::uint64_t>(index),
                         "sampled Gray oracle order index depth " + juce::String(depth));
        }
    }
}

void expectSortedAgainstGrayOracle(const std::vector<std::string>& input, const juce::String& label) {
    auto oracleSort = [](std::vector<std::string> values, bool descending) {
        std::stable_sort(values.begin(), values.end(),
                         [descending](const std::string& first, const std::string& second) {
                             const double firstLo = oracleLowerEdge(first);
                             const double secondLo = oracleLowerEdge(second);
                             return descending ? (firstLo > secondLo) : (firstLo < secondLo);
                         });
        return values;
    };

    const auto ascending = oracleSort(input, false);
    auto expectedAscending = input;
    dtcwpt::sortPathsByFrequency(expectedAscending, false);
    expect(expectedAscending == ascending,
           label + " ascending sort matches independent Gray-code oracle");

    const auto descending = oracleSort(input, true);
    auto expectedDescending = input;
    dtcwpt::sortPathsByFrequency(expectedDescending, true);
    expect(expectedDescending == descending,
           label + " descending sort matches independent Gray-code oracle");

    for (std::size_t index = 1; index < expectedAscending.size(); ++index) {
        expect(oracleLowerEdge(expectedAscending[index - 1]) <= oracleLowerEdge(expectedAscending[index]),
               label + ": ascending oracle edges are monotonic");
    }
    for (std::size_t index = 1; index < expectedDescending.size(); ++index) {
        expect(oracleLowerEdge(expectedDescending[index - 1]) >= oracleLowerEdge(expectedDescending[index]),
               label + ": descending oracle edges are monotonic");
    }
}

void testGrayCodeMappingBasics() {
    const auto root = dtcwpt::getNormalizedFrequencyRange(std::string());
    expectWithinAbsoluteError(root.lo, 0.0, 1.0e-15, "root lower edge");
    expectWithinAbsoluteError(root.hi, 1.0, 1.0e-15, "root upper edge");
    expectEquals(static_cast<int>(dtcwpt::getFrequencyOrderIndex(std::string())), 0, "root order index");

    const std::vector<std::string> ascending{
        "LLL", "LLH", "LHH", "LHL", "HHL", "HHH", "HLH", "HLL"
    };
    for (std::size_t index = 0; index < ascending.size(); ++index) {
        const auto range = dtcwpt::getNormalizedFrequencyRange(ascending[index]);
        const double expectedLo = static_cast<double>(index) / 8.0;
        const double expectedHi = static_cast<double>(index + 1) / 8.0;
        expectWithinAbsoluteError(range.lo, expectedLo, 1.0e-15,
                                  juce::String(ascending[index]) + " lower edge");
        expectWithinAbsoluteError(range.hi, expectedHi, 1.0e-15,
                                  juce::String(ascending[index]) + " upper edge");
        expectEquals(static_cast<int>(dtcwpt::getFrequencyOrderIndex(ascending[index])),
                     static_cast<int>(index),
                     juce::String(ascending[index]) + " order index");
    }

    for (int depth = 1; depth <= 12; ++depth) {
        const std::string dcPath(static_cast<std::size_t>(depth), 'L');
        const std::string nyquistPath = "H" + std::string(static_cast<std::size_t>(depth - 1), 'L');
        const auto dcRange = dtcwpt::getNormalizedFrequencyRange(dcPath);
        const auto nyquistRange = dtcwpt::getNormalizedFrequencyRange(nyquistPath);
        expectWithinAbsoluteError(dcRange.lo, 0.0, 1.0e-15, "DC-touching band lower edge");
        expectWithinAbsoluteError(nyquistRange.hi, 1.0, 1.0e-15, "Nyquist-touching band upper edge");
        expectEquals(static_cast<int>(dtcwpt::getFrequencyOrderIndex(dcPath)), 0,
                     "DC band order index");
        const std::uint64_t highestIndex = (std::uint64_t{1} << static_cast<std::uint64_t>(depth)) - 1;
        expectEquals(dtcwpt::getFrequencyOrderIndex(nyquistPath), highestIndex,
                     "Nyquist band order index");
        if (depth >= 3) {
            const std::string allHigh(static_cast<std::size_t>(depth), 'H');
            expect(dtcwpt::getNormalizedFrequencyRange(allHigh).hi < 1.0,
                   "all-H path should not touch Nyquist at depth " + juce::String(depth));
        }
    }

    for (int depth = 1; depth <= 6; ++depth) {
        std::vector<std::pair<double, std::uint64_t>> orderedBands;
        orderedBands.reserve(static_cast<std::size_t>(1 << depth));
        for (int mask = 0; mask < (1 << depth); ++mask) {
            std::string path;
            for (int bit = depth - 1; bit >= 0; --bit) {
                path.push_back(((mask >> bit) & 1) != 0 ? 'H' : 'L');
            }
            const auto range = dtcwpt::getNormalizedFrequencyRange(path);
            expectWithinAbsoluteError(range.hi - range.lo, std::ldexp(1.0, -depth), 1.0e-15,
                                      "path band width equals 2^-depth");
            orderedBands.emplace_back(range.lo, dtcwpt::getFrequencyOrderIndex(path));
        }
        std::sort(orderedBands.begin(), orderedBands.end());
        for (std::size_t index = 0; index < orderedBands.size(); ++index) {
            expectEquals(orderedBands[index].second, static_cast<std::uint64_t>(index),
                         "frequency order index matches lower-edge rank");
        }
    }
}

void expectDestinationRangesForTopology(const TopologySpec& config, const juce::String& label) {
    const auto& paths = pathsOf(config);
    dtcwpt::DTCWPTProcessor processor;
    processor.prepareToPlay(kSampleRate, 64, config, 1);
    const auto ranges = processor.getDestinationFrequencyRanges();
    expectEquals(static_cast<int>(ranges.size()),
                 static_cast<int>(paths.size()),
                 label + ": destination range count");
    double widthSum = 0.0;
    for (std::size_t index = 0; index < ranges.size(); ++index) {
        const std::size_t depth = paths[index].size();
        const auto expected = dtcwpt::getNormalizedFrequencyRange(paths[index]);
        expectWithinAbsoluteError(ranges[index].lo, expected.lo, 1.0e-15, label + ": range order lower edge");
        expectWithinAbsoluteError(ranges[index].hi, expected.hi, 1.0e-15, label + ": range order upper edge");
        expect(ranges[index].lo >= 0.0, label + ": lower edge non-negative");
        expect(ranges[index].lo < ranges[index].hi, label + ": range non-empty");
        expect(ranges[index].hi <= 1.0, label + ": upper edge bounded");
        const double width = std::ldexp(1.0, -static_cast<int>(depth));
        expectWithinAbsoluteError(ranges[index].hi - ranges[index].lo, width, 1.0e-15,
                                  label + ": band width equals 2^-depth");
        widthSum += ranges[index].hi - ranges[index].lo;
    }
    expectWithinAbsoluteError(widthSum, 1.0, 1.0e-12, label + ": band widths sum to one");
    for (std::size_t first = 0; first < ranges.size(); ++first) {
        for (std::size_t second = first + 1; second < ranges.size(); ++second) {
            const bool disjoint = ranges[first].hi <= ranges[second].lo
                               || ranges[second].hi <= ranges[first].lo;
            expect(disjoint, label + ": ranges pairwise disjoint");
        }
    }
}

void testDestinationRangesAndSorting() {
    expectDestinationRangesForTopology(makeTopology({"L", "H"}, 1), "depth-1 full packet");
    expectDestinationRangesForTopology(makeTopology(shuffledPaths(fullPacketPaths(3), 5U), 3),
                                       "shuffled depth-3 full packet");
    expectDestinationRangesForTopology(makeTopology(waveletTreePaths(5), 5), "wavelet tree depth 5");
    expectDestinationRangesForTopology(makeTopology(asymmetricMixedPaths(), 12), "asymmetric mixed topology");
    expectDestinationRangesForTopology(makeTopology(randomValidPaths(6, 42U), 6), "random mixed seed 42");
    expectDestinationRangesForTopology(makeTopology(randomValidPaths(7, 1337U), 7), "random mixed seed 1337");

    std::vector<std::string> mixed{"HHH", "L", "HLL", "HLH", "HHL"};
    dtcwpt::sortPathsByFrequency(mixed);
    expect(mixed == std::vector<std::string>{"L", "HHL", "HHH", "HLH", "HLL"},
           "sortPathsByFrequency ascending known mixed set");
    dtcwpt::sortPathsByFrequency(mixed, true);
    expect(mixed == std::vector<std::string>{"HLL", "HLH", "HHH", "HHL", "L"},
           "sortPathsByFrequency descending known mixed set");

    expectSortedAgainstGrayOracle(asymmetricMixedPaths(), "asymmetric mixed set");
    expectSortedAgainstGrayOracle(shuffledPaths(asymmetricMixedPaths(), 17U), "shuffled asymmetric set 17");
    expectSortedAgainstGrayOracle(shuffledPaths(asymmetricMixedPaths(), 2026U), "shuffled asymmetric set 2026");

    auto shuffledAsymmetric = shuffledPaths(asymmetricMixedPaths(), 17U);
    auto ascending = shuffledAsymmetric;
    dtcwpt::sortPathsByFrequency(ascending, false);
    for (std::size_t index = 1; index < ascending.size(); ++index) {
        const double previous = dtcwpt::getNormalizedFrequencyRange(ascending[index - 1]).lo;
        const double current = dtcwpt::getNormalizedFrequencyRange(ascending[index]).lo;
        expect(previous <= current, "ascending sort lower edges are monotonic");
    }
    auto descending = shuffledAsymmetric;
    dtcwpt::sortPathsByFrequency(descending, true);
    for (std::size_t index = 1; index < descending.size(); ++index) {
        const double previous = dtcwpt::getNormalizedFrequencyRange(descending[index - 1]).lo;
        const double current = dtcwpt::getNormalizedFrequencyRange(descending[index]).lo;
        expect(previous >= current, "descending sort lower edges are monotonic");
    }
    std::vector<std::string> sortedAscending = ascending;
    std::vector<std::string> sortedDescending = descending;
    std::reverse(sortedDescending.begin(), sortedDescending.end());
    expect(sortedAscending == sortedDescending, "descending sort reverses ascending order");
}

struct SelectivityTopology {
    std::string name;
    TopologySpec config;
};

std::vector<SelectivityTopology> buildSelectivityTopologies() {
    const std::vector<std::string> deepUnderHigh{
        "L",
        "HLLL", "HLLH", "HLHL", "HLHH", "HHLL", "HHLH", "HHHL", "HHHH"
    };
    return {
        {"full packet depth 3", makeTopology(fullPacketPaths(3), 3)},
        {"full packet depth 4", makeTopology(fullPacketPaths(4), 4)},
        {"wavelet tree depth 5", makeTopology(waveletTreePaths(5), 5)},
        {"asymmetric tree under H", makeTopology(deepUnderHigh, 12)}
    };
}

void testPhysicalFilterBankSelectivity() {
    constexpr int warmup = 1024;
    constexpr int totalSamples = 4096;
    constexpr int maxBlockSize = 1024;
    constexpr double amplitude = 0.5;

    for (const auto& topology : buildSelectivityTopologies()) {
        const auto& paths = pathsOf(topology.config);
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

        for (std::size_t bandIndex = 0; bandIndex < paths.size(); ++bandIndex) {
            const auto& path = paths[bandIndex];
            const auto range = dtcwpt::getNormalizedFrequencyRange(path);
            const double centerNormalized = 0.5 * (range.lo + range.hi);
            const double centerFrequency = centerNormalized * kSampleRate * 0.5;
            const auto sine = singleSine(totalSamples, centerFrequency, kSampleRate, amplitude, 0.0);

            energyProcessor.reset();
            auto signal = makeMultiChannelSignal(1, sine);
            runStream(energyProcessor, signal, {64});
            const auto energies = accumulated->energies;
            expect(energies.size() == paths.size(),
                   topology.name + ": energy count matches band count");

            std::vector<std::string> frequencyOrder = paths;
            dtcwpt::sortPathsByFrequency(frequencyOrder, false);
            const auto position = static_cast<std::size_t>(
                std::find(frequencyOrder.begin(), frequencyOrder.end(), path) - frequencyOrder.begin());
            std::vector<std::size_t> neighborIndices;
            if (position > 0) {
                const auto found = std::find(paths.begin(), paths.end(), frequencyOrder[position - 1]);
                if (found != paths.end()) {
                    neighborIndices.push_back(static_cast<std::size_t>(found - paths.begin()));
                }
            }
            if (position + 1 < frequencyOrder.size()) {
                const auto found = std::find(paths.begin(), paths.end(), frequencyOrder[position + 1]);
                if (found != paths.end()) {
                    neighborIndices.push_back(static_cast<std::size_t>(found - paths.begin()));
                }
            }

            const double ownEnergy = energies[bandIndex];
            bool strictlyMaximumOutsideNeighbors = ownEnergy > 0.0;
            std::size_t maximumIndex = 0;
            for (std::size_t other = 0; other < energies.size(); ++other) {
                if (energies[other] > energies[maximumIndex]) {
                    maximumIndex = other;
                }
                const bool isNeighbor = std::find(neighborIndices.begin(), neighborIndices.end(), other)
                                     != neighborIndices.end();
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
                expect(false, juce::String(topology.name) + " band " + juce::String(path)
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
                   juce::String(topology.name) + " band " + juce::String(path)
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
        std::vector<std::string> paths;
        int depth;
    };
    const std::vector<BurstTopology> topologies{
        {"full packet depth 3", fullPacketPaths(3), 3},
        {"wavelet tree depth 6", waveletTreePaths(6), 6}
    };
    for (const auto& topology : topologies) {
        const auto config = makeTopology(topology.paths, topology.depth);
        for (std::size_t bandIndex = 0; bandIndex < topology.paths.size(); ++bandIndex) {
            const auto& path = topology.paths[bandIndex];
            const auto range = dtcwpt::getNormalizedFrequencyRange(path);
            const double centerFrequency = 0.5 * (range.lo + range.hi) * kSampleRate * 0.5;
            const int stride = 1 << static_cast<int>(path.size());
            const int halfWidth = stride * 16;
            const int totalSamples = topology.depth <= 3 ? 2048 : 4096;
            const int centerSample = halfWidth + 80;
            const juce::String label = juce::String(topology.name) + " band " + juce::String(path)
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

void testAnalyticShiftInvarianceAndEnvelopeSmoothness() {
    struct ShiftTopology {
        std::string name;
        std::vector<std::string> paths;
        int depth;
    };
    const std::vector<ShiftTopology> topologies{
        {"full packet depth 3", fullPacketPaths(3), 3},
        {"full packet depth 4", fullPacketPaths(4), 4},
        {"wavelet tree depth 6", waveletTreePaths(6), 6}
    };

    constexpr int totalSamples = 4096;
    constexpr int impulseOffset = 512;
    for (const auto& topology : topologies) {
        const auto config = makeTopology(topology.paths, topology.depth);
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

    const auto paths = fullPacketPaths(3);
    const std::string targetPath = "LHL";
    const auto config = makeTopology(paths, 3);
    const int targetIndex = static_cast<int>(
        std::find(paths.begin(), paths.end(), targetPath) - paths.begin());
    expect(targetIndex >= 0 && targetIndex < static_cast<int>(paths.size()), "target band present");
    const auto range = dtcwpt::getNormalizedFrequencyRange(targetPath);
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
        dtcwpt_test::activeUnitTest() = this;
        beginTest("Gray-code frequency mapping and destination range contracts");
        testGrayCodeOracle();
        testGrayCodeMappingBasics();
        testDestinationRangesAndSorting();

        beginTest("Physical filter bank selectivity and zero-band attenuation");
        testPhysicalFilterBankSelectivity();

        beginTest("Analytic Hilbert pair shift invariance and envelope smoothness");
        testAnalyticShiftInvarianceAndEnvelopeSmoothness();

        beginTest("Per-band complex energy and input-time-aligned envelope shift invariance");
        testPerBandShiftInvarianceOfLocalizedBurst();
    }
};

static CoreFrequencyAndAnalyticSignalTests coreFrequencyAndAnalyticSignalTests;
