#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace dtcwpt::detail {

// Neither copyable nor movable. A filter has no valid state without its heap buffer, so a
// moved-from filter could only be made safe by a branch in pushSample(), which runs once per sample.
// Owners therefore construct filters in place.
class StatefulFilter {
public:
    explicit StatefulFilter(std::span<const double> kernel);

    StatefulFilter(const StatefulFilter&) = delete;
    StatefulFilter& operator=(const StatefulFilter&) = delete;
    StatefulFilter(StatefulFilter&&) = delete;
    StatefulFilter& operator=(StatefulFilter&&) = delete;

    void pushSample(double x) noexcept;

    double filtering() noexcept;

    void reset() noexcept;

private:
    std::vector<double> kernel_;
    std::vector<double> mirrorBuffer_;
    size_t size_ = 1;
    size_t cursor_ = 0;
    size_t readOffset_ = 0;
};

} // namespace dtcwpt::detail
