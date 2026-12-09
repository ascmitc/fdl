// SPDX-FileCopyrightText: 2024-present American Society Of Cinematographers
// SPDX-License-Identifier: Apache-2.0
//
// Tests for integer-noise absorption: the internal absorb_integer_noise()
// helper and the places that do (geometry_round) and do not (fdl_round and
// friends) apply it.
#include "template_case.h"

#include "fdl_rounding.h" // internal, header-only helper; see tests/CMakeLists.txt include path

#include <limits>
#include <vector>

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

// ---------------------------------------------------------------------------
// geometry_round (via the public fdl_geometry_round) absorbs noise on canvas
// and effective dimensions only.
// ---------------------------------------------------------------------------

namespace {

struct RoundCombo {
    fdl_rounding_even_t even;
    fdl_rounding_mode_t mode;
    const char* name;
};

const std::vector<RoundCombo>& all_combos() {
    static const std::vector<RoundCombo> combos = {
        {FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_UP, "whole/up"},
        {FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_DOWN, "whole/down"},
        {FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_ROUND, "whole/round"},
        {FDL_ROUNDING_EVEN_EVEN, FDL_ROUNDING_MODE_UP, "even/up"},
        {FDL_ROUNDING_EVEN_EVEN, FDL_ROUNDING_MODE_DOWN, "even/down"},
        {FDL_ROUNDING_EVEN_EVEN, FDL_ROUNDING_MODE_ROUND, "even/round"},
    };
    return combos;
}

fdl_round_strategy_t strategy_of(const RoundCombo& c) {
    fdl_round_strategy_t s = {};
    s.even = c.even;
    s.mode = c.mode;
    return s;
}

// Geometry whose canvas and effective are the same float box, no inner layers.
fdl_geometry_t bare_geometry(double w, double h) {
    fdl_geometry_t g = {};
    g.canvas_dims = {w, h};
    g.effective_dims = {w, h};
    return g;
}

} // namespace

TEST_CASE("geometry_round: noisy integer canvas rounds like the clean integer, every strategy", "[noise][geometry]") {
    const double bases[] = {1080.0, 1920.0, 1921.0, 2048.0, 4096.0};
    for (const auto& combo : all_combos()) {
        for (double base : bases) {
            const double noisy[] = {
                next_up(base),
                next_down(base),
                next_up(next_up(next_up(base))),
                next_down(next_down(next_down(base))),
                base + 1e-9,
                base - 1e-9,
            };
            fdl_dimensions_f64_t const clean = fdl_round_dimensions({base, base}, combo.even, combo.mode);
            for (double v : noisy) {
                CAPTURE(combo.name, base, v);
                auto out = fdl_geometry_round(bare_geometry(v, v), strategy_of(combo));
                REQUIRE(out.canvas_dims.width == clean.width);
                REQUIRE(out.canvas_dims.height == clean.height);
            }
        }
    }
}

TEST_CASE("geometry_round: the canonical 1920 / 1080 cases", "[noise][geometry]") {
    SECTION("up, whole: 1920.0000000000002 would ceil to 1921") {
        auto out = fdl_geometry_round(
            bare_geometry(1920.0000000000002, 1080.0000000000002), {FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_UP});
        REQUIRE(out.canvas_dims.width == 1920.0);
        REQUIRE(out.canvas_dims.height == 1080.0);
        REQUIRE(out.effective_dims.width == 1920.0);
        REQUIRE(out.effective_dims.height == 1080.0);
    }
    SECTION("up, even: 1920.0000000000002 would ceil to 1921 then even to 1922") {
        auto out = fdl_geometry_round(
            bare_geometry(1920.0000000000002, 1080.0000000000002), {FDL_ROUNDING_EVEN_EVEN, FDL_ROUNDING_MODE_UP});
        REQUIRE(out.canvas_dims.width == 1920.0);
        REQUIRE(out.canvas_dims.height == 1080.0);
        REQUIRE(out.effective_dims.width == 1920.0);
        REQUIRE(out.effective_dims.height == 1080.0);
    }
    SECTION("down, whole: 1919.9999999999998 would floor to 1919") {
        auto out = fdl_geometry_round(
            bare_geometry(1919.9999999999998, 1079.9999999999998), {FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_DOWN});
        REQUIRE(out.canvas_dims.width == 1920.0);
        REQUIRE(out.canvas_dims.height == 1080.0);
        // effective is integerized by ceil, never floor.
        REQUIRE(out.effective_dims.width == 1920.0);
        REQUIRE(out.effective_dims.height == 1080.0);
    }
    SECTION("down, even: 1919.9999999999998 would floor to 1919 then even to 1918") {
        auto out = fdl_geometry_round(
            bare_geometry(1919.9999999999998, 1079.9999999999998), {FDL_ROUNDING_EVEN_EVEN, FDL_ROUNDING_MODE_DOWN});
        REQUIRE(out.canvas_dims.width == 1920.0);
        REQUIRE(out.canvas_dims.height == 1080.0);
    }
    SECTION("round, whole") {
        auto out = fdl_geometry_round(
            bare_geometry(1920.0000000000002, 1079.9999999999998), {FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_ROUND});
        REQUIRE(out.canvas_dims.width == 1920.0);
        REQUIRE(out.canvas_dims.height == 1080.0);
    }
}

