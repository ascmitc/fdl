// SPDX-FileCopyrightText: 2024-present American Society Of Cinematographers
// SPDX-License-Identifier: Apache-2.0
// Unit tests for the exact rational arithmetic behind the template geometry pipeline (fdl_bigint.h and
// fdl_exact_geometry.h).
#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "fdl/fdl_core.h"
#include "fdl_exact_geometry.h"

namespace bi = fdl::detail::bi;
namespace xg = fdl::detail::xg;
using bi::I256;

namespace {

I256 from_decimal(std::string const& s) {
    bool const negative = !s.empty() && s[0] == '-';
    I256 r = bi::from_i64(static_cast<I256 const*>(nullptr), 0);
    I256 const ten = bi::from_i64(static_cast<I256 const*>(nullptr), 10);
    for (char const ch : s) {
        if (ch < '0' || ch > '9') {
            continue;
        }
        I256 t;
        bi::mul_ov(r, ten, &t);
        bi::add_ov(t, bi::from_i64(static_cast<I256 const*>(nullptr), ch - '0'), &r);
    }
    return negative ? bi::negate(r) : r;
}

std::string to_decimal(I256 v) {
    if (bi::is_zero(v)) {
        return "0";
    }
    bool const negative = bi::is_neg(v);
    v = bi::absolute(v);
    I256 const ten = bi::from_i64(static_cast<I256 const*>(nullptr), 10);
    std::string digits;
    while (!bi::is_zero(v)) {
        I256 q;
        I256 r;
        bi::divmod_trunc(v, ten, &q, &r);
        digits.insert(digits.begin(), static_cast<char>('0' + r.mag.w[0]));
        v = q;
    }
    return negative ? "-" + digits : digits;
}

} // namespace

TEST_CASE("I256 arithmetic matches known values", "[exact][bigint]") {
    I256 const a = from_decimal("123456789012345678901234567890123456789");
    I256 const b = from_decimal("987654321098765432109876543210");
    I256 p;
    REQUIRE_FALSE(bi::mul_ov(a, b, &p));
    REQUIRE(to_decimal(p) == "121932631137021795226185032733744855963362292333223746380111126352690");

    I256 q;
    I256 r;
    bi::divmod_trunc(p, b, &q, &r);
    REQUIRE(to_decimal(q) == "123456789012345678901234567890123456789");
    REQUIRE(bi::is_zero(r));

    bi::divmod_trunc(from_decimal("-1000000000000000000000000000007"), from_decimal("1000000007"), &q, &r);
    REQUIRE(to_decimal(q) == "-999999993000000048999");
    REQUIRE(to_decimal(r) == "-999657014");

    REQUIRE(
        to_decimal(bi::gcd_of(from_decimal("1000000000000000000000000000000"), from_decimal("6000000000"))) ==
        "2000000000");

    I256 s;
    REQUIRE_FALSE(bi::add_ov(from_decimal("-5"), from_decimal("3"), &s));
    REQUIRE(to_decimal(s) == "-2");
    REQUIRE(bi::compare_i(from_decimal("-5"), from_decimal("3")) < 0);
    REQUIRE(bi::compare_i(from_decimal("7"), from_decimal("7")) == 0);
}

TEST_CASE("I256 detects overflow", "[exact][bigint]") {
    I256 const two127 = from_decimal("170141183460469231731687303715884105728");
    I256 const two128 = from_decimal("340282366920938463463374607431768211456");
    I256 out;
    REQUIRE_FALSE(bi::mul_ov(two127, two128, &out)); // 2^255 still fits in 256 bits
    I256 doubled;
    REQUIRE(bi::mul_ov(out, from_decimal("2"), &doubled)); // 2^256 does not
}

