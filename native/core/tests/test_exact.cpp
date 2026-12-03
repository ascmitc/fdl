// SPDX-FileCopyrightText: 2024-present American Society Of Cinematographers
// SPDX-License-Identifier: Apache-2.0
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <limits>

#include "fdl/fdl_core.h"
#include "fdl_exact.h"

using fdl::detail::compare;
using fdl::detail::i128;
using fdl::detail::Q;
using fdl::detail::snap_to_int;

TEST_CASE("Q::from_double reads the shortest decimal", "[exact]") {
    Q const q = Q::from_double(1.65);
    REQUIRE(q.ok);
    REQUIRE(q.n == 33);
    REQUIRE(q.d == 20);

    Q const w = Q::from_double(3840.0);
    REQUIRE(w.ok);
    REQUIRE(w.n == 3840);
    REQUIRE(w.d == 1);

    Q const neg = Q::from_double(-0.25);
    REQUIRE(neg.n == -1);
    REQUIRE(neg.d == 4);

    REQUIRE_FALSE(Q::from_double(std::numeric_limits<double>::infinity()).ok);
    REQUIRE_FALSE(Q::from_double(std::numeric_limits<double>::quiet_NaN()).ok);
}

TEST_CASE("Exact scale gives the intended integer where doubles give noise", "[exact]") {
    // 1920 * 1.65 * 2 / (1920 * 1.65) must be exactly 2, with no ceil() surprise.
    Q const w = Q::from_double(1920.0);
    Q const squeeze = Q::from_double(1.65);
    Q const target = Q::from_double(3840.0);
    Q const fit = w * squeeze;
    Q const scaled = (w * squeeze * target) / fit;
    REQUIRE(scaled.ok);
    REQUIRE(scaled.d == 1);
    REQUIRE(scaled.n == 3840);
}

TEST_CASE("compare is exact (cross-multiplied)", "[exact]") {
    Q const a = Q::from_double(0.1);
    Q const b = Q::from_double(0.1);
    REQUIRE(compare(a, b) == 0);
    REQUIRE(compare(Q::from_double(1.0), Q::from_double(1.0000001)) < 0);
    REQUIRE(compare(Q::from_double(2.0), Q::from_double(1.5)) > 0);
}

TEST_CASE("Overflow marks the result invalid", "[exact]") {
    Q big = Q::from_int(1);
    big.n = static_cast<i128>(1) << 100;
    Q const prod = big * big;
    REQUIRE_FALSE(prod.ok);
    REQUIRE_FALSE((Q::from_int(1) / Q::from_int(0)).ok);
}

TEST_CASE("snap_to_int snaps only within the tolerance", "[exact]") {
    REQUIRE(snap_to_int(1920.0000000000002) == 1920.0);
    REQUIRE(snap_to_int(1919.9999999999998) == 1920.0);
    REQUIRE(snap_to_int(-1920.0000000000002) == -1920.0);
    REQUIRE(snap_to_int(1920.00000005) == 1920.0);
    REQUIRE(snap_to_int(1920.0000002) == 1920.0000002);
    REQUIRE(snap_to_int(0.5) == 0.5);
    REQUIRE(std::isnan(snap_to_int(std::numeric_limits<double>::quiet_NaN())));
    REQUIRE(std::isinf(snap_to_int(std::numeric_limits<double>::infinity())));
}

TEST_CASE("fdl_round ignores float noise at the integer boundary", "[exact]") {
    REQUIRE(fdl_round(3840.0000000000005, FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_UP) == 3840);
    REQUIRE(fdl_round(3839.9999999999995, FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_DOWN) == 3840);
}
