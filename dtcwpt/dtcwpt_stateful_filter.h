#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace dtcwpt {

class StatefulFilter {
public:
    StatefulFilter() = default;

    StatefulFilter(std::span<const double> kernel, int delay);

    void pushSample(double x) noexcept;

    double filtering() noexcept;

    int getDelay() const noexcept { return delay_; }

    void reset() noexcept;

private:
    std::vector<double> kernel_;
    std::vector<double> mirrorBuffer_;
    size_t size_ = 1;
    size_t cursor_ = 0;
    size_t readOffset_ = 0;
    int delay_ = 0;
};

} // namespace dtcwpt
