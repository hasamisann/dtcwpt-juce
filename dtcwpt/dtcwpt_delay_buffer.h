#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace dtcwpt::detail {

class DelayBuffer {
public:
    DelayBuffer() = default;

    // blockSize sizes the ring for the span length expected per call. It is a capacity hint, not a
    // limit on the spans passed to processInPlace(). A zero delaySamples allocates no ring and gives
    // the default-constructed state, because the pass-through path of processInPlace() never reads
    // one; a full packet has a zero delay on every band, so its banks would otherwise hold and clear
    // one unused ring per band, tree and channel.
    DelayBuffer(int delaySamples, int blockSize);

    DelayBuffer(const DelayBuffer&) = delete;
    DelayBuffer& operator=(const DelayBuffer&) = delete;

    // A moved-from DelayBuffer is in the default-constructed state, in which processInPlace() passes
    // samples through. The implicit moves would leave size_ and delay_ set over an empty buffer_,
    // and processInPlace() would then write through a null pointer.
    DelayBuffer(DelayBuffer&& other) noexcept;
    DelayBuffer& operator=(DelayBuffer&& other) noexcept;

    // Replaces each sample with the one delaySamples earlier in the stream. Spans of any length are
    // accepted, and the result does not depend on how the stream is split into spans.
    void processInPlace(std::span<double> samples) noexcept;

    void reset() noexcept;

private:
    size_t size_ = 0;
    std::vector<double> buffer_;
    size_t writeCursor_ = 0;
    int delay_ = 0;
};

} // namespace dtcwpt::detail
