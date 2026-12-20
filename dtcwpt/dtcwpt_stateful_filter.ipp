#include "dtcwpt_stateful_filter.h"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace dtcwpt {

StatefulFilter::StatefulFilter(std::span<const double> kernel, int delay)
    : delay_(delay) {
    assert(!kernel.empty());
    assert(delay >= 0);

    const auto isNonZero = [](double c) noexcept {
        return std::fpclassify(c) != FP_ZERO;
    };
    const auto first = std::find_if(kernel.begin(), kernel.end(), isNonZero);
    if (first != kernel.end()) {
        const auto last = std::find_if(kernel.rbegin(), kernel.rend(), isNonZero).base();
        kernel_.assign(first, last);
        readOffset_ = static_cast<size_t>(first - kernel.begin());
    }

    size_ = std::max<size_t>(readOffset_ + kernel_.size(), 1);
    mirrorBuffer_.assign(size_ * 2, 0.0);
}

void StatefulFilter::pushSample(double x) noexcept {
    mirrorBuffer_[cursor_] = x;
    mirrorBuffer_[cursor_ + size_] = x;

    if (++cursor_ == size_) {
        cursor_ = 0;
    }
}

double StatefulFilter::filtering() noexcept {
    const size_t newest = (cursor_ == 0 ? size_ - 1 : cursor_ - 1) + size_;
    const double* sample = mirrorBuffer_.data() + (newest - readOffset_);

    double result = 0.0;
    for (size_t i = 0; i < kernel_.size(); ++i) {
        result += kernel_[i] * sample[-static_cast<std::ptrdiff_t>(i)];
    }
    return result;
}

void StatefulFilter::reset() noexcept {
    std::fill(mirrorBuffer_.begin(), mirrorBuffer_.end(), 0.0);
    cursor_ = 0;
}

} // namespace dtcwpt
