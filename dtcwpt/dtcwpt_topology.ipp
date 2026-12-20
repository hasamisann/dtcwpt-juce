#include "dtcwpt_topology.h"

#include <algorithm>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace dtcwpt {

namespace {

struct PathShapeState {
    bool isLeaf = false;
    bool hasLow = false;
    bool hasHigh = false;
};

} // namespace

Topology Topology::fromPaths(std::span<const std::string> paths, int maxDepth) {
    if (maxDepth < 1 || maxDepth > Topology::kMaxDepth) {
        throw std::invalid_argument("maxDepth must be within 1..12");
    }
    if (paths.empty()) {
        throw std::invalid_argument("At least one destination path is required");
    }

    std::unordered_map<std::string, PathShapeState> shapes;
    std::unordered_map<std::string, int> bandIndexByPath;
    shapes.emplace(std::string(), PathShapeState{});
    bandIndexByPath.reserve(paths.size());
    shapes.reserve(paths.size() * 2);

    for (std::size_t index = 0; index < paths.size(); ++index) {
        const std::string& path = paths[index];
        if (path.empty()) {
            throw std::invalid_argument("Destination paths must be non-empty");
        }
        if (static_cast<int>(path.size()) > maxDepth) {
            throw std::invalid_argument("Topology depth exceeds configured maxDepth");
        }
        for (const char character : path) {
            if (character != 'L' && character != 'H') {
                throw std::invalid_argument("Destination paths may contain only 'L' or 'H'");
            }
        }
        if (!bandIndexByPath.emplace(path, static_cast<int>(index)).second) {
            throw std::invalid_argument("Destination paths must be unique");
        }

        shapes[path].isLeaf = true;
        for (std::size_t length = 1; length <= path.size(); ++length) {
            auto& parentShape = shapes[path.substr(0, length - 1)];
            if (path[length - 1] == 'L') {
                parentShape.hasLow = true;
            } else {
                parentShape.hasHigh = true;
            }
        }
    }

    for (const auto& path : paths) {
        for (std::size_t prefixLength = 1; prefixLength < path.size(); ++prefixLength) {
            if (bandIndexByPath.contains(path.substr(0, prefixLength))) {
                throw std::invalid_argument("Destination paths must not overlap ancestor leaves");
            }
        }
    }

    for (const auto& entry : shapes) {
        const PathShapeState& shape = entry.second;
        const bool hasChildren = shape.hasLow || shape.hasHigh;
        if (shape.isLeaf && hasChildren) {
            throw std::invalid_argument("Destination paths must not be both leaves and internal nodes");
        }
        if (!shape.isLeaf && (!shape.hasLow || !shape.hasHigh)) {
            throw std::invalid_argument("Topology must form a complete binary leaf set");
        }
    }

    Topology topology;
    topology.bands_.reserve(paths.size());
    for (const auto& path : paths) {
        BandDescriptor descriptor;
        descriptor.path = path;
        descriptor.depth = static_cast<int>(path.size());
        descriptor.stride = int{1} << descriptor.depth;
        descriptor.frequencyRange = getNormalizedFrequencyRange(path);
        descriptor.frequencyOrderIndex = getFrequencyOrderIndex(path);
        descriptor.isLowestFrequencyBand = descriptor.frequencyOrderIndex == 0;
        const auto highestIndex = (std::uint64_t{1} << static_cast<unsigned>(descriptor.depth)) - 1;
        descriptor.isHighestFrequencyBand = descriptor.frequencyOrderIndex == highestIndex;
        topology.maxDepth_ = std::max(topology.maxDepth_, descriptor.depth);
        topology.bands_.push_back(std::move(descriptor));
    }

    if (paths.size() > 1) {
        topology.internalNodes_.reserve(paths.size() - 1);
    }
    std::vector<std::string> pendingPrefixes;
    pendingPrefixes.reserve(paths.size());

    auto createInternal = [&](std::string prefix, int parentIndex, BranchKind branch) -> int {
        const int index = static_cast<int>(topology.internalNodes_.size());
        InternalNode node;
        node.depth = static_cast<int>(prefix.size());
        node.branch = branch;
        node.parentIndex = parentIndex;
        topology.internalNodes_.push_back(node);
        pendingPrefixes.push_back(std::move(prefix));
        return index;
    };

    createInternal(std::string(), -1, BranchKind::root);
    for (std::size_t nodeIndex = 0; nodeIndex < topology.internalNodes_.size(); ++nodeIndex) {
        const std::string prefix = pendingPrefixes[nodeIndex];
        auto attachChild = [&](bool isLow) {
            std::string childPrefix = prefix;
            childPrefix.push_back(isLow ? 'L' : 'H');
            int childIndex = -1;
            bool isLeaf = false;
            const auto leaf = bandIndexByPath.find(childPrefix);
            if (leaf != bandIndexByPath.end()) {
                isLeaf = true;
                childIndex = leaf->second;
            } else {
                if (!shapes.contains(childPrefix)) {
                    throw std::invalid_argument("Topology must form a complete binary leaf set");
                }
                childIndex = createInternal(std::move(childPrefix), static_cast<int>(nodeIndex),
                                            isLow ? BranchKind::lowChild : BranchKind::highChild);
            }
            if (isLow) {
                topology.internalNodes_[nodeIndex].lowChildIndex = childIndex;
                topology.internalNodes_[nodeIndex].lowIsLeaf = isLeaf;
            } else {
                topology.internalNodes_[nodeIndex].highChildIndex = childIndex;
                topology.internalNodes_[nodeIndex].highIsLeaf = isLeaf;
            }
        };
        attachChild(true);
        attachChild(false);
    }

    return topology;
}


