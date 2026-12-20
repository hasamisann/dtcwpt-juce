#pragma once

#include "dtcwpt_filter_structs.h"
#include "dtcwpt_stateful_filter.h"

namespace dtcwpt {

class SynthesisNode {
public:
    SynthesisNode() = default;

    explicit SynthesisNode(const filters::FilterCoefficients& coefs);

    int getFilterLowDelay() const noexcept { return delayLow_; }
    int getFilterHighDelay() const noexcept { return delayHigh_; }

    double processTick(double lowIn, double highIn) noexcept;
    void reset() noexcept;

private:
    bool oddTick_ = false;
    StatefulFilter filterLowEven_;
    StatefulFilter filterLowOdd_;
    StatefulFilter filterHighEven_;
    StatefulFilter filterHighOdd_;
    int delayLow_ = 0;
    int delayHigh_ = 0;
};

} // namespace dtcwpt
