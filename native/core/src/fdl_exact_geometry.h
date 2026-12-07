// SPDX-FileCopyrightText: 2024-present American Society Of Cinematographers
// SPDX-License-Identifier: Apache-2.0
/**
 * @file fdl_exact_geometry.h
 * @brief The template geometry pipeline (phases 4-9c) in exact rational arithmetic.
 *
 * Every value is a rational QT<I> (numerator / denominator over integer type I) from the moment the source geometry
 * is read until it is written, and is converted to double exactly once, correctly rounded.  I is __int128 first and
 * bi::I256 if that overflows.  If a calculation overflows I or sees a non-finite value, `Ctx::ok` turns false and the
 * caller tries the wider type, and finally the double pipeline.
 *
 * A double is read as the shortest decimal that round-trips to it (1.65 -> 33/20).  There is no tolerance anywhere:
 * every decision (compare, floor, ceil, round) is taken on the exact value of the stored decimals.
 */
#ifndef FDL_EXACT_GEOMETRY_INTERNAL_H
#define FDL_EXACT_GEOMETRY_INTERNAL_H

#include "fdl/fdl_core.h"

#include "fdl_bigint.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace fdl::detail::xg {

using fdl::detail::bi::I256;
using fdl::detail::bi::kLimbBits;
using fdl::detail::bi::kLimbs;
using fdl::detail::bi::U256;

using fdl::detail::bi::kOne;
using fdl::detail::bi::kOneU;
using fdl::detail::bi::kTwo;

inline constexpr int kDecimalBase = 10;
inline constexpr int kMaxDoubleDigits = 17; // significant digits that always round-trip a double
inline constexpr int kParseBufferSize = 64;
inline constexpr int kMaxShiftUp = 30;     // largest power of ten multiplied into a numerator
inline constexpr int kMaxShiftDown = -60;  // smallest power of ten used as a denominator
inline constexpr int kMantissaWindow = 64; // quotient bits generated before rounding to a double
inline constexpr int kDoubleMantissaBits = 53;

struct Ctx {
    bool ok = true;
};

template<class I> struct QT {
    I n{};
    I d{};
    bool ok = false;
};

template<class I> inline I int_of(int64_t v) {
    I const* tag = nullptr;
    return fdl::detail::bi::from_i64(tag, v);
}

template<class I> inline QT<I> q_from_int(int64_t v) {
    QT<I> q;
    q.n = int_of<I>(v);
    q.d = int_of<I>(kOne);
    q.ok = true;
    return q;
}

template<class I> inline QT<I> q_from_ints(I n, I d) {
    QT<I> q;
    q.n = n;
    q.d = d;
    q.ok = true;
    return q;
}

template<class I> inline QT<I> q_zero() {
    return q_from_int<I>(0);
}

template<class I> inline QT<I> q_half() {
    QT<I> q;
    q.n = int_of<I>(kOne);
    q.d = int_of<I>(kTwo);
    q.ok = true;
    return q;
}

template<class I> inline QT<I> q_invalid(Ctx& c) {
    c.ok = false;
    return QT<I>{};
}

/// Exact integer division (a is a multiple of g).
template<class I> inline I div_exact(I const& a, I const& g) {
    I q{};
    I r{};
    fdl::detail::bi::divmod_trunc(a, g, &q, &r);
    return q;
}

/// Reduce to lowest terms with a positive denominator.
template<class I> inline QT<I> q_reduce(QT<I> q) {
    using namespace fdl::detail::bi;
    I const g = gcd_of(q.n, q.d);
    if (compare_i(g, int_of<I>(kOne)) > 0) {
        q.n = div_exact(q.n, g);
        q.d = div_exact(q.d, g);
    }
    if (is_neg(q.d)) {
        q.n = negate(q.n);
        q.d = negate(q.d);
    }
    return q;
}

