#include "../util/TopologyFixtures.h"
#include "../util/AllocationTracker.h"

#include <dtcwpt/dtcwpt_dual_tree_banks.h>
#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <functional>
#include <random>
#include <set>
#include <stdexcept>
#include <type_traits>

using namespace dtcwpt_test;
using dtcwpt::BandDescriptor;
using dtcwpt::Topology;

static_assert(std::is_nothrow_default_constructible_v<Topology>);
static_assert(std::is_nothrow_move_constructible_v<Topology>);
static_assert(std::is_nothrow_move_assignable_v<Topology>);
static_assert(BandDescriptor{3, 3}.stride() == 8);
static_assert(BandDescriptor{3, 3}.frequencyRange() == dtcwpt::NormalizedFrequencyRange{0.375, 0.5});
static_assert(BandDescriptor{0, 3}.isLowestFrequencyBand() && !BandDescriptor{1, 3}.isLowestFrequencyBand());
static_assert(BandDescriptor{7, 3}.isHighestFrequencyBand() && !BandDescriptor{6, 3}.isHighestFrequencyBand());
static_assert(BandDescriptor{2, 2}.lowerHalf() == BandDescriptor{4, 3});
static_assert(BandDescriptor{2, 2}.upperHalf() == BandDescriptor{5, 3});
static_assert(BandDescriptor{2, 2}.contains({11, 4}) && !BandDescriptor{2, 2}.contains({12, 4}));
static_assert(!BandDescriptor{2, 2}.contains({1, 1}) && BandDescriptor{2, 2}.contains({2, 2}));

class CoreTopologyContractTests : public juce::UnitTest {
public:
    CoreTopologyContractTests() : juce::UnitTest("CoreTopologyContractTests") {}