#if defined(__SIZEOF_INT128__)
TEST_CASE("I256 agrees with __int128 on random operands", "[exact][bigint]") {
    uint64_t state = 0x9E3779B97F4A7C15ULL;
    auto next = [&state]() {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return state;
    };
    for (int i = 0; i < 200; ++i) {
        auto const x = static_cast<__int128>(next() >> 3) * (next() % 1000 + 1);
        auto const y = static_cast<__int128>(next() >> 5) + 1;
        auto big = [](__int128 v) {
            bool const neg = v < 0;
            auto m = static_cast<unsigned __int128>(neg ? -v : v);
            I256 r;
            r.mag.w[0] = static_cast<uint32_t>(m);
            r.mag.w[1] = static_cast<uint32_t>(m >> 32);
            r.mag.w[2] = static_cast<uint32_t>(m >> 64);
            r.mag.w[3] = static_cast<uint32_t>(m >> 96);
            r.neg = neg;
            return r;
        };
        I256 q;
        I256 r;
        bi::divmod_trunc(big(x), big(y), &q, &r);
        REQUIRE(bi::compare_i(q, big(x / y)) == 0);
        REQUIRE(bi::compare_i(r, big(x % y)) == 0);
        REQUIRE(bi::compare_i(bi::gcd_of(big(x), big(y)), big(bi::gcd_of(x, y))) == 0);
        I256 p;
        __int128 expected = 0;
        if (!__builtin_mul_overflow(x, y, &expected)) {
            REQUIRE_FALSE(bi::mul_ov(big(x), big(y), &p));
            REQUIRE(bi::compare_i(p, big(expected)) == 0);
        }
    }
}
#endif

namespace {

template<class I> void check_from_to_double() {
    xg::Ctx c;
    std::vector<double> const values = {
        1.65,
        0.9090909090909091,
        1920.0000000000002,
        959.9999999999999,
        4265.814185814186,
        212.9999999999998,
        2194.285714285714,
        1e-7,
        123456.789,
        -0.25,
        3840.0,
        6.5e12,
        1.0 / 3.0,
        1e-30,
    };
    for (double const v : values) {
        auto const q = xg::from_double<I>(c, v);
        REQUIRE(q.ok);
        REQUIRE(xg::to_double(c, q) == v);
    }
    REQUIRE(c.ok);
}

} // namespace

TEST_CASE("from_double reads the shortest decimal and to_double returns the same double", "[exact]") {
#if defined(__SIZEOF_INT128__)
    check_from_to_double<__int128>();
#endif
    check_from_to_double<I256>();

    xg::Ctx c;
    auto const q = xg::from_double<I256>(c, 1.65);
    REQUIRE(bi::compare_i(q.n, from_decimal("33")) == 0);
    REQUIRE(bi::compare_i(q.d, from_decimal("20")) == 0);

    xg::Ctx bad;
    REQUIRE_FALSE(xg::from_double<I256>(bad, std::numeric_limits<double>::infinity()).ok);
    REQUIRE_FALSE(bad.ok);
}

TEST_CASE("to_double is correctly rounded (half to even) for large numerators and denominators", "[exact]") {
    struct Vec {
        char const* n;
        char const* d;
        double expected;
    };
    Vec const vectors[] = {
        {"9007199254740993", "1", 0x1.0000000000000p+53},
        {"9007199254740995", "1", 0x1.0000000000002p+53},
        {"9007199254740997", "1", 0x1.0000000000002p+53},
        {"1", "3", 0x1.5555555555555p-2},
        {"2", "3", 0x1.5555555555555p-1},
        {"1000000000000000000000000000000", "3", 0x1.0d43b7bc05df1p+98},
        {"300000000000000000001", "10000000000000000000000007", 0x1.f75104d551d69p-16},
        {"1267650600228229401496703205377", "1180591620717411303421", 0x1.0000000000000p+30},
        {"1", "1237940039285380274899124225", 0x1.0000000000000p-90},
        {"-10000000000000000000000000", "7", -0x1.2e8303276de5cp+80},
        {"123456789012345678901234567", "1000000007", 0x1.b69b4b72ae57cp+56},
        {"1329227995784915946690783355118551041", "1152921504606846976", 0x1.0000000000000p+60},
        {"524810450344328105059256377126073400", "742026323668635606410750824491", 0x1.595853dc083b3p+19},
        {"285382813021594184895969418278667381", "509725926019754320960493015256", 0x1.116060a3c9bbbp+19},
        {"732467380301574847790679763687181199", "778563437082166638027914431014", 0x1.cb5f2e545b587p+19},
        {"838245623627619363388108620655066147", "75085238250463423811931043509", 0x1.54b220d0c8f8dp+23},
        {"65915485795257964279080649027028175", "637515960276077562819339344588", 0x1.93e2407d5c947p+16},
        {"557131352551243387252225922438829771", "722385924883736859297214228132", 0x1.7894ba88cc561p+19},
    };
    xg::Ctx c;
    for (auto const& v : vectors) {
        xg::QT<I256> const q = xg::q_from_ints(from_decimal(v.n), from_decimal(v.d));
        INFO(v.n << " / " << v.d);
        REQUIRE(xg::to_double(c, xg::q_reduce(q)) == v.expected);
    }
    REQUIRE(c.ok);
}