TEST_CASE("geometry_round: a noise-only canvas delta does not move the anchors", "[noise][geometry]") {
    fdl_geometry_t g = bare_geometry(1920.0000000000002, 1079.9999999999998);
    g.effective_dims = {1800.0, 900.0};
    g.effective_anchor = {100.0, 50.0};
    g.protection_anchor = {110.0, 60.0};
    g.framing_anchor = {120.0, 70.0};
    g.protection_dims = {1700.0, 800.0};
    g.framing_dims = {1600.0, 700.0};
    for (const auto& combo : all_combos()) {
        CAPTURE(combo.name);
        auto out = fdl_geometry_round(g, strategy_of(combo));
        // Snapped canvas == rounded canvas, so the symmetric delta is exactly 0.
        REQUIRE(out.effective_anchor.x == 100.0);
        REQUIRE(out.effective_anchor.y == 50.0);
        REQUIRE(out.protection_anchor.x == 110.0);
        REQUIRE(out.protection_anchor.y == 60.0);
        REQUIRE(out.framing_anchor.x == 120.0);
        REQUIRE(out.framing_anchor.y == 70.0);
    }
}

TEST_CASE("geometry_round: round mode snaps canvas to the half lattice", "[noise][geometry][half]") {
    // Clean halves go to the even neighbour; a value one ULP either side of a
    // half used to flip to the odd neighbour (or the other way round).
    const double halves[] = {1080.5, 1920.5, 1921.5, 2048.5};
    for (double base : halves) {
        for (fdl_rounding_even_t const even : {FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_EVEN_EVEN}) {
            fdl_round_strategy_t const strat = {even, FDL_ROUNDING_MODE_ROUND};
            fdl_dimensions_f64_t const clean = fdl_round_dimensions({base, base}, even, FDL_ROUNDING_MODE_ROUND);
            for (double v : {next_up(base), next_down(base), base + 1e-9, base - 1e-9}) {
                CAPTURE(base, v, static_cast<int>(even));
                auto out = fdl_geometry_round(bare_geometry(v, v), strat);
                REQUIRE(out.canvas_dims.width == clean.width);
                REQUIRE(out.canvas_dims.height == clean.height);
            }
        }
    }

    // Spot checks that pin the direction: both would be wrong without the snap.
    auto up_noise = fdl_geometry_round(
        bare_geometry(1920.5000000000002, 1920.5000000000002), {FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_ROUND});
    REQUIRE(up_noise.canvas_dims.width == 1920.0); // half-even of 1920.5; plain round gives 1921
    auto down_noise = fdl_geometry_round(
        bare_geometry(1921.4999999999998, 1921.4999999999998), {FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_ROUND});
    REQUIRE(down_noise.canvas_dims.width == 1922.0); // half-even of 1921.5; plain round gives 1921
}

TEST_CASE("geometry_round: the half-lattice snap shifts anchors by the snapped delta", "[noise][geometry][half]") {
    fdl_geometry_t g = bare_geometry(1920.5000000000002, 1080.5);
    g.effective_dims = {1800.0, 900.0};
    g.effective_anchor = {100.0, 50.0};
    g.protection_anchor = {110.0, 60.0};
    g.framing_anchor = {120.0, 70.0};
    auto out = fdl_geometry_round(g, {FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_ROUND});
    // 1920.5 -> 1920 and 1080.5 -> 1080 (both ties go to even): delta -0.5 each, anchors move -0.25 exactly.
    REQUIRE(out.canvas_dims.width == 1920.0);
    REQUIRE(out.canvas_dims.height == 1080.0);
    REQUIRE(out.effective_anchor.x == 99.75);
    REQUIRE(out.effective_anchor.y == 49.75);
    REQUIRE(out.protection_anchor.x == 109.75);
    REQUIRE(out.protection_anchor.y == 59.75);
    REQUIRE(out.framing_anchor.x == 119.75);
    REQUIRE(out.framing_anchor.y == 69.75);
}

