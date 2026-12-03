// SPDX-FileCopyrightText: 2024-present American Society Of Cinematographers
// SPDX-License-Identifier: Apache-2.0
#include <catch2/catch_test_macros.hpp>

#include "fdl/fdl_core.h"

#include <cmath>
#include <fstream>
#include <jsoncons/json.hpp>
#include <string>

using ojson = jsoncons::ojson;

static ojson load_vectors() {
    std::ifstream f(VECTORS_DIR "/framing/from_intent_vectors.json");
    REQUIRE(f.is_open());
    return ojson::parse(f);
}

static bool close_enough(double a, double b, double tol = 1e-6) {
    return std::abs(a - b) < tol;
}

TEST_CASE("compute_framing_from_intent matches Python golden vectors", "[framing][from_intent]") {
    auto root = load_vectors();
    const auto& vectors = root["vectors"];

    for (const auto& v : vectors.array_range()) {
        auto label = v["label"].as<std::string>();
        SECTION(label) {
            // Parse inputs
            fdl_dimensions_f64_t canvas_dims = {
                v["canvas_dims"]["width"].as<double>(), v["canvas_dims"]["height"].as<double>()};
            fdl_dimensions_f64_t working_dims = {
                v["working_dims"]["width"].as<double>(), v["working_dims"]["height"].as<double>()};
            double squeeze = v["squeeze"].as<double>();
            fdl_dimensions_i64_t aspect_ratio = {
                v["aspect_ratio"]["width"].as<int64_t>(), v["aspect_ratio"]["height"].as<int64_t>()};
            double protection = v["protection"].as<double>();

            fdl_round_strategy_t rounding;
            auto even_str = v["rounding"]["even"].as<std::string>();
            auto mode_str = v["rounding"]["mode"].as<std::string>();
            rounding.even = (even_str == "even") ? FDL_ROUNDING_EVEN_EVEN : FDL_ROUNDING_EVEN_WHOLE;
            if (mode_str == "up") {
                rounding.mode = FDL_ROUNDING_MODE_UP;
            } else if (mode_str == "down") {
                rounding.mode = FDL_ROUNDING_MODE_DOWN;
            } else {
                rounding.mode = FDL_ROUNDING_MODE_ROUND;
            }

            // Parse expected
            const auto& exp = v["expected"];
            double exp_dim_w = exp["dimensions"]["width"].as<double>();
            double exp_dim_h = exp["dimensions"]["height"].as<double>();
            double exp_anchor_x = exp["anchor_point"]["x"].as<double>();
            double exp_anchor_y = exp["anchor_point"]["y"].as<double>();
            bool exp_has_prot = exp["has_protection"].as<bool>();

            // Run
            auto result =
                fdl_compute_framing_from_intent(canvas_dims, working_dims, squeeze, aspect_ratio, protection, rounding);

            // Verify dimensions and anchor
            REQUIRE(close_enough(result.dimensions.width, exp_dim_w));
            REQUIRE(close_enough(result.dimensions.height, exp_dim_h));
            REQUIRE(close_enough(result.anchor_point.x, exp_anchor_x));
            REQUIRE(close_enough(result.anchor_point.y, exp_anchor_y));

            // Verify protection
            REQUIRE((result.has_protection != 0) == exp_has_prot);
            if (exp_has_prot) {
                double exp_prot_w = exp["protection_dimensions"]["width"].as<double>();
                double exp_prot_h = exp["protection_dimensions"]["height"].as<double>();
                double exp_prot_ax = exp["protection_anchor_point"]["x"].as<double>();
                double exp_prot_ay = exp["protection_anchor_point"]["y"].as<double>();

                REQUIRE(close_enough(result.protection_dimensions.width, exp_prot_w));
                REQUIRE(close_enough(result.protection_dimensions.height, exp_prot_h));
                REQUIRE(close_enough(result.protection_anchor_point.x, exp_prot_ax));
                REQUIRE(close_enough(result.protection_anchor_point.y, exp_prot_ay));
            }
        }
    }
}

TEST_CASE("compute_framing_from_intent applies the intent to the desqueezed image", "[framing][from_intent][squeeze]") {
    struct Case {
        double canvas_w;
        double canvas_h;
        double squeeze;
        int64_t aspect_w;
        int64_t aspect_h;
        double exp_w;
        double exp_h;
    };
    // Dimensions are stored pixels; the intent aspect describes the desqueezed image.
    Case const cases[] = {
        {2880, 2160, 2.0, 239, 100, 2581, 2160}, // pillarbox, was 2880x2410 (taller than canvas)
        {2880, 2160, 2.0, 16, 9, 1920, 2160},    // pillarbox, was 2880x3240
        {2000, 1000, 2.0, 2, 1, 1000, 1000},     // pillarbox, was 2000x2000
        {1920, 1080, 1.5, 16, 9, 1280, 1080},    // pillarbox
        {4448, 3096, 1.3, 239, 100, 4448, 2419}, // letterbox (unchanged)
        {4096, 2160, 1.0, 239, 100, 4096, 1714}, // squeeze 1 (unchanged)
        {1920, 1080, 0.5, 16, 9, 1920, 540},     // squeeze < 1, letterbox
        {1920, 1080, 0.5, 1, 1, 1920, 960},      // squeeze < 1, letterbox (desqueezed canvas is 0.89:1)
        {1920, 1080, 0.5, 3, 4, 1620, 1080},     // squeeze < 1, pillarbox
        {2000, 1000, 0.75, 2, 1, 2000, 750},     // squeeze < 1, letterbox
    };
    fdl_round_strategy_t const rounding{FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_ROUND};
    for (auto const& c : cases) {
        fdl_dimensions_f64_t const canvas{c.canvas_w, c.canvas_h};
        auto const r =
            fdl_compute_framing_from_intent(canvas, canvas, c.squeeze, {c.aspect_w, c.aspect_h}, 0.0, rounding);
        INFO(
            c.canvas_w << "x" << c.canvas_h << " squeeze " << c.squeeze << " intent " << c.aspect_w << ":"
                       << c.aspect_h);
        REQUIRE(close_enough(r.dimensions.width, c.exp_w));
        REQUIRE(close_enough(r.dimensions.height, c.exp_h));
        REQUIRE(r.dimensions.width <= c.canvas_w);
        REQUIRE(r.dimensions.height <= c.canvas_h);
        REQUIRE(r.anchor_point.x >= 0.0);
        REQUIRE(r.anchor_point.y >= 0.0);
    }
}

TEST_CASE("compute_framing_from_intent returns zeros for a non-positive squeeze", "[framing][from_intent][squeeze]") {
    fdl_round_strategy_t const rounding{FDL_ROUNDING_EVEN_WHOLE, FDL_ROUNDING_MODE_ROUND};
    fdl_dimensions_f64_t const canvas{1920, 1080};
    auto const r = fdl_compute_framing_from_intent(canvas, canvas, 0.0, {16, 9}, 0.0, rounding);
    REQUIRE(r.dimensions.width == 0.0);
    REQUIRE(r.dimensions.height == 0.0);
}
