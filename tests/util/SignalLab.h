#pragma once

#include <dtcwpt/dtcwpt_processor.h>

#include <cstddef>
#include <utility>
#include <vector>

namespace dtcwpt_test {

using MultiChannelSignal = std::vector<std::vector<double>>;

enum class SidechainRouting {
    none,
    direct,
    staged
};

struct PeakSample {
    int index = -1;
    double value = 0.0;
};

struct StreamRunResult {
    MultiChannelSignal output;
    int latency = 0;
    int processedSamples = 0;
    int zeroBlockCalls = 0;
};

std::vector<double> unitImpulse(int totalSamples, int offset);
std::vector<double> seededWhiteNoise(int totalSamples, unsigned int seed, double amplitude = 0.5);
std::vector<double> singleSine(int totalSamples, double frequency, double sampleRate,
                               double amplitude = 0.5, double phase = 0.0);
std::vector<double> multiToneSum(int totalSamples, const std::vector<double>& frequencies,
                                 double sampleRate, double amplitudePerTone = 0.2,
                                 double phaseOffset = 0.0);
std::vector<double> exponentialChirp(int totalSamples, double startFrequency, double endFrequency,
                                     double sampleRate, double amplitude = 0.5);
std::vector<double> constantDc(int totalSamples, double value = 0.5);
std::vector<double> nyquistAlternating(int totalSamples, double amplitude = 0.5);

double alignedMseDb(const std::vector<double>& input, const std::vector<double>& output, int latency);
double alignedMaxAbsError(const std::vector<double>& input, const std::vector<double>& output, int latency);
double rmsInRange(const std::vector<double>& samples, int begin, int end);
PeakSample peakIndexAndValue(const std::vector<double>& samples);
bool allSamplesFinite(const std::vector<double>& samples);
bool allSamplesFinite(const MultiChannelSignal& signal);

StreamRunResult runStream(dtcwpt::DTCWPTProcessor& processor,
                          const MultiChannelSignal& input,
                          const std::vector<int>& blockPattern,
                          const MultiChannelSignal* sidechain = nullptr,
                          SidechainRouting routing = SidechainRouting::none,
                          int extraSilentSamples = 0);

MultiChannelSignal makeMultiChannelSignal(int numChannels, const std::vector<double>& samples);
MultiChannelSignal zeroSignal(int numChannels, int totalSamples);
double maxAbsDifference(const MultiChannelSignal& first, const MultiChannelSignal& second);

}
