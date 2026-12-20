#include "../util/SignalLab.h"
#include "../util/TopologyFixtures.h"

#include <dtcwpt/dtcwpt_band_processor.h>
#include <dtcwpt/dtcwpt_processor.h>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr double kSampleRate = 48000.0;
constexpr double kBlockBudgetUs = 1.0e6 * 512.0 / kSampleRate;
constexpr int kWarmupBlocks = 20;
constexpr int kMeasuredBlocks = 120;

struct BlockTiming {
    double meanUs = 0.0;
    double maxUs = 0.0;
};

BlockTiming measureProcessor(const dtcwpt_test::TopologySpec& config) {
    dtcwpt::DTCWPTProcessor processor;
    processor.setBandProcessor(dtcwpt::makeLambdaProcessor([](int, double*, double*, size_t) {}));
    processor.prepareToPlay(kSampleRate, 512, config, 2);

    auto left = dtcwpt_test::seededWhiteNoise(512, 7U);
    auto right = dtcwpt_test::seededWhiteNoise(512, 11U);
    juce::AudioBuffer<double> buffer(2, 512);

    auto fillBuffer = [&]() {
        for (int index = 0; index < 512; ++index) {
            buffer.setSample(0, index, left[static_cast<std::size_t>(index)]);
            buffer.setSample(1, index, right[static_cast<std::size_t>(index)]);
        }
    };

    for (int block = 0; block < kWarmupBlocks; ++block) {
        fillBuffer();
        processor.processBlock(buffer);
    }

    double totalUs = 0.0;
    double maximumUs = 0.0;
    for (int block = 0; block < kMeasuredBlocks; ++block) {
        fillBuffer();
        const auto start = std::chrono::steady_clock::now();
        processor.processBlock(buffer);
        const auto finish = std::chrono::steady_clock::now();
        const double elapsedUs = std::chrono::duration<double, std::micro>(finish - start).count();
        totalUs += elapsedUs;
        maximumUs = std::max(maximumUs, elapsedUs);
    }

    BlockTiming timing;
    timing.meanUs = totalUs / static_cast<double>(kMeasuredBlocks);
    timing.maxUs = maximumUs;
    return timing;
}

}

class CoreDspBenchmarks : public juce::UnitTest {
public:
    CoreDspBenchmarks()
        : juce::UnitTest("CoreDspBenchmarks", "Benchmark") {
    }

    void runTest() override {
        beginTest("DTCWPTProcessor DWT depth 6 stereo passthrough");
        runCase("DWT depth 6", dtcwpt_test::makeTopology(dtcwpt_test::waveletTreePaths(6), 6));

        beginTest("DTCWPTProcessor full packet depth 8 stereo passthrough");
        runCase("full packet depth 8", dtcwpt_test::makeTopology(dtcwpt_test::fullPacketPaths(8), 8));
    }

private:
    void runCase(const std::string& label, const dtcwpt_test::TopologySpec& config) {
        const BlockTiming timing = measureProcessor(config);
        logMessage(juce::String(label) + ": mean " + juce::String(timing.meanUs, 1)
                   + " us/block, max " + juce::String(timing.maxUs, 1)
                   + " us/block, load " + juce::String(100.0 * timing.meanUs / kBlockBudgetUs, 2)
                   + " % of one core");
        expect(timing.meanUs > 0.0, juce::String(label) + ": a measurement was taken");
    }
};

static CoreDspBenchmarks coreDspBenchmarks;
