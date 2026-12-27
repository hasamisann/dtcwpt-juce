#include "dtcwpt_delay_buffer.h"

#include <algorithm>
#include <bit>
#include <stdexcept>
#include <utility>

namespace dtcwpt::detail {

DelayBuffer::DelayBuffer(int delaySamples, int blockSize)
    : delay_(delaySamples) {
    if (delaySamples < 0 || blockSize <= 0)
        throw std::invalid_argument("Delay must be non-negative and block size positive");
    if (delaySamples == 0)
        return;

    const size_t minimumSize = static_cast<size_t>(blockSize) * 2
                             + static_cast<size_t>(delaySamples);
    size_ = std::bit_ceil(std::max<size_t>(minimumSize, 1));
    buffer_.assign(size_ * 2, 0.0);
}

DelayBuffer::DelayBuffer(DelayBuffer&& other) noexcept
    : size_(std::exchange(other.size_, 0))
    , buffer_(std::move(other.buffer_))
    , writeCursor_(std::exchange(other.writeCursor_, 0))
    , delay_(std::exchange(other.delay_, 0)) {
}

DelayBuffer& DelayBuffer::operator=(DelayBuffer&& other) noexcept {
    // Taking the state into a temporary first makes self-assignment a no-op: the state leaves this
    // object and the swaps bring it back.
    DelayBuffer taken(std::move(other));
    std::swap(size_, taken.size_);
    buffer_.swap(taken.buffer_);
    std::swap(writeCursor_, taken.writeCursor_);
    std::swap(delay_, taken.delay_);
    return *this;
}

void DelayBuffer::processInPlace(std::span<double> samples) noexcept {
    if (delay_ == 0) {
        return;
    }

    // The ring keeps the latest size_ samples, so one pass can take at most size_ - delay_ samples
    // before its writes overwrite samples that are still due to be read. Longer spans go in pieces.
    const size_t mask = size_ - 1;
    const size_t maxChunk = size_ - static_cast<size_t>(delay_);
    while (!samples.empty()) {
        const size_t count = std::min(samples.size(), maxChunk);
        double* const data = samples.data();
        const size_t firstPart = std::min(count, size_ - writeCursor_);
        std::copy_n(data, firstPart, buffer_.data() + writeCursor_);
        std::copy_n(data, firstPart, buffer_.data() + writeCursor_ + size_);
        if (firstPart < count) {
            const size_t secondPart = count - firstPart;
            std::copy_n(data + firstPart, secondPart, buffer_.data());
            std::copy_n(data + firstPart, secondPart, buffer_.data() + size_);
        }

        const size_t currentHead = (writeCursor_ + count) & mask;
        const size_t readPosition = (currentHead - count - static_cast<size_t>(delay_)) & mask;
        std::copy_n(buffer_.data() + readPosition, count, data);
        writeCursor_ = currentHead;
        samples = samples.subspan(count);
    }
}

void DelayBuffer::reset() noexcept {
    std::fill(buffer_.begin(), buffer_.end(), 0.0);
    writeCursor_ = 0;
}

} // namespace dtcwpt::detail
