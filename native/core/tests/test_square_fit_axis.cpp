// SPDX-FileCopyrightText: 2024-present American Society Of Cinematographers
// SPDX-License-Identifier: Apache-2.0
//
// Regression tests for the fit-axis read-back in apply_canvas_template.
//
// For fit_method fill / fit_all the pipeline picks the axis whose ratio drives
// the scale, then needs to know which axis that was (spec 7.4.4/7.4.7: the
// *other* axis of target_dimensions may be 0 = "calculated by the application").
// Reading it back by comparing the scale ratio's denominator with the fit
// source's width is ambiguous when the fit source is square (width == height):
// a height-driven scale is then misreported as width-driven, the 0 target on
// the non-driving axis is not resolved, and the content is shifted by half the
// output size.  scale_ratio_t::width_drives removes the ambiguity.
#include "template_case.h"

using tc::near;
using tc::run_case;
using tc::TemplateCase;

TEST_CASE(
    "square fit, fill, height drives, target width 0: 0-sentinel resolves on the width axis", "[template][axis]") {
    // Mirrors resources/FDL/EdgeCases/float_noise Scen_38.  Fit source is
    // 1000x1000; target {0, 2000}.  w_ratio = 0, h_ratio = 2 => fill picks the
    // HEIGHT ratio.  The width target (0) must then be replaced by the scaled
    // width (2000), which centres the 2000-wide scaled content on a 2000-wide
    // padded output: no shift.
    TemplateCase c;
    c.target_w = 0.0;
    c.target_h = 2000.0;
    c.max_w = 2000.0;
    c.max_h = 2000.0;
    c.pad_to_max = true;
    auto r = run_case(c);

    REQUIRE(near(r.scale_factor, 2.0));
    REQUIRE(near(r.scaled_bbox.width, 2000.0));
    REQUIRE(near(r.scaled_bbox.height, 2000.0));
    REQUIRE(near(r.content_translation.x, 0.0));
    REQUIRE(near(r.content_translation.y, 0.0));
    REQUIRE(r.canvas.width == 2000);
    REQUIRE(r.canvas.height == 2000);
    REQUIRE(near(r.framing_dims.width, 2000.0));
    REQUIRE(near(r.framing_dims.height, 2000.0));
    REQUIRE(near(r.framing_anchor.x, 0.0));
    REQUIRE(near(r.framing_anchor.y, 0.0));
}

TEST_CASE(
    "square fit, fill, width drives, target height 0: 0-sentinel resolves on the height axis", "[template][axis]") {
    // Mirror image of the case above: width drives, height target is the
    // 0-sentinel.  This worked before the width_drives flag (the identity
    // comparison happens to be right when width drives); keep it pinned.
    TemplateCase c;
    c.target_w = 2000.0;
    c.target_h = 0.0;
    c.max_w = 2000.0;
    c.max_h = 2000.0;
    c.pad_to_max = true;
    c.h_align = "center";
    c.v_align = "top";
    auto r = run_case(c);

    REQUIRE(near(r.scale_factor, 2.0));
    REQUIRE(near(r.content_translation.x, 0.0));
    REQUIRE(near(r.content_translation.y, 0.0));
    REQUIRE(r.canvas.width == 2000);
    REQUIRE(r.canvas.height == 2000);
    REQUIRE(near(r.framing_dims.width, 2000.0));
    REQUIRE(near(r.framing_dims.height, 2000.0));
    REQUIRE(near(r.framing_anchor.x, 0.0));
    REQUIRE(near(r.framing_anchor.y, 0.0));
}

TEST_CASE("square fit with equal width and height ratios scales correctly on either axis choice", "[template][axis]") {
    // 1000x1000 -> 2000x2000: w_ratio == h_ratio == 2.  Whichever axis is
    // reported as driving, the result must be the same uniform 2x scale.
    for (const char* method : {"fill", "fit_all", "width", "height"}) {
        SECTION(method) {
            TemplateCase c;
            c.fit_method = method;
            c.target_w = 2000.0;
            c.target_h = 2000.0;
            c.h_align = "center";
            c.v_align = "center";
            auto r = run_case(c);

            REQUIRE(near(r.scale_factor, 2.0));
            REQUIRE(near(r.scaled_bbox.width, 2000.0));
            REQUIRE(near(r.scaled_bbox.height, 2000.0));
            REQUIRE(near(r.content_translation.x, 0.0));
            REQUIRE(near(r.content_translation.y, 0.0));
            REQUIRE(r.canvas.width == 2000);
            REQUIRE(r.canvas.height == 2000);
            REQUIRE(near(r.framing_dims.width, 2000.0));
            REQUIRE(near(r.framing_dims.height, 2000.0));
            REQUIRE(near(r.framing_anchor.x, 0.0));
            REQUIRE(near(r.framing_anchor.y, 0.0));
        }
    }
}

TEST_CASE("non-square fit, fill, height drives, target width 0 (control)", "[template][axis]") {
    // 1000x500 fit source: the denominator (500) never equals the fit width
    // (1000), so the old identity comparison was already right here.  The new
    // flag must give the same answer.  Target {0, 1000} => scale 2, scaled
    // 2000x1000, padded into a 2000x1000 output with no shift.
    TemplateCase c;
    c.src_w = 1000.0;
    c.src_h = 500.0;
    c.target_w = 0.0;
    c.target_h = 1000.0;
    c.max_w = 2000.0;
    c.max_h = 1000.0;
    c.pad_to_max = true;
    auto r = run_case(c);

    REQUIRE(near(r.scale_factor, 2.0));
    REQUIRE(near(r.scaled_bbox.width, 2000.0));
    REQUIRE(near(r.scaled_bbox.height, 1000.0));
    REQUIRE(near(r.content_translation.x, 0.0));
    REQUIRE(near(r.content_translation.y, 0.0));
    REQUIRE(r.canvas.width == 2000);
    REQUIRE(r.canvas.height == 1000);
    REQUIRE(near(r.framing_dims.width, 2000.0));
    REQUIRE(near(r.framing_dims.height, 1000.0));
}

TEST_CASE("anamorphic fit that is square after desqueeze, fill, height drives", "[template][axis]") {
    // 500x1000 source at squeeze 2.0 normalises to 1000x1000 (square), so the
    // old identity comparison is ambiguous here even though the raw dimensions
    // are not square.  Target {0, 2000} at squeeze 2.0 (same as source):
    // scale 2, scaled canvas 500*2*2 / 2 = 1000 wide by 2000 high in
    // target-squeeze pixels, padded into a 1000x2000 output with no shift.
    TemplateCase c;
    c.src_w = 500.0;
    c.src_h = 1000.0;
    c.squeeze = 2.0;
    c.target_w = 0.0;
    c.target_h = 2000.0;
    c.max_w = 1000.0;
    c.max_h = 2000.0;
    c.pad_to_max = true;
    auto r = run_case(c);

    REQUIRE(near(r.scale_factor, 2.0));
    REQUIRE(near(r.scaled_bbox.width, 1000.0));
    REQUIRE(near(r.scaled_bbox.height, 2000.0));
    REQUIRE(near(r.content_translation.x, 0.0));
    REQUIRE(near(r.content_translation.y, 0.0));
    REQUIRE(r.canvas.width == 1000);
    REQUIRE(r.canvas.height == 2000);
    REQUIRE(near(r.framing_dims.width, 1000.0));
    REQUIRE(near(r.framing_dims.height, 2000.0));
    REQUIRE(near(r.framing_anchor.x, 0.0));
    REQUIRE(near(r.framing_anchor.y, 0.0));
}
