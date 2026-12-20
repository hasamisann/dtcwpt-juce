#include "../util/TopologyFixtures.h"
#include "../util/AllocationTracker.h"
#include <dtcwpt/dtcwpt_dual_tree_banks.h>

#include <dtcwpt/dtcwpt_processor.h>
#include <dtcwpt/dtcwpt_topology.h>

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <limits>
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

        beginTest("Topology value object exposes dense immutable descriptors and factories");
        testTopologyValueObject();

        beginTest("SPEC-001 Copy assignment failure preserves a usable topology");
        const auto original = dtcwpt::Topology::fullPacket(1);
        const auto replacement = dtcwpt::Topology::fullPacket(4);
        auto target = original;
        bool failed = false;
        try {
            ScopedAllocationFailureInjector injector(2);
            target = replacement;
        } catch (const std::bad_alloc&) {
            failed = true;
        }
        expect(failed, "second allocation failed");
        expect(target == original && target.numBands() == 2 && target.numInternalNodes() == 1
               && target.maxDepth() == 1, "all original descriptors survive assignment failure");
        dtcwpt::DualTreeAnalysisBank bank;
        bank.prepare(target, 4, 1, {});
        double signal[5]{};
        bank.processChannel(0, signal, 4);
        expect(bank.bandSampleCount(0, 0) == 2, "original bank processes samples");
        bank.reset();
        bank.processChannel(0, signal, 5);
        expect(bank.bandSampleCount(0, 0) == 0, "oversized block rejected");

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

    void testTopologyValueObject() {
        expectEquals(dtcwpt::Topology::kMaxDepth, 12, "Topology kMaxDepth is 12");

        const dtcwpt::Topology empty;
        expect(empty.empty(), "default Topology is empty");
        expectEquals(empty.numBands(), 0, "empty Topology band count");
        expectEquals(empty.numInternalNodes(), 0, "empty Topology internal node count");
        expectEquals(empty.maxDepth(), 0, "empty Topology max depth");
        expect(empty.paths().empty(), "empty Topology has no paths");

        const auto fullTwo = dtcwpt::Topology::fullPacket(2);
        expect(fullTwo == dtcwpt::Topology::fromPaths(fullPacketPaths(2)),
               "fullPacket matches fromPaths full packet fixture");
        expect(fullTwo == dtcwpt::Topology::fromPaths({"LL", "LH", "HL", "HH"}),
               "fullPacket matches natural path order");
        expectEquals(fullTwo.numBands(), 4, "depth-2 full packet band count");
        expectEquals(fullTwo.numInternalNodes(), 3, "depth-2 full packet internal count");
        expectEquals(fullTwo.maxDepth(), 2, "depth-2 full packet max depth");

        const auto dwtThree = dtcwpt::Topology::waveletTree(3);
        expect(dwtThree == dtcwpt::Topology::fromPaths(waveletTreePaths(3)),
               "waveletTree matches fromPaths wavelet tree fixture");
        expect(dwtThree.paths() == std::vector<std::string>{"LLL", "LLH", "LH", "H"},
               "waveletTree depth-3 path order");
        expect(!(dtcwpt::Topology::fromPaths({"L", "H"}) == dtcwpt::Topology::fromPaths({"H", "L"})),
               "Topology equality distinguishes destination order");

        const auto shuffledDepthThree = shuffledPaths(fullPacketPaths(3), 77U);
        const auto shuffledTopology = dtcwpt::Topology::fromPaths(shuffledDepthThree);
        expect(shuffledTopology.paths() == shuffledDepthThree,
               "fromPaths preserves caller-supplied destination order");
        expectEquals(shuffledTopology.numBands(), 8, "depth-3 shuffled band count");
        expectEquals(shuffledTopology.numInternalNodes(), 7, "depth-3 shuffled internal count");
        expectEquals(shuffledTopology.maxDepth(), 3, "depth-3 shuffled max depth");

        for (const auto& band : shuffledTopology.bands()) {
            const auto expectedDepth = static_cast<int>(band.path.size());
            expectEquals(band.depth, expectedDepth, "BandDescriptor depth matches path length");
            expectEquals(band.stride, 1 << expectedDepth, "BandDescriptor stride matches depth");
            expect(band.frequencyRange == dtcwpt::getNormalizedFrequencyRange(band.path),
                   "BandDescriptor frequency range matches path mapping");
            expectEquals(band.frequencyOrderIndex, dtcwpt::getFrequencyOrderIndex(band.path),
                         "BandDescriptor frequency order index matches path mapping");
            expect(band.isLowestFrequencyBand == (band.frequencyOrderIndex == 0),
                   "BandDescriptor lowest flag matches frequency order index zero");
            const auto highestIndex = (std::uint64_t{1} << expectedDepth) - 1;
            expect(band.isHighestFrequencyBand == (band.frequencyOrderIndex == highestIndex),
                   "BandDescriptor highest flag matches highest frequency order index");
        }
        const auto& depthTwoBands = fullTwo.bands();
        expect(depthTwoBands[0].path == "LL" && depthTwoBands[0].isLowestFrequencyBand
                   && !depthTwoBands[0].isHighestFrequencyBand,
               "LL descriptor flags");
        expectWithinAbsoluteError(depthTwoBands[0].frequencyRange.lo, 0.0, 1.0e-15,
                                  "LL lower edge");
        expectWithinAbsoluteError(depthTwoBands[0].frequencyRange.hi, 0.25, 1.0e-15,
                                  "LL upper edge");
        const auto hlIterator = std::find_if(depthTwoBands.begin(), depthTwoBands.end(),
                                             [](const dtcwpt::BandDescriptor& band) {
                                                 return band.path == "HL";
                                             });
        const auto hlIndex = static_cast<std::size_t>(hlIterator - depthTwoBands.begin());
        expect(hlIndex < depthTwoBands.size(), "HL descriptor present");
        if (hlIndex < depthTwoBands.size()) {
            expect(depthTwoBands[hlIndex].isHighestFrequencyBand,
                   "HL descriptor is highest frequency band");
            expect(!depthTwoBands[hlIndex].isLowestFrequencyBand,
                   "HL descriptor is not lowest frequency band");
            expectEquals(depthTwoBands[hlIndex].frequencyOrderIndex, std::uint64_t{3},
                         "HL descriptor frequency order index");
            expectWithinAbsoluteError(depthTwoBands[hlIndex].frequencyRange.lo, 0.75, 1.0e-15,
                                      "HL lower edge");
            expectWithinAbsoluteError(depthTwoBands[hlIndex].frequencyRange.hi, 1.0, 1.0e-15,
                                      "HL upper edge");
        }

        const auto mixed = dtcwpt::Topology::fromPaths(asymmetricMixedPaths());
        expectEquals(mixed.numBands(), 9, "asymmetric mixed band count");
        expectEquals(mixed.numInternalNodes(), 8, "asymmetric mixed internal count");
        const auto nodes = mixed.internalNodes();
        expect(!nodes.empty(), "asymmetric mixed has internal nodes");
        if (!nodes.empty()) {
            expectEquals(nodes[0].depth, 0, "root internal node depth");
            expect(nodes[0].branch == dtcwpt::BranchKind::root, "root internal node branch");
            expectEquals(nodes[0].parentIndex, -1, "root internal node parent index");
        }
        for (std::size_t index = 0; index < nodes.size(); ++index) {
            const auto& node = nodes[index];
            if (index > 0) {
                expect(node.branch == dtcwpt::BranchKind::lowChild
                           || node.branch == dtcwpt::BranchKind::highChild,
                       "non-root internal branch is lowChild or highChild");
                expect(node.parentIndex >= 0 && node.parentIndex < static_cast<int>(index),
                       "non-root internal parent precedes child");
                expectEquals(nodes[static_cast<std::size_t>(node.parentIndex)].depth + 1,
                             node.depth, "internal child depth follows parent depth");
            }
            if (node.lowIsLeaf) {
                expect(node.lowChildIndex >= 0 && node.lowChildIndex < mixed.numBands(),
                       "low leaf link indexes bands");
                if (node.lowChildIndex >= 0 && node.lowChildIndex < mixed.numBands()) {
                    expectEquals(mixed.bands()[static_cast<std::size_t>(node.lowChildIndex)].depth,
                                 node.depth + 1, "low leaf descriptor depth");
                }
            } else {
                expect(node.lowChildIndex > static_cast<int>(index)
                           && node.lowChildIndex < mixed.numInternalNodes(),
                       "low internal link indexes later internal nodes");
                if (node.lowChildIndex > static_cast<int>(index)
                    && node.lowChildIndex < mixed.numInternalNodes()) {
                    const auto& child = nodes[static_cast<std::size_t>(node.lowChildIndex)];
                    expectEquals(child.parentIndex, static_cast<int>(index),
                                 "low internal child parent index");
                    expect(child.branch == dtcwpt::BranchKind::lowChild,
                           "low internal child branch");
                    expectEquals(child.depth, node.depth + 1, "low internal child depth");
                }
            }
            if (node.highIsLeaf) {
                expect(node.highChildIndex >= 0 && node.highChildIndex < mixed.numBands(),
                       "high leaf link indexes bands");
                if (node.highChildIndex >= 0 && node.highChildIndex < mixed.numBands()) {
                    expectEquals(mixed.bands()[static_cast<std::size_t>(node.highChildIndex)].depth,
                                 node.depth + 1, "high leaf descriptor depth");
                }
            } else {
                expect(node.highChildIndex > static_cast<int>(index)
                           && node.highChildIndex < mixed.numInternalNodes(),
                       "high internal link indexes later internal nodes");
                if (node.highChildIndex > static_cast<int>(index)
                    && node.highChildIndex < mixed.numInternalNodes()) {
                    const auto& child = nodes[static_cast<std::size_t>(node.highChildIndex)];
                    expectEquals(child.parentIndex, static_cast<int>(index),
                                 "high internal child parent index");
                    expect(child.branch == dtcwpt::BranchKind::highChild,
                           "high internal child branch");
                    expectEquals(child.depth, node.depth + 1, "high internal child depth");
                }
            }
        }

        const auto tryValid = dtcwpt::Topology::tryFromPaths(fullPacketPaths(2));
        expect(tryValid.has_value(), "tryFromPaths accepts valid complete leaf set");
        if (tryValid.has_value()) {
            expect(*tryValid == fullTwo, "tryFromPaths value equals fromPaths value");
        }
        expect(!dtcwpt::Topology::tryFromPaths(std::vector<std::string>{"L"}).has_value(),
               "tryFromPaths rejects incomplete leaf set");
        expect(!dtcwpt::Topology::tryFromPaths(std::vector<std::string>{}).has_value(),
               "tryFromPaths rejects empty leaf set");
        expect(!dtcwpt::Topology::tryFromPaths(std::vector<std::string>{"L", "L"}).has_value(),
               "tryFromPaths rejects duplicate leaf");
        expect(!dtcwpt::Topology::tryFromPaths(std::vector<std::string>{"L", "H"}, 0).has_value(),
               "tryFromPaths rejects maxDepth zero");
        expect(!dtcwpt::Topology::tryFromPaths(std::vector<std::string>{"L", "H"}, 13).has_value(),
               "tryFromPaths rejects maxDepth above kMaxDepth");

        expectInvalidArgument([]() {
            (void) dtcwpt::Topology::fullPacket(0);
        }, "fullPacket depth zero");
        expectInvalidArgument([]() {
            (void) dtcwpt::Topology::fullPacket(13);
        }, "fullPacket depth above kMaxDepth");
        expectInvalidArgument([]() {
            (void) dtcwpt::Topology::waveletTree(0);
        }, "waveletTree depth zero");
        expectInvalidArgument([]() {
            (void) dtcwpt::Topology::waveletTree(13);
        }, "waveletTree depth above kMaxDepth");
    }

    void testAcceptsValidCompleteLeafSets() {
        expectAccepted({"L", "H"}, 1, 1, "depth-1 full packet");
        expectAccepted({"L", "H"}, 1, 3, "depth-1 three channels");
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

        const double notANumber = std::numeric_limits<double>::quiet_NaN();
        const double positiveInfinity = std::numeric_limits<double>::infinity();
        const double negativeInfinity = -std::numeric_limits<double>::infinity();
        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(notANumber, 64, makeTopology(validPaths, 12), 1);
        }, "NaN sampleRate");
        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(positiveInfinity, 64, makeTopology(validPaths, 12), 1);
        }, "positive infinite sampleRate");
        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(negativeInfinity, 64, makeTopology(validPaths, 12), 1);
        }, "negative infinite sampleRate");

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
            processor.prepareToPlay(kSampleRate, 64, makeTopology(validPaths, 12), -1);
        }, "channelNum -1");

        expectInvalidArgument([&]() {
            dtcwpt::DTCWPTProcessor processor;
            processor.prepareToPlay(kSampleRate, 64, dtcwpt::Topology{}, 1);
        }, "empty Topology");
    }
};

static CoreTopologyContractTests coreTopologyContractTests;
