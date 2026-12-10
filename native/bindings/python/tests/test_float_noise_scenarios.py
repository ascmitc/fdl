# SPDX-FileCopyrightText: 2024-present American Society Of Cinematographers
# SPDX-License-Identifier: Apache-2.0
"""
Regression tests for floating-point noise in template application.

Each scenario under resources/FDL/EdgeCases/float_noise applies a canvas template to a source FDL where binary
floating-point noise (a stored 1920.0000000000002, a fit width that lands 1 ulp above an integer, a tie that a
rounding error breaks) used to flip a ceil/floor/round or the fit-axis choice and produce an off-by-one canvas or
effective dimension.

The expectations are the INTENDED results: the integers the template would give if every stored value were the
number it was meant to be.  scenarios.json records those integers ("expected") and, per scenario, the intent (what
the stored values were meant to be and why the result follows).  Scen_43 and Scen_44 are the sources that store
noise (212.9999999999998 for 213, 3640.8888888888887 for 32768/9): their expected results are the intended values,
not what the stored digits would give if followed literally.  Scen_37 is the same chain as Scen_43 with exactly
representable stored values.

Scenarios are also registered in fdl.testing.scenario_config (35-44), so the parameterized template tests and the
imaging tests exercise them too; this module adds the intended-integer check and a full comparison of the output
canvas, including protection, anchors and the _scale_factor / _content_translation / _scaled_bounding_box
custom attributes.
"""

import json
import math
import uuid
from pathlib import Path

import pytest
from fdl.testing import SCENARIO_CONFIGS
from fdl_ffi import get_lib

from fdl import read_from_file

FOLDER = Path(__file__).parents[4] / "resources" / "FDL" / "EdgeCases" / "float_noise"
SCENARIOS = json.loads((FOLDER / "scenarios.json").read_text())
SCENARIO_IDS = [s["scenario"] for s in SCENARIOS]

_lib = get_lib()
REL_TOL, ABS_TOL = _lib.fdl_fp_rel_tol(), _lib.fdl_fp_abs_tol()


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


def _source_path(scenario):
    return _source_dir(scenario) / scenario["source_fdl"]


def _apply(scenario):
    folder = FOLDER / scenario["scenario"]
    source = read_from_file(_source_path(scenario))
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


def _output_canvas_json(result):
    """The new canvas as written to JSON, including custom attributes."""
    doc = json.loads(result.fdl.as_json())
    for context in doc["contexts"]:
        for canvas in context["canvases"]:
            if canvas["id"] == result.canvas.id:
                return canvas
    raise AssertionError("output canvas not found")


def _expected_canvas_json(scenario):
    doc = json.loads((FOLDER / scenario["scenario"] / scenario["result_fdl"]).read_text())
    return doc["contexts"][-1]["canvases"][-1]


def _scenario(name):
    return next(s for s in SCENARIOS if s["scenario"] == name)


def _diff(expected, actual, path=""):
    """Differences between two JSON values: integers and strings exactly, floats at the library tolerance."""
    if isinstance(expected, dict) and isinstance(actual, dict):
        out = []
        for key in sorted(set(expected) | set(actual)):
            if key not in expected or key not in actual:
                out.append(f"{path}/{key}: present in only one side")
            else:
                out.extend(_diff(expected[key], actual[key], f"{path}/{key}"))
        return out
    if isinstance(expected, list) and isinstance(actual, list):
        if len(expected) != len(actual):
            return [f"{path}: length {len(expected)} != {len(actual)}"]
        return [d for i, (e, a) in enumerate(zip(expected, actual)) for d in _diff(e, a, f"{path}[{i}]")]
    if isinstance(expected, bool) or isinstance(actual, bool) or not isinstance(expected, (int, float)):
        return [] if expected == actual else [f"{path}: {expected!r} != {actual!r}"]
    if isinstance(expected, int) and isinstance(actual, int):
        return [] if expected == actual else [f"{path}: {expected} != {actual}"]
    if math.isclose(expected, actual, rel_tol=REL_TOL, abs_tol=ABS_TOL):
        return []
    return [f"{path}: {expected!r} != {actual!r}"]


def test_scenarios_json_matches_registered_configs():
    """Every float_noise scenario is registered in scenario_config, with the same folder and template."""
    configs = {c.dir_name: c for c in SCENARIO_CONFIGS.values()}
    assert len(SCENARIOS) == 10
    for scenario in SCENARIOS:
        config = configs[scenario["scenario"]]
        variant = config.variants[0]
        assert config.template_filename == scenario["template"]
        assert config.result_pattern.format(variant=variant.fdl_basename) == scenario["result_fdl"]
        assert variant.fdl_basename + ".fdl" == scenario["source_fdl"]
        assert config.template_label == scenario["template_label"]
        assert (variant.canvas_label or config.canvas_label) == scenario["canvas"]
        assert (variant.context_label or config.context_label) == scenario["context"]
        assert config.framing_intent_id == scenario["framing_intent"]


