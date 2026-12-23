#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the ID7 fullscreen mask that clears the native speed-limit preview."""

from pathlib import Path


def smoothstep(start, end, point):
    value = max(0.0, min(1.0, (point - start) / (end - start)))
    return value * value * (3.0 - 2.0 * value)


def make_mask():
    width, height = 816, 304
    # Sample the 1632x608 map at half resolution. Convert x to panel pixels.
    lift = []
    for column in range(width):
        x = 144 + 2 * column + 1
        lift.append(smoothstep(300, 505, x) * (1.0 - smoothstep(677, 900, x)))

    pixels = bytearray()
    for row in range(height):
        y = 2 * row + 1
        normal = 1.0 - smoothstep(560, 608, y)
        for influence in lift:
            end = 608 - 75 * influence
            start = end - (48 + 52 * influence)
            clear = 1.0 - smoothstep(start, end, y)
            # Retain some map detail behind the sign so the clearance blends
            # into the map without a solid black cutout.
            pixels.append(round(255 * (0.30 + 0.70 * min(1.0, clear / normal))))
    return pixels


if __name__ == "__main__":
    path = Path(__file__).resolve().parents[1] / "native/fullmap-map/vehicles/masks"
    (path / "ID7-sign-clearance-816x304.r8").write_bytes(make_mask())
