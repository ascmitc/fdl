# SPDX-FileCopyrightText: 2024-present American Society Of Cinematographers
# SPDX-License-Identifier: Apache-2.0
"""
Regression tests for broadcast-PAR template applications that were off by one pixel.

resources/FDL/EdgeCases/float_noise/par_regression_cases.json holds self-contained FDL documents whose
anamorphic_squeeze values are broadcast pixel aspects stored as 16-digit decimals (e.g. 0.9090909090909091 for
10/11). Each case's "expected" integers are PR #74's exact-rational result for those stored decimals; this test
checks that this implementation's plain double pipeline with integer-noise absorption independently reaches the
same canvas / effective integers, without relying on exact-rational arithmetic.

The embedded documents reference a framing_intent_id with no corresponding framing_intents entry (they were
captured as minimal repro cases, not full valid FDLs), so they are read with validation disabled.
"""

import json
import uuid
from pathlib import Path

import pytest

from fdl import read_from_string

FOLDER = Path(__file__).parents[4] / "resources" / "FDL" / "EdgeCases" / "float_noise"
CASES = json.loads((FOLDER / "par_regression_cases.json").read_text())["cases"]
CASE_IDS = [c["label"] for c in CASES]


@pytest.mark.parametrize("case", CASES, ids=CASE_IDS)
def test_par_regression_case_matches_expected_integers(case):
    source = read_from_string(json.dumps(case["document"]), validate=False)
    context = source.contexts[0]
    canvas = context.canvases[0]
    framing = canvas.framing_decisions[0]
    template = source.canvas_templates[0]

    result = template.apply(
        source_canvas=canvas,
        source_framing=framing,
        new_canvas_id=uuid.uuid4().hex[:30],
        new_fd_name="",
        source_context_label=context.label,
        context_creator="Test",
    )

    expected = case["expected"]
    assert [result.canvas.dimensions.width, result.canvas.dimensions.height] == expected["canvas"]
    eff = result.canvas.effective_dimensions
    assert eff is not None
    assert [eff.width, eff.height] == expected["effective"]
