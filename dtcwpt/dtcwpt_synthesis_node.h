#pragma once

#include "dtcwpt_filter_structs.h"
#include "dtcwpt_stateful_filter.h"

namespace dtcwpt::detail {

// Neither copyable nor movable, because its StatefulFilter members are not.
class SynthesisNode {
public:
    explicit SynthesisNode(const filters::FilterCoefficients& coefs);

    SynthesisNode(const SynthesisNode&) = delete;
    SynthesisNode& operator=(const SynthesisNode&) = delete;
    SynthesisNode(SynthesisNode&&) = delete;
    SynthesisNode& operator=(SynthesisNode&&) = delete;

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
