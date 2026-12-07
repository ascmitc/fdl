# SPDX-FileCopyrightText: 2024-present American Society Of Cinematographers
# SPDX-License-Identifier: Apache-2.0
"""
Regression tests for the exact-rational template pipeline.

Doubles such as 1.65 or 0.9090909090909091 (10/11 stored to 16 digits) are not exact, so a pipeline that works in
doubles adds noise at every step and can flip a ceil, a round or the choice of fit axis.  The pipeline reads every
stored value as its shortest decimal and keeps exact ratios until the single conversion to double at the end.
"""

import json
import uuid
from fractions import Fraction
from pathlib import Path

import pytest

from fdl import FDL, read_from_file

RESOURCES = Path(__file__).parents[4] / "resources" / "FDL"
PAR_CASES = json.loads((RESOURCES / "EdgeCases" / "float_noise" / "par_regression_cases.json").read_text())["cases"]


def _apply_document(document, new_canvas_id="out_"):
    """Apply the first template of an unvalidated FDL document to its first canvas and framing decision."""
    fdl_doc = FDL.parse(json.dumps(document).encode())
    context = fdl_doc.contexts[0]
    canvas = context.canvases[0]
    return fdl_doc.canvas_templates[0].apply(
        source_canvas=canvas,
        source_framing=canvas.framing_decisions[0],
        new_canvas_id=new_canvas_id,
        new_fd_name="",
        source_context_label=context.label,
        context_creator="Test",
    )


@pytest.mark.parametrize("case", PAR_CASES, ids=[c["label"] for c in PAR_CASES])
def test_broadcast_pixel_aspect_cases(case):
    """Integer canvas and effective dimensions equal the exact result (these cases also need 256-bit arithmetic)."""
    result = _apply_document(case["document"])
    canvas = result.canvas
    assert [canvas.dimensions.width, canvas.dimensions.height] == case["expected"]["canvas"]
    assert [canvas.effective_dimensions.width, canvas.effective_dimensions.height] == case["expected"]["effective"]


def test_fit_all_with_full_precision_squeezes_picks_the_height_axis():
    """The fit axis comes from an exact comparison; the stored _scale_factor is the height ratio, not the width one."""
    source_squeeze, target_squeeze = 1.2408378568469822, 1.4935507560039405
    fw, fh = 1724.39, 1609.73
    document = {
        "uuid": str(uuid.uuid4()),
        "version": {"major": 2, "minor": 0},
        "fdl_creator": "test",
        "framing_intents": [],
        "contexts": [
            {
                "label": "T",
                "canvases": [
                    {
                        "id": "C",
                        "label": "c",
                        "source_canvas_id": "C",
                        "dimensions": {"width": 2000, "height": 1800},
                        "anamorphic_squeeze": source_squeeze,
                        "framing_decisions": [
                            {
                                "id": "C-F",
                                "label": "f",
                                "framing_intent_id": "F",
                                "dimensions": {"width": fw, "height": fh},
                                "anchor_point": {"x": 100.0, "y": 50.0},
                            }
                        ],
                    }
                ],
            }
        ],
        "canvas_templates": [
            {
                "id": "T",
                "label": "t",
                "target_dimensions": {"width": 1473, "height": 1194},
                "target_anamorphic_squeeze": target_squeeze,
                "fit_source": "framing_decision.dimensions",
                "fit_method": "fit_all",
                "alignment_method_horizontal": "center",
                "alignment_method_vertical": "center",
                "round": {"even": "whole", "mode": "round"},
            }
        ],
    }
    result = _apply_document(document)
    attrs = json.loads(result.fdl.as_json())["contexts"][0]["canvases"][-1]

    def exact(value):
        return Fraction(repr(value))

    width_ratio = (1473 * exact(target_squeeze)) / (exact(fw) * exact(source_squeeze))
    height_ratio = Fraction(1194) / exact(fh)
    assert height_ratio < width_ratio  # height drives the fit
    assert attrs["_scale_factor"] == float(height_ratio)


def test_clean_inputs_give_clean_outputs():
    """Scen5 result B is chained from clean values; re-applying its template must not write 212.9999999999998."""
    folder = RESOURCES / "Scenarios_For_Implementers" / "Scen_5_Normalizing_LensSqueezeTo1"
    source = read_from_file(folder / "Results" / "Scen5-RESULT-B_4448x3096_1x_FramingChart.fdl")
    template = read_from_file(folder / "Scen_5_Normalizing_LensSqueezeTo1-CANVAS-TEMPLATE.fdl").canvas_templates[0]
    context = source.contexts[0]
    canvas = context.canvases[0]
    result = template.apply(
        source_canvas=canvas,
        source_framing=canvas.framing_decisions[0],
        new_canvas_id="out_",
        new_fd_name="",
        source_context_label=context.label,
        context_creator="Test",
    )
    assert result.framing_decision.anchor_point.x == 213.0
