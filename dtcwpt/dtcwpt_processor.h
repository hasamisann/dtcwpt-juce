#pragma once

#include "dtcwpt_band_processor.h"
#include "dtcwpt_dual_tree_banks.h"
#include "dtcwpt_topology.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace dtcwpt {

class DTCWPTProcessor {
public:
    DTCWPTProcessor();
    ~DTCWPTProcessor() = default;

    DTCWPTProcessor(const DTCWPTProcessor&) = delete;
    DTCWPTProcessor& operator=(const DTCWPTProcessor&) = delete;
    DTCWPTProcessor(DTCWPTProcessor&&) = delete;
    DTCWPTProcessor& operator=(DTCWPTProcessor&&) = delete;

    void prepareToPlay(double sampleRate, int maxBlockSize,
                       const Topology& topology, int channelNum);

    void processBlock(juce::AudioBuffer<double>& buffer) noexcept;
    void processBlock(juce::AudioBuffer<double>& buffer,
                      const juce::AudioBuffer<double>* sidechain) noexcept;

    int getLatency() const noexcept;
    int getTailLengthSamples() const noexcept;
    const Topology& getTopology() const noexcept;

    void reset() noexcept;

    void setBandProcessor(std::unique_ptr<BandProcessor> processor);

private:
    double sampleRate_ = 0.0;
    int maxBlockSize_ = 0;
    int channelNum_ = 0;
    int maxDelay_ = 0;
    int tailLengthSamples_ = 0;
    int maxSamplesPerBand_ = 0;

    Topology topology_;
    detail::DualTreeAnalysisBank mainBank_;
    detail::DualTreeAnalysisBank sidechainBank_;
    detail::DualTreeSynthesisBank synthesisBank_;

    BandData cachedBandData_;
    std::vector<double> silenceBuffer_;
    std::vector<double> discardBuffer_;

    std::uint64_t streamPos_ = 0;
    // False until the first usable sidechain block after prepareToPlay() or reset(). prepareToPlay()
    // allocates the sidechain bank either way. While false, processBlock() skips the sidechain
    // analysis and reset() skips clearing the bank.
    bool sidechainBankRunning_ = false;

    std::unique_ptr<BandProcessor> bandProcessor_;
    bool prepared_ = false;

    void processBlockInternal(juce::AudioBuffer<double>& buffer,
                              const juce::AudioBuffer<double>* sidechain) noexcept;
    bool prepareBandData(bool hasSidechain) noexcept;
};

} // namespace dtcwpt