TEST_CASE("geometry_round: up and down never snap canvas to the half lattice", "[noise][geometry][half]") {
    // Only round-to-nearest has a decision boundary at the half, so for up /
    // down a value near a half is rounded exactly as fdl_round would round it
    // and the anchors absorb the unsnapped delta.
    const double v = 1920.5000000000002;
    for (fdl_rounding_mode_t const mode : {FDL_ROUNDING_MODE_UP, FDL_ROUNDING_MODE_DOWN}) {
        fdl_geometry_t g = bare_geometry(v, 1080.0);
        g.effective_dims = {1800.0, 900.0};
        g.effective_anchor = {100.0, 50.0};
        auto out = fdl_geometry_round(g, {FDL_ROUNDING_EVEN_WHOLE, mode});
        double const rounded = static_cast<double>(fdl_round(v, FDL_ROUNDING_EVEN_WHOLE, mode));
        CAPTURE(static_cast<int>(mode), rounded);
        REQUIRE(out.canvas_dims.width == rounded);
        REQUIRE(out.effective_anchor.x == 100.0 + (rounded - v) / 2.0);
    }
}

TEST_CASE("geometry_round: effective noise is absorbed on the integer lattice before ceil", "[noise][geometry]") {
    for (const auto& combo : all_combos()) {
        CAPTURE(combo.name);
        fdl_geometry_t g = {};
        g.canvas_dims = {2000.0, 1200.0};
        g.effective_dims = {1920.0000000000002, 1080.0000000000002};
        g.effective_anchor = {40.0, 60.0};
        auto out = fdl_geometry_round(g, strategy_of(combo));
        // ceil(1920.0000000000002) would be 1921; the snap makes it 1920 and the ceil delta exactly 0.
        REQUIRE(out.effective_dims.width == 1920.0);
        REQUIRE(out.effective_dims.height == 1080.0);
        REQUIRE(out.effective_anchor.x == 40.0);
        REQUIRE(out.effective_anchor.y == 60.0);
    }

    // Noise below an integer: ceil was already right; the anchor must still not move.
    fdl_geometry_t below = {};
    below.canvas_dims = {2000.0, 1200.0};
    below.effective_dims = {1919.9999999999998, 1079.9999999999998};
    below.effective_anchor = {40.0, 60.0};
    auto out_below = fdl_geometry_round(below, {FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_UP});
    REQUIRE(out_below.effective_dims.width == 1920.0);
    REQUIRE(out_below.effective_dims.height == 1080.0);
    REQUIRE(out_below.effective_anchor.x == 40.0);
    REQUIRE(out_below.effective_anchor.y == 60.0);
}

TEST_CASE(
    "geometry_round: effective is not snapped to the half lattice, even in round mode", "[noise][geometry][half]") {
    // Effective uses ceil, whose boundary is an integer.  1920.5000000000002
    // is a genuine fractional width: ceil -> 1921, and the anchor absorbs the
    // real (unsnapped) ceil delta.
    const double v = 1920.5000000000002;
    fdl_geometry_t g = {};
    g.canvas_dims = {2000.0, 1200.0};
    g.effective_dims = {v, 1080.0};
    g.effective_anchor = {40.0, 60.0};
    auto out = fdl_geometry_round(g, {FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_ROUND});
    REQUIRE(out.effective_dims.width == 1921.0);
    REQUIRE(out.effective_anchor.x == 40.0 - (1921.0 - v) / 2.0);
    REQUIRE(out.effective_anchor.x != 40.0 - 0.25); // what a half-lattice snap would have produced
}

TEST_CASE("geometry_round: anchors, protection and framing are never snapped", "[noise][geometry]") {
    fdl_geometry_t g = {};
    g.canvas_dims = {2000.0, 1200.0};
    g.effective_dims = {1920.0, 1080.0};
    g.protection_dims = {1900.0000000000002, 1060.0000000000002};
    g.framing_dims = {1000.0000000000002, 500.0000000000001};
    g.effective_anchor = {40.0000000000001, 60.0};
    g.protection_anchor = {50.00000000000001, 70.0};
    g.framing_anchor = {100.0000000000002, 200.0};
    for (const auto& combo : all_combos()) {
        CAPTURE(combo.name);
        auto out = fdl_geometry_round(g, strategy_of(combo));
        // Canvas and effective were already integral, so every delta is 0 and
        // inner layers must come back bit-for-bit.
        REQUIRE(out.protection_dims.width == 1900.0000000000002);
        REQUIRE(out.protection_dims.height == 1060.0000000000002);
        REQUIRE(out.framing_dims.width == 1000.0000000000002);
        REQUIRE(out.framing_dims.height == 500.0000000000001);
        REQUIRE(out.effective_anchor.x == 40.0000000000001);
        REQUIRE(out.protection_anchor.x == 50.00000000000001);
        REQUIRE(out.framing_anchor.x == 100.0000000000002);
    }
}

