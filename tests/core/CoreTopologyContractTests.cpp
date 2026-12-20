#include "../util/TopologyFixtures.h"

#include <dtcwpt/dtcwpt_processor.h>

#include <juce_core/juce_core.h>

#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace dtcwpt_test;

class CoreTopologyContractTests : public juce::UnitTest {
public:
    CoreTopologyContractTests()
        : juce::UnitTest("CoreTopologyContractTests") {
    }

    void runTest() override {
        beginTest("complete leaf set oracle rejects single-branch and incomplete sets");
        testCompleteLeafSetOracle();

        beginTest("accepts valid complete binary leaf sets");
        testAcceptsValidCompleteLeafSets();

        beginTest("rejects invalid configurations with std::invalid_argument");
        testRejectsInvalidConfigurations();
    }

private:
    static constexpr double kSampleRate = 48000.0;

    void testCompleteLeafSetOracle() {
        expect(!isCompleteBinaryLeafSet({"L"}), "single low branch is not a complete leaf set");
        expect(!isCompleteBinaryLeafSet({"H"}), "single high branch is not a complete leaf set");
        expect(!isCompleteBinaryLeafSet({"LL", "LH"}), "missing high root branch is incomplete");
        expect(!isCompleteBinaryLeafSet({"L", "HL"}), "missing HH sibling is incomplete");
        expect(!isCompleteBinaryLeafSet({}), "empty leaf set is incomplete");
        expect(isCompleteBinaryLeafSet({"L", "H"}), "depth-1 pair is complete");
        for (int depth = 1; depth <= 8; ++depth) {
            expect(isCompleteBinaryLeafSet(fullPacketPaths(depth)),
                   "full packet depth " + juce::String(depth) + " is complete");
            expect(isCompleteBinaryLeafSet(waveletTreePaths(depth)),
                   "wavelet tree depth " + juce::String(depth) + " is complete");
        }
        expect(isCompleteBinaryLeafSet(asymmetricMixedPaths()), "asymmetric mixed fixture is complete");
        expect(isCompleteBinaryLeafSet(shuffledPaths(asymmetricMixedPaths(), 2026U)),
               "shuffled asymmetric mixed fixture is complete");
    }

    void expectInvalidArgument(const std::function<void()>& action, const juce::String& label) {
        bool threwInvalidArgument = false;
        try {
            action();
        } catch (const std::invalid_argument&) {
            threwInvalidArgument = true;
        } catch (...) {
        }
        expect(threwInvalidArgument, label + " should throw std::invalid_argument");
    }

    void expectAccepted(const std::vector<std::string>& paths, int maxDepth, int channels,
                        const juce::String& label) {
        expect(isCompleteBinaryLeafSet(paths), label + ": fixture must be a complete binary leaf set");
        dtcwpt::DTCWPTProcessor processor;
        try {
            processor.prepareToPlay(kSampleRate, 64, makeTopology(paths, maxDepth), channels);
        } catch (const std::exception& error) {
            expect(false, label + ": valid topology threw " + juce::String(error.what()));
            return;
        } catch (...) {
            expect(false, label + ": valid topology threw an unknown exception");
            return;
        }
        expect(processor.getLatency() >= 0, label + ": latency should be non-negative");
        expectEquals(static_cast<int>(processor.getDestinationFrequencyRanges().size()),
                     static_cast<int>(paths.size()),
                     label + ": destination range count should match leaf count");
    }

