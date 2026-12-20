#pragma once

#include "dtcwpt_filter_structs.h"
#include "dtcwpt_stateful_filter.h"

namespace dtcwpt {

struct AnalysisChildOutputs {
    double low = 0.0;
    double high = 0.0;
};

class AnalysisNode {
public:
    AnalysisNode() = default;

    explicit AnalysisNode(const filters::FilterCoefficients& coefs);

    bool processArrival(double sampleValue, AnalysisChildOutputs& outputs) noexcept;

    void setParity(bool skipNextArrival) noexcept { parity_ = skipNextArrival; }

    void reset() noexcept;

private:
    StatefulFilter filterLow_;
    StatefulFilter filterHigh_;
    bool parity_ = false;
};

} // namespace dtcwpt
