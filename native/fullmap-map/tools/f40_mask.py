#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# F40 calibration by kostja89, atlanteg/FULLMAP pull request #1 (173abb9).
"""Build the F40 fullscreen mask: the map's outline follows the dial numerals.

All places are panel pixels (1920x720). They were read off a photo of the
cluster, rectified with the turn card's corners and the ID7 arc as references,
so they are good to a few pixels. The mask covers the map quad of
vehicles/F40.conf at half resolution. Only regeneration requires NumPy and Pillow.
"""

import argparse
from pathlib import Path

QUAD = (144, 48, 1632, 672)
RAMP = 40  # px from alpha 0 on the outline to alpha 1 inside it

# The line of alpha 0, clockwise from the top centre.
OUTLINE = [
    (960, 110), (1100, 110), (1230, 111), (1330, 118), (1425, 130), (1500, 146), (1556, 167),
    (1625, 205), (1680, 252), (1722, 300), (1746, 340), (1750, 372), (1738, 410), (1716, 440),
    (1699, 470), (1686, 498), (1655, 530), (1617, 556), (1582, 573), (1540, 579), (1420, 579),
    (1300, 592), (1180, 618), (1060, 636), (960, 640), (860, 636), (740, 618), (660, 594),
    (600, 578), (500, 574), (360, 573), (330, 567), (312, 552), (280, 522), (250, 490), (230, 455),
    (207, 410), (192, 372), (190, 345), (212, 310), (245, 276), (284, 243), (330, 200), (398, 158),
    (470, 135), (560, 120), (650, 113), (735, 110), (835, 110),
]

# What the map must leave clear: x0, y0, x1, y1.
KEEP_CLEAR = {
    "330": (637, 64, 735, 99),
    "270": (462, 78, 559, 113),
    "210": (309, 115, 394, 151),
    "150": (190, 207, 278, 244),
    "100": (109, 324, 184, 357),
    "60": (160, 444, 222, 476),
    "30": (245, 552, 306, 584),
    "0": (351, 579, 392, 619),
    "km/h": (400, 592, 470, 617),
    "speed limit sign": (491, 584, 576, 669),
    "model badge": (832, 85, 1092, 107),
    "rpm 7": (1210, 65, 1247, 104),
    "rpm 6": (1391, 84, 1427, 123),
    "rpm 5": (1555, 119, 1591, 159),
    "rpm 4": (1686, 209, 1724, 246),
    "rpm 3": (1759, 335, 1794, 372),
    "rpm 2": (1707, 452, 1740, 489),
    "rpm 1": (1630, 546, 1657, 590),
    "rpm 0": (1507, 584, 1544, 621),
    "1/min": (1421, 582, 1500, 634),
}


def spline(points, steps=24):
    """Closed centripetal Catmull-Rom curve through the points."""
    import numpy as np

    p = np.array(points, float)
    n = len(p)
    out = []
    for i in range(n):
        a, b, c, d = p[i - 1], p[i], p[(i + 1) % n], p[(i + 2) % n]
        t0 = 0
        t1 = np.hypot(*(b - a)) ** 0.5
        t2 = t1 + np.hypot(*(c - b)) ** 0.5
        t3 = t2 + np.hypot(*(d - c)) ** 0.5
        for t in np.linspace(t1, t2, steps, endpoint=False):
            a1 = (t1 - t) / (t1 - t0) * a + (t - t0) / (t1 - t0) * b
            a2 = (t2 - t) / (t2 - t1) * b + (t - t1) / (t2 - t1) * c
            a3 = (t3 - t) / (t3 - t2) * c + (t - t2) / (t3 - t2) * d
            b1 = (t2 - t) / (t2 - t0) * a1 + (t - t0) / (t2 - t0) * a2
            b2 = (t3 - t) / (t3 - t1) * a2 + (t - t1) / (t3 - t1) * a3
            out.append((t2 - t) / (t2 - t1) * b1 + (t - t1) / (t2 - t1) * b2)
    return np.array(out)


def make_mask():
    import numpy as np
    from PIL import Image, ImageDraw

    qx, qy, qw, qh = QUAD
    line = spline(OUTLINE)
    poly = Image.new("L", (1920, 720), 0)
    ImageDraw.Draw(poly).polygon([tuple(q) for q in line], fill=255)
    inside = np.array(poly) > 0
    ys, xs = np.mgrid[0:720, 0:1920]
    dist = np.full(inside.shape, 1e9)
    for x, y in line[::2]:
        dist = np.minimum(dist, np.hypot(xs - x, ys - y))
    t = np.clip(np.where(inside, dist, 0) / RAMP, 0, 1)
    alpha = np.uint8(np.round(t * t * (3 - 2 * t) * 255))
    quad = Image.fromarray(alpha).crop((qx, qy, qx + qw, qy + qh))
    return quad.resize((qw // 2, qh // 2), getattr(Image, "Resampling", Image).BOX).tobytes()


def check(mask):
    qx, qy, qw, qh = QUAD
    width, height = qw // 2, qh // 2
    if len(mask) != width * height:
        raise SystemExit(f"expected {width * height} R8 bytes, found {len(mask)}")

    def alpha(x, y):
        if not (qx <= x < qx + qw and qy <= y < qy + qh):
            return 0
        # The renderer uses bilinear sampling with texel centres at half pixels.
        sx = max(0, min(width - 1, (x - qx) / 2 - 0.25))
        sy = max(0, min(height - 1, (y - qy) / 2 - 0.25))
        ix, iy = int(sx), int(sy)
        right, below = min(ix + 1, width - 1), min(iy + 1, height - 1)
        fx, fy = sx - ix, sy - iy
        top = (1 - fx) * mask[iy * width + ix] + fx * mask[iy * width + right]
        bottom = (1 - fx) * mask[below * width + ix] + fx * mask[below * width + right]
        return (1 - fy) * top + fy * bottom

    for name, (x0, y0, x1, y1) in KEEP_CLEAR.items():
        worst = max(alpha(x, y) for y in range(y0, y1 + 1) for x in range(x0, x1 + 1))
        if worst > 0.02 * 255:
            raise SystemExit(f"the map covers {name}: alpha {worst / 255:.3f}")
    if alpha(960, 400) < 250:
        raise SystemExit("the F40 map centre is not opaque")
    print(f"F40 R8 {width}x{height}: {len(KEEP_CLEAR)} dial/sign/badge areas clear and map centre opaque")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true", help="regenerate the checked-in mask")
    args = parser.parse_args()
    path = Path(__file__).resolve().parents[1] / "vehicles/masks/F40-816x336.r8"
    mask = make_mask() if args.write else path.read_bytes()
    check(mask)
    if args.write:
        path.write_bytes(mask)
