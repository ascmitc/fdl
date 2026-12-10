# SPDX-FileCopyrightText: 2024-present American Society Of Cinematographers
# SPDX-License-Identifier: Apache-2.0
import pytest
from fdl.canvas import Canvas
from fdl.fdl_types import DimensionsFloat, DimensionsInt, PointFloat
from fdl.framing_decision import FramingDecision
from fdl.rounding import RoundStrategy

from fdl import set_rounding


@pytest.mark.parametrize(
    ("intent_ratio", "canvas_dim", "canvas_eff", "canvas_sqz", "protection", "expected_dim", "expected_prot"),
    [
        # one to one
        ({"width": 16, "height": 9}, {"width": 1920, "height": 1080}, None, 1, 0, {"width": 1920, "height": 1080}, None),
        # one to one squeeze 2
        ({"width": 16, "height": 9}, {"width": 960, "height": 1080}, None, 2, 0, {"width": 960, "height": 1080}, None),
        # 10% protection
        (
            {"width": 16, "height": 9},
            {"width": 1920, "height": 1080},
            {"width": 1920, "height": 1080},
            1,
            0.1,
            {"width": 1920 - 192, "height": 1080 - 108},
            {"width": 1920, "height": 1080},
        ),
        # effective canvas and 10% protection
        (
            {"width": 16, "height": 9},
            {"width": 1920, "height": 1080},
            {"width": 1920 - 192, "height": 1080 - 108},
            1,
            0.1,
            {"width": 1556, "height": 874},
            {"width": 1920 - 192, "height": 1080 - 108},
        ),
        # Wide intent
        (
            {"width": 235, "height": 100},
            {"width": 1920, "height": 1080},
            {"width": 1920, "height": 1080},
            1,
            0,
            {"width": 1920, "height": 818},
            None,
        ),
        # Tall intent
        (
            {"width": 4, "height": 3},
            {"width": 1920, "height": 1080},
            {"width": 1920, "height": 1080},
            1,
            0,
            {"width": 1440, "height": 1080},
            None,
        ),
    ],
)
def test_from_framing_intent(
    sample_framing_intent_obj,
    sample_canvas_obj,
    intent_ratio,
    canvas_dim,
    canvas_eff,
    canvas_sqz,
    protection,
    expected_dim,
    expected_prot,
):
    intent = sample_framing_intent_obj
    intent.aspect_ratio = DimensionsInt(**intent_ratio)
    intent.protection = protection
    canvas = sample_canvas_obj
    canvas.dimensions = DimensionsInt(**canvas_dim)
    canvas.anamorphic_squeeze = canvas_sqz
    if canvas_eff is not None:
        canvas.effective_dimensions = DimensionsInt(**canvas_eff)
    else:
        canvas.effective_dimensions = None

    # Override rounding to match values in samples
    set_rounding(RoundStrategy(even="even", mode="round"))
    result = FramingDecision.from_framing_intent(canvas=canvas, framing_intent=intent)
    assert result.dimensions == DimensionsFloat(**expected_dim)

    if expected_prot is not None:
        assert result.protection_dimensions == DimensionsFloat(**expected_prot)
    else:
        assert result.protection_dimensions is None


@pytest.mark.parametrize(
    ("h_method", "v_method", "protection_dim", "protection_pnt", "expected"),
    [
        ("left", "top", None, None, {"x": 0, "y": 0}),
        ("left", "top", {"width": 550, "height": 550}, {"x": 0, "y": 0}, {"x": 0, "y": 0}),
        ("left", "center", None, None, {"x": 0, "y": 250}),
        ("left", "center", {"width": 550, "height": 550}, {"x": 0, "y": 255}, {"x": 0, "y": 250}),
        ("left", "bottom", None, None, {"x": 0, "y": 500}),
        ("left", "bottom", {"width": 550, "height": 550}, {"x": 0, "y": 450}, {"x": 0, "y": 500}),
        ("center", "top", None, None, {"x": 250, "y": 0}),
        ("center", "top", {"width": 550, "height": 550}, {"x": 225, "y": 0}, {"x": 250, "y": 0}),
        ("center", "center", None, None, {"x": 250, "y": 250}),
        ("center", "center", {"width": 550, "height": 550}, {"x": 225, "y": 225}, {"x": 250, "y": 250}),
        ("center", "bottom", None, None, {"x": 250, "y": 500}),
        ("center", "bottom", {"width": 550, "height": 550}, {"x": 225, "y": 450}, {"x": 250, "y": 500}),
        ("right", "top", None, None, {"x": 500, "y": 0}),
        ("right", "top", {"width": 550, "height": 550}, {"x": 450, "y": 0}, {"x": 500, "y": 0}),
        ("right", "center", None, None, {"x": 500, "y": 250}),
        ("right", "center", {"width": 550, "height": 550}, {"x": 450, "y": 225}, {"x": 500, "y": 250}),
        ("right", "bottom", None, None, {"x": 500, "y": 500}),
        ("right", "bottom", {"width": 550, "height": 550}, {"x": 450, "y": 450}, {"x": 500, "y": 500}),
    ],
)
def test_adjust_anchor_point(h_method, v_method, protection_dim, protection_pnt, expected):
    canvas = Canvas(id="test_canvas", source_canvas_id="test_canvas", dimensions=DimensionsInt(width=1000, height=1000))
    framing_decision = FramingDecision(
        id="test_decision", framing_intent_id="test_intent", dimensions=DimensionsFloat(width=500, height=500)
    )
    if protection_dim is not None:
        framing_decision.protection_dimensions = DimensionsFloat(**protection_dim)
        framing_decision.protection_anchor_point = PointFloat(**protection_pnt)

    framing_decision.adjust_anchor_point(canvas=canvas, h_method=h_method, v_method=v_method)
    assert framing_decision.anchor_point == PointFloat(**expected)


