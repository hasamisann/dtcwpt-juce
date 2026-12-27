#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace dtcwpt::detail {

class StatefulFilter {
public:
    explicit StatefulFilter(std::span<const double> kernel);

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