template<class I> inline QT<I> mul(Ctx& c, QT<I> const& a, QT<I> const& b) {
    using namespace fdl::detail::bi;
    if (!a.ok || !b.ok) {
        return q_invalid<I>(c);
    }
    I const g1 = gcd_of(a.n, b.d);
    I const g2 = gcd_of(b.n, a.d);
    I const one = int_of<I>(1);
    I const an = compare_i(g1, one) > 0 ? div_exact(a.n, g1) : a.n;
    I const bd = compare_i(g1, one) > 0 ? div_exact(b.d, g1) : b.d;
    I const bn = compare_i(g2, one) > 0 ? div_exact(b.n, g2) : b.n;
    I const ad = compare_i(g2, one) > 0 ? div_exact(a.d, g2) : a.d;
    I n{};
    I d{};
    if (mul_ov(an, bn, &n) || mul_ov(ad, bd, &d)) {
        return q_invalid<I>(c);
    }
    return q_from_ints(n, d);
}

template<class I> inline QT<I> neg(Ctx& c, QT<I> const& a) {
    if (!a.ok) {
        return q_invalid<I>(c);
    }
    QT<I> r = a;
    r.n = fdl::detail::bi::negate(a.n);
    return r;
}

template<class I> inline QT<I> div(Ctx& c, QT<I> const& a, QT<I> const& b) {
    using namespace fdl::detail::bi;
    if (!a.ok || !b.ok || is_zero(b.n)) {
        return q_invalid<I>(c);
    }
    QT<I> inv;
    inv.n = b.d;
    inv.d = b.n;
    inv.ok = true;
    if (is_neg(inv.d)) {
        inv.n = negate(inv.n);
        inv.d = negate(inv.d);
    }
    return mul(c, a, inv);
}

template<class I> inline QT<I> add(Ctx& c, QT<I> const& a, QT<I> const& b) {
    using namespace fdl::detail::bi;
    if (!a.ok || !b.ok) {
        return q_invalid<I>(c);
    }
    I const g = gcd_of(a.d, b.d);
    I const da = div_exact(a.d, g);
    I const db = div_exact(b.d, g);
    I t1{};
    I t2{};
    I n{};
    I d{};
    if (mul_ov(a.n, db, &t1) || mul_ov(b.n, da, &t2) || add_ov(t1, t2, &n) || mul_ov(da, b.d, &d)) {
        return q_invalid<I>(c);
    }
    return q_reduce(q_from_ints(n, d));
}

template<class I> inline QT<I> sub(Ctx& c, QT<I> const& a, QT<I> const& b) {
    return add(c, a, neg(c, b));
}

/// Exact comparison; marks the context failed (and returns 0) if the cross-multiplication overflows.
template<class I> inline int cmp(Ctx& c, QT<I> const& a, QT<I> const& b) {
    using namespace fdl::detail::bi;
    if (!a.ok || !b.ok) {
        c.ok = false;
        return 0;
    }
    I lhs{};
    I rhs{};
    if (mul_ov(a.n, b.d, &lhs) || mul_ov(b.n, a.d, &rhs)) {
        c.ok = false;
        return 0;
    }
    return compare_i(lhs, rhs);
}

template<class I> inline bool q_is_zero(QT<I> const& a) {
    return fdl::detail::bi::is_zero(a.n);
}

template<class I> inline QT<I> qmin(Ctx& c, QT<I> const& a, QT<I> const& b) {
    return cmp(c, a, b) <= 0 ? a : b;
}

template<class I> inline QT<I> qmax(Ctx& c, QT<I> const& a, QT<I> const& b) {
    return cmp(c, a, b) >= 0 ? a : b;
}

/// floor(a)
template<class I> inline I floor_i(QT<I> const& a) {
    using namespace fdl::detail::bi;
    I q{};
    I r{};
    divmod_trunc(a.n, a.d, &q, &r);
    if (!is_zero(r) && is_neg(a.n)) {
        I out{};
        add_ov(q, int_of<I>(-kOne), &out);
        return out;
    }
    return q;
}

template<class I> inline I ceil_i(QT<I> const& a) {
    using namespace fdl::detail::bi;
    I q{};
    I r{};
    divmod_trunc(a.n, a.d, &q, &r);
    if (!is_zero(r) && !is_neg(a.n)) {
        I out{};
        add_ov(q, int_of<I>(kOne), &out);
        return out;
    }
    return q;
}

template<class I> inline QT<I> q_of(I v) {
    return q_from_ints(v, int_of<I>(kOne));
}

template<class I> inline QT<I> abs_q(QT<I> a) {
    a.n = fdl::detail::bi::absolute(a.n);
    return a;
}