std::optional<Topology> Topology::tryFromPaths(std::span<const std::string> paths,
                                               int maxDepth) noexcept {
    try {
        return fromPaths(paths, maxDepth);
    } catch (...) {
        return std::nullopt;
    }
}

Topology Topology::fullPacket(int depth) {
    if (depth < 1 || depth > kMaxDepth) {
        throw std::invalid_argument("depth must be within 1..12");
    }
    const std::uint32_t count = std::uint32_t{1} << static_cast<unsigned>(depth);
    std::vector<std::string> paths;
    paths.reserve(count);
    for (std::uint32_t mask = 0; mask < count; ++mask) {
        std::string path;
        path.reserve(static_cast<std::size_t>(depth));
        for (int bit = depth - 1; bit >= 0; --bit) {
            path.push_back(((mask >> static_cast<unsigned>(bit)) & 1U) != 0U ? 'H' : 'L');
        }
        paths.push_back(std::move(path));
    }
    return fromPaths(paths, depth);
}

Topology Topology::waveletTree(int depth) {
    if (depth < 1 || depth > kMaxDepth) {
        throw std::invalid_argument("depth must be within 1..12");
    }
    std::vector<std::string> paths;
    paths.reserve(static_cast<std::size_t>(depth) + 1);
    paths.push_back(std::string(static_cast<std::size_t>(depth), 'L'));
    for (int highDepth = depth; highDepth >= 1; --highDepth) {
        paths.push_back(std::string(static_cast<std::size_t>(highDepth - 1), 'L') + "H");
    }
    return fromPaths(paths, depth);
}

std::vector<std::string> Topology::paths() const {
    std::vector<std::string> result;
    result.reserve(bands_.size());
    for (const auto& band : bands_) {
        result.push_back(band.path);
    }
    return result;
}

bool Topology::operator==(const Topology& other) const noexcept {
    if (maxDepth_ != other.maxDepth_ || bands_.size() != other.bands_.size()
        || internalNodes_.size() != other.internalNodes_.size()) {
        return false;
    }
    for (std::size_t index = 0; index < bands_.size(); ++index) {
        if (!(bands_[index] == other.bands_[index])) {
            return false;
        }
    }
    for (std::size_t index = 0; index < internalNodes_.size(); ++index) {
        if (!(internalNodes_[index] == other.internalNodes_[index])) {
            return false;
        }
    }
    return true;
}

} // namespace dtcwpt