    void runTest() override {
        beginTest("SPEC-201 Presets tile the spectrum in ascending order");
        expect(Topology{} == Topology::fullPacket(1) && Topology{} == Topology::octaveBand(1)
               && Topology{} == Topology::fromBandDepths({1, 1}));
        for (int depth = 1; depth <= 12; ++depth) {
            const auto packet = Topology::fullPacket(depth);
            expectEquals(packet.numBands(), 1 << depth);
            double previous = 0;
            bool ordered = true;
            for (std::size_t i = 0; i < packet.bands().size(); ++i) {
                const auto band = packet.bands()[i];
                ordered &= band.frequencyIndex == i && band.depth == depth && std::equal_to<>{}(band.frequencyRange().lo, previous);
                previous = band.frequencyRange().hi;
            }
            expect(ordered && std::equal_to<>{}(previous, 1.0));
            std::vector<int> depths{depth};
            for (int d = depth; d > 0; --d) {
                depths.push_back(d);
            }
            expect(bandDepths(Topology::octaveBand(depth)) == depths);
            expect(Topology::octaveBand(depth) == Topology::fromBandDepths(depths));
        }
        for (int invalid : {-1, 0, 13}) {
            for (auto factory : {Topology::fullPacket, Topology::octaveBand}) {
                expectThrowsType(factory(invalid), std::invalid_argument);
            }
        }

        beginTest("SPEC-201 The recursive oracle agrees on all sequences through length ten");
        int accepted = 0;
        int disagreements = 0;
        std::vector<int> depths;
        const auto visit = [&](auto& self) -> void {
            const auto result = Topology::tryFromBandDepths(depths);
            accepted += result.has_value();
            disagreements += (result.has_value() != isCompleteDyadicPartition(depths, 4));
            if (result && bandDepths(*result) != depths) {
                ++disagreements;
            }
            if (depths.size() < 10) {
                for (int depth = 1; depth <= 4; ++depth) {
                    depths.push_back(depth);
                    self(self);
                    depths.pop_back();
                }
            }
        };
        visit(visit);
        expectEquals(accepted, 369);
        expectEquals(disagreements, 0);
        for (const auto& invalid : std::vector<std::vector<int>>{
                 {}, {1}, {1, 1, 1}, {1, 2}, {2, 1, 2}, {2, 2, 2, 1}, {0, 1},
                 {13, 13}, {-1, 1}, std::vector<int>(4097, 12)}) {
            expectThrowsType(Topology::fromBandDepths(invalid), std::invalid_argument);
            expect(!Topology::tryFromBandDepths(invalid));
        }

        beginTest("SPEC-201 Band queries handle the root, maximum depth and invalid descriptors");
        const BandDescriptor root{0, 0};
        const BandDescriptor highest{4095, 12};
        expect(root.isValid() && highest.isValid());
        expect(root.stride() == 1 && root.frequencyRange() == dtcwpt::NormalizedFrequencyRange{0.0, 1.0});
        expect(highest.stride() == 4096 && highest.frequencyRange() == dtcwpt::NormalizedFrequencyRange{4095.0 / 4096, 1.0});
        expect(root.isHighestFrequencyBand() && highest.isHighestFrequencyBand());
        expect(root.contains(highest) && highest.contains(highest) && !highest.contains(root));
        expect(!BandDescriptor{0, 12}.lowerHalf().isValid());
        expect(!highest.upperHalf().isValid());
        for (const auto band : std::array<BandDescriptor, 9>{{
                 {1, 0}, {65535, 2}, {32768, 5}, {4096, 12}, {0, 13}, {8191, 13}, {0, 32}, {0, 255}, {65535, 255}}}) {
            expect(!band.isValid());
            expectEquals(band.stride(), band.depth <= 12 ? 1 << band.depth : 0);
            expect(band.frequencyRange() == dtcwpt::NormalizedFrequencyRange{0.0, 0.0});
            expect(!band.isLowestFrequencyBand());
            expect(!band.isHighestFrequencyBand());
            expect(!band.lowerHalf().isValid());
            expect(!band.upperHalf().isValid());
            expect(!band.contains(band) && !root.contains(band) && !band.contains(highest));
        }

        beginTest("SPEC-202 Splits and merges preserve exact coverage");
        const auto uniform = Topology::fullPacket(3);
        expect(!uniform.withBandSplit(-1) && !uniform.withBandSplit(8));
        expect(!Topology::octaveBand(12).withBandSplit(0));
        expect(!uniform.withBandsMerged({}) && !uniform.withBandsMerged({3, 3})
               && !uniform.withBandsMerged({6, 4}));
        expect(!uniform.withBandsMerged({65535, 2}));
        expect(!uniform.withBandsMerged({0, 12}));
        expect(!uniform.withBandsMerged({0, 255}));
        expect(uniform.withBandsMerged({1, 1}) == Topology::fromBandDepths({3, 3, 3, 3, 1}));
        const std::array counts{1, 4, 25, 676};
        for (int limit = 1; limit <= 4; ++limit) {
            std::set<std::vector<int>> seen;
            const auto explore = [&](auto& self, const Topology& t) -> void {
                if (!seen.insert(bandDepths(t)).second) {
                    return;
                }
                for (std::size_t i = 0; i < t.bands().size(); ++i) {
                    const auto cell = t.bands()[i];
                    if (cell.depth < limit) {
                        const auto split = t.withBandSplit(static_cast<int>(i));
                        expect(split && split->numBands() == t.numBands() + 1
                               && split->bands()[i] == cell.lowerHalf() && split->bands()[i + 1] == cell.upperHalf()
                               && split->withBandsMerged(cell) == t);
                        if (split) {
                            self(self, *split);
                        }
                    }
                }
            };
            explore(explore, Topology{});
            expectEquals(static_cast<int>(seen.size()), counts[static_cast<std::size_t>(limit - 1)]);
        }
        std::mt19937 rng(42);
        Topology edited;
        for (int step = 0; step < 2000; ++step) {
            const auto index = rng() % edited.bands().size();
            auto cell = edited.bands()[index];
            if (cell.depth == 12 || (cell.depth > 1 && rng() % 2 == 0)) {
                cell.frequencyIndex >>= 1;
                --cell.depth;
                edited = edited.withBandsMerged(cell).value();
            } else {
                edited = edited.withBandSplit(static_cast<int>(index)).value();
            }
            expect(isCompleteDyadicPartition(bandDepths(edited), 12));
        }

        beginTest("SPEC-001 Moves restore the default and failed copies preserve the destination");
        auto source = mixedDepthTopology();
        auto moved = std::move(source);
        expect(source == Topology{} && moved == mixedDepthTopology());
        source = std::move(moved);
        expect(moved == Topology{} && source == mixedDepthTopology());
        const auto original = Topology::fullPacket(2);
        moved = original;
        bool failed = false;
        try {
            ScopedAllocationFailureInjector injector(1);
            moved = source;
        } catch (const std::bad_alloc&) {
            failed = true;
        }
        expect(failed && std::ranges::equal(moved.bands(), original.bands()));
        const auto valid = bandDepths(source);
        std::optional<Topology> result;
        {
            ScopedAllocationFailureInjector injector(1);
            result = Topology::tryFromBandDepths(valid);
        }
        expect(!result);
        const auto copy = source;
        bool validQueries = false;
        const auto allocations = countAllocationsDuring([&] {
            validQueries = source.bands().size() == 9 && source.numBands() == 9
                && source.minDepth() == 2 && source.maxDepth() == 5 && source == copy;
        });
        expect(validQueries && allocations == 0);

        beginTest("Self move assignment keeps the topology");
        std::vector<Topology> slots{Topology::fullPacket(3), mixedDepthTopology()};
        for (std::size_t from = 0, to = 0; to < slots.size(); ++from, ++to) {
            slots[to] = std::move(slots[from]);
        }
        expect(slots[0] == Topology::fullPacket(3), "full packet survives self move assignment");
        expect(slots[1] == mixedDepthTopology(), "mixed topology survives self move assignment");
    }
};

