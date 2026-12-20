#pragma once

#include <span>

namespace dtcwpt::filters {

struct FilterCoefficients {
    std::span<const double> h0;
    std::span<const double> h1;
    std::span<const double> g0;
    std::span<const double> g1;
    int d0 = 0;
    int d1 = 0;
};

} // namespace dtcwpt::filters
