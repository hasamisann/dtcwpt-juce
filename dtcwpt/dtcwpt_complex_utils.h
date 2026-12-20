#pragma once

#include <cstddef>

namespace dtcwpt {

void complexToMagPhase(const double* re, const double* im,
                       double* mag, double* phase, size_t n) noexcept;

void magPhaseToComplex(const double* mag, const double* phase,
                       double* re, double* im, size_t n) noexcept;

} // namespace dtcwpt