/// Half-to-even rounding of a non-negative value.
template<class I> inline I bankers_i(Ctx& c, QT<I> const& a) {
    using namespace fdl::detail::bi;
    I const fl = floor_i(a);
    QT<I> const frac = sub(c, a, q_of(fl));
    int const k = cmp(c, frac, q_half<I>());
    if (k < 0) {
        return fl;
    }
    I out{};
    if (k > 0 || fdl::detail::bi::is_odd(fl)) {
        add_ov(fl, int_of<I>(kOne), &out);
        return out;
    }
    return fl;
}

/// Port of fdl_round() on an exact value.
template<class I> inline I round_q(Ctx& c, QT<I> const& value, fdl_rounding_even_t even, fdl_rounding_mode_t mode) {
    using namespace fdl::detail::bi;
    bool const negative = is_neg(value.n);
    QT<I> const v = abs_q(value);
    I r{};
    if (mode == FDL_ROUNDING_MODE_UP) {
        r = ceil_i(v);
    } else if (mode == FDL_ROUNDING_MODE_DOWN) {
        r = floor_i(v);
    } else {
        r = bankers_i(c, v);
    }
    I const one = int_of<I>(1);
    if (even == FDL_ROUNDING_EVEN_EVEN) {
        if (mode == FDL_ROUNDING_MODE_UP) {
            if (fdl::detail::bi::is_odd(r)) {
                add_ov(r, one, &r);
            }
        } else if (mode == FDL_ROUNDING_MODE_DOWN) {
            if (fdl::detail::bi::is_odd(r)) {
                add_ov(r, negate(one), &r);
            }
        } else if (fdl::detail::bi::is_odd(r)) {
            I up{};
            I down{};
            add_ov(r, one, &up);
            add_ov(r, negate(one), &down);
            QT<I> const du = abs_q(sub(c, q_of(up), v));
            QT<I> const dd = abs_q(sub(c, q_of(down), v));
            r = (cmp(c, du, dd) <= 0) ? up : down;
        }
    }
    return negative ? negate(r) : r;
}

/// Read a double as the shortest decimal that round-trips to it (1.65 -> 33/20).
template<class I> inline QT<I> from_double(Ctx& c, double x) {
    using namespace fdl::detail::bi;
    if (!std::isfinite(x)) {
        return q_invalid<I>(c);
    }
    if (x == 0.0) {
        return q_zero<I>();
    }
    char buf[kParseBufferSize];
    for (int prec = 0; prec < kMaxDoubleDigits; ++prec) {
        std::snprintf(buf, sizeof buf, "%.*e", prec, x);
        if (std::strtod(buf, nullptr) == x) {
            break;
        }
    }
    char const* p = buf;
    bool negative = false;
    if (*p == '-') {
        negative = true;
        ++p;
    }
    int64_t digits = 0;
    int ndig = 0;
    while (*p != 'e' && *p != '\0') {
        if (*p >= '0' && *p <= '9') {
            digits = (digits * kDecimalBase) + (*p - '0');
            ++ndig;
        }
        ++p;
    }
    int const exp10 = (*p == 'e') ? std::atoi(p + 1) : 0;
    int const shift = exp10 - (ndig - 1);
    if (shift > kMaxShiftUp || shift < kMaxShiftDown) {
        return q_invalid<I>(c);
    }
    I pow10 = int_of<I>(kOne);
    I const ten = int_of<I>(10);
    for (int i = 0; i < (shift < 0 ? -shift : shift); ++i) {
        if (mul_ov(pow10, ten, &pow10)) {
            return q_invalid<I>(c);
        }
    }
    I n = int_of<I>(negative ? -digits : digits);
    I d = int_of<I>(kOne);
    if (shift >= 0) {
        if (mul_ov(n, pow10, &n)) {
            return q_invalid<I>(c);
        }
    } else {
        d = pow10;
    }
    return q_reduce(q_from_ints(n, d));
}

/**
 * @brief Correctly rounded (round-half-even) conversion of an exact rational to the nearest double.
 *
 * Both operands below 2^53: one IEEE division of two exact operands is already correctly rounded.  Otherwise the
 * quotient is generated bit by bit with a sticky bit.
 */
