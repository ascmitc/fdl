// SPDX-FileCopyrightText: 2024-present American Society Of Cinematographers
// SPDX-License-Identifier: Apache-2.0
/**
 * @file fdl_rounding.h
 * @brief Banker's rounding (half-to-even) implementation.
 *
 * Provides the core rounding primitive that matches Python's built-in round()
 * behavior, ensuring consistent results across the C++ and Python implementations.
 */
#ifndef FDL_ROUNDING_INTERNAL_H
#define FDL_ROUNDING_INTERNAL_H

#include <cmath>
#include <cstdint>
#include <limits>

#include "fdl_constants.h"

namespace fdl::detail {

/**
 * @brief Safely cast a double to int64_t, clamping to [INT64_MIN, INT64_MAX].
 *
 * Prevents undefined behavior from casting doubles that exceed the
 * representable range of int64_t.
 *
 * @param value  The floating-point value to convert.
 * @return The integer value, clamped to int64_t bounds.
 */
inline int64_t safe_to_int64(double value) {
    // Doubles beyond int64_t range would cause UB in static_cast.
    constexpr auto kMax = static_cast<double>(std::numeric_limits<int64_t>::max());
    constexpr auto kMin = static_cast<double>(std::numeric_limits<int64_t>::min());
    if (value >= kMax) {
        return std::numeric_limits<int64_t>::max();
    }
    if (value <= kMin) {
        return std::numeric_limits<int64_t>::min();
    }
    return static_cast<int64_t>(value);
}

/**
 * Banker's rounding (half-to-even), matching Python's built-in round().
 *
 * At exact halfway points (e.g. 0.5, 1.5), rounds to the nearest even integer.
 * This avoids systematic rounding bias.
 *
 * @param value  The floating-point value to round.
 * @return Rounded integer value.
 */
inline int64_t bankers_round(double value) {
    double rounded = std::round(value);
    // Check if we're exactly at the halfway point
    double const remainder = value - std::floor(value);
    if (std::abs(remainder - constants::kHalfway) < constants::kFpHalfwayTolerance) {
        // Halfway case: round to even
        auto r = safe_to_int64(rounded);
        if (r % constants::kEvenDivisor != 0) {
            // rounded is odd, go the other way
            rounded = std::floor(value + constants::kHalfway);
            if (safe_to_int64(rounded) % constants::kEvenDivisor != 0) {
                rounded = std::ceil(value - constants::kHalfway);
            }
        }
    }
    return safe_to_int64(rounded);
}

/**
 * Snap a float that is within floating-point noise of a lattice point onto that lattice point.
 *
 * Formula, with tol = constants::kIntegerNoiseTolerance (1e-7, absolute, in pixels):
 *   n = round(v)                      (nearest integer)
 *   if |v - n| < tol                  -> n
 *   if also_half_lattice:
 *     h = floor(v) + 0.5              (the half-integer inside v's unit interval)
 *     if |v - h| < tol                -> h
 *   otherwise                         -> v unchanged
 *
 * Purpose: values produced by (x * num) / den are one or a few ULPs from the exact rational result.
 * Snapping them before a discontinuous rounding step (ceil, floor, half-even) makes the step see the
 * value the arithmetic was meant to produce, e.g. 1920.0000000000002 -> 1920 so ceil gives 1920, not
 * 1921.  The tolerance is documented at kIntegerNoiseTolerance.  The FDL spec defines no tolerance, so
 * this is NOT part of fdl_round and must only be applied by internal callers on values that are
 * computed (not authored).
 *
 * @param v                 Value to snap.
 * @param also_half_lattice Also snap to the nearest half-integer (n + 0.5).  Only useful ahead of
 *                          round-to-nearest, whose decision boundary is the half; ceil/floor
 *                          boundaries are integers.
 * @return The lattice point if v is within tolerance of one, otherwise v.  Non-finite input is
 *         returned unchanged.  The result is never negative zero.
 */
inline double absorb_integer_noise(double v, bool also_half_lattice) {
    if (!std::isfinite(v)) {
        return v;
    }
    double const nearest_int = std::round(v);
    if (std::abs(v - nearest_int) < constants::kIntegerNoiseTolerance) {
        // "+ 0.0" turns -0.0 (e.g. v = -1e-9) into +0.0 and leaves every other value alone.
        return nearest_int + 0.0;
    }
    if (also_half_lattice) {
        double const nearest_half = std::floor(v) + constants::kHalfway;
        if (std::abs(v - nearest_half) < constants::kIntegerNoiseTolerance) {
            return nearest_half;
        }
    }
    return v;
}

} // namespace fdl::detail

#endif // FDL_ROUNDING_INTERNAL_H