@pytest.mark.parametrize(
    ("h_method", "v_method", "expected"),
    [
        ("left", "top", {"x": 0, "y": 0}),
        ("left", "center", {"x": 0, "y": 225}),
        ("left", "bottom", {"x": 0, "y": 450}),
        ("center", "top", {"x": 225, "y": 0}),
        ("center", "center", {"x": 225, "y": 225}),
        ("center", "bottom", {"x": 225, "y": 450}),
        ("right", "top", {"x": 450, "y": 0}),
        ("right", "center", {"x": 450, "y": 225}),
        ("right", "bottom", {"x": 450, "y": 450}),
    ],
)
def test_adjust_protection_anchor_point(h_method, v_method, expected):
    canvas = Canvas(id="test_canvas", source_canvas_id="test_canvas", dimensions=DimensionsInt(width=1000, height=1000))
    framing_decision = FramingDecision(
        id="test_decision", framing_intent_id="test_intent", protection_dimensions=DimensionsFloat(width=550, height=550)
    )

    framing_decision.adjust_protection_anchor_point(canvas=canvas, h_method=h_method, v_method=v_method)
    assert framing_decision.protection_anchor_point == PointFloat(**expected)


@pytest.mark.parametrize(
    ("eff_anchor", "aspect", "protection", "expected_anchor", "expected_dims", "expected_prot"),
    [
        # Effective area at the origin: the canvas-centred framing would overflow it, so it is shifted back inside.
        ((0, 0), (16, 9), 0.0, (256, 0), (3840, 2160), None),
        # Effective area centred in the canvas: the canvas-centred position already fits and is unchanged.
        ((176, 468), (16, 9), 0.0, (304, 468), (3840, 2160), None),
        # With protection the protection rectangle is placed inside and the framing keeps its offset within it.
        ((0, 0), (239, 100), 0.1, (204, 531), (3688, 1544), (0, 446, 4096, 1714)),
        ((352, 936), (239, 100), 0.1, (556, 1021), (3688, 1544), (352, 936, 4096, 1714)),
    ],
)
def test_populate_from_intent_keeps_framing_inside_effective_area(
    eff_anchor, aspect, protection, expected_anchor, expected_dims, expected_prot
):
    """Dimensions come from the intent and never change; only the position is corrected, and only on overflow."""
    from fdl.framing_intent import FramingIntent

    from fdl import RoundStrategy

    canvas = Canvas(id="c", source_canvas_id="c", dimensions=DimensionsInt(width=4448, height=3096))
    canvas.set_effective(DimensionsInt(width=4096, height=2160), PointFloat(x=eff_anchor[0], y=eff_anchor[1]))
    intent = FramingIntent(id="i", aspect_ratio=DimensionsInt(width=aspect[0], height=aspect[1]), protection=protection)

    fd = FramingDecision.from_framing_intent(canvas, intent, RoundStrategy(even="even", mode="up"))

    assert (fd.dimensions.width, fd.dimensions.height) == expected_dims
    assert (fd.anchor_point.x, fd.anchor_point.y) == expected_anchor
    if expected_prot is None:
        assert fd.protection_dimensions is None
    else:
        pa, pd = fd.protection_anchor_point, fd.protection_dimensions
        assert (pa.x, pa.y, pd.width, pd.height) == expected_prot


def test_adjust_protection_anchor_point_without_protection_is_a_noop():
    """A framing decision without protection must not crash the process (uncaught C++ exception)."""
    import subprocess
    import sys

    code = (
        "from fdl.canvas import Canvas\n"
        "from fdl.fdl_types import DimensionsInt\n"
        "from fdl.framing_decision import FramingDecision\n"
        "c = Canvas(id='c', source_canvas_id='c', dimensions=DimensionsInt(width=1000, height=1000))\n"
        "fd = FramingDecision(id='d', framing_intent_id='i')\n"
        "fd.adjust_protection_anchor_point(canvas=c, h_method='center', v_method='center')\n"
        "assert fd.protection_anchor_point is None, fd.protection_anchor_point\n"
        "assert fd.protection_dimensions is None\n"
    )
    result = subprocess.run([sys.executable, "-c", code], capture_output=True, text=True, check=False)
    assert result.returncode == 0, result.stderr


def test_populate_from_intent_without_protection_clears_previous_protection():
    from fdl.framing_intent import FramingIntent

    from fdl import RoundStrategy

    canvas = Canvas(id="c", source_canvas_id="c", dimensions=DimensionsInt(width=4096, height=2160))
    rounding = RoundStrategy(even="even", mode="up")
    aspect = DimensionsInt(width=239, height=100)
    framing_decision = FramingDecision.from_framing_intent(canvas, FramingIntent(id="i", aspect_ratio=aspect, protection=0.1), rounding)
    assert framing_decision.protection_dimensions is not None
    assert framing_decision.protection_anchor_point is not None

    framing_decision.populate_from_intent(canvas, FramingIntent(id="i", aspect_ratio=aspect, protection=0.0), rounding)

    assert framing_decision.protection_dimensions is None
    assert framing_decision.protection_anchor_point is None