template<class I> inline double to_double(Ctx& c, QT<I> const& q) {
    using namespace fdl::detail::bi;
    if (!q.ok) {
        c.ok = false;
        return 0.0;
    }
    if (is_zero(q.n)) {
        return 0.0;
    }
    bool const negative = is_neg(q.n);
    U256 const N = magnitude(q.n);
    U256 const D = magnitude(q.d);
    constexpr uint64_t kTwo53 = static_cast<uint64_t>(1) << 53;
    auto low64 = [](U256 const& u) { return (static_cast<uint64_t>(u.w[kOne]) << kLimbBits) | u.w[0]; };
    auto fits53 = [&](U256 const& u) {
        for (int i = kTwo; i < kLimbs; ++i) {
            if (u.w[i] != 0) {
                return false;
            }
        }
        return low64(u) < kTwo53;
    };
    if (fits53(N) && fits53(D)) {
        double const r = static_cast<double>(low64(N)) / static_cast<double>(low64(D));
        return negative ? -r : r;
    }
    U256 ip;
    U256 rem;
    u_divmod(N, D, &ip, &rem);
    uint64_t mant = 0;
    int nbits = 0;
    int exp2 = 0;
    bool sticky = false;
    int const len = u_bitlen(ip);
    if (len > 0) {
        if (len > kMantissaWindow) {
            int const drop = len - kMantissaWindow;
            for (int i = len - kOne; i >= drop; --i) {
                mant = (mant << kOne) | (u_bit(ip, i) ? kOneU : 0U);
            }
            for (int i = 0; i < drop; ++i) {
                sticky = sticky || u_bit(ip, i);
            }
            sticky = sticky || !u_is_zero(rem);
            exp2 = drop;
            nbits = kMantissaWindow;
            rem = U256{};
        } else {
            for (int i = len - kOne; i >= 0; --i) {
                mant = (mant << kOne) | (u_bit(ip, i) ? kOneU : 0U);
            }
            nbits = len;
        }
    }
    while (nbits < kMantissaWindow && !u_is_zero(rem)) {
        bool carry = false;
        rem = u_shl1(rem, 0, &carry);
        unsigned bit = 0;
        if (carry || u_cmp(rem, D) >= 0) {
            rem = u_sub(rem, D);
            bit = kOneU;
        }
        mant = (mant << kOne) | bit;
        --exp2;
        if (mant != 0) {
            ++nbits;
        }
    }
    sticky = sticky || !u_is_zero(rem);
    if (nbits > kDoubleMantissaBits) {
        int const drop = nbits - 53;
        uint64_t const low = mant & ((static_cast<uint64_t>(1) << drop) - 1);
        uint64_t const halfv = static_cast<uint64_t>(1) << (drop - 1);
        mant >>= drop;
        exp2 += drop;
        if (low > halfv || (low == halfv && (sticky || ((mant & kOneU) != 0)))) {
            ++mant;
        }
    }
    double const r = std::ldexp(static_cast<double>(mant), exp2);
    return negative ? -r : r;
}

// ---------------------------------------------------------------------------
// Exact geometry
// ---------------------------------------------------------------------------

template<class I> struct QDims {
    QT<I> w;
    QT<I> h;
};
template<class I> struct QPt {
    QT<I> x;
    QT<I> y;
};

template<class I> struct QGeom {
    QDims<I> canvas, eff, prot, fram;
    QPt<I> eff_a, prot_a, fram_a;
};

template<class I> inline QDims<I> q_dims(Ctx& c, fdl_dimensions_f64_t d) {
    return {from_double<I>(c, d.width), from_double<I>(c, d.height)};
}
template<class I> inline QPt<I> q_pt(Ctx& c, fdl_point_f64_t p) {
    return {from_double<I>(c, p.x), from_double<I>(c, p.y)};
}

template<class I> inline QGeom<I> q_geom(Ctx& c, fdl_geometry_t const& g) {
    return {
        q_dims<I>(c, g.canvas_dims),
        q_dims<I>(c, g.effective_dims),
        q_dims<I>(c, g.protection_dims),
        q_dims<I>(c, g.framing_dims),
        q_pt<I>(c, g.effective_anchor),
        q_pt<I>(c, g.protection_anchor),
        q_pt<I>(c, g.framing_anchor)};
}

template<class I> inline bool dims_zero(QDims<I> const& d) {
    return q_is_zero(d.w) && q_is_zero(d.h);
}

