#pragma once

#include "dtcwpt_filter_structs.h"
#include "dtcwpt_stateful_filter.h"

namespace dtcwpt::detail {

struct AnalysisChildOutputs {
    double low = 0.0;
    double high = 0.0;
};

// Neither copyable nor movable, because its StatefulFilter members are not.
class AnalysisNode {
public:
    explicit AnalysisNode(const filters::FilterCoefficients& coefs);

    AnalysisNode(const AnalysisNode&) = delete;
    AnalysisNode& operator=(const AnalysisNode&) = delete;
    AnalysisNode(AnalysisNode&&) = delete;
    AnalysisNode& operator=(AnalysisNode&&) = delete;

    bool processArrival(double sampleValue, AnalysisChildOutputs& outputs) noexcept;

    void setParity(bool skipNextArrival) noexcept { parity_ = skipNextArrival; }

    void reset() noexcept;

private:
    StatefulFilter filterLow_;
    StatefulFilter filterHigh_;
    bool parity_ = false;
};

} // namespace dtcwpt::detail
