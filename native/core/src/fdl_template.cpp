// SPDX-FileCopyrightText: 2024-present American Society Of Cinematographers
// SPDX-License-Identifier: Apache-2.0
/**
 * @file fdl_template.cpp
 * @brief Canvas template application — the full transformation pipeline.
 *
 * Pipeline phases:
 * 1. Read template parameters (fit method, alignment, max dims, rounding).
 * 2. Validate that fit_source and preserve paths exist in the source data.
 * 3. Populate source geometry from canvas/framing handles.
 * 4. Fill hierarchy gaps and calculate anchor offsets.
 * 5. Normalize, scale, and round the geometry.
 * 6. Compute output canvas size (with optional max-dimension clamping).
 * 7. Compute content translation shift (alignment within padded/cropped canvas).
 * 8. Apply offsets to anchors (with clamping and theoretical tracking).
 * 9. Crop dimensions to visible portion within canvas bounds.
 * 10. Build the output FDL document with source copy + transformed canvas.
 */
#include "fdl_template.h"
#include "fdl_compat.h"
#include "fdl_constants.h"
#include "fdl_doc.h"
#include "fdl_enum_map.h"
#include "fdl_exact_geometry.h"
#include "fdl_geometry.h"
#include "fdl_pipeline.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

/**
 * @name File-scope helpers
 * @{
 */

