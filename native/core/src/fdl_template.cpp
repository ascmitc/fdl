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
#include "fdl_geometry.h"
#include "fdl_exact.h"
#include "fdl_pipeline.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace {

// PROTOTYPE: exact (rational) scale step.  See fdl_exact.h.
struct exact_scale_t {
    bool ok = false;
    bool width_drives = false;
    double scale_factor = 0.0;
    fdl::detail::Q num;
    fdl::detail::Q den;
    fdl::detail::Q source_squeeze;
    fdl::detail::Q target_squeeze;
};

exact_scale_t make_exact_scale(
    fdl_dimensions_f64_t fit_dims,
    double input_squeeze,
    fdl_dimensions_f64_t target_dims,
    double target_squeeze,
    fdl_fit_method_t fit_method) {
    using fdl::detail::Q;
    exact_scale_t e;
    Q const ssq = Q::from_double(input_squeeze);
    Q const tsq = Q::from_double(target_squeeze);
    Q const fnw = Q::from_double(fit_dims.width) * ssq;
    Q const fnh = Q::from_double(fit_dims.height);
    Q const tnw = Q::from_double(target_dims.width) * tsq;
    Q const tnh = Q::from_double(target_dims.height);
    if (!fnw.ok || !fnh.ok || !tnw.ok || !tnh.ok || fnw.n == 0 || fnh.n == 0) {
        return e;
    }
    // w_ratio = tnw/fnw, h_ratio = tnh/fnh  ->  compare by cross-multiplication (exact).
    int const cmp = fdl::detail::compare(tnw * fnh, tnh * fnw);
    bool width = true;
    switch (fit_method) {
    case FDL_FIT_METHOD_FIT_ALL:
        width = (cmp <= 0);
        break;
    case FDL_FIT_METHOD_FILL:
        width = (cmp >= 0);
        break;
    case FDL_FIT_METHOD_WIDTH:
        width = true;
        break;
    case FDL_FIT_METHOD_HEIGHT:
        width = false;
        break;
    default:
        return e;
    }
    e.width_drives = width;
    e.num = width ? tnw : tnh;
    e.den = width ? fnw : fnh;
    e.source_squeeze = ssq;
    e.target_squeeze = tsq;
    Q const f = e.num / e.den;
    e.ok = f.ok && ssq.ok && tsq.ok && e.den.n != 0;
    e.scale_factor = e.ok ? f.to_double() : 0.0;
    return e;
}

// (value * source_squeeze * num) / (den * target_squeeze) for x / widths; (value * num) / den for y / heights.
double exact_x(double v, exact_scale_t const& e, bool* ok) {
    using fdl::detail::Q;
    Q const r = (Q::from_double(v) * e.source_squeeze * e.num) / (e.den * e.target_squeeze);
    *ok = *ok && r.ok;
    return r.ok ? r.to_double() : 0.0;
}

double exact_y(double v, exact_scale_t const& e, bool* ok) {
    using fdl::detail::Q;
    Q const r = (Q::from_double(v) * e.num) / e.den;
    *ok = *ok && r.ok;
    return r.ok ? r.to_double() : 0.0;
}

fdl_dimensions_f64_t exact_dims(fdl_dimensions_f64_t d, exact_scale_t const& e, bool* ok) {
    return {exact_x(d.width, e, ok), exact_y(d.height, e, ok)};
}

fdl_point_f64_t exact_point(fdl_point_f64_t p, exact_scale_t const& e, bool* ok) {
    return {exact_x(p.x, e, ok), exact_y(p.y, e, ok)};
}

} // namespace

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

    geometry = fdl_geometry_fill_hierarchy_gaps(geometry, anchor_offset);

    // --- Calculate scale factor ---
    fdl_dimensions_f64_t const fit_norm = fdl_dimensions_normalize(fit_dims, input_squeeze);
    fdl_dimensions_f64_t const target_norm = fdl_dimensions_normalize(target_dims, target_squeeze);
    auto const scale_ratio = fdl::detail::calculate_scale_ratio(fit_norm, target_norm, fit_method);
    exact_scale_t const exact = make_exact_scale(fit_dims, input_squeeze, target_dims, target_squeeze, fit_method);
    double const scale_factor = exact.ok ? exact.scale_factor : scale_ratio.numerator / scale_ratio.denominator;

    // --- Phase 5: Scale (no rounding yet) ---
    // Use ratio-based scaling: (value * numerator) / denominator preserves precision
    // for integer inputs, avoiding IEEE 754 rounding errors in the scale factor.
    //
    // Rounding is deferred to a single step at the end of the pipeline
    // (after crop).  Keeping all fields float through alignment/offset/crop
    // avoids intermediate quantization and lets the final round absorb
    // schema-integer deltas symmetrically via anchor shifts.
    bool exact_ok = exact.ok;
    if (exact_ok) {
        fdl_geometry_t g = geometry;
        g.canvas_dims = exact_dims(geometry.canvas_dims, exact, &exact_ok);
        g.effective_dims = exact_dims(geometry.effective_dims, exact, &exact_ok);
        g.protection_dims = exact_dims(geometry.protection_dims, exact, &exact_ok);
        g.framing_dims = exact_dims(geometry.framing_dims, exact, &exact_ok);
        g.effective_anchor = exact_point(geometry.effective_anchor, exact, &exact_ok);
        g.protection_anchor = exact_point(geometry.protection_anchor, exact, &exact_ok);
        g.framing_anchor = exact_point(geometry.framing_anchor, exact, &exact_ok);
        if (exact_ok) {
            geometry = g;
        }
    }
    if (!exact_ok) {
        geometry = fdl::detail::geometry_normalize_and_scale_ratio(
            geometry, input_squeeze, scale_ratio.numerator, scale_ratio.denominator, target_squeeze);
    }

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
        width_drives_scale = exact_ok ? exact.width_drives : (scale_ratio.denominator == fit_norm.width);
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
