#pragma once

#include "dtcwpt_topology.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace dtcwpt {

struct ChannelBandView {
    double* re = nullptr;
    double* im = nullptr;
    size_t numSamples = 0;
};

struct BandData {
    std::vector<std::vector<ChannelBandView>> bands;
    std::vector<std::vector<ChannelBandView>> sidechainBands;

    std::uint64_t inputStartSample = 0;
    std::size_t numInputSamples = 0;

    int numChannels = 0;
    int numBands = 0;
    bool hasSidechain = false;

    std::span<const BandDescriptor> descriptors;
};

class BandProcessor {
public:
    virtual ~BandProcessor() = default;

    virtual void prepare(double sampleRate, int maxSamplesPerBand,
                         int numBands, int numChannels) = 0;

    // The processor reuses `data` for every chunk and indexes its tables without size checks, so a
    // callback that resized or swapped them would cause out-of-bounds access on the next chunk; const
    // makes that a compile error. The samples behind `re` / `im` stay writable, and writing them is
    // how a callback changes the output.
    virtual void processAllBands(const BandData& data);

    virtual void processBand(int bandIndex, double* re, double* im,
                             size_t numSamples);

    virtual void reset() noexcept = 0;
};

using BandProcessorFunc = std::function<void(int bandIndex, double* re, double* im, size_t numSamples)>;

std::unique_ptr<BandProcessor> makeLambdaProcessor(BandProcessorFunc func);

} // namespace dtcwpt
