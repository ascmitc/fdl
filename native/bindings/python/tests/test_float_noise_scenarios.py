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


def _apply(scenario):
    folder = FOLDER / scenario["scenario"]
    source = read_from_file(folder / scenario["source_fdl"])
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