template<class I> inline QPt<I> pt_sub_clamp0(Ctx& c, QPt<I> const& p, QPt<I> const& off) {
    return {qmax(c, sub(c, p.x, off.x), q_zero<I>()), qmax(c, sub(c, p.y, off.y), q_zero<I>())};
}

/// geometry_fill_hierarchy_gaps, exact.
template<class I> inline QGeom<I> fill_gaps(Ctx& c, QGeom<I> g, QPt<I> const& anchor_offset) {
    QDims<I> ref_dims;
    QPt<I> ref_anchor;
    if (!dims_zero(g.canvas)) {
        ref_dims = g.canvas;
        ref_anchor = {q_zero<I>(), q_zero<I>()};
    } else if (!dims_zero(g.eff)) {
        ref_dims = g.eff;
        ref_anchor = g.eff_a;
    } else if (!dims_zero(g.prot)) {
        ref_dims = g.prot;
        ref_anchor = g.prot_a;
    } else {
        ref_dims = g.fram;
        ref_anchor = g.fram_a;
    }
    if (dims_zero(g.canvas)) {
        g.canvas = ref_dims;
    }
    if (dims_zero(g.eff)) {
        g.eff = ref_dims;
        g.eff_a = ref_anchor;
    }
    g.eff_a = pt_sub_clamp0(c, g.eff_a, anchor_offset);
    g.prot_a = pt_sub_clamp0(c, g.prot_a, anchor_offset);
    g.fram_a = pt_sub_clamp0(c, g.fram_a, anchor_offset);
    return g;
}

/// Dimensions and anchor of a layer by geometry path.
template<class I> inline void layer(QGeom<I> const& g, fdl_geometry_path_t path, QDims<I>* d, QPt<I>* a) {
    switch (path) {
    case FDL_GEOMETRY_PATH_CANVAS_EFFECTIVE_DIMENSIONS:
        *d = g.eff;
        *a = g.eff_a;
        break;
    case FDL_GEOMETRY_PATH_FRAMING_PROTECTION_DIMENSIONS:
        *d = g.prot;
        *a = g.prot_a;
        break;
    case FDL_GEOMETRY_PATH_FRAMING_DIMENSIONS:
        *d = g.fram;
        *a = g.fram_a;
        break;
    default:
        *d = g.canvas;
        *a = {q_zero<I>(), q_zero<I>()};
        break;
    }
}

/// fdl_alignment_shift, exact.
template<class I>
inline QT<I> alignment_shift(
    Ctx& c,
    QT<I> const& fit_size,
    QT<I> const& fit_anchor,
    QT<I> const& output_size,
    QT<I> const& canvas_size,
    QT<I> const& target_size,
    bool is_center,
    QT<I> const& align_factor,
    bool pad_to_max) {
    QT<I> const overflow = sub(c, canvas_size, output_size);
    if (q_is_zero(overflow) && !pad_to_max) {
        return q_zero<I>();
    }
    bool const center_target = pad_to_max || is_center;
    QT<I> const target_offset = center_target ? mul(c, sub(c, output_size, target_size), q_half<I>()) : q_zero<I>();
    QT<I> const gap = sub(c, target_size, fit_size);
    QT<I> const alignment_offset = mul(c, gap, align_factor);
    QT<I> shift = sub(c, add(c, target_offset, alignment_offset), fit_anchor);
    if (!pad_to_max && cmp(c, overflow, q_zero<I>()) > 0) {
        shift = qmax(c, qmin(c, shift, q_zero<I>()), neg(c, overflow));
    }
    return shift;
}

/// geometry_crop's crop_dim, exact.
template<class I>
inline QDims<I> crop_dim(Ctx& c, QDims<I> const& d, QPt<I> const& theo, QPt<I> const& clamped, QDims<I> const& canvas) {
    if (dims_zero(d)) {
        return d;
    }
    QT<I> const clip_left = qmax(c, q_zero<I>(), neg(c, theo.x));
    QT<I> const clip_top = qmax(c, q_zero<I>(), neg(c, theo.y));
    QT<I> vw = sub(c, d.w, clip_left);
    QT<I> vh = sub(c, d.h, clip_top);
    vw = qmin(c, vw, sub(c, canvas.w, clamped.x));
    vh = qmin(c, vh, sub(c, canvas.h, clamped.y));
    return {qmax(c, q_zero<I>(), vw), qmax(c, q_zero<I>(), vh)};
}

