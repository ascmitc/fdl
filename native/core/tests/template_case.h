// SPDX-FileCopyrightText: 2024-present American Society Of Cinematographers
// SPDX-License-Identifier: Apache-2.0
//
// Shared test helper: build a one-canvas / one-framing-decision source FDL plus
// a canvas template from a plain parameter struct, apply the template through
// the public C API, and return the values the template tests assert on.
#ifndef FDL_TESTS_TEMPLATE_CASE_H
#define FDL_TESTS_TEMPLATE_CASE_H

#include <catch2/catch_test_macros.hpp>

#include "fdl/fdl_core.h"

#include <cmath>
#include <jsoncons/json.hpp>
#include <string>

using ojson = jsoncons::ojson;

namespace tc {

struct TemplateCase {
    double src_w = 1000.0;
    double src_h = 1000.0;
    double squeeze = 1.0;
    double target_squeeze = -1.0; // < 0: same as squeeze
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

struct TemplateResult {
    bool ok = false;
    double scale_factor = 0.0;
    fdl_dimensions_f64_t scaled_bbox = {};
    fdl_point_f64_t content_translation = {};
    fdl_dimensions_i64_t canvas = {};
    fdl_dimensions_i64_t effective = {};
    fdl_dimensions_f64_t framing_dims = {};
    fdl_point_f64_t framing_anchor = {};
};

inline ojson dims_json(double w, double h) {
    ojson d(jsoncons::json_object_arg);
    d.insert_or_assign("width", w);
    d.insert_or_assign("height", h);
    return d;
}

inline TemplateResult run_case(const TemplateCase& c) {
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
    t.insert_or_assign("target_anamorphic_squeeze", c.target_squeeze < 0.0 ? c.squeeze : c.target_squeeze);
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

    TemplateResult out;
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
    out.effective = fdl_canvas_get_effective_dimensions(out_canvas);
    auto* out_fd = fdl_canvas_framing_decision_at(out_canvas, 0);
    REQUIRE(out_fd != nullptr);
    out.framing_dims = fdl_framing_decision_get_dimensions(out_fd);
    out.framing_anchor = fdl_framing_decision_get_anchor_point(out_fd);
    out.ok = true;

    fdl_template_result_free(&result);
    fdl_doc_free(parsed.doc);
    return out;
}

inline bool near(double a, double b) {
    return std::abs(a - b) < 1e-9;
}

} // namespace tc

#endif // FDL_TESTS_TEMPLATE_CASE_H