TEST_CASE("exact scale: 1920 * 1.65 * 2 / (1920 * 1.65) is exactly 2", "[exact]") {
    xg::Ctx c;
    using Q = xg::QT<I256>;
    Q const w = xg::from_double<I256>(c, 1920.0);
    Q const squeeze = xg::from_double<I256>(c, 1.65);
    Q const fit = xg::mul(c, w, squeeze);
    Q const scaled = xg::div(c, xg::mul(c, xg::mul(c, w, squeeze), xg::from_double<I256>(c, 3840.0)), fit);
    REQUIRE(c.ok);
    REQUIRE(xg::to_double(c, scaled) == 3840.0);
}

TEST_CASE("comparison reports overflow instead of treating the values as equal", "[exact]") {
#if defined(__SIZEOF_INT128__)
    xg::Ctx c;
    using Q = xg::QT<__int128>;
    __int128 const huge = static_cast<__int128>(1) << 100;
    __int128 const den = static_cast<__int128>(1) << 40;
    Q const narrow_a = xg::q_from_ints(huge, den + 1);
    Q const narrow_b = xg::q_from_ints(huge + 1, den + 3);
    xg::cmp(c, narrow_a, narrow_b);
    REQUIRE_FALSE(c.ok); // the cross-multiplication needs more than 128 bits
#endif
    xg::Ctx wide;
    using QW = xg::QT<I256>;
    QW const wide_a = xg::q_from_ints(from_decimal("1267650600228229401496703205376"), from_decimal("1099511627777"));
    QW const wide_b = xg::q_from_ints(from_decimal("1267650600228229401496703205377"), from_decimal("1099511627779"));
    REQUIRE(xg::cmp(wide, wide_a, wide_b) > 0);
    REQUIRE(wide.ok);
}

TEST_CASE("exact rounding matches fdl_round on exactly representable values", "[exact]") {
    double const values[] = {
        0.0, 0.25, 0.5, 1.5, 2.5, 3.5, 4.5, 2.4375, 2.5625, 1919.5, 1920.5, 1921.5, -0.5, -1.5, -2.5};
    fdl_rounding_even_t const evens[] = {FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_EVEN_EVEN};
    fdl_rounding_mode_t const modes[] = {FDL_ROUNDING_MODE_UP, FDL_ROUNDING_MODE_DOWN, FDL_ROUNDING_MODE_ROUND};
    xg::Ctx c;
    for (double const v : values) {
        for (auto const even : evens) {
            for (auto const mode : modes) {
                INFO("value " << v << " even " << even << " mode " << mode);
                auto const exact = xg::round_q(c, xg::from_double<I256>(c, v), even, mode);
                REQUIRE(to_decimal(exact) == std::to_string(fdl_round(v, even, mode)));
            }
        }
    }
    REQUIRE(c.ok);
}

TEST_CASE("fdl_round is plain spec rounding and does not snap its input", "[exact]") {
    REQUIRE(fdl_round(3840.0000000000005, FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_UP) == 3841);
    REQUIRE(fdl_round(3839.9999999999995, FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_DOWN) == 3839);
}
