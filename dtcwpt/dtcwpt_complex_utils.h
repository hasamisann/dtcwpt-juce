#pragma once

#include <cstddef>

namespace dtcwpt {

// Supports each sample whose magnitude is zero or lies between 1e-150 and 1e150. The magnitude is the square
// root of re^2 + im^2, and that sum overflows to +infinity above about 1.3e154 and underflows below about
// 1.5e-154, where the returned magnitude is zero or loses precision. std::hypot covers the whole double range
// but costs more on this per-sample path, and band samples of audio signals stay far inside the supported range.
void complexToMagPhase(const double* re, const double* im,
                       double* mag, double* phase, size_t n) noexcept;

void magPhaseToComplex(const double* mag, const double* phase,
                       double* re, double* im, size_t n) noexcept;

} // namespace dtcwpt
