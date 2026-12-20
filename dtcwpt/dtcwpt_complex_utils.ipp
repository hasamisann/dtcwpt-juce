#include "dtcwpt_complex_utils.h"

#include <cmath>

namespace dtcwpt {

void complexToMagPhase(const double* re, const double* im,
                       double* mag, double* phase, size_t n) noexcept {
    for (size_t i = 0; i < n; ++i) {
        const double r = re[i];
        const double j = im[i];
        mag[i] = std::sqrt(r * r + j * j);
        phase[i] = std::atan2(j, r);
    }
}

void magPhaseToComplex(const double* mag, const double* phase,
                       double* re, double* im, size_t n) noexcept {
    for (size_t i = 0; i < n; ++i) {
        const double m = mag[i];
        const double p = phase[i];
        re[i] = m * std::cos(p);
        im[i] = m * std::sin(p);
    }
}

} // namespace dtcwpt