@pytest.mark.parametrize("scenario", SCENARIOS, ids=SCENARIO_IDS)
def test_float_noise_scenario_intended_integers(scenario):
    """Canvas and effective dimensions are exactly the intended integers recorded in scenarios.json."""
    result = _apply(scenario)
    expected = scenario["expected"]
    assert [result.canvas.dimensions.width, result.canvas.dimensions.height] == expected["canvas_dimensions"]
    eff = result.canvas.effective_dimensions
    assert eff is not None
    assert [eff.width, eff.height] == expected["effective_dimensions"]


@pytest.mark.parametrize("scenario", SCENARIOS, ids=SCENARIO_IDS)
def test_float_noise_scenario_matches_expected_fdl(scenario):
    """The whole output canvas (dimensions, effective area, framing, protection, anchors, custom attributes) equals
    the expected result FDL: integers exactly, floats at the library tolerance."""
    differences = _diff(_expected_canvas_json(scenario), _output_canvas_json(_apply(scenario)))
    assert not differences, "\n".join(differences)


@pytest.mark.parametrize("scenario", SCENARIOS, ids=SCENARIO_IDS)
def test_float_noise_scenario_expected_fdl_holds_the_intended_integers(scenario):
    """The committed expected FDL and scenarios.json agree, so a regenerated fixture cannot drift from the intent."""
    canvas = _expected_canvas_json(scenario)
    assert [canvas["dimensions"]["width"], canvas["dimensions"]["height"]] == scenario["expected"]["canvas_dimensions"]
    eff = canvas["effective_dimensions"]
    assert [eff["width"], eff["height"]] == scenario["expected"]["effective_dimensions"]


@pytest.mark.parametrize("scenario", SCENARIOS, ids=SCENARIO_IDS)
def test_float_noise_scenario_inputs_exist(scenario):
    folder = FOLDER / scenario["scenario"]
    assert (folder / scenario["template"]).exists()
    assert _source_path(scenario).exists()
    assert (folder / scenario["result_fdl"]).exists()
    assert (folder / scenario["result_exr"]).exists()


def test_scen_37_chained_source_is_exact_and_gives_the_intended_result():
    """Scen_37: a chained result whose stored values are exactly representable gives the intended integers."""
    scenario = _scenario("Scen_37_ChainedResult_CeilNoise")
    assert "212.9999999999998" not in _source_path(scenario).read_text()

    result = _apply(scenario)
    attrs = _output_canvas_json(result)
    # Height drives the fit: 2160 / 2400 = 9/10, so the scaled protection width is 4266 * 9/10 / 2 = 1919.7,
    # and the effective width is its ceil.
    assert attrs["_scale_factor"] == 0.9
    assert attrs["_scaled_bounding_box"]["width"] == 1919.7
    assert (result.canvas.effective_dimensions.width, result.canvas.effective_dimensions.height) == (1920, 2160)


def test_scen_43_stored_noise_gives_the_intended_value():
    """Scen_43: the Scen_37 chain stored as published decimals, with 212.9999999999998 where 213 was meant.

    The stored digits taken literally put the scaled width a hair above 1920 and give an effective width of 1921; the
    intended value is 1920.
    """
    scenario = _scenario("Scen_43_StoredNoise_LiteralCeil")
    assert "212.9999999999998" in _source_path(scenario).read_text()

    result = _apply(scenario)
    assert (result.canvas.dimensions.width, result.canvas.dimensions.height) == (3840, 2160)
    assert (result.canvas.effective_dimensions.width, result.canvas.effective_dimensions.height) == (1920, 2160)


def test_scen_44_stored_noise_does_not_move_the_canvas():
    """Scen_44: a stored framing width of 3640.8888888888887 is 32768/9 rounded to a double (1.9e-13 low).

    The intended values are canvas and effective height 2430. This implementation's plain double pipeline
    already lands on 2430 for the stored digits, because the noise here does not cross a rounding boundary;
    canvas height 2432 is PR #74's exact-rational result (computed from the stored digits as exact
    rationals rather than as the doubles actually read back), not what a naive double pipeline produces.
    """
    scenario = _scenario("Scen_44_StoredNoise_CanvasGrows")
    assert "3640.8888888888887" in _source_path(scenario).read_text()

    result = _apply(scenario)
    assert (result.canvas.dimensions.width, result.canvas.dimensions.height) == (4320, 2430)
    assert (result.canvas.effective_dimensions.width, result.canvas.effective_dimensions.height) == (4320, 2430)
