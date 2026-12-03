// SPDX-FileCopyrightText: 2024-present American Society Of Cinematographers
// SPDX-License-Identifier: Apache-2.0
/**
 * @file fdl_exact.h
 * @brief PROTOTYPE: exact rational arithmetic for the template scale step.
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
        char buf[64];
        for (int prec = 0; prec < 17; ++prec) { // prec = digits after the point in %e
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
                digits = digits * 10 + (*p - '0');
                ++ndig;
            }
            ++p;
        }
        int const exp10 = (*p == 'e') ? std::atoi(p + 1) : 0;
        int const shift = exp10 - (ndig - 1); // value = digits * 10^shift
        if (shift > 20 || shift < -30) {
            return invalid();
        }
        Q q;
        q.n = neg ? -digits : digits;
        i128 pow10 = 1;
        for (int i = 0; i < (shift < 0 ? -shift : shift); ++i) {
            pow10 *= 10;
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
        if (g > 1) {
            q.n /= g;
            q.d /= g;
        }
        if (q.d < 0) {
            q.n = -q.n;
            q.d = -q.d;
        }
        return q;
    }

    double to_double() const {
        return static_cast<double>(static_cast<long double>(n) / static_cast<long double>(d));
    }
};

inline Q operator*(Q const& a, Q const& b) {
    if (!a.ok || !b.ok) {
        return Q::invalid();
    }
    // cross-reduce first to keep numbers small
    i128 const g1 = gcd128(a.n, b.d);
    i128 const g2 = gcd128(b.n, a.d);
    i128 const an = g1 > 1 ? a.n / g1 : a.n;
    i128 const bd = g1 > 1 ? b.d / g1 : b.d;
    i128 const bn = g2 > 1 ? b.n / g2 : b.n;
    i128 const ad = g2 > 1 ? a.d / g2 : a.d;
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
    i128 l = 0;
    i128 r = 0;
    if (__builtin_mul_overflow(a.n, b.d, &l) || __builtin_mul_overflow(b.n, a.d, &r)) {
        return 0;
    }
    return (l < r) ? -1 : (l > r ? 1 : 0);
}

/// Snap tolerance in pixels.  Float noise in the pipeline is up to about 1e-12; a sweep of 31,863 template outputs gave
/// identical results for any tolerance from 1e-11 to 1e-6, so 1e-7 sits well inside the safe range.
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
