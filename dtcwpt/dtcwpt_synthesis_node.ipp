#include "dtcwpt_synthesis_node.h"

#include <cassert>
#include <span>
#include <vector>

namespace dtcwpt {

namespace {

std::vector<double> extractPhase(std::span<const double> kernel, size_t parity) {
    std::vector<double> phase;
    for (size_t i = parity; i < kernel.size(); i += 2) {
        phase.push_back(kernel[i]);
    }
    if (phase.empty()) {
        phase.push_back(0.0);
    }
    return phase;
}

} // namespace

SynthesisNode::SynthesisNode(const filters::FilterCoefficients& coefs)
    : filterLowEven_(extractPhase(coefs.g0, 0), coefs.d0)
    , filterLowOdd_(extractPhase(coefs.g0, 1), coefs.d0)
    , filterHighEven_(extractPhase(coefs.g1, 0), coefs.d1)
    , filterHighOdd_(extractPhase(coefs.g1, 1), coefs.d1)
    , delayLow_(coefs.d0)
    , delayHigh_(coefs.d1) {
    assert(!coefs.g0.empty());
    assert(!coefs.g1.empty());
}

double SynthesisNode::processTick(double lowIn, double highIn) noexcept {
    double output;
    if (!oddTick_) {
        filterLowEven_.pushSample(lowIn);
        filterLowOdd_.pushSample(lowIn);
        filterHighEven_.pushSample(highIn);
        filterHighOdd_.pushSample(highIn);
        output = filterLowEven_.filtering() + filterHighEven_.filtering();
    } else {
        output = filterLowOdd_.filtering() + filterHighOdd_.filtering();
    }
    oddTick_ = !oddTick_;
    return output;
}

void SynthesisNode::reset() noexcept {
    filterLowEven_.reset();
    filterLowOdd_.reset();
    filterHighEven_.reset();
    filterHighOdd_.reset();
    oddTick_ = false;
}

} // namespace dtcwpt
