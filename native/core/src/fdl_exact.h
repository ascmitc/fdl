// SPDX-FileCopyrightText: 2024-present American Society Of Cinematographers
// SPDX-License-Identifier: Apache-2.0
/**
 * @file fdl_exact.h
 * @brief Exact rational arithmetic for the template scale step.
 *
 * Doubles such as 1.65 are not exactly representable, so `w * 1.65 * n / (w * 1.65)` can come back as
 * 3840.0000000000005 and a later ceil() turns it into 3841.  The scale step instead keeps every quantity as
 * an exact ratio of integers and divides once, at the very end.
 *
 * A double is read as the SHORTEST decimal that round-trips to it (1.65 -> 33/20), i.e. the number as it was
 * written in the FDL, not the binary value that happens to be stored.  Arithmetic uses 128-bit integers with
 * overflow detection; if anything overflows or is not finite, `ok` is false and the caller falls back to the
 * existing double path.
 */
#ifndef FDL_EXACT_INTERNAL_H
#define FDL_EXACT_INTERNAL_H

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace fdl::detail {

using i128 = __int128;

namespace exact_constants {
inline constexpr int kDecimalBase = 10;
inline constexpr int kBufferSize = 64;    ///< Enough for "-d.ddddddddddddddddde+XXX".
inline constexpr int kMaxPrecision = 17;  ///< Digits after the point that always round-trip a double.
inline constexpr int kMaxShiftUp = 20;    ///< Largest power of ten multiplied into the numerator.
inline constexpr int kMaxShiftDown = -30; ///< Smallest power of ten (denominator 10^30 fits in 128 bits).
inline constexpr int kLess = -1;
inline constexpr int kEqual = 0;
inline constexpr int kGreater = 1;
inline constexpr i128 kUnit = 1;
inline constexpr i128 kZero = 0;
} // namespace exact_constants

inline i128 gcd128(i128 a, i128 b) {
    if (a < 0) {
        a = -a;
    }
    if (b < 0) {
        b = -b;
    }
    while (b != 0) {
        i128 const t = a % b;
        a = b;
        b = t;
    }
    return a;
}

struct Q {
    i128 n = 0;
    i128 d = 1;
    bool ok = true;

    static Q invalid() {
        Q q;
        q.ok = false;
        return q;
    }

    static Q from_int(long long v) {
        Q q;
        q.n = v;
        return q;
    }

    /** Read a double as the shortest decimal that round-trips to it. */
    static Q from_double(double x) {
        if (!std::isfinite(x)) {
            return invalid();
        }
        if (x == 0.0) {
            return from_int(0);
        }
        char buf[exact_constants::kBufferSize];
        for (int prec = 0; prec < exact_constants::kMaxPrecision; ++prec) { // prec = digits after the point in %e
            std::snprintf(buf, sizeof buf, "%.*e", prec, x);
            if (std::strtod(buf, nullptr) == x) {
                break;
            }
        }
        // buf looks like -d.ddddde+XX
        char const* p = buf;
        bool neg = false;
        if (*p == '-') {
            neg = true;
            ++p;
        }
        i128 digits = 0;
        int ndig = 0;
        while (*p != 'e' && *p != '\0') {
            if (*p >= '0' && *p <= '9') {
                digits = digits * exact_constants::kDecimalBase + (*p - '0');
                ++ndig;
            }
            ++p;
        }
        int const exp10 = (*p == 'e') ? std::atoi(p + 1) : 0;
        int const shift = exp10 - (ndig - 1); // value = digits * 10^shift
        if (shift > exact_constants::kMaxShiftUp || shift < exact_constants::kMaxShiftDown) {
            return invalid();
        }
        Q q;
        q.n = neg ? -digits : digits;
        i128 pow10 = exact_constants::kUnit;
        for (int i = 0; i < (shift < 0 ? -shift : shift); ++i) {
            pow10 *= exact_constants::kDecimalBase;
        }
        if (shift >= 0) {
            q.n *= pow10;
        } else {
            q.d = pow10;
        }
        return q.reduced();
    }

    Q reduced() const {
        if (!ok) {
            return *this;
        }
        Q q = *this;
        i128 const g = gcd128(q.n, q.d);
        if (g > exact_constants::kUnit) {
            q.n /= g;
            q.d /= g;
        }
        if (q.d < 0) {
            q.n = -q.n;
            q.d = -q.d;
        }
        return q;
    }

    double to_double() const { return static_cast<double>(static_cast<long double>(n) / static_cast<long double>(d)); }
};

inline Q operator*(Q const& a, Q const& b) {
    if (!a.ok || !b.ok) {
        return Q::invalid();
    }
    // cross-reduce first to keep numbers small
    i128 const g1 = gcd128(a.n, b.d);
    i128 const g2 = gcd128(b.n, a.d);
    i128 const an = g1 > exact_constants::kUnit ? a.n / g1 : a.n;
    i128 const bd = g1 > exact_constants::kUnit ? b.d / g1 : b.d;
    i128 const bn = g2 > exact_constants::kUnit ? b.n / g2 : b.n;
    i128 const ad = g2 > exact_constants::kUnit ? a.d / g2 : a.d;
    Q q;
    if (__builtin_mul_overflow(an, bn, &q.n) || __builtin_mul_overflow(ad, bd, &q.d)) {
        return Q::invalid();
    }
    return q.reduced();
}

inline Q operator/(Q const& a, Q const& b) {
    if (!a.ok || !b.ok || b.n == 0) {
        return Q::invalid();
    }
    Q inv;
    inv.n = b.d;
    inv.d = b.n;
    return a * inv.reduced();
}

/** Exact comparison: <0, 0, >0 (undefined if either is invalid). */
inline int compare(Q const& a, Q const& b) {
    i128 l = exact_constants::kZero;
    i128 r = exact_constants::kZero;
    if (__builtin_mul_overflow(a.n, b.d, &l) || __builtin_mul_overflow(b.n, a.d, &r)) {
        return exact_constants::kEqual;
    }
    return (l < r) ? exact_constants::kLess : (l > r ? exact_constants::kGreater : exact_constants::kEqual);
}

/// Snap tolerance in pixels.  Float noise in the pipeline is up to about 1e-12; a sweep of 31,863 template outputs gave
/// identical results for any tolerance from 1e-11 to 1e-6, so 1e-7 sits well inside the safe range.
///
/// Alternative considered (not used): a tolerance relative to the value, clamped to an absolute range,
///     tol(v) = min(max(1e-12 * |v|, 1e-12), 1e-6)
/// i.e. about 1e-12 for small values, growing with |v| (one part in 10^12), never above 1e-6.  It gave the same sweep
/// results as the fixed value; the fixed 1e-7 was chosen for simplicity and a wider safety margin.
inline constexpr double kSnapTolerance = 1e-7;

/**
 * @brief Nearest integer if @p v is within kSnapTolerance of it, otherwise @p v unchanged.
 *
 * Used only at the final integer-rounding decisions (canvas / effective dimensions), not in the scaling math,
 * so that ceil/floor/round act on the intended value instead of on floating-point noise.
 */
inline double snap_to_int(double v) {
    if (!std::isfinite(v)) {
        return v;
    }
    double const nearest = std::round(v);
    return (std::fabs(v - nearest) <= kSnapTolerance) ? nearest : v;
}

} // namespace fdl::detail

#endif // FDL_EXACT_INTERNAL_H
