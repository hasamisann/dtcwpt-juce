#include "dtcwpt_analysis_node.h"

namespace dtcwpt::detail {

AnalysisNode::AnalysisNode(const filters::FilterCoefficients& coefs)
    : filterLow_(coefs.h0)
    , filterHigh_(coefs.h1) {
}

bool AnalysisNode::processArrival(double sampleValue, AnalysisChildOutputs& outputs) noexcept {
    filterLow_.pushSample(sampleValue);
    filterHigh_.pushSample(sampleValue);

    if (parity_) {
        parity_ = false;
        return false;
    }

    outputs.low = filterLow_.filtering();
    outputs.high = filterHigh_.filtering();
    parity_ = true;
    return true;
}

void AnalysisNode::reset() noexcept {
    filterLow_.reset();
    filterHigh_.reset();
    parity_ = false;
}

} // namespace dtcwpt::detail
