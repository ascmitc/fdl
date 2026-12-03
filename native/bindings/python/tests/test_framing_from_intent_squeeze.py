# SPDX-FileCopyrightText: 2024-present American Society Of Cinematographers
# SPDX-License-Identifier: Apache-2.0
"""Framing decisions generated from an intent on an anamorphic canvas must stay inside the canvas.

Dimensions are stored pixels; the intent aspect ratio describes the desqueezed image.
"""

import pytest

from fdl import RoundStrategy
from fdl.canvas import Canvas
from fdl.fdl_types import DimensionsInt
from fdl.framing_decision import FramingDecision
from fdl.framing_intent import FramingIntent

ROUND = RoundStrategy(even="whole", mode="round")


@pytest.mark.parametrize(
    ("w", "h", "squeeze", "aw", "ah", "exp_w", "exp_h"),
    [
        (2880, 2160, 2.0, 239, 100, 2581, 2160),
        (2880, 2160, 2.0, 4, 3, 1440, 2160),
        (2000, 1000, 2.0, 2, 1, 1000, 1000),
        (3424, 2202, 2.0, 2, 1, 2202, 2202),
        (4096, 2160, 1.33, 239, 100, 3882, 2160),
        (1920, 1080, 1.5, 16, 9, 1280, 1080),
        (4448, 3096, 1.3, 239, 100, 4448, 2419),
        # squeeze < 1 (horizontally stretched stored pixels)
        (1920, 1080, 0.5, 16, 9, 1920, 540),
        (1920, 1080, 0.5, 1, 1, 1920, 960),
        (1920, 1080, 0.5, 3, 4, 1620, 1080),
        (2000, 1000, 0.75, 2, 1, 2000, 750),
    ],
)
def test_framing_from_intent_with_squeeze(w, h, squeeze, aw, ah, exp_w, exp_h):
    canvas = Canvas(
        id="c", source_canvas_id="c", dimensions=DimensionsInt(width=w, height=h), anamorphic_squeeze=squeeze
    )
    intent = FramingIntent(id="i", aspect_ratio=DimensionsInt(width=aw, height=ah), protection=0.0)
    fd = FramingDecision.from_framing_intent(canvas, intent, ROUND)

    assert (fd.dimensions.width, fd.dimensions.height) == (exp_w, exp_h)
    assert fd.dimensions.width <= w
    assert fd.dimensions.height <= h
    assert fd.anchor_point.x >= 0
    assert fd.anchor_point.y >= 0
