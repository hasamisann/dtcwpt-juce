#include "../util/SignalLab.h"
#include "../util/SpecAssertions.h"
#include "../util/TopologyFixtures.h"

#include <dtcwpt/dtcwpt_band_processor.h>
#include <dtcwpt/dtcwpt_processor.h>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace dtcwpt_test;

namespace {

constexpr double kSampleRate = 48000.0;

struct BandSnapshot {
    std::vector<double> re;
    std::vector<double> im;
};

struct CallbackSnapshot {
    bool hasSidechain = false;
    int numChannels = 0;
    int numBands = 0;
    std::uint64_t inputStartSample = 0;
    std::size_t numInputSamples = 0;
    std::vector<std::vector<BandSnapshot>> main;
    std::vector<std::vector<BandSnapshot>> sidechain;
};

class SnapshotBandProcessor : public dtcwpt::BandProcessor {
public:
    void prepare(double, int, int, int) override {
    }

    void reset() noexcept override {
        snapshots.clear();
    }

    void processAllBands(const dtcwpt::BandData& data) override {
        CallbackSnapshot snapshot;
        snapshot.hasSidechain = data.hasSidechain;
        snapshot.numChannels = data.numChannels;
        snapshot.numBands = data.numBands;
        snapshot.inputStartSample = data.inputStartSample;
        snapshot.numInputSamples = data.numInputSamples;
        snapshot.main.resize(static_cast<std::size_t>(data.numChannels));
        snapshot.sidechain.resize(static_cast<std::size_t>(data.numChannels));
        for (int channel = 0; channel < data.numChannels; ++channel) {
            snapshot.main[static_cast<std::size_t>(channel)].resize(static_cast<std::size_t>(data.numBands));
            snapshot.sidechain[static_cast<std::size_t>(channel)].resize(static_cast<std::size_t>(data.numBands));
            for (int band = 0; band < data.numBands; ++band) {
                const auto& mainView = data.bands[static_cast<std::size_t>(channel)][static_cast<std::size_t>(band)];
                auto& mainBand = snapshot.main[static_cast<std::size_t>(channel)][static_cast<std::size_t>(band)];
                mainBand.re.assign(mainView.re, mainView.re + mainView.numSamples);
                mainBand.im.assign(mainView.im, mainView.im + mainView.numSamples);
                if (data.hasSidechain) {
                    const auto& sidechainView = data.sidechainBands[static_cast<std::size_t>(channel)][static_cast<std::size_t>(band)];
                    auto& sidechainBand = snapshot.sidechain[static_cast<std::size_t>(channel)][static_cast<std::size_t>(band)];
                    sidechainBand.re.assign(sidechainView.re, sidechainView.re + sidechainView.numSamples);
                    sidechainBand.im.assign(sidechainView.im, sidechainView.im + sidechainView.numSamples);
                }
            }
        }
        snapshots.push_back(std::move(snapshot));
    }