static CoreTopologyContractTests coreTopologyContractTests;

class FilterBankPlanTests : public juce::UnitTest {
    using Node = dtcwpt::detail::PlanNode;

    static bool validPlan(const Topology& topology) {
        using namespace dtcwpt::detail;
        const auto plan = compileFilterBankPlan(topology);
        const int depth = topology.maxDepth();
        if (plan.nodes.size() + 1 != plan.bands.size() || !std::ranges::equal(plan.bands, topology.bands())
            || plan.leafSubbandDelays.size() != plan.bands.size() || plan.latency != 8 + 13 * ((1 << depth) - 2)
            || plan.tailLength != plan.latency) {
            return false;
        }
        std::vector<int> visits(plan.nodes.size(), 0);
        std::vector<int> leaves(plan.bands.size(), 0);
        std::vector<int> bits(plan.nodes.size(), 0);
        ++visits[0];
        for (std::size_t i = 0; i < plan.nodes.size(); ++i) {
            const auto& node = plan.nodes[i];
            if (visits[i] != 1 || bits[i] != expectedBranchBits(node.cell)) {
                return false;
            }
            for (int high : {0, 1}) {
                const auto index = static_cast<std::size_t>(high ? node.highpassChildIndex : node.lowpassChildIndex);
                const int route = 2 * bits[i] + high;
                if (high ? node.highpassIsBand : node.lowpassIsBand) {
                    if (index >= leaves.size() || ++leaves[index] != 1 || route != expectedBranchBits(plan.bands[index])
                        || plan.bands[index].depth != node.cell.depth + 1
                        || plan.leafSubbandDelays[index] != 13 * ((1 << (depth - plan.bands[index].depth)) - 1)) {
                        return false;
                    }
                } else {
                    if (index <= i || index >= visits.size() || ++visits[index] != 1
                        || plan.nodes[index].cell.depth != node.cell.depth + 1) {
                        return false;
                    }
                    bits[index] = route;
                }
            }
        }
        return std::ranges::all_of(leaves, [](int count) { return count == 1; });
    }

public:
    FilterBankPlanTests() : juce::UnitTest("FilterBankPlanTests") {}

