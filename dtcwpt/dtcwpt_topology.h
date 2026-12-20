#pragma once

#include "dtcwpt_frequency_mapping.h"

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace dtcwpt {

enum class BranchKind : std::uint8_t {
    root,
    lowChild,
    highChild
};

struct InternalNode {
    int depth = 0;
    BranchKind branch = BranchKind::root;
    int parentIndex = -1;
    int lowChildIndex = -1;
    int highChildIndex = -1;
    bool lowIsLeaf = false;
    bool highIsLeaf = false;

    bool operator==(const InternalNode&) const noexcept = default;
};

struct BandDescriptor {
    int depth = 0;
    int stride = 1;
    NormalizedFrequencyRange frequencyRange{};
    std::uint64_t frequencyOrderIndex = 0;
    bool isLowestFrequencyBand = false;
    bool isHighestFrequencyBand = false;
    std::string path;

    bool operator==(const BandDescriptor& other) const noexcept {
        return depth == other.depth
            && stride == other.stride
            && frequencyRange == other.frequencyRange
            && frequencyOrderIndex == other.frequencyOrderIndex
            && isLowestFrequencyBand == other.isLowestFrequencyBand
            && isHighestFrequencyBand == other.isHighestFrequencyBand
            && path == other.path;
    }
};

class Topology {
public:
    static constexpr int kMaxDepth = 12;

    Topology() = default;
    Topology(const Topology&) = default;
    Topology& operator=(const Topology& other) {
        Topology copy(other);
        *this = std::move(copy);
        return *this;
    }
    Topology(Topology&&) noexcept = default;
    Topology& operator=(Topology&&) noexcept = default;

    static Topology fromPaths(std::span<const std::string> paths, int maxDepth = kMaxDepth);
    static Topology fromPaths(const std::vector<std::string>& paths, int maxDepth = kMaxDepth) {
        return fromPaths(std::span<const std::string>(paths.data(), paths.size()), maxDepth);
    }
    static Topology fromPaths(std::initializer_list<std::string> paths, int maxDepth = kMaxDepth) {
        return fromPaths(std::span<const std::string>(paths.begin(), paths.size()), maxDepth);
    }

    static std::optional<Topology> tryFromPaths(std::span<const std::string> paths,
                                                int maxDepth = kMaxDepth) noexcept;
    static std::optional<Topology> tryFromPaths(const std::vector<std::string>& paths,
                                                int maxDepth = kMaxDepth) noexcept {
        return tryFromPaths(std::span<const std::string>(paths.data(), paths.size()), maxDepth);
    }
    static std::optional<Topology> tryFromPaths(std::initializer_list<std::string> paths,
                                                int maxDepth = kMaxDepth) noexcept {
        return tryFromPaths(std::span<const std::string>(paths.begin(), paths.size()), maxDepth);
    }

    static Topology fullPacket(int depth);
    static Topology waveletTree(int depth);

    std::span<const BandDescriptor> bands() const noexcept { return bands_; }
    std::span<const InternalNode> internalNodes() const noexcept { return internalNodes_; }
    int numBands() const noexcept { return static_cast<int>(bands_.size()); }
    int numInternalNodes() const noexcept { return static_cast<int>(internalNodes_.size()); }
    int maxDepth() const noexcept { return maxDepth_; }
    bool empty() const noexcept { return bands_.empty(); }
    std::vector<std::string> paths() const;

    bool operator==(const Topology& other) const noexcept;
    bool operator!=(const Topology& other) const noexcept { return !(*this == other); }

private:
    std::vector<InternalNode> internalNodes_;
    std::vector<BandDescriptor> bands_;
    int maxDepth_ = 0;
};

} // namespace dtcwpt