namespace {

/**
 * @brief Convert horizontal alignment enum to a 0.0-1.0 factor.
 * @param align  Horizontal alignment enum value.
 * @return 0.0 for left, 1.0 for right, 0.5 for center.
 */
double alignment_factor_h(fdl_halign_t align) {
    if (align == FDL_HALIGN_LEFT) {
        return fdl::constants::kAlignStart;
    }
    if (align == FDL_HALIGN_RIGHT) {
        return fdl::constants::kAlignEnd;
    }
    return fdl::constants::kAlignCenter;
}

/**
 * @brief Convert vertical alignment enum to a 0.0-1.0 factor.
 * @param align  Vertical alignment enum value.
 * @return 0.0 for top, 1.0 for bottom, 0.5 for center.
 */
double alignment_factor_v(fdl_valign_t align) {
    if (align == FDL_VALIGN_TOP) {
        return 0.0;
    }
    if (align == FDL_VALIGN_BOTTOM) {
        return fdl::constants::kAlignEnd;
    }
    return fdl::constants::kAlignCenter;
}

/**
 * @brief Populate one layer of the geometry from source canvas/framing handles.
 * @param geo      Geometry struct to populate (modified in place).
 * @param path     Which layer to populate.
 * @param canvas   Source canvas handle.
 * @param framing  Source framing decision handle.
 */
void populate_layer(
    fdl_geometry_t& geo, fdl_geometry_path_t path, const fdl_canvas_t* canvas, const fdl_framing_decision_t* framing) {

    fdl_dimensions_f64_t dims;
    fdl_point_f64_t anchor;
    if (fdl_resolve_geometry_layer(canvas, framing, path, &dims, &anchor) != 0) {
        return;
    }

    switch (path) {
    case FDL_GEOMETRY_PATH_CANVAS_DIMENSIONS:
        geo.canvas_dims = dims;
        break;
    case FDL_GEOMETRY_PATH_CANVAS_EFFECTIVE_DIMENSIONS:
        geo.effective_dims = dims;
        geo.effective_anchor = anchor;
        break;
    case FDL_GEOMETRY_PATH_FRAMING_PROTECTION_DIMENSIONS:
        geo.protection_dims = dims;
        geo.protection_anchor = anchor;
        break;
    case FDL_GEOMETRY_PATH_FRAMING_DIMENSIONS:
        geo.framing_dims = dims;
        geo.framing_anchor = anchor;
        break;
    default:
        break;
    }
}

/**
 * @brief Populate geometry from @p start_path down to the innermost layer.
 * @param geo         Geometry struct to populate (modified in place).
 * @param start_path  First layer to populate; iteration continues to framing.
 * @param canvas      Source canvas handle.
 * @param framing     Source framing decision handle.
 */
void populate_from_path(
    fdl_geometry_t& geo,
    fdl_geometry_path_t start_path,
    const fdl_canvas_t* canvas,
    const fdl_framing_decision_t* framing) {

    for (uint32_t p = start_path; p <= FDL_GEOMETRY_PATH_FRAMING_DIMENSIONS; ++p) {
        populate_layer(geo, static_cast<fdl_geometry_path_t>(p), canvas, framing);
    }
}

/**
 * @brief Safely copy a C string accessor result to std::string (empty if null).
 * @param s  Pointer to a C string, or nullptr.
 * @return The string value, or an empty string if @p s is null.
 */
std::string safe_copy(const char* s) {
    return (s != nullptr) ? std::string(s) : std::string();
}

/**
 * @brief Build the output FDL document from transformed geometry (Phase 10).
 *
 * Constructs the output FDL document containing:
 * - A context with the source canvas (copied with its framing decisions)
 * - The new transformed canvas with computed geometry
 * - A copy of the canvas template definition
 * - Custom attributes on the output canvas for scale factor, content translation,
 *   and scaled bounding box
 *
 * Template configuration fields are re-read from the template handle to avoid
 * passing 12+ configuration parameters. The accessors are lightweight JSON lookups.
 *
 * @param tmpl                  Template handle.
 * @param source_canvas         Source canvas handle.
 * @param source_framing        Source framing decision handle.
 * @param new_canvas_id         ID for the new output canvas.
 * @param new_fd_name           Label for the new framing decision (may be null).
 * @param source_context_label  Source context label for canvas naming (may be null).
 * @param context_creator       Creator string for the output context (may be null).
 * @param geometry              Final transformed geometry after all pipeline phases.
 * @param scale_factor          Computed scale factor (stored as custom attribute).
 * @param content_translation   Content translation shift (stored as custom attribute).
 *                              FINAL, unrounded float translation of the scaled content: the
 *                              pre-round alignment shift plus the canvas-rounding shift
 *                              (canvas_delta/2) that fdl_geometry_round applied to the anchors.
 *                              Not quantized so consumers place content with sub-pixel precision.
 * @param scaled_bounding_box   Scaled bounding box before output sizing (stored as custom attribute).
 *                              Unrounded float by design — captured post-scale, pre-round to
 *                              preserve the exact scaled canvas extent; may not match the
 *                              integer canvas.dimensions that the round step produces.
 * @param target_squeeze        Resolved target anamorphic squeeze (0 already replaced with input squeeze).
 * @return Template result with output FDL and metadata, or error string on failure.
 */
fdl_template_result_t build_template_output_document(
    const fdl_canvas_template_t* tmpl,
    const fdl_canvas_t* source_canvas,
    const fdl_framing_decision_t* source_framing,
    const char* new_canvas_id,
    const char* new_fd_name,
    const char* source_context_label,
    const char* context_creator,
    const fdl_geometry_t& geometry,
    double scale_factor,
    fdl_point_f64_t content_translation,
    fdl_dimensions_f64_t scaled_bounding_box,
    double target_squeeze) {

    fdl_template_result_t result = {};

    // Re-read template config from handle (lightweight JSON lookups)
    fdl_dimensions_i64_t const target_dims_i = fdl_canvas_template_get_target_dimensions(tmpl);
    fdl_geometry_path_t const fit_source = fdl_canvas_template_get_fit_source(tmpl);
    fdl_fit_method_t const fit_method = fdl_canvas_template_get_fit_method(tmpl);
    fdl_halign_t const h_align = fdl_canvas_template_get_alignment_method_horizontal(tmpl);
    fdl_valign_t const v_align = fdl_canvas_template_get_alignment_method_vertical(tmpl);
    fdl_round_strategy_t const rounding = fdl_canvas_template_get_round(tmpl);
    bool const has_preserve = fdl_canvas_template_has_preserve_from_source_canvas(tmpl) != 0;
    fdl_geometry_path_t const preserve_path =
        has_preserve ? fdl_canvas_template_get_preserve_from_source_canvas(tmpl) : FDL_GEOMETRY_PATH_CANVAS_DIMENSIONS;
    bool const has_max_dims = fdl_canvas_template_has_maximum_dimensions(tmpl) != 0;
    fdl_dimensions_i64_t const max_dims_i =
        has_max_dims ? fdl_canvas_template_get_maximum_dimensions(tmpl) : fdl_dimensions_i64_t{0, 0};
    bool const pad_to_max = fdl_canvas_template_get_pad_to_maximum(tmpl) != 0;

    // Copy string accessor results to locals to avoid thread-local buffer aliasing
    std::string label_str = safe_copy(fdl_canvas_template_get_label(tmpl));
    if (label_str.empty()) {
        label_str = "Template";
    }

    std::string const source_canvas_id_s = safe_copy(fdl_canvas_get_id(source_canvas));
    std::string const source_fi_id_s = safe_copy(fdl_framing_decision_get_framing_intent_id(source_framing));

    std::string canvas_label;
    if (source_context_label != nullptr) {
        std::string const src_canvas_label_s = safe_copy(fdl_canvas_get_label(source_canvas));
        canvas_label =
            std::string(label_str).append(": ").append(source_context_label).append(" ").append(src_canvas_label_s);
    } else {
        canvas_label = label_str;
    }

    // Build new FDL document, preserving the source's default_framing_intent
    fdl_doc_t* source_doc = source_canvas->owner;
    std::string const src_default_fi = safe_copy(fdl_doc_get_default_framing_intent(source_doc));
    fdl_doc_t* out_doc = fdl_doc_create_with_header(
        "00000000-0000-0000-0000-000000000000", // placeholder UUID
        fdl::constants::kDefaultVersionMajor,
        0,
        (context_creator != nullptr) ? context_creator : "",
        src_default_fi.c_str());

    if (out_doc == nullptr) {
        result.error = fdl_strdup("Failed to create output document");
        return result;
    }

    // Copy all framing intents from source document
    // NOTE: safe_copy into std::string before the call to avoid dangling pointers.
    // fdl_framing_intent_get_id / get_label return const char* into a thread-local
    // string cache. If the cache reaches its eviction threshold between argument
    // evaluations (C++ argument evaluation order is unspecified), the pointer from
    // the first call can be invalidated when the second call triggers map_.clear().
    uint32_t const fi_count = fdl_doc_framing_intents_count(source_doc);
    for (uint32_t i = 0; i < fi_count; ++i) {
        auto* fi = fdl_doc_framing_intent_at(source_doc, i);
        std::string const fi_id_s = safe_copy(fdl_framing_intent_get_id(fi));
        std::string const fi_label_s = safe_copy(fdl_framing_intent_get_label(fi));
        auto ar = fdl_framing_intent_get_aspect_ratio(fi);
        fdl_doc_add_framing_intent(
            out_doc, fi_id_s.c_str(), fi_label_s.c_str(), ar.width, ar.height, fdl_framing_intent_get_protection(fi));
    }

    // Add context with source canvas and new canvas
    auto* out_ctx = fdl_doc_add_context(out_doc, label_str.c_str(), context_creator);

    // Add source canvas (copy)
    auto src_dims = fdl_canvas_get_dimensions(source_canvas);
    std::string const src_label_s = safe_copy(fdl_canvas_get_label(source_canvas));
    std::string const src_scid_s = safe_copy(fdl_canvas_get_source_canvas_id(source_canvas));
    auto* src_cvs = fdl_context_add_canvas(
        out_ctx,
        source_canvas_id_s.c_str(),
        src_label_s.c_str(),
        src_scid_s.c_str(),
        src_dims.width,
        src_dims.height,
        fdl_canvas_get_anamorphic_squeeze(source_canvas));

    if (fdl_canvas_has_effective_dimensions(source_canvas) != 0) {
        auto src_eff = fdl_canvas_get_effective_dimensions(source_canvas);
        auto src_eff_a = fdl_canvas_get_effective_anchor_point(source_canvas);
        fdl_canvas_set_effective_dimensions(src_cvs, src_eff, src_eff_a);
    }

    // Copy source framing decisions
    uint32_t const fd_count = fdl_canvas_framing_decisions_count(source_canvas);
    for (uint32_t i = 0; i < fd_count; ++i) {
        // const_cast required: fdl_canvas_framing_decision_at() takes non-const
        // because it may create/cache a handle, but does not modify the canvas data.
        auto* sfd = fdl_canvas_framing_decision_at(
            const_cast<fdl_canvas_t*>(source_canvas), i); // NOLINT(cppcoreguidelines-pro-type-const-cast)
        if (sfd == nullptr) {
            continue;
        }

        std::string const sfd_id_s = safe_copy(fdl_framing_decision_get_id(sfd));
        std::string const sfd_label_s = safe_copy(fdl_framing_decision_get_label(sfd));
        std::string const sfd_fi_id_s = safe_copy(fdl_framing_decision_get_framing_intent_id(sfd));
        auto sfd_dims = fdl_framing_decision_get_dimensions(sfd);
        auto sfd_anchor = fdl_framing_decision_get_anchor_point(sfd);

        auto* copied_fd = fdl_canvas_add_framing_decision(
            src_cvs,
            sfd_id_s.c_str(),
            sfd_label_s.c_str(),
            sfd_fi_id_s.c_str(),
            sfd_dims.width,
            sfd_dims.height,
            sfd_anchor.x,
            sfd_anchor.y);

        if (fdl_framing_decision_has_protection(sfd) != 0) {
            auto sfd_prot = fdl_framing_decision_get_protection_dimensions(sfd);
            auto sfd_prot_a = fdl_framing_decision_get_protection_anchor_point(sfd);
            fdl_framing_decision_set_protection(copied_fd, sfd_prot, sfd_prot_a);
        }
    }

    // Add new canvas (output of transformation)
    auto out_canvas_w = static_cast<int64_t>(std::round(geometry.canvas_dims.width));
    auto out_canvas_h = static_cast<int64_t>(std::round(geometry.canvas_dims.height));
    auto* new_cvs = fdl_context_add_canvas(
        out_ctx,
        new_canvas_id,
        canvas_label.c_str(),
        source_canvas_id_s.c_str(),
        out_canvas_w,
        out_canvas_h,
        target_squeeze);

    // Set effective dimensions on new canvas
    bool const has_eff = fdl_dimensions_is_zero(geometry.effective_dims) == 0;
    if (has_eff) {
        fdl_dimensions_i64_t const eff_dims = {
            static_cast<int64_t>(std::round(geometry.effective_dims.width)),
            static_cast<int64_t>(std::round(geometry.effective_dims.height))};
        fdl_canvas_set_effective_dimensions(new_cvs, eff_dims, geometry.effective_anchor);
    }

    // Build framing decision ID
    std::string const fd_id = std::string(new_canvas_id).append("-").append(source_fi_id_s);

    // Add new framing decision
    auto* new_fd = fdl_canvas_add_framing_decision(
        new_cvs,
        fd_id.c_str(),
        (new_fd_name != nullptr) ? new_fd_name : "",
        source_fi_id_s.c_str(),
        geometry.framing_dims.width,
        geometry.framing_dims.height,
        geometry.framing_anchor.x,
        geometry.framing_anchor.y);

    // Set protection if present
    if (fdl_dimensions_is_zero(geometry.protection_dims) == 0) {
        fdl_framing_decision_set_protection(new_fd, geometry.protection_dims, geometry.protection_anchor);
    }

    // Copy canvas template into output FDL
    std::string const tmpl_id_s = safe_copy(fdl_canvas_template_get_id(tmpl));
    auto* out_ct = fdl_doc_add_canvas_template(
        out_doc,
        tmpl_id_s.c_str(),
        label_str.c_str(),
        target_dims_i.width,
        target_dims_i.height,
        target_squeeze,
        fit_source,
        fit_method,
        h_align,
        v_align,
        rounding);

    if (has_preserve) {
        fdl_canvas_template_set_preserve_from_source_canvas(out_ct, preserve_path);
    }
    if (has_max_dims) {
        fdl_canvas_template_set_maximum_dimensions(out_ct, max_dims_i);
    }
    if (pad_to_max) {
        fdl_canvas_template_set_pad_to_maximum(out_ct, FDL_TRUE);
    }

    // Store computed transformation values as custom attributes
    fdl_canvas_set_custom_attr_float(new_cvs, FDL_ATTR_SCALE_FACTOR, scale_factor);
    fdl_canvas_set_custom_attr_point_f64(new_cvs, FDL_ATTR_CONTENT_TRANSLATION, content_translation);
    fdl_canvas_set_custom_attr_dims_f64(new_cvs, FDL_ATTR_SCALED_BOUNDING_BOX, scaled_bounding_box);

    // Populate result
    result.output_fdl = out_doc;
    result.context_label = fdl_strdup(label_str.c_str());
    result.canvas_id = fdl_strdup(new_canvas_id);
    result.framing_decision_id = fdl_strdup(fd_id.c_str());
    result.error = nullptr;

    return result;
}

} // namespace

