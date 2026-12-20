#include "dtcwpt_analysis_node.h"

namespace dtcwpt {

AnalysisNode::AnalysisNode(const filters::FilterCoefficients& coefs)
    : filterLow_(coefs.h0, coefs.d0)
    , filterHigh_(coefs.h1, coefs.d1) {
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

} // namespace dtcwpt
