#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace dtcwpt {

class DelayBuffer {
public:
    DelayBuffer() = default;

    DelayBuffer(int delaySamples, int blockSize);

    void processInPlace(std::span<double> samples) noexcept;

    void reset() noexcept;

private:
    size_t size_ = 0;
    std::vector<double> buffer_;
    size_t writeCursor_ = 0;
    int delay_ = 0;
};

} // namespace dtcwpt
