// SPDX-FileCopyrightText: 2024-present American Society Of Cinematographers
// SPDX-License-Identifier: Apache-2.0
//
// Tests for integer-noise absorption: the internal absorb_integer_noise()
// helper and the places that do (geometry_round) and do not (fdl_round and
// friends) apply it.
#include <catch2/catch_test_macros.hpp>

#include "fdl/fdl_core.h"
#include "fdl_rounding.h" // internal, header-only helper; see tests/CMakeLists.txt include path

#include <cmath>
#include <limits>

using fdl::detail::absorb_integer_noise;

namespace {

double next_up(double v) {
    return std::nextafter(v, std::numeric_limits<double>::infinity());
}

double next_down(double v) {
    return std::nextafter(v, -std::numeric_limits<double>::infinity());
}

} // namespace

TEST_CASE("kIntegerNoiseTolerance is 1e-7 absolute", "[noise][helper]") {
    REQUIRE(fdl::constants::kIntegerNoiseTolerance == 1e-7);
}

TEST_CASE("absorb_integer_noise snaps float noise around an integer", "[noise][helper]") {
    for (bool half : {false, true}) {
        CAPTURE(half);
        REQUIRE(absorb_integer_noise(1920.0000000000002, half) == 1920.0);
        REQUIRE(absorb_integer_noise(1919.9999999999998, half) == 1920.0);
        REQUIRE(absorb_integer_noise(1920.0, half) == 1920.0);
        REQUIRE(absorb_integer_noise(next_up(1920.0), half) == 1920.0);
        REQUIRE(absorb_integer_noise(next_down(1920.0), half) == 1920.0);
    }
}

TEST_CASE("absorb_integer_noise tolerance boundary is 1e-7 exclusive", "[noise][helper]") {
    for (bool half : {false, true}) {
        CAPTURE(half);
        // Just inside the tolerance: snapped (|v - 1920| = 9.0e-8 < 1e-7).
        REQUIRE(absorb_integer_noise(1920.00000009, half) == 1920.0);
        REQUIRE(absorb_integer_noise(1919.99999991, half) == 1920.0);
        // Just outside the tolerance: unchanged (|v - 1920| = 1.0000008e-7 >= 1e-7).
        REQUIRE(absorb_integer_noise(1920.0000001, half) == 1920.0000001);
        REQUIRE(absorb_integer_noise(1919.9999999, half) == 1919.9999999);
        // Clearly fractional values are untouched.
        REQUIRE(absorb_integer_noise(1920.25, half) == 1920.25);
        REQUIRE(absorb_integer_noise(1920.001, half) == 1920.001);
    }
}

TEST_CASE("absorb_integer_noise handles negatives and zero", "[noise][helper]") {
    for (bool half : {false, true}) {
        CAPTURE(half);
        REQUIRE(absorb_integer_noise(-1920.0000000000002, half) == -1920.0);
        REQUIRE(absorb_integer_noise(-1919.9999999999998, half) == -1920.0);
        REQUIRE(absorb_integer_noise(-1920.00000009, half) == -1920.0);
        REQUIRE(absorb_integer_noise(-1920.0000001, half) == -1920.0000001);
        // Noise around zero snaps to +0.0, never -0.0.
        double const from_below = absorb_integer_noise(-1e-9, half);
        REQUIRE(from_below == 0.0);
        REQUIRE_FALSE(std::signbit(from_below));
        REQUIRE(absorb_integer_noise(1e-9, half) == 0.0);
        REQUIRE(absorb_integer_noise(0.0, half) == 0.0);
        REQUIRE_FALSE(std::signbit(absorb_integer_noise(-0.0, half)));
    }
}

TEST_CASE("absorb_integer_noise returns non-finite input unchanged", "[noise][helper]") {
    constexpr double kInf = std::numeric_limits<double>::infinity();
    for (bool half : {false, true}) {
        CAPTURE(half);
        REQUIRE(std::isnan(absorb_integer_noise(std::numeric_limits<double>::quiet_NaN(), half)));
        REQUIRE(absorb_integer_noise(kInf, half) == kInf);
        REQUIRE(absorb_integer_noise(-kInf, half) == -kInf);
    }
}

TEST_CASE("absorb_integer_noise snaps to the half lattice only when asked", "[noise][helper]") {
    // Integer-only: halves (and noise around them) are left alone.
    REQUIRE(absorb_integer_noise(1920.5, false) == 1920.5);
    REQUIRE(absorb_integer_noise(1920.5000000000002, false) == 1920.5000000000002);
    REQUIRE(absorb_integer_noise(1920.4999999999998, false) == 1920.4999999999998);

    // Half lattice: noise around n + 0.5 snaps to exactly n + 0.5.
    REQUIRE(absorb_integer_noise(1920.5, true) == 1920.5);
    REQUIRE(absorb_integer_noise(1920.5000000000002, true) == 1920.5);
    REQUIRE(absorb_integer_noise(1920.4999999999998, true) == 1920.5);
    REQUIRE(absorb_integer_noise(1920.50000009, true) == 1920.5);
    REQUIRE(absorb_integer_noise(1920.49999991, true) == 1920.5);
    // Outside the tolerance of the half: unchanged.
    REQUIRE(absorb_integer_noise(1920.5000001, true) == 1920.5000001);
    REQUIRE(absorb_integer_noise(1920.4999999, true) == 1920.4999999);

    // Negative halves.
    REQUIRE(absorb_integer_noise(-1920.5000000000002, true) == -1920.5);
    REQUIRE(absorb_integer_noise(-1920.4999999999998, true) == -1920.5);
    REQUIRE(absorb_integer_noise(-1920.5000000000002, false) == -1920.5000000000002);

    // The integer lattice still wins where it applies.
    REQUIRE(absorb_integer_noise(1920.0000000000002, true) == 1920.0);
}
