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
#include <catch2/catch_test_macros.hpp>

#include "fdl/fdl_core.h"

#include <cmath>
#include <jsoncons/json.hpp>
#include <string>

using ojson = jsoncons::ojson;

namespace {

struct AxisCase {
    double src_w = 1000.0;
    double src_h = 1000.0;
    double squeeze = 1.0;
    double target_w = 0.0;
    double target_h = 0.0;
    const char* fit_method = "fill";
    double max_w = 0.0; // 0 => no maximum_dimensions
    double max_h = 0.0;
    bool pad_to_max = false;
    const char* h_align = "left";
    const char* v_align = "center";
    const char* even = "whole";
    const char* mode = "round";
};

struct AxisResult {
    bool ok = false;
    double scale_factor = 0.0;
    fdl_dimensions_f64_t scaled_bbox = {};
    fdl_point_f64_t content_translation = {};
    fdl_dimensions_i64_t canvas = {};
    fdl_dimensions_f64_t framing_dims = {};
    fdl_point_f64_t framing_anchor = {};
};

ojson dims_json(double w, double h) {
    ojson d(jsoncons::json_object_arg);
    d.insert_or_assign("width", w);
    d.insert_or_assign("height", h);
    return d;
}

AxisResult run_case(const AxisCase& c) {
    ojson root(jsoncons::json_object_arg);
    root.insert_or_assign("uuid", "00000000-0000-0000-0000-0000000000a1");
    root.insert_or_assign("version", ojson(jsoncons::json_object_arg));
    root["version"].insert_or_assign("major", 2);
    root["version"].insert_or_assign("minor", 0);
    root.insert_or_assign("fdl_creator", "test");
    root.insert_or_assign("framing_intents", ojson(jsoncons::json_array_arg));
    root.insert_or_assign("contexts", ojson(jsoncons::json_array_arg));
    root.insert_or_assign("canvas_templates", ojson(jsoncons::json_array_arg));

    ojson canvas(jsoncons::json_object_arg);
    canvas.insert_or_assign("id", "CVS_SQ");
    canvas.insert_or_assign("label", "Square");
    canvas.insert_or_assign("source_canvas_id", "CVS_SQ");
    canvas.insert_or_assign("dimensions", dims_json(c.src_w, c.src_h));
    canvas.insert_or_assign("anamorphic_squeeze", c.squeeze);

    ojson fd(jsoncons::json_object_arg);
    fd.insert_or_assign("id", "CVS_SQ-FD");
    fd.insert_or_assign("label", "Full");
    fd.insert_or_assign("framing_intent_id", "FI");
    fd.insert_or_assign("dimensions", dims_json(c.src_w, c.src_h));
    ojson anchor(jsoncons::json_object_arg);
    anchor.insert_or_assign("x", 0.0);
    anchor.insert_or_assign("y", 0.0);
    fd.insert_or_assign("anchor_point", std::move(anchor));
    ojson fds(jsoncons::json_array_arg);
    fds.push_back(std::move(fd));
    canvas.insert_or_assign("framing_decisions", std::move(fds));

    ojson canvases(jsoncons::json_array_arg);
    canvases.push_back(std::move(canvas));
    ojson ctx(jsoncons::json_object_arg);
    ctx.insert_or_assign("label", "Test");
    ctx.insert_or_assign("canvases", std::move(canvases));
    root["contexts"].push_back(std::move(ctx));

    ojson t(jsoncons::json_object_arg);
    t.insert_or_assign("id", "CT_AXIS");
    t.insert_or_assign("label", "Axis");
    t.insert_or_assign("target_dimensions", dims_json(c.target_w, c.target_h));
    t.insert_or_assign("target_anamorphic_squeeze", c.squeeze);
    t.insert_or_assign("fit_source", "framing_decision.dimensions");
    t.insert_or_assign("fit_method", c.fit_method);
    t.insert_or_assign("alignment_method_horizontal", c.h_align);
    t.insert_or_assign("alignment_method_vertical", c.v_align);
    if (c.max_w > 0.0 && c.max_h > 0.0) {
        t.insert_or_assign("maximum_dimensions", dims_json(c.max_w, c.max_h));
    }
    if (c.pad_to_max) {
        t.insert_or_assign("pad_to_maximum", true);
    }
    ojson round(jsoncons::json_object_arg);
    round.insert_or_assign("even", c.even);
    round.insert_or_assign("mode", c.mode);
    t.insert_or_assign("round", std::move(round));
    root["canvas_templates"].push_back(std::move(t));

    std::string json_str;
    root.dump(json_str);

    AxisResult out;
    auto parsed = fdl_doc_parse_json(json_str.c_str(), json_str.size());
    REQUIRE(parsed.doc != nullptr);
    auto* src_ctx = fdl_doc_context_at(parsed.doc, 0);
    auto* src_canvas = fdl_context_canvas_at(src_ctx, 0);
    auto* src_fd = fdl_canvas_framing_decision_at(src_canvas, 0);
    auto* tmpl = fdl_doc_canvas_template_at(parsed.doc, 0);
    REQUIRE(tmpl != nullptr);

    auto result = fdl_apply_canvas_template(tmpl, src_canvas, src_fd, "NEW_CVS", "axis", "Test", "test");
    INFO("Error: " << (result.error ? result.error : "none"));
    REQUIRE(result.error == nullptr);
    REQUIRE(result.output_fdl != nullptr);

    auto* out_ctx = fdl_doc_context_at(result.output_fdl, 0);
    auto* out_canvas = fdl_context_canvas_at(out_ctx, 1);
    REQUIRE(out_canvas != nullptr);

    REQUIRE(fdl_canvas_get_custom_attr_float(out_canvas, FDL_ATTR_SCALE_FACTOR, &out.scale_factor) == 0);
    REQUIRE(fdl_canvas_get_custom_attr_dims_f64(out_canvas, FDL_ATTR_SCALED_BOUNDING_BOX, &out.scaled_bbox) == 0);
    REQUIRE(
        fdl_canvas_get_custom_attr_point_f64(out_canvas, FDL_ATTR_CONTENT_TRANSLATION, &out.content_translation) == 0);
    out.canvas = fdl_canvas_get_dimensions(out_canvas);
    auto* out_fd = fdl_canvas_framing_decision_at(out_canvas, 0);
    REQUIRE(out_fd != nullptr);
    out.framing_dims = fdl_framing_decision_get_dimensions(out_fd);
    out.framing_anchor = fdl_framing_decision_get_anchor_point(out_fd);
    out.ok = true;

    fdl_template_result_free(&result);
    fdl_doc_free(parsed.doc);
    return out;
}

bool near(double a, double b) {
    return std::abs(a - b) < 1e-9;
}

} // namespace

TEST_CASE(
    "square fit, fill, height drives, target width 0: 0-sentinel resolves on the width axis", "[template][axis]") {
    // Mirrors resources/FDL/EdgeCases/float_noise Scen_38.  Fit source is
    // 1000x1000; target {0, 2000}.  w_ratio = 0, h_ratio = 2 => fill picks the
    // HEIGHT ratio.  The width target (0) must then be replaced by the scaled
    // width (2000), which centres the 2000-wide scaled content on a 2000-wide
    // padded output: no shift.
    AxisCase c;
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
    AxisCase c;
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
            AxisCase c;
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
    AxisCase c;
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
    AxisCase c;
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
