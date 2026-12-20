#include "TopologyFixtures.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <random>
#include <set>
#include <stdexcept>

namespace dtcwpt_test {

std::vector<std::string> pathsOf(const TopologySpec& config) {
    return config.paths();
}

TopologySpec makeRawTopology(std::vector<std::string> paths, int maxDepth) {
    return dtcwpt::Topology::fromPaths(paths, maxDepth);
}

void BandMetadataBinding::bind(dtcwpt::BandData& data, const std::vector<std::string>& paths) {
    descriptors.clear();
    descriptors.reserve(paths.size());
    for (const auto& path : paths) {
        dtcwpt::BandDescriptor descriptor;
        descriptor.path = path;
        descriptor.depth = static_cast<int>(path.size());
        descriptor.stride = 1 << descriptor.depth;
        descriptor.frequencyRange = dtcwpt::getNormalizedFrequencyRange(path);
        descriptor.frequencyOrderIndex = dtcwpt::getFrequencyOrderIndex(path);
        descriptor.isLowestFrequencyBand = descriptor.frequencyOrderIndex == 0;
        const std::uint64_t highestIndex = descriptor.depth == 0
            ? 0
            : (std::uint64_t{1} << descriptor.depth) - 1;
        descriptor.isHighestFrequencyBand = descriptor.frequencyOrderIndex == highestIndex;
        descriptors.push_back(std::move(descriptor));
    }
    data.descriptors = descriptors;
}

TopologySpec makeTopology(std::vector<std::string> paths, int maxDepth) {
    return makeRawTopology(std::move(paths), maxDepth);
}

std::vector<std::string> fullPacketPaths(int depth) {
    std::vector<std::string> paths;
    if (depth < 1) {
        throw std::invalid_argument("fullPacketPaths requires depth >= 1");
    }
    const std::uint32_t count = std::uint32_t{1} << static_cast<std::uint32_t>(depth);
    paths.reserve(count);
    for (std::uint32_t mask = 0; mask < count; ++mask) {
        std::string path;
        path.reserve(static_cast<std::size_t>(depth));
        for (int bit = depth - 1; bit >= 0; --bit) {
            path.push_back(((mask >> bit) & 1U) != 0U ? 'H' : 'L');
        }
        paths.push_back(std::move(path));
    }
    return paths;
}

std::vector<std::string> waveletTreePaths(int depth) {
    if (depth < 1) {
        throw std::invalid_argument("waveletTreePaths requires depth >= 1");
    }
    std::vector<std::string> paths;
    paths.reserve(static_cast<std::size_t>(depth + 1));
    paths.push_back(std::string(static_cast<std::size_t>(depth), 'L'));
    for (int highDepth = depth; highDepth >= 1; --highDepth) {
        paths.push_back(std::string(static_cast<std::size_t>(highDepth - 1), 'L') + "H");
    }
    return paths;
}

std::vector<std::string> asymmetricMixedPaths() {
    return {
        "LLLL",
        "LLLH",
        "LLH",
        "LH",
        "HL",
        "HHL",
        "HHHLL",
        "HHHLH",
        "HHHH"
    };
}

std::vector<std::string> randomValidPaths(int maxDepth, unsigned int seed) {
    if (maxDepth < 1) {
        throw std::invalid_argument("randomValidPaths requires maxDepth >= 1");
    }
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> distribution(0.0, 1.0);
    for (int attempt = 0; attempt < 64; ++attempt) {
        std::vector<std::string> leaves;
        std::function<void(const std::string&)> visit = [&](const std::string& path) {
            const int depth = static_cast<int>(path.size());
            const bool mustSplit = path.empty() && maxDepth >= 1;
            const bool canSplit = depth < maxDepth;
            const bool split = canSplit && (mustSplit || distribution(rng) < 0.6);
            if (split) {
                visit(path + "L");
                visit(path + "H");
            } else {
                leaves.push_back(path);
            }
        };
        visit("");
        if (maxDepth < 2) {
            return leaves;
        }
        std::size_t minDepth = leaves.front().size();
        std::size_t maxLeafDepth = leaves.front().size();
        for (const auto& leaf : leaves) {
            minDepth = std::min(minDepth, leaf.size());
            maxLeafDepth = std::max(maxLeafDepth, leaf.size());
        }
        if (minDepth < maxLeafDepth) {
            return leaves;
        }
    }
    return fullPacketPaths(maxDepth);
}

bool isCompleteBinaryLeafSet(const std::vector<std::string>& paths) {
    if (paths.empty()) {
        return false;
    }
    std::set<std::string> leaves(paths.begin(), paths.end());
    if (leaves.size() != paths.size()) {
        return false;
    }
    std::set<std::string> nodes;
    nodes.insert("");
    for (const auto& path : paths) {
        if (path.empty()) {
            return false;
        }
        for (char character : path) {
            if (character != 'L' && character != 'H') {
                return false;
            }
        }
        for (std::size_t length = 1; length <= path.size(); ++length) {
            nodes.insert(path.substr(0, length));
        }
    }
    for (const auto& node : nodes) {
        const bool isLeaf = leaves.count(node) != 0;
        const std::string lowChild = node + "L";
        const std::string highChild = node + "H";
        const bool hasLow = nodes.count(lowChild) != 0;
        const bool hasHigh = nodes.count(highChild) != 0;
        if (isLeaf) {
            if (hasLow || hasHigh) {
                return false;
            }
        } else if (!hasLow || !hasHigh) {
            return false;
        }
    }
    return true;
}

std::vector<std::string> reversedPaths(std::vector<std::string> paths) {
    std::reverse(paths.begin(), paths.end());
    return paths;
}

std::vector<std::string> shuffledPaths(std::vector<std::string> paths, unsigned int seed) {
    std::mt19937 rng(seed);
    std::shuffle(paths.begin(), paths.end(), rng);
    return paths;
}

}