/** @} */ // end File-scope helpers

namespace {

struct exact_pipeline_result_t {
    bool ok = false;
    fdl_geometry_t geometry = {};
    double scale_factor = 0.0;
    fdl_point_f64_t content_translation = {0.0, 0.0};
    fdl_dimensions_f64_t scaled_bounding_box = {0.0, 0.0};
};

/// Phases 4-9c of apply_canvas_template in exact arithmetic over integer type I (see fdl_exact_geometry.h).
template<class I>
exact_pipeline_result_t run_exact_pipeline(
    fdl_geometry_t const& raw,
    fdl_point_f64_t anchor_offset_d,
    fdl_dimensions_f64_t fit_dims_d,
    double input_squeeze,
    double target_squeeze,
    fdl_geometry_path_t fit_source,
    fdl_dimensions_f64_t target_dims,
    bool has_max_dims,
    double max_w,
    double max_h,
    bool pad_to_max,
    fdl_fit_method_t fit_method,
    fdl_halign_t h_align,
    fdl_valign_t v_align,
    fdl_round_strategy_t rounding) {
    using namespace fdl::detail::xg;
    using Q = QT<I>;
    exact_pipeline_result_t out;
    Ctx c;

    // Scale factor (exact): width or height ratio, chosen by exact cross-multiplication.
    Q const ssq = from_double<I>(c, input_squeeze);
    Q const tsq = from_double<I>(c, target_squeeze);
    Q const fnw = mul(c, from_double<I>(c, fit_dims_d.width), ssq);
    Q const fnh = from_double<I>(c, fit_dims_d.height);
    Q const tnw = mul(c, from_double<I>(c, target_dims.width), tsq);
    Q const tnh = from_double<I>(c, target_dims.height);
    if (!c.ok || q_is_zero(fnw) || q_is_zero(fnh)) {
        return out;
    }
    int const ratio_cmp = cmp(c, mul(c, tnw, fnh), mul(c, tnh, fnw));
    bool width_drives = true;
    switch (fit_method) {
    case FDL_FIT_METHOD_FIT_ALL:
        width_drives = (ratio_cmp <= 0);
        break;
    case FDL_FIT_METHOD_FILL:
        width_drives = (ratio_cmp >= 0);
        break;
    case FDL_FIT_METHOD_WIDTH:
        width_drives = true;
        break;
    case FDL_FIT_METHOD_HEIGHT:
        width_drives = false;
        break;
    default:
        return out;
    }
    Q const num = width_drives ? tnw : tnh;
    Q const den = width_drives ? fnw : fnh;

    QGeom<I> g = q_geom<I>(c, raw);
    g = fill_gaps(c, g, q_pt<I>(c, anchor_offset_d));

    // Scale: (v * source_squeeze * num) / (den * target_squeeze) on x / widths, (v * num) / den on y / heights.
    auto sx = [&](Q const& v) { return div(c, mul(c, mul(c, v, ssq), num), mul(c, den, tsq)); };
    auto sy = [&](Q const& v) { return div(c, mul(c, v, num), den); };
    auto sd = [&](QDims<I> const& d) { return QDims<I>{sx(d.w), sy(d.h)}; };
    auto sp = [&](QPt<I> const& p) { return QPt<I>{sx(p.x), sy(p.y)}; };
    g = {sd(g.canvas), sd(g.eff), sd(g.prot), sd(g.fram), sp(g.eff_a), sp(g.prot_a), sp(g.fram_a)};

    QDims<I> scaled_fit;
    QPt<I> scaled_fit_anchor;
    layer(g, fit_source, &scaled_fit, &scaled_fit_anchor);
    QDims<I> const scaled_bbox = g.canvas;

    // Output size per axis.
    Q const max_wq = from_double<I>(c, max_w);
    Q const max_hq = from_double<I>(c, max_h);
    auto out_size = [&](Q const& canvas_size, Q const& max_size) {
        if (has_max_dims && pad_to_max) {
            return max_size;
        }
        if (has_max_dims && cmp(c, canvas_size, max_size) > 0) {
            return max_size;
        }
        return canvas_size;
    };
    Q const out_w = out_size(g.canvas.w, max_wq);
    Q const out_h = out_size(g.canvas.h, max_hq);

    // Resolve an unset (0) target on the non-driving axis.
    bool const width_would_crop = has_max_dims && cmp(c, scaled_bbox.w, max_wq) > 0;
    bool const height_would_crop = has_max_dims && cmp(c, scaled_bbox.h, max_hq) > 0;
    QDims<I> target = q_dims<I>(c, target_dims);
    if (width_drives) {
        if (!height_would_crop && q_is_zero(target.h)) {
            target.h = scaled_bbox.h;
        }
    } else {
        if (!width_would_crop && q_is_zero(target.w)) {
            target.w = scaled_bbox.w;
        }
    }

    Q factor_h = q_half<I>();
    if (h_align == FDL_HALIGN_LEFT) {
        factor_h = q_zero<I>();
    } else if (h_align == FDL_HALIGN_RIGHT) {
        factor_h = q_from_int<I>(kOne);
    }
    Q factor_v = q_half<I>();
    if (v_align == FDL_VALIGN_TOP) {
        factor_v = q_zero<I>();
    } else if (v_align == FDL_VALIGN_BOTTOM) {
        factor_v = q_from_int<I>(kOne);
    }
    Q const shift_x = alignment_shift(
        c,
        scaled_fit.w,
        scaled_fit_anchor.x,
        out_w,
        g.canvas.w,
        target.w,
        h_align == FDL_HALIGN_CENTER,
        factor_h,
        pad_to_max);
    Q const shift_y = alignment_shift(
        c,
        scaled_fit.h,
        scaled_fit_anchor.y,
        out_h,
        g.canvas.h,
        target.h,
        v_align == FDL_VALIGN_CENTER,
        factor_v,
        pad_to_max);
    QPt<I> content_translation = {shift_x, shift_y};
    g.canvas = {out_w, out_h};

    // Offset (theoretical anchors may be negative), clamp to >= 0, crop.
    QPt<I> const theo_eff = {add(c, g.eff_a.x, shift_x), add(c, g.eff_a.y, shift_y)};
    QPt<I> const theo_prot = {add(c, g.prot_a.x, shift_x), add(c, g.prot_a.y, shift_y)};
    QPt<I> const theo_fram = {add(c, g.fram_a.x, shift_x), add(c, g.fram_a.y, shift_y)};
    Q const zero = q_zero<I>();
    g.eff_a = {qmax(c, theo_eff.x, zero), qmax(c, theo_eff.y, zero)};
    g.prot_a = {qmax(c, theo_prot.x, zero), qmax(c, theo_prot.y, zero)};
    g.fram_a = {qmax(c, theo_fram.x, zero), qmax(c, theo_fram.y, zero)};

    QDims<I> vis_eff = crop_dim(c, g.eff, theo_eff, g.eff_a, g.canvas);
    QDims<I> vis_prot = crop_dim(c, g.prot, theo_prot, g.prot_a, g.canvas);
    QDims<I> vis_fram = crop_dim(c, g.fram, theo_fram, g.fram_a, g.canvas);
    vis_eff = clamp_dims(c, vis_eff, g.canvas);
    if (!dims_zero(vis_prot)) {
        vis_prot = clamp_dims(c, vis_prot, vis_eff);
    }
    QDims<I> const parent = dims_zero(vis_prot) ? vis_eff : vis_prot;
    vis_fram = clamp_dims(c, vis_fram, parent);
    g.eff = vis_eff;
    g.prot = vis_prot;
    g.fram = vis_fram;

    // Round integer-typed fields once, at the end, and fold the canvas delta into the content translation.
    QDims<I> const pre_round_canvas = g.canvas;
    g = geometry_round(c, g, rounding);
    content_translation.x = add(c, content_translation.x, mul(c, sub(c, g.canvas.w, pre_round_canvas.w), q_half<I>()));
    content_translation.y = add(c, content_translation.y, mul(c, sub(c, g.canvas.h, pre_round_canvas.h), q_half<I>()));

    Q const scale = div(c, num, den);

    if (!c.ok) {
        return out;
    }
    out.geometry.canvas_dims = out_dims(c, g.canvas);
    out.geometry.effective_dims = out_dims(c, g.eff);
    out.geometry.protection_dims = out_dims(c, g.prot);
    out.geometry.framing_dims = out_dims(c, g.fram);
    out.geometry.effective_anchor = out_pt(c, g.eff_a);
    out.geometry.protection_anchor = out_pt(c, g.prot_a);
    out.geometry.framing_anchor = out_pt(c, g.fram_a);
    out.content_translation = out_pt(c, content_translation);
    out.scaled_bounding_box = out_dims(c, scaled_bbox);
    out.scale_factor = to_double(c, scale);
    out.ok = c.ok;
    return out;
}

} // namespace