// ---------------------------------------------------------------------------
// The public rounding primitives are plain spec rounding: no snapping.
// ---------------------------------------------------------------------------

TEST_CASE("fdl_round does NOT absorb integer noise", "[noise][rounding]") {
    // If any of these started snapping, fdl_round would no longer be plain
    // spec rounding (and would diverge from other implementations).
    REQUIRE(fdl_round(1920.0000000000002, FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_UP) == 1921);
    REQUIRE(fdl_round(1920.0000000000002, FDL_ROUNDING_EVEN_EVEN, FDL_ROUNDING_MODE_UP) == 1922);
    REQUIRE(fdl_round(1919.9999999999998, FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_DOWN) == 1919);
    REQUIRE(fdl_round(1919.9999999999998, FDL_ROUNDING_EVEN_EVEN, FDL_ROUNDING_MODE_DOWN) == 1918);
    // Half lattice: 1921.4999999999998 is not a tie, so it rounds down.
    REQUIRE(fdl_round(1921.4999999999998, FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_ROUND) == 1921);
    REQUIRE(fdl_round(1920.5000000000002, FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_ROUND) == 1921);
    // Negative values mirror.
    REQUIRE(fdl_round(-1920.0000000000002, FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_UP) == -1921);
}

TEST_CASE("fdl_round_dimensions and fdl_round_point do NOT absorb integer noise", "[noise][rounding]") {
    auto dims =
        fdl_round_dimensions({1920.0000000000002, 1919.9999999999998}, FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_UP);
    REQUIRE(dims.width == 1921.0);
    REQUIRE(dims.height == 1920.0);
    auto down =
        fdl_round_dimensions({1920.0000000000002, 1919.9999999999998}, FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_DOWN);
    REQUIRE(down.width == 1920.0);
    REQUIRE(down.height == 1919.0);
    auto pt = fdl_round_point({1920.0000000000002, 1919.9999999999998}, FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_UP);
    REQUIRE(pt.x == 1921.0);
    REQUIRE(pt.y == 1920.0);
}

// ---------------------------------------------------------------------------
// End to end: a squeeze that is not exactly representable (1.3) makes the
// scaled canvas width land one ULP off the target through the whole template
// pipeline.  Source 1032x1000 at 1.3x, fit width to 1920 -> 1920.0000000000002;
// source 1008x1000 -> 1919.9999999999998.
// ---------------------------------------------------------------------------

TEST_CASE("template pipeline: noisy scaled canvas rounds to the target width", "[noise][template]") {
    struct Row {
        double src_w;
        const char* even;
        const char* mode;
        double noisy_target;
    };
    // up: exact would be 1920, noise above; down: exact would be 1920, noise below.
    const Row rows[] = {
        {1032.0, "whole", "up", 1920.0000000000002},
        {1032.0, "even", "up", 1920.0000000000002},
        {1008.0, "whole", "down", 1919.9999999999998},
        {1008.0, "even", "down", 1919.9999999999998},
        {1032.0, "whole", "round", 1920.0000000000002},
        {1008.0, "even", "round", 1919.9999999999998},
    };
    for (const auto& row : rows) {
        SECTION(std::string(row.even) + "/" + row.mode + " from " + std::to_string(static_cast<int>(row.src_w))) {
            tc::TemplateCase c;
            c.src_w = row.src_w;
            c.src_h = 1000.0;
            c.squeeze = 1.3;
            c.target_squeeze = 1.0;
            c.fit_method = "width";
            c.target_w = 1920.0;
            c.target_h = 0.0;
            c.h_align = "center";
            c.v_align = "center";
            c.even = row.even;
            c.mode = row.mode;
            auto r = tc::run_case(c);

            // The pipeline really does produce the noisy value...
            REQUIRE(r.scaled_bbox.width == row.noisy_target);
            REQUIRE(r.scaled_bbox.width != 1920.0);
            // ...and the integer-typed outputs land on the intended 1920.
            REQUIRE(r.canvas.width == 1920);
            REQUIRE(r.effective.width == 1920);
            REQUIRE(tc::near(r.framing_dims.width, 1920.0));
            REQUIRE(tc::near(r.framing_anchor.x, 0.0));
        }
    }
}
