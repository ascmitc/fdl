// SPDX-FileCopyrightText: 2024-present American Society Of Cinematographers
// SPDX-License-Identifier: Apache-2.0
/**
 * @file fdl_pipeline.h
 * @brief Internal pipeline helper functions for template application.
 *
 * Scale factor calculation, output sizing, alignment shift, and dimension clamping
 * — the building blocks of the canvas template application pipeline.
 */
#ifndef FDL_PIPELINE_INTERNAL_H
#define FDL_PIPELINE_INTERNAL_H

#include "fdl/fdl_core.h"

#include "fdl_constants.h"

namespace fdl::detail {

/**
 * @brief Scale factor represented as numerator / denominator.
 *
 * Keeping the ratio split avoids the precision loss inherent in computing
 * a single double when the quotient is not exactly representable in IEEE 754.
 * The scaling pipeline computes (value * numerator) / denominator instead of
 * value * (numerator / denominator), which is exact for integer inputs that
 * fit within 2^53.
 */
struct scale_ratio_t {
    double numerator = 0.0;
    double denominator = fdl::constants::kIdentityDenominator;
    /// True if the width ratio drives the scale.  Needed because comparing the denominator with the fit source's
    /// width is ambiguous when width and height are equal (e.g. a square fit source).
    bool width_drives = true;
};

/**
 * @brief Calculate scale factor based on fit method.
 * @param fit_norm    Normalized fit-source dimensions.
 * @param target_norm Normalized target dimensions.
 * @param fit_method  Fit method (width, height, fill, fit_all).
 * @return Scale factor (always > 0).
 */
double calculate_scale_factor(
    fdl_dimensions_f64_t fit_norm, fdl_dimensions_f64_t target_norm, fdl_fit_method_t fit_method);

/**
 * @brief Calculate scale ratio (numerator/denominator) based on fit method.
 *
 * Returns the numerator and denominator separately so that downstream
 * scaling can multiply before dividing, preserving precision.
 *
 * @param fit_norm    Normalized fit-source dimensions.
 * @param target_norm Normalized target dimensions.
 * @param fit_method  Fit method (width, height, fill, fit_all).
 * @return Scale ratio with separate numerator and denominator.
 */
scale_ratio_t calculate_scale_ratio(
    fdl_dimensions_f64_t fit_norm, fdl_dimensions_f64_t target_norm, fdl_fit_method_t fit_method);

/**
 * @brief Determine output canvas size for a single axis.
 * @param canvas_size  Scaled canvas size along this axis.
 * @param max_size     Maximum allowed size (from target dimensions).
 * @param has_max      Whether a maximum constraint exists.
 * @param pad_to_max   Whether to pad to maximum size.
 * @return Output size for this axis.
 */
double output_size_for_axis(double canvas_size, double max_size, bool has_max, bool pad_to_max);

/**
 * @brief Calculate content translation shift for a single axis.
 * @param fit_size      Fit-source size along this axis.
 * @param fit_anchor    Fit-source anchor along this axis.
 * @param output_size   Output canvas size along this axis.
 * @param canvas_size   Scaled canvas size along this axis.
 * @param target_size   Target size along this axis.
 * @param is_center     Whether alignment is centered.
 * @param align_factor  Alignment factor (0.0 = start, 0.5 = center, 1.0 = end).
 * @param pad_to_max    Whether padding is applied.
 * @return Shift amount in pixels.
 */
double alignment_shift(
    double fit_size,
    double fit_anchor,
    double output_size,
    double canvas_size,
    double target_size,
    bool is_center,
    double align_factor,
    bool pad_to_max);

/**
 * @brief Clamp dimensions to maximum bounds.
 * @param dims        Input dimensions.
 * @param clamp_dims  Maximum allowed dimensions.
 * @param out_delta   [out] Reduction applied to each axis (dims - result).
 * @return Clamped dimensions.
 */
fdl_dimensions_f64_t dimensions_clamp_to_dims(
    fdl_dimensions_f64_t dims, fdl_dimensions_f64_t clamp_dims, fdl_point_f64_t* out_delta);

} // namespace fdl::detail

#endif // FDL_PIPELINE_INTERNAL_H
