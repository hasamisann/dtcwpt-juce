#pragma once

#include <dtcwpt/dtcwpt_band_processor.h>
#include <dtcwpt/dtcwpt_processor.h>

#include <juce_audio_basics/juce_audio_basics.h>

#include <string>
#include <vector>

namespace dtcwpt_test {

using TopologySpec = dtcwpt::TopologyConfig;

const std::vector<std::string>& pathsOf(const TopologySpec& config) noexcept;
TopologySpec makeRawTopology(std::vector<std::string> paths, int maxDepth = 12);
void processWithStagedSidechain(dtcwpt::DTCWPTProcessor& processor,
                                juce::AudioBuffer<double>& mainBuffer,
                                juce::AudioBuffer<double>& sidechainBuffer);

struct NamedTopology {
    std::string name;
    TopologySpec config;
};

struct BandMetadataBinding {
    std::vector<int> legacyIds;
    void bind(dtcwpt::BandData& data, const std::vector<std::string>& paths);
};

TopologySpec makeTopology(std::vector<std::string> paths, int maxDepth = 12);
std::vector<std::string> fullPacketPaths(int depth);
std::vector<std::string> waveletTreePaths(int depth);
std::vector<std::string> asymmetricMixedPaths();
std::vector<std::string> randomValidPaths(int maxDepth, unsigned int seed);
bool isCompleteBinaryLeafSet(const std::vector<std::string>& paths);

std::vector<std::string> reversedPaths(std::vector<std::string> paths);
std::vector<std::string> shuffledPaths(std::vector<std::string> paths, unsigned int seed);

}
