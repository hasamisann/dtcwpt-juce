#include "SignalLab.h"

#include "TopologyFixtures.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <stdexcept>

namespace dtcwpt_test {

namespace {

constexpr double twoPi = 6.28318530717958647692;

double infiniteError() {
    return std::numeric_limits<double>::infinity();
}

bool finiteRange(const std::vector<double>& samples, int first, int last) {
    for (int index = first; index < last; ++index) {
        if (!std::isfinite(samples[static_cast<std::size_t>(index)])) {
            return false;
        }
    }
    return true;
}

}

std::vector<double> unitImpulse(int totalSamples, int offset) {
    std::vector<double> samples(static_cast<std::size_t>(std::max(0, totalSamples)), 0.0);
    if (offset >= 0 && offset < totalSamples) {
        samples[static_cast<std::size_t>(offset)] = 1.0;
    }
    return samples;
}

std::vector<double> seededWhiteNoise(int totalSamples, unsigned int seed, double amplitude) {
    std::vector<double> samples(static_cast<std::size_t>(std::max(0, totalSamples)), 0.0);
    std::mt19937 generator(seed);
    std::uniform_real_distribution<double> distribution(-amplitude, amplitude);
    for (double& sample : samples) {
        sample = distribution(generator);
    }
    return samples;
}

std::vector<double> singleSine(int totalSamples, double frequency, double sampleRate,
                               double amplitude, double phase) {
    std::vector<double> samples(static_cast<std::size_t>(std::max(0, totalSamples)), 0.0);
    for (int index = 0; index < totalSamples; ++index) {
        const double time = static_cast<double>(index) / sampleRate;
        samples[static_cast<std::size_t>(index)] = amplitude * std::cos(twoPi * frequency * time + phase);
    }
    return samples;
}

std::vector<double> multiToneSum(int totalSamples, const std::vector<double>& frequencies,
                                 double sampleRate, double amplitudePerTone, double phaseOffset) {
    std::vector<double> samples(static_cast<std::size_t>(std::max(0, totalSamples)), 0.0);
    for (std::size_t tone = 0; tone < frequencies.size(); ++tone) {
        const double frequency = frequencies[tone];
        const double tonePhase = phaseOffset + static_cast<double>(tone) * 0.37;
        for (int index = 0; index < totalSamples; ++index) {
            const double time = static_cast<double>(index) / sampleRate;
            samples[static_cast<std::size_t>(index)] += amplitudePerTone * std::cos(twoPi * frequency * time + tonePhase);
        }
    }
    return samples;
}

std::vector<double> exponentialChirp(int totalSamples, double startFrequency, double endFrequency,
                                     double sampleRate, double amplitude) {
    std::vector<double> samples(static_cast<std::size_t>(std::max(0, totalSamples)), 0.0);
    if (totalSamples <= 0) {
        return samples;
    }
    const double duration = static_cast<double>(totalSamples) / sampleRate;
    const double ratio = endFrequency / startFrequency;
    for (int index = 0; index < totalSamples; ++index) {
        const double time = static_cast<double>(index) / sampleRate;
        double phase = 0.0;
        if (std::abs(ratio - 1.0) < 1.0e-12) {
            phase = twoPi * startFrequency * time;
        } else {
            phase = twoPi * startFrequency * duration * (std::pow(ratio, time / duration) - 1.0) / std::log(ratio);
        }
        samples[static_cast<std::size_t>(index)] = amplitude * std::cos(phase);
    }
    return samples;
}

std::vector<double> constantDc(int totalSamples, double value) {
    return std::vector<double>(static_cast<std::size_t>(std::max(0, totalSamples)), value);
}

std::vector<double> nyquistAlternating(int totalSamples, double amplitude) {
    std::vector<double> samples(static_cast<std::size_t>(std::max(0, totalSamples)), 0.0);
    for (int index = 0; index < totalSamples; ++index) {
        samples[static_cast<std::size_t>(index)] = (index % 2 == 0) ? amplitude : -amplitude;
    }
    return samples;
}

double alignedMseDb(const std::vector<double>& input, const std::vector<double>& output, int latency) {
    if (input.empty() || latency < 0
        || output.size() < input.size() + static_cast<std::size_t>(latency)) {
        return infiniteError();
    }
    if (!allSamplesFinite(input) || !allSamplesFinite(output)) {
        return infiniteError();
    }
    double mse = 0.0;
    double signalPower = 0.0;
    for (std::size_t index = 0; index < input.size(); ++index) {
        const double difference = input[index] - output[index + static_cast<std::size_t>(latency)];
        mse += difference * difference;
        signalPower += input[index] * input[index];
    }
    mse /= static_cast<double>(input.size());
    signalPower /= static_cast<double>(input.size());
    constexpr double epsilon = 1.0e-30;
    const double result = 10.0 * std::log10((mse + epsilon) / (signalPower + epsilon));
    return std::isfinite(result) ? result : infiniteError();
}

double alignedMaxAbsError(const std::vector<double>& input, const std::vector<double>& output, int latency) {
    if (input.empty() || latency < 0
        || output.size() < input.size() + static_cast<std::size_t>(latency)) {
        return infiniteError();
    }
    if (!allSamplesFinite(input) || !allSamplesFinite(output)) {
        return infiniteError();
    }
    double maximum = 0.0;
    for (std::size_t index = 0; index < input.size(); ++index) {
        const double difference = std::abs(input[index] - output[index + static_cast<std::size_t>(latency)]);
        if (!std::isfinite(difference)) {
            return infiniteError();
        }
        maximum = std::max(maximum, difference);
    }
    return maximum;
}

double rmsInRange(const std::vector<double>& samples, int begin, int end) {
    const int size = static_cast<int>(samples.size());
    const int first = std::clamp(begin, 0, size);
    const int last = std::clamp(end, first, size);
    if (last <= first) {
        return 0.0;
    }
    if (!finiteRange(samples, first, last)) {
        return infiniteError();
    }
    double sumOfSquares = 0.0;
    for (int index = first; index < last; ++index) {
        const double value = samples[static_cast<std::size_t>(index)];
        sumOfSquares += value * value;
    }
    const double result = std::sqrt(sumOfSquares / static_cast<double>(last - first));
    return std::isfinite(result) ? result : infiniteError();
}

PeakSample peakIndexAndValue(const std::vector<double>& samples) {
    PeakSample peak;
    double peakMagnitude = -1.0;
    for (std::size_t index = 0; index < samples.size(); ++index) {
        if (!std::isfinite(samples[index])) {
            peak.index = -1;
            peak.value = std::numeric_limits<double>::infinity();
            return peak;
        }
        const double magnitude = std::abs(samples[index]);
        if (magnitude > peakMagnitude) {
            peakMagnitude = magnitude;
            peak.index = static_cast<int>(index);
            peak.value = samples[index];
        }
    }
    return peak;
}

bool allSamplesFinite(const std::vector<double>& samples) {
    return std::all_of(samples.begin(), samples.end(), [](double value) { return std::isfinite(value); });
}

bool allSamplesFinite(const MultiChannelSignal& signal) {
    return std::all_of(signal.begin(), signal.end(), [](const std::vector<double>& channel) {
        return allSamplesFinite(channel);
    });
}

StreamRunResult runStream(dtcwpt::DTCWPTProcessor& processor,
                          const MultiChannelSignal& input,
                          const std::vector<int>& blockPattern,
                          const MultiChannelSignal* sidechain,
                          SidechainRouting routing,
                          int extraSilentSamples) {
    StreamRunResult result;
    result.latency = processor.getLatency();
    if (input.empty()) {
        return result;
    }

    const std::vector<int> pattern = blockPattern.empty() ? std::vector<int>{512} : blockPattern;
    const bool hasPositiveBlockSize = std::any_of(pattern.begin(), pattern.end(),
                                                  [](int length) { return length > 0; });
    if (!hasPositiveBlockSize) {
        throw std::invalid_argument("runStream requires at least one positive block size");
    }

    const int mainChannels = static_cast<int>(input.size());
    const int inputSamples = static_cast<int>(input.front().size());
    const int totalSamples = inputSamples + std::max(0, extraSilentSamples);
    const int sidechainChannels = sidechain != nullptr ? static_cast<int>(sidechain->size()) : 0;
    const int sidechainSamples = (sidechain != nullptr && !sidechain->empty())
        ? static_cast<int>(sidechain->front().size())
        : 0;

    result.output.assign(static_cast<std::size_t>(mainChannels),
                         std::vector<double>(static_cast<std::size_t>(totalSamples), 0.0));
    result.processedSamples = totalSamples;

    std::size_t patternIndex = 0;
    int cursor = 0;
    while (cursor < totalSamples) {
        const int requested = pattern[patternIndex % pattern.size()];
        ++patternIndex;
        const bool useSidechain = sidechain != nullptr && routing != SidechainRouting::none;
        if (requested <= 0) {
            juce::AudioBuffer<double> emptyMain(mainChannels, 0);
            if (useSidechain) {
                juce::AudioBuffer<double> emptySidechain(sidechainChannels, 0);
                if (routing == SidechainRouting::direct) {
                    processor.processBlock(emptyMain, &emptySidechain);
                } else {
                    processWithStagedSidechain(processor, emptyMain, emptySidechain);
                }
            } else {
                processor.processBlock(emptyMain);
            }
            ++result.zeroBlockCalls;
            continue;
        }
        const int length = std::min(requested, totalSamples - cursor);
        if (length == 0) {
            continue;
        }

        juce::AudioBuffer<double> mainBuffer(mainChannels, length);
        mainBuffer.clear();
        for (int channel = 0; channel < mainChannels; ++channel) {
            const auto& source = input[static_cast<std::size_t>(channel)];
            for (int offset = 0; offset < length; ++offset) {
                const int index = cursor + offset;
                if (index < static_cast<int>(source.size())) {
                    mainBuffer.setSample(channel, offset, source[static_cast<std::size_t>(index)]);
                }
            }
        }

        if (useSidechain) {
            juce::AudioBuffer<double> sidechainBuffer(sidechainChannels, length);
            sidechainBuffer.clear();
            for (int channel = 0; channel < sidechainChannels; ++channel) {
                const auto& source = (*sidechain)[static_cast<std::size_t>(channel)];
                for (int offset = 0; offset < length; ++offset) {
                    const int index = cursor + offset;
                    if (index < static_cast<int>(source.size()) && index < sidechainSamples) {
                        sidechainBuffer.setSample(channel, offset, source[static_cast<std::size_t>(index)]);
                    }
                }
            }
            if (routing == SidechainRouting::direct) {
                processor.processBlock(mainBuffer, &sidechainBuffer);
            } else {
                processWithStagedSidechain(processor, mainBuffer, sidechainBuffer);
            }
        } else {
            processor.processBlock(mainBuffer);
        }

        for (int channel = 0; channel < mainChannels; ++channel) {
            const double* output = mainBuffer.getReadPointer(channel);
            auto& destination = result.output[static_cast<std::size_t>(channel)];
            for (int offset = 0; offset < length; ++offset) {
                destination[static_cast<std::size_t>(cursor + offset)] = output[offset];
            }
        }
        cursor += length;
    }
    return result;
}

MultiChannelSignal makeMultiChannelSignal(int numChannels, const std::vector<double>& samples) {
    return MultiChannelSignal(static_cast<std::size_t>(std::max(0, numChannels)), samples);
}

MultiChannelSignal zeroSignal(int numChannels, int totalSamples) {
    return MultiChannelSignal(static_cast<std::size_t>(std::max(0, numChannels)),
                              std::vector<double>(static_cast<std::size_t>(std::max(0, totalSamples)), 0.0));
}

double maxAbsDifference(const MultiChannelSignal& first, const MultiChannelSignal& second) {
    if (first.empty() || second.empty() || first.size() != second.size()) {
        return infiniteError();
    }
    double maximum = 0.0;
    for (std::size_t channel = 0; channel < first.size(); ++channel) {
        if (first[channel].empty() || second[channel].empty()
            || first[channel].size() != second[channel].size()) {
            return infiniteError();
        }
        for (std::size_t index = 0; index < first[channel].size(); ++index) {
            const double a = first[channel][index];
            const double b = second[channel][index];
            if (!std::isfinite(a) || !std::isfinite(b)) {
                return infiniteError();
            }
            maximum = std::max(maximum, std::abs(a - b));
        }
    }
    return maximum;
}

}