    std::vector<CallbackSnapshot> snapshots;
};

juce::AudioBuffer<double> makeBuffer(const MultiChannelSignal& signal, int startSample, int length) {
    const int channels = static_cast<int>(signal.size());
    juce::AudioBuffer<double> buffer(channels, length);
    buffer.clear();
    for (int channel = 0; channel < channels; ++channel) {
        const auto& source = signal[static_cast<std::size_t>(channel)];
        for (int offset = 0; offset < length; ++offset) {
            const int index = startSample + offset;
            if (index >= 0 && index < static_cast<int>(source.size())) {
                buffer.setSample(channel, offset, source[static_cast<std::size_t>(index)]);
            }
        }
    }
    return buffer;
}

bool bitEqual(const std::vector<double>& first, const std::vector<double>& second) {
    if (first.size() != second.size()) {
        return false;
    }
    if (first.empty()) {
        return true;
    }
    return std::memcmp(first.data(), second.data(), first.size() * sizeof(double)) == 0;
}

bool bandsBitEqual(const BandSnapshot& first, const BandSnapshot& second) {
    return bitEqual(first.re, second.re) && bitEqual(first.im, second.im);
}

void expectIdenticalMainAndSidechain(const std::vector<CallbackSnapshot>& snapshots,
                                     const juce::String& label) {
    expect(!snapshots.empty(), label + ": callbacks occurred");
    bool sawAnySamples = false;
    for (const auto& snapshot : snapshots) {
        expect(snapshot.hasSidechain, label + ": hasSidechain must be true");
        expect(snapshot.main.size() == snapshot.sidechain.size(),
               label + ": main and sidechain channel vectors have equal size");
        if (!snapshot.hasSidechain || snapshot.main.size() != snapshot.sidechain.size()) {
            continue;
        }
        for (std::size_t channel = 0; channel < snapshot.main.size(); ++channel) {
            for (std::size_t band = 0; band < snapshot.main[channel].size(); ++band) {
                const auto& mainBand = snapshot.main[channel][band];
                const auto& sidechainBand = snapshot.sidechain[channel][band];
                sawAnySamples = sawAnySamples || !mainBand.re.empty();
                expect(bandsBitEqual(mainBand, sidechainBand),
                       label + ": sidechain band must be bit-identical to main band");
            }
        }
    }
    expect(sawAnySamples, label + ": subband samples were observed");
}

void expectCountsMatchMain(const std::vector<CallbackSnapshot>& snapshots,
                           const juce::String& label,
                           double& sidechainEnergyOut) {
    sidechainEnergyOut = 0.0;
    for (const auto& snapshot : snapshots) {
        expect(snapshot.hasSidechain, label + ": hasSidechain");
        if (!snapshot.hasSidechain) {
            continue;
        }
        for (std::size_t channel = 0; channel < snapshot.main.size(); ++channel) {
            for (std::size_t band = 0; band < snapshot.main[channel].size(); ++band) {
                const auto& mainBand = snapshot.main[channel][band];
                const auto& sidechainBand = snapshot.sidechain[channel][band];
                expect(sidechainBand.re.size() == mainBand.re.size(),
                       label + ": sidechain numSamples matches main numSamples");
                expect(sidechainBand.im.size() == mainBand.im.size(),
                       label + ": sidechain imaginary numSamples matches main");
                for (double sample : sidechainBand.re) {
                    sidechainEnergyOut += sample * sample;
                }
                for (double sample : sidechainBand.im) {
                    sidechainEnergyOut += sample * sample;
                }
            }
        }
    }
}

std::vector<dtcwpt_test::NamedTopology> buildSidechainTopologies() {
    return {
        {"full packet depth 3", dtcwpt::Topology::fullPacket(3)},
        {"octave band depth 5", dtcwpt::Topology::octaveBand(5)},
        {"asymmetric mixed topology", mixedDepthTopology()},
        {"random mixed seed 17", randomTopology(5, 17U)}
    };
}

void testDirectSidechainParityAcrossTopologiesAndPatterns() {
    const auto topologies = buildSidechainTopologies();
    const std::vector<std::vector<int>> normalPatterns{
        {64},
        {7, 19, 64},
        {0, 1, 3, 17, 64, 0, 129, 512}
    };
    const std::vector<int> oversizedPattern{65, 128, 300, 1024, 1, 257};

    for (const auto& topology : topologies) {
        for (const auto& pattern : normalPatterns) {
            auto signal = seededWhiteNoise(800, 123U);
            MultiChannelSignal stereo{
                signal,
                seededWhiteNoise(800, 124U)
            };

            dtcwpt::DTCWPTProcessor processor;
            auto capture = std::make_unique<SnapshotBandProcessor>();
            auto* captured = capture.get();
            processor.setBandProcessor(std::move(capture));
            processor.prepareToPlay(kSampleRate, 512, topology.config, 2);
            runStream(processor, stereo, pattern, &stereo, SidechainRouting::direct);

            expectIdenticalMainAndSidechain(captured->snapshots,
                                            juce::String(topology.name) + " direct parity");
        }

        {
            MultiChannelSignal stereo{
                seededWhiteNoise(1500, 223U),
                seededWhiteNoise(1500, 224U)
            };
            dtcwpt::DTCWPTProcessor processor;
            auto capture = std::make_unique<SnapshotBandProcessor>();
            auto* captured = capture.get();
            processor.setBandProcessor(std::move(capture));
            processor.prepareToPlay(kSampleRate, 64, topology.config, 2);
            runStream(processor, stereo, oversizedPattern, &stereo, SidechainRouting::direct);

            expectIdenticalMainAndSidechain(captured->snapshots,
                                            juce::String(topology.name) + " direct oversized parity");
        }
    }
}

std::vector<double> makeDistinctChannel(int totalSamples, unsigned int seed,
                                        const std::vector<double>& tones, double phaseOffset,
                                        double chirpStart, double chirpEnd) {
    const auto noise = seededWhiteNoise(totalSamples, seed, 0.12);
    const auto toneSum = multiToneSum(totalSamples, tones, kSampleRate, 0.11, phaseOffset);
    const auto chirp = exponentialChirp(totalSamples, chirpStart, chirpEnd, kSampleRate, 0.16);
    std::vector<double> samples(static_cast<std::size_t>(totalSamples), 0.0);
    for (int index = 0; index < totalSamples; ++index) {
        const auto position = static_cast<std::size_t>(index);
        samples[position] = 0.6 * noise[position] + toneSum[position] + chirp[position];
    }
    return samples;
}

MultiChannelSignal makeDistinctStereo(int totalSamples, bool sidechain) {
    if (!sidechain) {
        return MultiChannelSignal{
            makeDistinctChannel(totalSamples, 101U, {300.0, 900.0, 2100.0}, 0.1, 100.0, 4500.0),
            makeDistinctChannel(totalSamples, 102U, {430.0, 1200.0, 2800.0}, 0.3, 150.0, 5200.0)
        };
    }
    return MultiChannelSignal{
        makeDistinctChannel(totalSamples, 201U, {1600.0, 3900.0, 6800.0}, 0.5, 800.0, 10000.0),
        makeDistinctChannel(totalSamples, 202U, {2100.0, 4700.0, 8100.0}, 0.7, 1000.0, 12000.0)
    };
}

void expectSidechainMatchesReferenceMain(const std::vector<CallbackSnapshot>& snapshots,
                                         const std::vector<CallbackSnapshot>& referenceSnapshots,
                                         const juce::String& label) {
    std::vector<const CallbackSnapshot*> sidechainSnapshots;
    for (const auto& snapshot : snapshots) {
        if (snapshot.hasSidechain) {
            sidechainSnapshots.push_back(&snapshot);
        }
    }
    expect(!sidechainSnapshots.empty(), label + ": sidechain callbacks observed");
    expect(!referenceSnapshots.empty(), label + ": reference callbacks observed");
    expectEquals(static_cast<int>(sidechainSnapshots.size()),
                 static_cast<int>(referenceSnapshots.size()),
                 label + ": sidechain-present callback count matches reference");
    bool sawSamples = false;
    bool sawDistinctMainAndSidechain = false;
    const std::size_t count = std::min(sidechainSnapshots.size(), referenceSnapshots.size());
    for (std::size_t snapshotIndex = 0; snapshotIndex < count; ++snapshotIndex) {
        const auto& subject = *sidechainSnapshots[snapshotIndex];
        const auto& reference = referenceSnapshots[snapshotIndex];
        expect(subject.main.size() == reference.main.size(),
               label + ": subject main and reference channel counts match");
        if (subject.main.size() != reference.main.size()) {
            continue;
        }
        for (std::size_t channel = 0; channel < subject.main.size(); ++channel) {
            expect(subject.main[channel].size() == reference.main[channel].size(),
                   label + ": band count matches reference");
            const std::size_t bands = std::min(subject.main[channel].size(), reference.main[channel].size());
            for (std::size_t band = 0; band < bands; ++band) {
                const auto& subjectSidechain = subject.sidechain[channel][band];
                const auto& referenceMain = reference.main[channel][band];
                const auto& subjectMain = subject.main[channel][band];
                expect(subjectSidechain.re.size() == referenceMain.re.size()
                           && subjectSidechain.im.size() == referenceMain.im.size(),
                       label + ": sidechain sample counts match reference main");
                expect(bandsBitEqual(subjectSidechain, referenceMain),
                       label + ": sidechain band matches standalone reference main band");
                if (!subjectSidechain.re.empty()) {
                    sawSamples = true;
                }
                if (!bandsBitEqual(subjectMain, subjectSidechain)) {
                    sawDistinctMainAndSidechain = true;
                }
            }
        }
    }
    expect(sawSamples, label + ": subband samples observed");
    expect(sawDistinctMainAndSidechain, label + ": distinct main and sidechain signals produce distinct bands");
}

void testDistinctMainAndSidechainMatchesReference() {
    const std::vector<NamedTopology> topologies{
        {"full packet depth 3", dtcwpt::Topology::fullPacket(3)},
        {"asymmetric mixed topology", mixedDepthTopology()}
    };
    const std::vector<std::vector<int>> directPatterns{
        {64},
        {0, 1, 3, 17, 64, 0, 129, 512},
        {65, 128, 300, 1024, 1, 257}
    };
    constexpr int totalSamples = 1500;
    const auto mainSignal = makeDistinctStereo(totalSamples, false);
    const auto sidechainSignal = makeDistinctStereo(totalSamples, true);
    expect(mainSignal[0] != sidechainSignal[0], "distinct main and sidechain left channels differ");

    for (const auto& topology : topologies) {
        for (const auto& pattern : directPatterns) {
            const juce::String label = juce::String(topology.name)
                + " direct distinct pattern " + juce::String(pattern.front());
            dtcwpt::DTCWPTProcessor processor;
            auto capture = std::make_unique<SnapshotBandProcessor>();
            auto* captured = capture.get();
            processor.setBandProcessor(std::move(capture));
            processor.prepareToPlay(kSampleRate, 64, topology.config, 2);
            runStream(processor, mainSignal, pattern, &sidechainSignal, SidechainRouting::direct);

            dtcwpt::DTCWPTProcessor reference;
            auto referenceCapture = std::make_unique<SnapshotBandProcessor>();
            auto* referenceCaptured = referenceCapture.get();
            reference.setBandProcessor(std::move(referenceCapture));
            reference.prepareToPlay(kSampleRate, 64, topology.config, 2);
            runStream(reference, sidechainSignal, pattern);

            expectSidechainMatchesReferenceMain(captured->snapshots,
                                                referenceCaptured->snapshots, label);
        }
    }
}

void testSidechainGapIsAnalysedAsSilence() {
    const auto topology = dtcwpt::Topology::fullPacket(4);
    constexpr int totalSamples = 1200;
    const auto mainSignal = makeDistinctStereo(totalSamples, false);
    const auto sidechainSignal = makeDistinctStereo(totalSamples, true);
    const std::vector<int> preGapLengths{64, 37};
    const std::vector<int> gapLengths{17, 13, 19, 80};
    const std::vector<int> resumedLengths{29, 64, 7, 51, 50, 3, 37};

    dtcwpt::DTCWPTProcessor processor;
    auto capture = std::make_unique<SnapshotBandProcessor>();
    auto* captured = capture.get();
    processor.setBandProcessor(std::move(capture));
    processor.prepareToPlay(kSampleRate, 64, topology, 2);

    dtcwpt::DTCWPTProcessor reference;
    auto referenceCapture = std::make_unique<SnapshotBandProcessor>();
    auto* referenceCaptured = referenceCapture.get();
    reference.setBandProcessor(std::move(referenceCapture));
    reference.prepareToPlay(kSampleRate, 64, topology, 2);

    int cursor = 0;
    auto processWithSidechainBlock = [&](int length) {
        auto mainBuffer = makeBuffer(mainSignal, cursor, length);
        auto sidechainBuffer = makeBuffer(sidechainSignal, cursor, length);
        processor.processBlock(mainBuffer, &sidechainBuffer);
        auto referenceBuffer = makeBuffer(sidechainSignal, cursor, length);
        reference.processBlock(referenceBuffer);
        cursor += length;
    };
    auto processGapBlock = [&](int length) {
        auto mainBuffer = makeBuffer(mainSignal, cursor, length);
        processor.processBlock(mainBuffer);
        juce::AudioBuffer<double> silentBuffer(2, length);
        silentBuffer.clear();
        reference.processBlock(silentBuffer);
        cursor += length;
    };

    for (int length : preGapLengths) {
        processWithSidechainBlock(length);
    }
    const std::size_t beforeGapCount = captured->snapshots.size();
    const auto referenceBeforeGapCount = static_cast<std::ptrdiff_t>(referenceCaptured->snapshots.size());
    int gapSamples = 0;
    for (int length : gapLengths) {
        processGapBlock(length);
        gapSamples += length;
    }
    expect(gapSamples % (1 << topology.maxDepth()) != 0,
           "gap length is not a multiple of the coarsest band stride");
    const std::size_t afterGapCount = captured->snapshots.size();
    const auto referenceAfterGapCount = static_cast<std::ptrdiff_t>(referenceCaptured->snapshots.size());
    expect(afterGapCount > beforeGapCount, "gap main-only callbacks occurred");
    for (std::size_t index = beforeGapCount; index < afterGapCount; ++index) {
        expect(!captured->snapshots[index].hasSidechain,
               "gap callbacks report hasSidechain false");
    }
    referenceCaptured->snapshots.erase(referenceCaptured->snapshots.begin() + referenceBeforeGapCount,
                                       referenceCaptured->snapshots.begin() + referenceAfterGapCount);
    for (int length : resumedLengths) {
        processWithSidechainBlock(length);
    }

    expectSidechainMatchesReferenceMain(captured->snapshots,
                                        referenceCaptured->snapshots,
                                        "gap analysed as silence");
}

double peakSidechainMagnitude(const std::vector<CallbackSnapshot>& snapshots) {
    double peak = 0.0;
    for (const auto& snapshot : snapshots) {
        for (const auto& channel : snapshot.sidechain) {
            for (const auto& band : channel) {
                for (double sample : band.re) {
                    peak = std::max(peak, std::abs(sample));
                }
                for (double sample : band.im) {
                    peak = std::max(peak, std::abs(sample));
                }
            }
        }
    }
    return peak;
}

void testSidechainContentBeforeGapIsAbsentAfterLongGap() {
    const std::vector<NamedTopology> topologies{
        {"full packet depth 4", dtcwpt::Topology::fullPacket(4)},
        {"octave band depth 6", dtcwpt::Topology::octaveBand(6)}
    };
    constexpr int loudSamples = 512;
    constexpr int resumedSamples = 256;

    for (const auto& topology : topologies) {
        const juce::String label(topology.name);
        dtcwpt::DTCWPTProcessor processor;
        auto capture = std::make_unique<SnapshotBandProcessor>();
        auto* captured = capture.get();
        processor.setBandProcessor(std::move(capture));
        processor.prepareToPlay(kSampleRate, 64, topology.config, 2);

        const int gapSamples = processor.getLatency() + processor.getTailLengthSamples() + 38;
        const int totalSamples = loudSamples + gapSamples + resumedSamples;
        const auto mainSignal = makeDistinctStereo(totalSamples, false);
        const auto sidechainSignal = makeDistinctStereo(totalSamples, true);

        int cursor = 0;
        while (cursor < loudSamples) {
            auto mainBuffer = makeBuffer(mainSignal, cursor, 64);
            auto sidechainBuffer = makeBuffer(sidechainSignal, cursor, 64);
            processor.processBlock(mainBuffer, &sidechainBuffer);
            cursor += 64;
        }
        expect(peakSidechainMagnitude(captured->snapshots) > 0.1,
               label + ": sidechain bands carry signal before the gap");

        const int gapEnd = cursor + gapSamples;
        while (cursor < gapEnd) {
            const int length = std::min(61, gapEnd - cursor);
            auto mainBuffer = makeBuffer(mainSignal, cursor, length);
            processor.processBlock(mainBuffer);
            cursor += length;
        }

        captured->snapshots.clear();
        const int resumedEnd = cursor + resumedSamples;
        while (cursor < resumedEnd) {
            auto mainBuffer = makeBuffer(mainSignal, cursor, 64);
            juce::AudioBuffer<double> silentSidechain(2, 64);
            silentSidechain.clear();
            processor.processBlock(mainBuffer, &silentSidechain);
            cursor += 64;
        }
        expect(!captured->snapshots.empty(), label + ": resumed callbacks occurred");
        for (const auto& snapshot : captured->snapshots) {
            expect(snapshot.hasSidechain, label + ": resumed callbacks report hasSidechain true");
        }
        expectEquals(peakSidechainMagnitude(captured->snapshots), 0.0,
                     label + ": silent sidechain after a long gap yields silent sidechain bands");
    }
}

void testFirstSidechainBlockAtUnalignedStreamPosition() {
    const auto topology = dtcwpt::Topology::fullPacket(4);
    const auto left = seededWhiteNoise(1024, 1601U);
    const auto right = seededWhiteNoise(1024, 1602U);
    MultiChannelSignal signal{left, right};

    dtcwpt::DTCWPTProcessor processor;
    auto capture = std::make_unique<SnapshotBandProcessor>();
    auto* captured = capture.get();
    processor.setBandProcessor(std::move(capture));
    processor.prepareToPlay(kSampleRate, 128, topology, 2);

    int cursor = 0;
    auto processLengths = [&](const std::vector<int>& lengths, bool withSidechain) {
        for (int length : lengths) {
            auto mainBuffer = makeBuffer(signal, cursor, length);
            auto sidechainBuffer = makeBuffer(signal, cursor, length);
            processor.processBlock(mainBuffer, withSidechain ? &sidechainBuffer : nullptr);
            cursor += length;
        }
    };

    processLengths({4, 4, 5}, false);
    processLengths({128, 128}, true);
    captured->snapshots.clear();
    processLengths({64}, true);
    expectIdenticalMainAndSidechain(captured->snapshots,
                                    "sidechain first supplied at an unaligned stream position");
}

void testGapResynchronization() {
    const auto topologies = std::vector<dtcwpt_test::NamedTopology>{
        {"full packet depth 4", dtcwpt::Topology::fullPacket(4)},
        {"octave band depth 5", dtcwpt::Topology::octaveBand(5)}
    };

    for (const auto& topology : topologies) {
        const auto mainLeft = seededWhiteNoise(1024, 601U);
        const auto mainRight = seededWhiteNoise(1024, 602U);
        const auto sideLeft = seededWhiteNoise(1024, 701U);
        const auto sideRight = seededWhiteNoise(1024, 702U);
        MultiChannelSignal mainSignal{mainLeft, mainRight};
        MultiChannelSignal sidechainSignal{sideLeft, sideRight};

        dtcwpt::DTCWPTProcessor processor;
        auto capture = std::make_unique<SnapshotBandProcessor>();
        auto* captured = capture.get();
        processor.setBandProcessor(std::move(capture));
        processor.prepareToPlay(kSampleRate, 128, topology.config, 2);

        int cursor = 0;
        auto processLengths = [&](const std::vector<int>& lengths, bool withSidechain) {
            for (int length : lengths) {
                auto mainBuffer = makeBuffer(mainSignal, cursor, length);
                auto sidechainBuffer = makeBuffer(sidechainSignal, cursor, length);
                if (!withSidechain) {
                    processor.processBlock(mainBuffer, nullptr);
                } else {
                    processor.processBlock(mainBuffer, &sidechainBuffer);
                }
                cursor += length;
            }
        };

        processLengths({64, 64}, true);
        expect(!captured->snapshots.empty(), "pre-gap sidechain callbacks occurred");
        for (const auto& snapshot : captured->snapshots) {
            expect(snapshot.hasSidechain,
                   juce::String(topology.name) + ": pre-gap sidechain active");
            if (!snapshot.hasSidechain) {
                continue;
            }
            for (std::size_t channel = 0; channel < snapshot.main.size(); ++channel) {
                for (std::size_t band = 0; band < snapshot.main[channel].size(); ++band) {
                    expect(snapshot.sidechain[channel][band].re.size() == snapshot.main[channel][band].re.size(),
                           juce::String(topology.name) + ": pre-gap counts match");
                }
            }
        }

        captured->snapshots.clear();
        processLengths({4, 4, 5}, false);
        expect(!captured->snapshots.empty(),
               juce::String(topology.name) + ": gap callbacks occurred");
        for (const auto& snapshot : captured->snapshots) {
            expect(!snapshot.hasSidechain,
                   juce::String(topology.name) + ": gap blocks without sidechain report hasSidechain false");
        }

        captured->snapshots.clear();
        processLengths({32, 17, 64, 5, 37, 64, 11, 48, 64}, true);
        expect(!captured->snapshots.empty(), "resumed sidechain callbacks occurred");
        double sidechainEnergy = 0.0;
        expectCountsMatchMain(captured->snapshots,
                              juce::String(topology.name) + " resumed sidechain counts",
                              sidechainEnergy);
        expect(sidechainEnergy > 0.0,
               juce::String(topology.name) + ": resumed sidechain bands contain signal");
        bool allResumedHaveSidechain = true;
        for (const auto& snapshot : captured->snapshots) {
            allResumedHaveSidechain = allResumedHaveSidechain && snapshot.hasSidechain;
        }
        expect(allResumedHaveSidechain, "all resumed callbacks report hasSidechain true");
    }

    {
        const auto topology = dtcwpt::Topology::fullPacket(4);
        const auto left = seededWhiteNoise(1024, 1501U);
        const auto right = seededWhiteNoise(1024, 1502U);
        MultiChannelSignal mainSignal{left, right};
        MultiChannelSignal sidechainSignal{left, right};

        dtcwpt::DTCWPTProcessor processor;
        auto capture = std::make_unique<SnapshotBandProcessor>();
        auto* captured = capture.get();
        processor.setBandProcessor(std::move(capture));
        processor.prepareToPlay(kSampleRate, 128, topology, 2);

        int cursor = 0;
        auto processLengths = [&](const std::vector<int>& lengths, bool withSidechain) {
            for (int length : lengths) {
                auto mainBuffer = makeBuffer(mainSignal, cursor, length);
                auto sidechainBuffer = makeBuffer(sidechainSignal, cursor, length);
                if (!withSidechain) {
                    processor.processBlock(mainBuffer, nullptr);
                } else {
                    processor.processBlock(mainBuffer, &sidechainBuffer);
                }
                cursor += length;
            }
        };

        processLengths({64, 64}, true);
        processLengths({4, 4, 5}, false);
        processLengths({128, 128}, true);
        captured->snapshots.clear();
        processLengths({64}, true);
        expectIdenticalMainAndSidechain(captured->snapshots,
                                        "aligned sidechain phase after gap flush");
    }
}

void processSingleBlock(dtcwpt::DTCWPTProcessor& processor,
                        const MultiChannelSignal& mainSignal,
                        const MultiChannelSignal* sidechainSignal,
                        int mainLength,
                        int sidechainLength) {
    auto mainBuffer = makeBuffer(mainSignal, 0, mainLength);
    if (sidechainSignal == nullptr) {
        processor.processBlock(mainBuffer);
        return;
    }
    auto sidechainBuffer = makeBuffer(*sidechainSignal, 0, sidechainLength);
    processor.processBlock(mainBuffer, &sidechainBuffer);
}

void testChannelCountAdaptationAndInvalidSidechain() {
    const auto config = dtcwpt::Topology::fullPacket(2);
    constexpr int length = 256;

    {
        dtcwpt::DTCWPTProcessor processor;
        auto capture = std::make_unique<SnapshotBandProcessor>();
        auto* captured = capture.get();
        processor.setBandProcessor(std::move(capture));
        processor.prepareToPlay(kSampleRate, length, config, 2);

        const auto mainLeft = seededWhiteNoise(length, 801U);
        const auto mainRight = seededWhiteNoise(length, 901U);
        MultiChannelSignal stereoMain{mainLeft, mainRight};
        MultiChannelSignal monoSidechain{mainLeft};

        captured->snapshots.clear();
        processor.reset();
        processSingleBlock(processor, stereoMain, &monoSidechain, 0, 0);
        expect(captured->snapshots.empty(),
               "zero-sample main and sidechain blocks produce no callbacks");
        processSingleBlock(processor, stereoMain, &monoSidechain, length, length);
        expect(!captured->snapshots.empty(),
               "valid sidechain block after zero-sample blocks processes cleanly");
        for (const auto& snapshot : captured->snapshots) {
            expect(snapshot.hasSidechain, "sidechain remains active after zero-sample block");
        }

        captured->snapshots.clear();
        processor.reset();
        processSingleBlock(processor, stereoMain, &monoSidechain, length, length);
        expect(!captured->snapshots.empty(), "mono sidechain stereo processor callback");
        for (const auto& snapshot : captured->snapshots) {
            expect(snapshot.hasSidechain, "mono sidechain active");
            expect(snapshot.main.size() == 2 && snapshot.sidechain.size() == 2,
                   "stereo processor keeps two sidechain channels");
            if (snapshot.main.size() != 2 || snapshot.sidechain.size() != 2) {
                continue;
            }
            for (std::size_t band = 0; band < snapshot.main[0].size(); ++band) {
                expect(bandsBitEqual(snapshot.sidechain[0][band], snapshot.sidechain[1][band]),
                       "mono sidechain duplicates channel 0 into channel 1");
                expect(bandsBitEqual(snapshot.sidechain[0][band], snapshot.main[0][band]),
                       "duplicated sidechain channel 0 matches main channel 0");
            }
            bool channelsDiffer = false;
            for (std::size_t band = 0; band < snapshot.main[0].size(); ++band) {
                channelsDiffer = channelsDiffer || !bandsBitEqual(snapshot.main[0][band], snapshot.main[1][band]);
            }
            expect(channelsDiffer, "stereo main channels carry distinct signals");
        }

        captured->snapshots.clear();
        processor.reset();
        const auto sc0 = seededWhiteNoise(length, 1001U);
        const auto sc1 = seededWhiteNoise(length, 1002U);
        const auto sc2 = seededWhiteNoise(length, 1003U);
        MultiChannelSignal stereoMain3{sc0, sc1};
        MultiChannelSignal sidechain3{sc0, sc1, sc2};
        processSingleBlock(processor, stereoMain3, &sidechain3, length, length);
        expect(!captured->snapshots.empty(), "3-channel sidechain stereo processor callback");
        for (const auto& snapshot : captured->snapshots) {
            expect(snapshot.hasSidechain, "3-channel sidechain active for stereo processor");
            if (!snapshot.hasSidechain || snapshot.main.size() != 2) {
                continue;
            }
            for (std::size_t band = 0; band < snapshot.main[0].size(); ++band) {
                expect(bandsBitEqual(snapshot.sidechain[0][band], snapshot.main[0][band]),
                       "3-channel sidechain uses channel 0");
                expect(bandsBitEqual(snapshot.sidechain[1][band], snapshot.main[1][band]),
                       "3-channel sidechain uses channel 1");
            }
        }

        captured->snapshots.clear();
        processor.reset();
        MultiChannelSignal zeroChannelSidechain;
        processSingleBlock(processor, stereoMain, &zeroChannelSidechain, length, length);
        expect(!captured->snapshots.empty(), "zero-channel sidechain main still processed");
        for (const auto& snapshot : captured->snapshots) {
            expect(!snapshot.hasSidechain, "zero-channel sidechain disables hasSidechain");
        }

        captured->snapshots.clear();
        processor.reset();
        processSingleBlock(processor, stereoMain, &monoSidechain, 128, 64);
        expect(!captured->snapshots.empty(),
               "mismatched shorter sidechain main still processed");
        for (const auto& snapshot : captured->snapshots) {
            expect(!snapshot.hasSidechain, "mismatched shorter sidechain length disables hasSidechain");
        }

        captured->snapshots.clear();
        processor.reset();
        processSingleBlock(processor, stereoMain, &sidechain3, 128, 200);
        expect(!captured->snapshots.empty(),
               "mismatched longer sidechain main still processed");
        for (const auto& snapshot : captured->snapshots) {
            expect(!snapshot.hasSidechain, "mismatched longer sidechain length disables hasSidechain");
        }

        captured->snapshots.clear();
        processSingleBlock(processor, stereoMain, &monoSidechain, length, length);
        expect(!captured->snapshots.empty(), "valid sidechain after mismatches is processed");
        for (const auto& snapshot : captured->snapshots) {
            expect(snapshot.hasSidechain, "valid sidechain re-enables hasSidechain");
        }
    }

    {
        dtcwpt::DTCWPTProcessor processor;
        auto capture = std::make_unique<SnapshotBandProcessor>();
        auto* captured = capture.get();
        processor.setBandProcessor(std::move(capture));
        processor.prepareToPlay(kSampleRate, 64, config, 2);
        const auto left = seededWhiteNoise(64, 1101U);
        const auto right = seededWhiteNoise(64, 1102U);
        MultiChannelSignal stereo{left, right};
        juce::AudioBuffer<double> oversizedSidechain(2, 128);
        oversizedSidechain.clear();
        auto mainBuffer = makeBuffer(stereo, 0, 64);
        processor.processBlock(mainBuffer, &oversizedSidechain);
        expect(!captured->snapshots.empty(), "oversized sidechain main still processed");
        for (const auto& snapshot : captured->snapshots) {
            expect(!snapshot.hasSidechain, "mismatched oversized sidechain is ignored safely");
        }
    }
}

}

class CoreSidechainSyncTests : public juce::UnitTest {
public:
    CoreSidechainSyncTests()
        : juce::UnitTest("CoreSidechainSyncTests") {
    }

    void runTest() override {
        dtcwpt_test::activeUnitTest() = this;
        beginTest("Direct sidechain keeps identical stereo main and sidechain bands");
        testDirectSidechainParityAcrossTopologiesAndPatterns();

        beginTest("Distinct main and sidechain bands match independent reference");
        testDistinctMainAndSidechainMatchesReference();

        beginTest("Sidechain gap is analysed as silence");
        testSidechainGapIsAnalysedAsSilence();

        beginTest("Sidechain content from before a gap is absent after a long gap");
        testSidechainContentBeforeGapIsAbsentAfterLongGap();

        beginTest("First sidechain block at an unaligned stream position is phase aligned");
        testFirstSidechainBlockAtUnalignedStreamPosition();

        beginTest("Sidechain gap resynchronization preserves counts and phase alignment");
        testGapResynchronization();

        beginTest("Sidechain channel count adaptation and invalid sidechain handling");
        testChannelCountAdaptationAndInvalidSidechain();
    }
};

static CoreSidechainSyncTests coreSidechainSyncTests;
