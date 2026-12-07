// SPDX-FileCopyrightText: 2024-present American Society Of Cinematographers
// SPDX-License-Identifier: Apache-2.0
/**
 * @file fdl_bigint.h
 * @brief Small fixed-width signed integers for the exact rational template pipeline (fdl_exact_geometry.h).
 *
 * Provides I256, a portable signed 256-bit integer (32-bit limbs, no compiler extensions), and, where the compiler has
 * `__int128`, the same generic operations for `__int128`.  Only what the pipeline needs is implemented: add, subtract
 * and multiply with overflow detection, comparison, truncated division and GCD.  Speed is not a goal; the 256-bit type
 * is only used when a calculation overflows 128 bits.
 */
#ifndef FDL_BIGINT_INTERNAL_H
#define FDL_BIGINT_INTERNAL_H

#include <algorithm>
#include <cstdint>
#include <iterator>

namespace fdl::detail::bi {

inline constexpr int kLimbs = 8;
inline constexpr int kLimbBits = 32;
inline constexpr int kBits = kLimbs * kLimbBits;
inline constexpr uint64_t kLimbMask = 0xFFFFFFFFULL;

// Named small values (the project's lint configuration treats every literal other than 0 as a magic number).
inline constexpr int kOne = 1;
inline constexpr int kTwo = 2;
inline constexpr int kThree = 3;
inline constexpr unsigned kOneU = 1U;
inline constexpr int kLess = -1;
inline constexpr int kGreater = 1;
inline constexpr int kEqual = 0;

// ---------------------------------------------------------------------------
// U256: unsigned magnitude, little-endian 32-bit limbs
// ---------------------------------------------------------------------------
struct U256 {
    uint32_t w[kLimbs] = {};
};

inline bool u_is_zero(U256 const& a) {
    return std::all_of(std::begin(a.w), std::end(a.w), [](uint32_t limb) { return limb == 0; });
}

inline U256 u_from_u64(uint64_t v) {
    U256 r;
    r.w[0] = static_cast<uint32_t>(v & kLimbMask);
    r.w[kOne] = static_cast<uint32_t>(v >> kLimbBits);
    return r;
}

inline int u_cmp(U256 const& a, U256 const& b) {
    for (int i = kLimbs - kOne; i >= 0; --i) {
        if (a.w[i] != b.w[i]) {
            return a.w[i] < b.w[i] ? kLess : kGreater;
        }
    }
    return 0;
}

inline U256 u_add(U256 const& a, U256 const& b, bool* ovf) {
    U256 r;
    uint64_t carry = 0;
    for (int i = 0; i < kLimbs; ++i) {
        uint64_t const s = static_cast<uint64_t>(a.w[i]) + b.w[i] + carry;
        r.w[i] = static_cast<uint32_t>(s & kLimbMask);
        carry = s >> kLimbBits;
    }
    if (carry != 0) {
        *ovf = true;
    }
    return r;
}

/// a - b, requires a >= b.
inline U256 u_sub(U256 const& a, U256 const& b) {
    U256 r;
    int64_t borrow = 0;
    for (int i = 0; i < kLimbs; ++i) {
        int64_t const d = static_cast<int64_t>(a.w[i]) - static_cast<int64_t>(b.w[i]) - borrow;
        r.w[i] = static_cast<uint32_t>(d & static_cast<int64_t>(kLimbMask));
        borrow = d < 0 ? kOne : 0;
    }
    return r;
}

inline U256 u_mul(U256 const& a, U256 const& b, bool* ovf) {
    uint32_t t[kTwo * kLimbs] = {};
    for (int i = 0; i < kLimbs; ++i) {
        uint64_t carry = 0;
        for (int j = 0; j < kLimbs; ++j) {
            uint64_t const cur = (static_cast<uint64_t>(a.w[i]) * b.w[j]) + t[i + j] + carry;
            t[i + j] = static_cast<uint32_t>(cur & kLimbMask);
            carry = cur >> kLimbBits;
        }
        t[i + kLimbs] = static_cast<uint32_t>(carry);
    }
    U256 r;
    for (int i = 0; i < kLimbs; ++i) {
        r.w[i] = t[i];
    }
    for (int i = kLimbs; i < kTwo * kLimbs; ++i) {
        if (t[i] != 0) {
            *ovf = true;
        }
    }
    return r;
}

inline int u_bitlen(U256 const& a) {
    for (int i = kLimbs - kOne; i >= 0; --i) {
        if (a.w[i] != 0) {
            int n = 0;
            for (uint32_t t = a.w[i]; t != 0; t >>= kOne) {
                ++n;
            }
            return (i * kLimbBits) + n;
        }
    }
    return 0;
}

inline bool u_bit(U256 const& a, int i) {
    return ((a.w[i / kLimbBits] >> (i % kLimbBits)) & kOneU) != 0;
}

inline U256 u_shl1(U256 const& a, unsigned in_bit, bool* out_carry) {
    U256 r;
    uint32_t carry = in_bit;
    for (int i = 0; i < kLimbs; ++i) {
        uint32_t const next = a.w[i] >> (kLimbBits - 1);
        r.w[i] = (a.w[i] << kOne) | carry;
        carry = next;
    }
    *out_carry = carry != 0;
    return r;
}

inline U256 u_shr1(U256 const& a) {
    U256 r;
    for (int i = 0; i < kLimbs; ++i) {
        uint32_t const hi = (i < kLimbs - 1) ? (a.w[i + 1] << (kLimbBits - 1)) : 0U;
        r.w[i] = (a.w[i] >> kOne) | hi;
    }
    return r;
}

/// Binary long division.  b must be non-zero.
inline void u_divmod(U256 const& a, U256 const& b, U256* q, U256* r) {
    U256 quo;
    U256 rem;
    for (int i = u_bitlen(a) - kOne; i >= 0; --i) {
        bool carry = false;
        rem = u_shl1(rem, u_bit(a, i) ? kOneU : 0U, &carry);
        if (carry || u_cmp(rem, b) >= 0) {
            rem = u_sub(rem, b); // modular subtraction is exact: the true value is < b
            quo.w[i / kLimbBits] |= static_cast<uint32_t>(kOne) << (i % kLimbBits);
        }
    }
    *q = quo;
    *r = rem;
}

/// Binary (Stein) GCD.
inline U256 u_gcd(U256 a, U256 b) {
    if (u_is_zero(a)) {
        return b;
    }
    if (u_is_zero(b)) {
        return a;
    }
    int shift = 0;
    while (!u_bit(a, 0) && !u_bit(b, 0)) {
        a = u_shr1(a);
        b = u_shr1(b);
        ++shift;
    }
    while (!u_bit(a, 0)) {
        a = u_shr1(a);
    }
    while (!u_is_zero(b)) {
        while (!u_bit(b, 0)) {
            b = u_shr1(b);
        }
        if (u_cmp(a, b) > 0) {
            U256 const t = a;
            a = b;
            b = t;
        }
        b = u_sub(b, a);
    }
    for (int i = 0; i < shift; ++i) {
        bool c = false;
        a = u_shl1(a, 0, &c);
    }
    return a;
}

// ---------------------------------------------------------------------------
// I256: signed (sign + magnitude)
// ---------------------------------------------------------------------------
struct I256 {
    U256 mag;
    bool neg = false;
};

// ---------------------------------------------------------------------------
// Generic operations on I256 (the pipeline is written against these names)
// ---------------------------------------------------------------------------
inline I256 from_i64([[maybe_unused]] I256 const* tag, int64_t v) {
    I256 r;
    r.neg = v < 0;
    uint64_t const m = v < 0 ? static_cast<uint64_t>(0) - static_cast<uint64_t>(v) : static_cast<uint64_t>(v);
    r.mag = u_from_u64(m);
    return r;
}

inline bool is_zero(I256 const& a) {
    return u_is_zero(a.mag);
}
inline bool is_neg(I256 const& a) {
    return a.neg && !u_is_zero(a.mag);
}
inline I256 negate(I256 a) {
    a.neg = !a.neg;
    return a;
}
inline I256 absolute(I256 a) {
    a.neg = false;
    return a;
}

inline bool add_ov(I256 const& a, I256 const& b, I256* r) {
    bool ovf = false;
    I256 out;
    if (is_neg(a) == is_neg(b)) {
        out.mag = u_add(a.mag, b.mag, &ovf);
        out.neg = is_neg(a);
    } else if (u_cmp(a.mag, b.mag) >= 0) {
        out.mag = u_sub(a.mag, b.mag);
        out.neg = is_neg(a);
    } else {
        out.mag = u_sub(b.mag, a.mag);
        out.neg = is_neg(b);
    }
    if (u_is_zero(out.mag)) {
        out.neg = false;
    }
    *r = out;
    return ovf;
}

inline bool mul_ov(I256 const& a, I256 const& b, I256* r) {
    bool ovf = false;
    I256 out;
    out.mag = u_mul(a.mag, b.mag, &ovf);
    out.neg = (is_neg(a) != is_neg(b)) && !u_is_zero(out.mag);
    *r = out;
    return ovf;
}

/// -1, 0, 1
inline int compare_i(I256 const& a, I256 const& b) {
    bool const na = is_neg(a);
    bool const nb = is_neg(b);
    if (na != nb) {
        return na ? kLess : kGreater;
    }
    int const m = u_cmp(a.mag, b.mag);
    return na ? -m : m;
}

/// Truncated division (rounds toward zero); b must be non-zero.
inline void divmod_trunc(I256 const& a, I256 const& b, I256* q, I256* r) {
    I256 quo;
    I256 rem;
    u_divmod(a.mag, b.mag, &quo.mag, &rem.mag);
    quo.neg = (is_neg(a) != is_neg(b)) && !u_is_zero(quo.mag);
    rem.neg = is_neg(a) && !u_is_zero(rem.mag);
    *q = quo;
    *r = rem;
}

inline I256 gcd_of(I256 const& a, I256 const& b) {
    I256 r;
    r.mag = u_gcd(a.mag, b.mag);
    return r;
}

inline U256 magnitude(I256 const& a) {
    return a.mag;
}

inline bool is_odd(I256 const& a) {
    return (a.mag.w[0] & kOneU) != 0;
}

#ifdef __SIZEOF_INT128__
using i128 = __int128;

// The same generic operations for __int128, used first because they are much faster.
inline i128 from_i64([[maybe_unused]] i128 const* tag, int64_t v) {
    return v;
}
inline bool is_zero(i128 a) {
    return a == 0;
}
inline bool is_neg(i128 a) {
    return a < 0;
}
inline i128 negate(i128 a) {
    return -a;
}
inline i128 absolute(i128 a) {
    return a < 0 ? -a : a;
}
inline bool add_ov(i128 a, i128 b, i128* r) {
    // Wrapping add in unsigned arithmetic, then the usual sign test (overflow iff the operands have the same sign and
    // the result has a different one).
    auto const ua = static_cast<unsigned __int128>(a);
    auto const ub = static_cast<unsigned __int128>(b);
    auto const sum = static_cast<i128>(ua + ub);
    *r = sum;
    return ((a < 0) == (b < 0)) && ((sum < 0) != (a < 0));
}
inline bool mul_ov(i128 a, i128 b, i128* r) {
    if (a == 0 || b == 0) {
        *r = 0;
        return false;
    }
    auto const ua = static_cast<unsigned __int128>(a < 0 ? -a : a);
    auto const ub = static_cast<unsigned __int128>(b < 0 ? -b : b);
    constexpr unsigned __int128 kMaxPositive = (~static_cast<unsigned __int128>(0)) >> 1;
    bool const negative = (a < 0) != (b < 0);
    // |a| * |b| must not exceed 2^127 - 1 (or 2^127 for a negative result); test with a division, which cannot wrap.
    unsigned __int128 limit = kMaxPositive;
    if (negative) {
        limit += kOne;
    }
    if (ua > limit / ub) {
        return true;
    }
    auto const product = static_cast<i128>(ua * ub);
    *r = product;
    if (negative) {
        *r = -product;
    }
    return false;
}
inline int compare_i(i128 a, i128 b) {
    if (a < b) {
        return kLess;
    }
    return a > b ? kGreater : kEqual;
}
inline void divmod_trunc(i128 a, i128 b, i128* q, i128* r) {
    *q = a / b;
    *r = a % b;
}
inline i128 gcd_of(i128 a, i128 b) {
    a = absolute(a);
    b = absolute(b);
    while (b != 0) {
        i128 const t = a % b;
        a = b;
        b = t;
    }
    return a;
}
inline U256 magnitude(i128 a) {
    auto const m = static_cast<unsigned __int128>(a < 0 ? -a : a);
    U256 r;
    r.w[0] = static_cast<uint32_t>(m & kLimbMask);
    r.w[kOne] = static_cast<uint32_t>((m >> kLimbBits) & kLimbMask);
    r.w[kTwo] = static_cast<uint32_t>((m >> (kTwo * kLimbBits)) & kLimbMask);
    r.w[kThree] = static_cast<uint32_t>((m >> (kThree * kLimbBits)) & kLimbMask);
    return r;
}
inline bool is_odd(i128 a) {
    return (a & kOne) != 0;
}
#endif

} // namespace fdl::detail::bi

#endif // FDL_BIGINT_INTERNAL_H