    void testAcceptsValidCompleteLeafSets() {
        expectAccepted({"L", "H"}, 1, 1, "depth-1 full packet");
        expectEquals(static_cast<int>(fullPacketPaths(12).size()), 4096,
                     "depth-12 full packet has 4096 leaves");

        for (int depth = 1; depth <= 12; ++depth) {
            expectAccepted(fullPacketPaths(depth), depth, 1,
                           "full packet depth " + juce::String(depth));
        }

        for (int depth = 1; depth <= 12; ++depth) {
            expectAccepted(waveletTreePaths(depth), depth, 1,
                           "wavelet tree depth " + juce::String(depth));
        }

        expectAccepted(asymmetricMixedPaths(), 12, 1, "asymmetric mixed depth under both branches");

        const std::vector<std::string> deepUnderHigh{
            "L",
            "HLLL", "HLLH", "HLHL", "HLHH", "HHLL", "HHLH", "HHHL", "HHHH"
        };
        expectAccepted(deepUnderHigh, 12, 1, "deep asymmetric full packet under H");

        const std::vector<std::string> deepUnderLow{
            "H",
            "LLLL", "LLLH", "LLHL", "LLHH", "LHLL", "LHLH", "LHHL", "LHHH"
        };
        expectAccepted(deepUnderLow, 12, 1, "deep asymmetric full packet under L");

        const std::vector<std::string> depthThree = fullPacketPaths(3);
        expectAccepted(reversedPaths(depthThree), 12, 1, "reversed depth-3 complete leaf set");
        expectAccepted(shuffledPaths(depthThree, 1U), 12, 1, "shuffled depth-3 complete leaf set seed 1");
        expectAccepted(shuffledPaths(depthThree, 7U), 12, 1, "shuffled depth-3 complete leaf set seed 7");
        expectAccepted(shuffledPaths(depthThree, 42U), 12, 1, "shuffled depth-3 complete leaf set seed 42");

        const std::vector<std::string> asymmetric = asymmetricMixedPaths();
        expectAccepted(reversedPaths(asymmetric), 12, 1, "reversed asymmetric mixed topology");
        expectAccepted(shuffledPaths(asymmetric, 99U), 12, 1, "shuffled asymmetric mixed topology");
    }

    void testRejectsInvalidConfigurations() {
        const std::vector<std::string> validPaths{"L", "H"};

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64, makeTopology({}, 12), 1);
        }, "empty destination list");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64, makeTopology({"L", ""}, 12), 1);
        }, "empty destination path");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64, makeTopology({"l", "H"}, 12), 1);
        }, "lowercase destination path");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64, makeTopology({"LA", "H"}, 12), 1);
        }, "invalid letter A in destination path");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64, makeTopology({"01", "H"}, 12), 1);
        }, "digit destination path");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64, makeTopology({"L", "H", "L"}, 12), 1);
        }, "duplicate destination leaf");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64, makeTopology({"L", "LL", "LH", "H"}, 12), 1);
        }, "ancestor and descendant overlap");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64, makeTopology({"L"}, 12), 1);
        }, "incomplete leaf set missing root sibling");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64, makeTopology({"LL", "H"}, 12), 1);
        }, "incomplete leaf set missing L branch sibling");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64, makeTopology({"LLL", "LLH", "LH"}, 12), 1);
        }, "incomplete leaf set missing H root branch");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64, makeTopology(fullPacketPaths(4), 3), 1);
        }, "complete leaf set deeper than configured maxDepth");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64,
                                    makeTopology({"LLLL", "LLLH", "LLH", "LH", "H"}, 3), 1);
        }, "partial leaf set deeper than configured maxDepth");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64, makeTopology(fullPacketPaths(13), 12), 1);
        }, "complete depth-13 leaf set exceeding supported max depth");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64,
                                    makeTopology({std::string(13, 'L'), "H"}, 12), 1);
        }, "partial depth-13 leaf set exceeding supported max depth");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64, makeTopology(validPaths, 0), 1);
        }, "maxDepth 0");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64, makeTopology(validPaths, -1), 1);
        }, "maxDepth -1");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64, makeTopology(validPaths, 13), 1);
        }, "maxDepth 13");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(0.0, 64, makeTopology(validPaths, 12), 1);
        }, "sampleRate 0");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(-48000.0, 64, makeTopology(validPaths, 12), 1);
        }, "negative sampleRate");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 0, makeTopology(validPaths, 12), 1);
        }, "maxBlockSize 0");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, -64, makeTopology(validPaths, 12), 1);
        }, "negative maxBlockSize");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64, makeTopology(validPaths, 12), 0);
        }, "channelNum 0");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64, makeTopology(validPaths, 12), 3);
        }, "channelNum 3");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64, makeTopology(validPaths, 12), -1);
        }, "channelNum -1");
    }
};

static CoreTopologyContractTests coreTopologyContractTests;
