# SPDX-FileCopyrightText: 2024-present American Society Of Cinematographers
# SPDX-License-Identifier: Apache-2.0
"""
Regression tests for floating-point noise in template application.

Each scenario under resources/FDL/EdgeCases/float_noise applies a canvas template to a source FDL where
binary floating-point noise (e.g. 1920.0000000000002) used to flip a ceil/floor/round or the fit-axis choice
and produce an off-by-one canvas or effective dimension.  The expected result FDL holds the intended values.
"""

import json
import uuid
from pathlib import Path

import pytest

from fdl import read_from_file

FOLDER = Path(__file__).parents[4] / "resources" / "FDL" / "EdgeCases" / "float_noise"
SCENARIOS = json.loads((FOLDER / "scenarios.json").read_text())
TOLERANCE = 1e-6


def _find(items, key_values):
    for item in items:
        if any(getattr(item, attr, None) == value for attr, value in key_values):
            return item
    return None


def _source_dir(scenario):
    """Scenario folder, or the shared source directory (relative to the FDL resources root) the scenario names."""
    if "source_dir" in scenario:
        return FOLDER.parents[1] / scenario["source_dir"]
    return FOLDER / scenario["scenario"]


def _apply(scenario):
    folder = FOLDER / scenario["scenario"]
    source = read_from_file(_source_dir(scenario) / scenario["source_fdl"])
    template_fdl = read_from_file(folder / scenario["template"])

    context = _find(source.contexts, [("label", scenario["context"])])
    assert context is not None, f"context {scenario['context']!r} not found"
    canvas = _find(context.canvases, [("id", scenario["canvas"]), ("label", scenario["canvas"])])
    assert canvas is not None, f"canvas {scenario['canvas']!r} not found"
    framing = _find(canvas.framing_decisions, [("framing_intent_id", scenario["framing_intent"])])
    assert framing is not None, f"framing intent {scenario['framing_intent']!r} not found"
    template = template_fdl.canvas_templates[0]

    return template.apply(
        source_canvas=canvas,
        source_framing=framing,
        new_canvas_id=uuid.UUID("12345678-1234-5678-1234-567812345678").hex[:30],
        new_fd_name="",
        source_context_label=context.label,
        context_creator="Test",
    )


def _expected(scenario):
    folder = FOLDER / scenario["scenario"]
    fdl = read_from_file(folder / scenario["result_fdl"])
    canvas = fdl.contexts[-1].canvases[-1]
    return canvas, canvas.framing_decisions[0]


def _close(a, b):
    return abs(a - b) <= TOLERANCE


@pytest.mark.parametrize("scenario", SCENARIOS, ids=[s["scenario"] for s in SCENARIOS])
def test_float_noise_scenario(scenario):
    result = _apply(scenario)
    exp_canvas, exp_fd = _expected(scenario)

    assert result.canvas.dimensions.width == exp_canvas.dimensions.width
    assert result.canvas.dimensions.height == exp_canvas.dimensions.height

    if exp_canvas.effective_dimensions is not None:
        eff = result.canvas.effective_dimensions
        assert eff is not None
        assert eff.width == exp_canvas.effective_dimensions.width
        assert eff.height == exp_canvas.effective_dimensions.height
        assert _close(result.canvas.effective_anchor_point.x, exp_canvas.effective_anchor_point.x)
        assert _close(result.canvas.effective_anchor_point.y, exp_canvas.effective_anchor_point.y)

    assert _close(result.framing_decision.dimensions.width, exp_fd.dimensions.width)
    assert _close(result.framing_decision.dimensions.height, exp_fd.dimensions.height)
    assert _close(result.framing_decision.anchor_point.x, exp_fd.anchor_point.x)
    assert _close(result.framing_decision.anchor_point.y, exp_fd.anchor_point.y)


def _output_attrs(result):
    """The custom attributes written on the new canvas."""
    doc = json.loads(result.fdl.as_json())
    for context in doc["contexts"]:
        for canvas in context["canvases"]:
            if canvas["id"] == result.canvas.id:
                return canvas
    raise AssertionError("output canvas not found")


@pytest.mark.parametrize("scenario", SCENARIOS, ids=[s["scenario"] for s in SCENARIOS])
def test_float_noise_scenario_custom_attributes(scenario):
    """_scale_factor, _content_translation and _scaled_bounding_box agree with the expected result."""
    got = _output_attrs(_apply(scenario))
    expected_doc = json.loads((FOLDER / scenario["scenario"] / scenario["result_fdl"]).read_text())
    expected = expected_doc["contexts"][-1]["canvases"][-1]

    assert _close(got["_scale_factor"], expected["_scale_factor"])
    for key in ("x", "y"):
        assert _close(got["_content_translation"][key], expected["_content_translation"][key])
    for key in ("width", "height"):
        assert _close(got["_scaled_bounding_box"][key], expected["_scaled_bounding_box"][key])


def _output_effective(scenario):
    result = _apply(scenario)
    eff = result.canvas.effective_dimensions
    return (eff.width, eff.height), _output_attrs(result)


def _scenario(name):
    return next(s for s in SCENARIOS if s["scenario"] == name)


def test_scen_37_chained_source_is_exact_and_gives_the_intended_result():
    """Scen_37: a chained result whose stored values are exactly representable gives the intended integers."""
    source = (FOLDER / "Scen_37_ChainedResult_CeilNoise" / "B_ChainedScen5B_4448x3096_1x.fdl").read_text()
    assert "212.9999999999998" not in source

    size, attrs = _output_effective(_scenario("Scen_37_ChainedResult_CeilNoise"))
    # Height drives the fit: 2160 / 2400 = 9/10, so the scaled protection width is 4266 * 9/10 / 2 = 1919.7,
    # and the effective width is its ceil.
    assert attrs["_scale_factor"] == 0.9
    assert attrs["_scaled_bounding_box"]["width"] == 1919.7
    assert size == (1920, 2160)


def test_scen_43_stored_noise_is_followed_literally():
    """Scen_43 shows the problem on purpose: stored noise in the source is followed, not corrected.

    The source is a published chained result that stores 212.9999999999998 and repeating decimals rounded to a double.
    Taken literally these put the scaled width a hair above 1920, so the effective width is 1921 where the intended
    value is 1920.  Treating values within a tolerance of an integer as that integer is deferred to spec 2.1.
    """
    source = (FOLDER / "Scen_43_StoredNoise_LiteralCeil" / "B_ChainedScen5B_4448x3096_1x.fdl").read_text()
    assert "212.9999999999998" in source

    size, _ = _output_effective(_scenario("Scen_43_StoredNoise_LiteralCeil"))
    assert size == (1921, 2160)


def test_scen_44_stored_noise_can_move_the_canvas():
    """Scen_44 shows the problem on the canvas: a stored framing width of 3640.8888888888887 (3640 and 8/9 rounded
    to a double, 1.9e-13 low) makes the exact fit scale put the height at 2430 plus 1.3e-13.  The effective height
    is then 2431 and the even/up canvas height 2432, where the intended values are 2430 and 2430.
    """
    source = (FOLDER.parent / "generated" / "source" / "test_squeeze_1_5_source.fdl").read_text()
    assert "3640.8888888888887" in source

    result = _apply(_scenario("Scen_44_StoredNoise_CanvasGrows"))
    assert (result.canvas.dimensions.width, result.canvas.dimensions.height) == (4320, 2432)
    assert (result.canvas.effective_dimensions.width, result.canvas.effective_dimensions.height) == (4320, 2431)