namespace fdl::detail {

fdl_template_result_t apply_canvas_template(
    const fdl_canvas_template_t* tmpl,
    const fdl_canvas_t* source_canvas,
    const fdl_framing_decision_t* source_framing,
    const char* new_canvas_id,
    const char* new_fd_name,
    const char* source_context_label,
    const char* context_creator) {

    fdl_template_result_t result = {};

    if ((tmpl == nullptr) || (source_canvas == nullptr) || (source_framing == nullptr) || (new_canvas_id == nullptr)) {
        result.error = fdl_strdup("NULL parameter");
        return result;
    }

    // --- Read template fields ---
    double input_squeeze = fdl_canvas_get_anamorphic_squeeze(source_canvas);
    if (input_squeeze == 0.0) {
        input_squeeze = fdl::constants::kIdentitySqueeze;
    }

    double target_squeeze = fdl_canvas_template_get_target_anamorphic_squeeze(tmpl);
    if (target_squeeze == 0.0) {
        target_squeeze = input_squeeze;
    }

    fdl_fit_method_t const fit_method = fdl_canvas_template_get_fit_method(tmpl);
    fdl_geometry_path_t const fit_source = fdl_canvas_template_get_fit_source(tmpl);
    fdl_halign_t const h_align = fdl_canvas_template_get_alignment_method_horizontal(tmpl);
    fdl_valign_t const v_align = fdl_canvas_template_get_alignment_method_vertical(tmpl);
    bool const has_preserve = fdl_canvas_template_has_preserve_from_source_canvas(tmpl) != 0;
    fdl_geometry_path_t const preserve_path =
        has_preserve ? fdl_canvas_template_get_preserve_from_source_canvas(tmpl) : FDL_GEOMETRY_PATH_CANVAS_DIMENSIONS;

    bool const has_max_dims = fdl_canvas_template_has_maximum_dimensions(tmpl) != 0;
    fdl_dimensions_i64_t const max_dims_i =
        has_max_dims ? fdl_canvas_template_get_maximum_dimensions(tmpl) : fdl_dimensions_i64_t{0, 0};
    auto max_w = static_cast<double>(max_dims_i.width);
    auto max_h = static_cast<double>(max_dims_i.height);
    bool const pad_to_max = fdl_canvas_template_get_pad_to_maximum(tmpl) != 0;

    fdl_round_strategy_t const rounding = fdl_canvas_template_get_round(tmpl);

    // Spec 7.4.12: "If maximum_dimensions is defined and pad_to_maximum =
    // true, then round has no effect due to maximum_dimensions already being
    // defined."  In the deferred-rounding pipeline this is satisfied
    // automatically: canvas_dims is set to max_dims (integer) before the
    // final geometry_round, so its rounding delta is zero and no anchor
    // shift occurs.  Effective_dims may still require integerization and is
    // rounded normally.

    fdl_dimensions_i64_t const target_dims_i = fdl_canvas_template_get_target_dimensions(tmpl);
    fdl_dimensions_f64_t const target_dims = {
        static_cast<double>(target_dims_i.width), static_cast<double>(target_dims_i.height)};

    // --- Validate that fit_source and preserve paths exist in source ---
    auto validate_path_exists = [&](fdl_geometry_path_t path, const char* field_name) -> bool {
        if (path == FDL_GEOMETRY_PATH_CANVAS_EFFECTIVE_DIMENSIONS &&
            fdl_canvas_has_effective_dimensions(source_canvas) == 0) {
            std::string msg = "Template ";
            msg += field_name;
            msg += " references 'canvas.effective_dimensions' but the source canvas "
                   "does not have effective_dimensions defined.";
            result.error = fdl_strdup(msg.c_str());
            return false;
        }
        if (path == FDL_GEOMETRY_PATH_FRAMING_PROTECTION_DIMENSIONS &&
            fdl_framing_decision_has_protection(source_framing) == 0) {
            std::string msg = "Template ";
            msg += field_name;
            msg += " references 'framing_decision.protection_dimensions' but the source "
                   "framing decision does not have protection_dimensions defined.";
            result.error = fdl_strdup(msg.c_str());
            return false;
        }
        return true;
    };

    if (!validate_path_exists(fit_source, "fit_source")) {
        return result;
    }
    if (has_preserve && !validate_path_exists(preserve_path, "preserve_from_source_canvas")) {
        return result;
    }

    // --- Phase 3: Populate source geometry ---
    fdl_geometry_t geometry = {};

    if (has_preserve) {
        populate_from_path(geometry, preserve_path, source_canvas, source_framing);
    }
    // Populate from fit_source (may overwrite preserve values for overlapping layers)
    populate_from_path(geometry, fit_source, source_canvas, source_framing);

    // --- Phase 4: Prepare hierarchy and calculate anchor offset ---
    fdl_dimensions_f64_t fit_dims;
    fdl_point_f64_t fit_anchor_raw;
    fdl_geometry_get_dims_anchor_from_path(&geometry, fit_source, &fit_dims, &fit_anchor_raw);

    fdl_point_f64_t anchor_offset = fit_anchor_raw;
    if (has_preserve) {
        fdl_dimensions_f64_t preserve_dims;
        fdl_point_f64_t preserve_anchor;
        fdl_geometry_get_dims_anchor_from_path(&geometry, preserve_path, &preserve_dims, &preserve_anchor);
        if (fdl_dimensions_is_zero(preserve_dims) == 0) {
            anchor_offset = preserve_anchor;
        }
    }

    fdl_geometry_t const geometry_raw = geometry;
    geometry = fdl_geometry_fill_hierarchy_gaps(geometry, anchor_offset);

    // --- Exact path (phases 4-9c) ---
    // The whole geometry pipeline is evaluated in exact rational arithmetic and converted to double once, at the end
    // (see fdl_exact_geometry.h).  __int128 is tried first, then 256-bit integers where a calculation overflows it.
    // The double pipeline below runs only if both overflow, or for non-finite inputs.
    {
        auto attempt = [&](auto tag) {
            return run_exact_pipeline<decltype(tag)>(
                geometry_raw,
                anchor_offset,
                fit_dims,
                input_squeeze,
                target_squeeze,
                fit_source,
                target_dims,
                has_max_dims,
                max_w,
                max_h,
                pad_to_max,
                fit_method,
                h_align,
                v_align,
                rounding);
        };
        exact_pipeline_result_t xr;
#ifdef __SIZEOF_INT128__
        xr = attempt(fdl::detail::bi::i128{});
#endif
        if (!xr.ok) {
            xr = attempt(fdl::detail::bi::I256{});
        }
        if (xr.ok) {
            return build_template_output_document(
                tmpl,
                source_canvas,
                source_framing,
                new_canvas_id,
                new_fd_name,
                source_context_label,
                context_creator,
                xr.geometry,
                xr.scale_factor,
                xr.content_translation,
                xr.scaled_bounding_box,
                target_squeeze);
        }
    }

    // --- Calculate scale factor ---
    fdl_dimensions_f64_t const fit_norm = fdl_dimensions_normalize(fit_dims, input_squeeze);
    fdl_dimensions_f64_t const target_norm = fdl_dimensions_normalize(target_dims, target_squeeze);
    auto const scale_ratio = fdl::detail::calculate_scale_ratio(fit_norm, target_norm, fit_method);
    double const scale_factor = scale_ratio.numerator / scale_ratio.denominator;

    // --- Phase 5: Scale (no rounding yet) ---
    // Use ratio-based scaling: (value * numerator) / denominator preserves precision
    // for integer inputs, avoiding IEEE 754 rounding errors in the scale factor.
    //
    // Rounding is deferred to a single step at the end of the pipeline
    // (after crop).  Keeping all fields float through alignment/offset/crop
    // avoids intermediate quantization and lets the final round absorb
    // schema-integer deltas symmetrically via anchor shifts.
    geometry = fdl::detail::geometry_normalize_and_scale_ratio(
        geometry, input_squeeze, scale_ratio.numerator, scale_ratio.denominator, target_squeeze);

    // Extract scaled values BEFORE crop
    fdl_dimensions_f64_t scaled_fit;
    fdl_point_f64_t scaled_fit_anchor;
    fdl_geometry_get_dims_anchor_from_path(&geometry, fit_source, &scaled_fit, &scaled_fit_anchor);
    // Stored as `_scaled_bounding_box` custom attribute — unrounded float by
    // design.  Captured here (post-scale, pre-round) so downstream consumers
    // see the exact scaled canvas extent, independent of the final rounded
    // canvas.dimensions.
    fdl_dimensions_f64_t const scaled_bounding_box = geometry.canvas_dims;

    // --- Phases 6-8: Output canvas size and content translation ---
    double const out_w = fdl_output_size_for_axis(
        geometry.canvas_dims.width, max_w, has_max_dims ? FDL_TRUE : FDL_FALSE, pad_to_max ? FDL_TRUE : FDL_FALSE);
    double const out_h = fdl_output_size_for_axis(
        geometry.canvas_dims.height, max_h, has_max_dims ? FDL_TRUE : FDL_FALSE, pad_to_max ? FDL_TRUE : FDL_FALSE);

    // Spec 7.4.4/7.4.7: target_dimensions on the axis that did NOT drive
    // the scale ratio may be left unset by the author ("may be calculated
    // by the application and not predefined by the user"). The schema's
    // sentinel for "unset" on that axis is target_dimensions == 0 (see
    // target_dimensions_int in the schema, which — unlike every other
    // dimensions field — permits 0). When that sentinel is present, the
    // real value is the scaled, preserve-extended canvas on that axis,
    // captured above as `scaled_bounding_box`. Any nonzero value is a
    // real, author-provided target and is used as-is.
    //
    // This applies identically to fit_all/fill: they are not a distinct
    // sizing model, just an automatic choice of *which* axis drives the
    // scale — once that axis is chosen, the other axis's target_dimensions
    // is resolved exactly as it would be had the user picked that axis's
    // fit_method explicitly.
    bool width_drives_scale;
    switch (fit_method) {
    case FDL_FIT_METHOD_WIDTH:
        width_drives_scale = true;
        break;
    case FDL_FIT_METHOD_HEIGHT:
        width_drives_scale = false;
        break;
    default:
        // fit_all/fill: calculate_scale_ratio() already picked the driving
        // axis above; read it back from its result instead of redoing the
        // w_ratio/h_ratio comparison.
        width_drives_scale = scale_ratio.width_drives;
        break;
    }
    // The 0-sentinel substitution above is skipped when the axis instead
    // *crops* (scaled_bounding_box overflows maximum_dimensions — e.g.
    // fit_method "fill" deliberately overflows the non-driving axis, or
    // "width"/"height" can too when preserve extends far enough): in a
    // crop, target_dimensions is the real, load-bearing crop window, and
    // alignment_method genuinely determines which portion of the overflow
    // is kept. Substituting the overflowing scaled size there would
    // collapse the gap to zero and silently disable cropping alignment
    // (e.g. "right"/"bottom" would incorrectly behave like flush-left/top).
    bool const width_would_crop = has_max_dims && (scaled_bounding_box.width > max_w);
    bool const height_would_crop = has_max_dims && (scaled_bounding_box.height > max_h);
    fdl_dimensions_f64_t target_dims_resolved = target_dims;
    if (width_drives_scale) {
        if (!height_would_crop && target_dims.height == 0.0) {
            target_dims_resolved.height = scaled_bounding_box.height;
        }
    } else {
        if (!width_would_crop && target_dims.width == 0.0) {
            target_dims_resolved.width = scaled_bounding_box.width;
        }
    }

    bool const is_center_h = (h_align == FDL_HALIGN_CENTER);
    bool const is_center_v = (v_align == FDL_VALIGN_CENTER);
    double const af_h = alignment_factor_h(h_align);
    double const af_v = alignment_factor_v(v_align);

    double const shift_x = fdl_alignment_shift(
        scaled_fit.width,
        scaled_fit_anchor.x,
        out_w,
        geometry.canvas_dims.width,
        target_dims_resolved.width,
        is_center_h ? FDL_TRUE : FDL_FALSE,
        af_h,
        pad_to_max ? FDL_TRUE : FDL_FALSE);
    double const shift_y = fdl_alignment_shift(
        scaled_fit.height,
        scaled_fit_anchor.y,
        out_h,
        geometry.canvas_dims.height,
        target_dims_resolved.height,
        is_center_v ? FDL_TRUE : FDL_FALSE,
        af_v,
        pad_to_max ? FDL_TRUE : FDL_FALSE);

    // Pre-round alignment shift.  Phase 9c adds the canvas-rounding shift
    // before this is stored as the `_content_translation` custom attribute
    // (final, sub-pixel float translation of the scaled content).
    fdl_point_f64_t content_translation = {shift_x, shift_y};
    // Phase 8b/9 use the pre-round alignment shift (geometry is still float).
    fdl_point_f64_t const align_shift = content_translation;
    geometry.canvas_dims = {out_w, out_h};

    // --- Phase 8b: Apply offsets ---
    fdl_point_f64_t theo_eff;
    fdl_point_f64_t theo_prot;
    fdl_point_f64_t theo_fram;
    geometry = fdl_geometry_apply_offset(geometry, align_shift, &theo_eff, &theo_prot, &theo_fram);

    // --- Phase 9: Crop ---
    geometry = fdl_geometry_crop(geometry, theo_eff, theo_prot, theo_fram);

    // --- Phase 9b: Round integer-typed schema fields at the end ---
    // Rounds canvas_dims and effective_dims, absorbs the deltas symmetrically
    // into anchor positions (delta/2), enforces hierarchy, and clamps anchors
    // inside the canvas.
    //
    // Note: when pad_to_maximum + maximum_dimensions is active, canvas_dims
    // is already integer (taken from max_dims) so its rounding delta is zero
    // and no anchor shift occurs on that axis — matching spec 7.4.12's
    // "round has no effect" semantics for canvas.  Inner effective_dims may
    // still be fractional from float cropping and gets integerized here as
    // required by the schema.
    fdl_dimensions_f64_t const pre_round_canvas = geometry.canvas_dims;
    geometry = fdl_geometry_round(geometry, rounding);

    // --- Phase 9c: Finalize content_translation ---
    // fdl_geometry_round moves every anchor by +canvas_delta/2 to keep the
    // crop centered on the rounded canvas.  That is a real displacement of
    // the scaled content relative to the canvas origin, so it is folded into
    // the stored translation: `_content_translation` is the FINAL translation
    // that places the scaled (unrounded) content so that it agrees with the
    // anchors written to the FDL.  Only the canvas delta is added: the
    // effective-box ceil nudge and anchor clamping only re-fit the integer
    // crop rectangle, they do not move the content.
    content_translation.x += (geometry.canvas_dims.width - pre_round_canvas.width) / fdl::constants::kCenterDivisor;
    content_translation.y += (geometry.canvas_dims.height - pre_round_canvas.height) / fdl::constants::kCenterDivisor;

    // --- Phase 10: Build output FDL document ---
    return build_template_output_document(
        tmpl,
        source_canvas,
        source_framing,
        new_canvas_id,
        new_fd_name,
        source_context_label,
        context_creator,
        geometry,
        scale_factor,
        content_translation,
        scaled_bounding_box,
        target_squeeze);
}

} // namespace fdl::detail