    void runTest() override {
        using dtcwpt::detail::compileFilterBankPlan;
        beginTest("SPEC-203 Filter routes match all four tabulated trees");
        const Node rootNode{{0, 0}, 1, 2};
        expect(compileFilterBankPlan(Topology::fullPacket(2)).nodes == std::vector<Node>{
            rootNode, {{0, 1}, 0, 1, true, true}, {{1, 1}, 3, 2, true, true}});
        expect(compileFilterBankPlan(Topology::fullPacket(3)).nodes == std::vector<Node>{
            rootNode, {{0, 1}, 3, 4}, {{1, 1}, 5, 6},
            {{0, 2}, 0, 1, true, true}, {{1, 2}, 3, 2, true, true},
            {{3, 2}, 7, 6, true, true}, {{2, 2}, 4, 5, true, true}});
        expect(compileFilterBankPlan(mixedDepthTopology()).nodes == std::vector<Node>{
            rootNode, {{0, 1}, 3, 3, false, true}, {{1, 1}, 8, 4, true, false},
            {{0, 2}, 5, 2, false, true}, {{2, 2}, 4, 6, true, false},
            {{0, 3}, 0, 1, true, true}, {{5, 3}, 7, 5, false, true},
            {{11, 4}, 7, 6, true, true}});
        expect(compileFilterBankPlan(Topology::octaveBand(6)).nodes == std::vector<Node>{
            {{0, 0}, 1, 6, false, true}, {{0, 1}, 2, 5, false, true},
            {{0, 2}, 3, 4, false, true}, {{0, 3}, 4, 3, false, true},
            {{0, 4}, 5, 2, false, true}, {{0, 5}, 0, 1, true, true}});
        for (int d = 1; d <= 12; ++d) {
            expect(validPlan(Topology::fullPacket(d)));
            expect(validPlan(Topology::octaveBand(d)));
        }
        expect(validPlan(mixedDepthTopology()));
        for (unsigned seed = 1; seed <= 1000; ++seed) {
            expect(validPlan(randomTopology(12, seed)), juce::String(seed));
        }

        beginTest("The root uses CDF, spectrum edges use Q-shift and interior cells share PACKET");
        const auto plan = compileFilterBankPlan(Topology::fullPacket(Topology::kMaxDepth));
        for (const auto& node : plan.nodes) {
            using namespace dtcwpt::filters;
            const auto [index, depth] = node.cell;
            const bool edge = index == 0 || index + 1 == (1 << depth);
            const auto& real = depth == 0 ? CDF_RE : (edge ? QSHIFT14_RE : PACKET);
            const auto& imag = depth == 0 ? CDF_IM : (edge ? QSHIFT14_IM : PACKET);
            expect(&filterCoefficientsFor(node, false) == &real && &filterCoefficientsFor(node, true) == &imag,
                   "depth " + juce::String(depth) + " frequency index " + juce::String(index));
        }

        beginTest("Four bands remain usable after failed assignment and reject oversized blocks");
        const auto original = Topology::fullPacket(2);
        auto target = original;
        const auto source = Topology::fullPacket(4);
        bool failed = false;
        try {
            ScopedAllocationFailureInjector injector(1);
            target = source;
        } catch (const std::bad_alloc&) {
            failed = true;
        }
        expect(failed && std::ranges::equal(target.bands(), original.bands()));
        dtcwpt::detail::DualTreeAnalysisBank bank;
        bank.prepare(compileFilterBankPlan(target), 4, 1);
        double signal[5]{};
        bank.processChannel(0, signal, 4);
        expect(bank.bandSampleCount(0, 0) == 1);
        bank.reset();
        bank.processChannel(0, signal, 5);
        expect(bank.bandSampleCount(0, 0) == 0);
    }
};

static FilterBankPlanTests filterBankPlanTests;