template<class I> inline QDims<I> clamp_dims(Ctx& c, QDims<I> const& d, QDims<I> const& bound) {
    return {qmin(c, d.w, bound.w), qmin(c, d.h, bound.h)};
}

template<class I> inline QT<I> clamp_range(Ctx& c, QT<I> const& a, QT<I> const& lo, QT<I> const& hi) {
    if (cmp(c, a, lo) < 0) {
        return lo;
    }
    if (cmp(c, a, hi) > 0) {
        return hi;
    }
    return a;
}

/// geometry_round, exact: integer decisions (round, ceil) are taken on the exact values, with no tolerance.
template<class I> inline QGeom<I> geometry_round(Ctx& c, QGeom<I> g, fdl_round_strategy_t strategy) {
    QDims<I> const float_canvas = g.canvas;
    QDims<I> const float_eff = g.eff;
    g.canvas = {
        q_of(round_q(c, float_canvas.w, strategy.even, strategy.mode)),
        q_of(round_q(c, float_canvas.h, strategy.even, strategy.mode))};

    QT<I> const canvas_dw = sub(c, g.canvas.w, float_canvas.w);
    QT<I> const canvas_dh = sub(c, g.canvas.h, float_canvas.h);
    QT<I> const hdw = mul(c, canvas_dw, q_half<I>());
    QT<I> const hdh = mul(c, canvas_dh, q_half<I>());
    g.eff_a = {add(c, g.eff_a.x, hdw), add(c, g.eff_a.y, hdh)};
    g.prot_a = {add(c, g.prot_a.x, hdw), add(c, g.prot_a.y, hdh)};
    g.fram_a = {add(c, g.fram_a.x, hdw), add(c, g.fram_a.y, hdh)};

    QT<I> const eff_cw = q_of(ceil_i(float_eff.w));
    QT<I> const eff_ch = q_of(ceil_i(float_eff.h));
    QT<I> const eff_ceil_dw = sub(c, eff_cw, float_eff.w);
    QT<I> const eff_ceil_dh = sub(c, eff_ch, float_eff.h);
    g.eff_a = {
        sub(c, g.eff_a.x, mul(c, eff_ceil_dw, q_half<I>())), sub(c, g.eff_a.y, mul(c, eff_ceil_dh, q_half<I>()))};

    g.eff = {qmin(c, eff_cw, g.canvas.w), qmin(c, eff_ch, g.canvas.h)};

    QT<I> const zero = q_zero<I>();
    QT<I> const eff_max_ax = qmax(c, zero, sub(c, g.canvas.w, g.eff.w));
    QT<I> const eff_max_ay = qmax(c, zero, sub(c, g.canvas.h, g.eff.h));
    g.eff_a = {clamp_range(c, g.eff_a.x, zero, eff_max_ax), clamp_range(c, g.eff_a.y, zero, eff_max_ay)};
    g.prot_a = {clamp_range(c, g.prot_a.x, zero, g.canvas.w), clamp_range(c, g.prot_a.y, zero, g.canvas.h)};
    g.fram_a = {clamp_range(c, g.fram_a.x, zero, g.canvas.w), clamp_range(c, g.fram_a.y, zero, g.canvas.h)};

    g.prot = {qmin(c, g.prot.w, sub(c, g.canvas.w, g.prot_a.x)), qmin(c, g.prot.h, sub(c, g.canvas.h, g.prot_a.y))};
    g.fram = {qmin(c, g.fram.w, sub(c, g.canvas.w, g.fram_a.x)), qmin(c, g.fram.h, sub(c, g.canvas.h, g.fram_a.y))};

    g.prot = {qmin(c, g.prot.w, g.eff.w), qmin(c, g.prot.h, g.eff.h)};
    g.fram = {qmin(c, g.fram.w, g.eff.w), qmin(c, g.fram.h, g.eff.h)};
    return g;
}

template<class I> inline fdl_dimensions_f64_t out_dims(Ctx& c, QDims<I> const& d) {
    return {to_double(c, d.w), to_double(c, d.h)};
}
template<class I> inline fdl_point_f64_t out_pt(Ctx& c, QPt<I> const& p) {
    return {to_double(c, p.x), to_double(c, p.y)};
}

} // namespace fdl::detail::xg

#endif // FDL_EXACT_GEOMETRY_INTERNAL_H
