#pragma once

#include "dtcwpt_filter_structs.h"
#include "dtcwpt_stateful_filter.h"

namespace dtcwpt::detail {

class SynthesisNode {
public:
    explicit SynthesisNode(const filters::FilterCoefficients& coefs);

    double processTick(double lowIn, double highIn) noexcept;
    void reset() noexcept;

private:
    bool oddTick_ = false;
    StatefulFilter filterLowEven_;
    StatefulFilter filterLowOdd_;
    StatefulFilter filterHighEven_;
    StatefulFilter filterHighOdd_;
};

} // namespace dtcwpt::detail
