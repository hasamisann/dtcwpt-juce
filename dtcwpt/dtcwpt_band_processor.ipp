#include "dtcwpt_band_processor.h"

#include <stdexcept>
#include <utility>

namespace dtcwpt {

void BandProcessor::processAllBands(const BandData& data) {
    for (int ch = 0; ch < data.numChannels; ++ch) {
        for (int b = 0; b < data.numBands; ++b) {
            const auto& view = data.bands[static_cast<std::size_t>(ch)][static_cast<std::size_t>(b)];
            processBand(b, view.re, view.im, view.numSamples);
        }
    }
}

void BandProcessor::processBand(int /*bandIndex*/, double* /*re*/,
                                double* /*im*/, size_t /*numSamples*/) {
}

namespace {

class LambdaBandProcessor : public BandProcessor {
public:
    explicit LambdaBandProcessor(BandProcessorFunc func) : func_(std::move(func)) {}

    void prepare(double /*sampleRate*/, int /*maxSamplesPerBand*/,
                 int /*numBands*/, int /*numChannels*/) override {}

    void reset() noexcept override {}

    void processBand(int bandIndex, double* re, double* im, size_t numSamples) override {
        func_(bandIndex, re, im, numSamples);
    }

private:
    BandProcessorFunc func_;
};

} // namespace

std::unique_ptr<BandProcessor> makeLambdaProcessor(BandProcessorFunc func) {
    // Calling an empty function throws std::bad_function_call on the audio thread, where processBlock
    // can only discard it and pass the bands through unprocessed. Rejecting it here reports the mistake
    // at setup time.
    if (!func) {
        throw std::invalid_argument("Band processor function must not be empty");
    }
    return std::make_unique<LambdaBandProcessor>(std::move(func));
}

} // namespace dtcwpt
