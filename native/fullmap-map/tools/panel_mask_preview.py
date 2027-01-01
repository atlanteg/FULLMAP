#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Preview the fullscreen map's alpha on an ID7 panel as the shader draws it.

A numpy port of the map's packed-block effect for the measured ID7 layout
(quad 144,32 1632x608, shape_arch = 400, panel 1920x720). --edge picks the
panel edge the map feed sends as u_panel_edge (MapFeed::apply_panel_edge):

  fullscreen  panel-safe, u_panel_edge = 1 (the default);
  extended    "More map", panel-extended, u_panel_edge = 3;
  soft        panel-soft, u_panel_edge = 2;
  aura        the ID7 fullscreen renderer setting on the parametric contour
              (Id7PanelRenderer::AuraMap, PanelEdge::AuraContour) in
              panel-safe or panel-extended: u_aura_soft_edge = 0;
  aura-soft   the same in panel-soft: u_aura_soft_edge = 1.

PanelEdge::AuraContourAdjusted, the "soft edge for shifted map" test, is the
aura program for a map moved or scaled off the calibrated quad: the contour
follows the quad, the clearances stay on the panel. At the calibrated quad
modelled here it draws as aura / aura-soft.

The steps:

  1. cluster_arc_field_at() / cluster_arc() in fullmap-render/kit/shape_mask.h,
     the fullscreen branch (half width > 700): the bezel-fitted polynomial
     contour with a 52 px feather. The profile's shape_top, shape_bottom and
     shape_fade_* do not reach this branch;
  2. map_edge_block_shader() in fullmap-render/kit/block_pack.cpp:
     fullscreen: panel_edge_alpha() (kPanelEdge), the lower-left graduations
                 and the dip under the position marker, depth 29;
     extended:   the same with depth 32, then extend_map_edge(), which carries
                 the map down to the left of the marker and keeps the factory
                 speed-limit sign clear unless --no-sign-shade;
     soft:       no kPanelEdge; the profile's r8 mask
                 (masks/ID7-sign-clearance-816x304.r8) multiplies the alpha
                 unless --no-sign-shade (FullView::plan, u_mask_on);
     aura, aura-soft: no kPanelEdge and no r8 mask; the speed-limit sign is
                 always kept clear (radius 45-51 px at 538,621) and aura-soft
                 fades the map out from y 520 to 601;
     then, in every mode, panel_badge_clearance() * speedometer_clearance()
     (kPanelClearance).

No overspeed rim, no bottom darken (the ID7 profile has shape_fade_black = 0).

Writes, into --out:
  panel-mask-alpha.png   the quad's alpha, 1632x608
  panel-mask-steps.png   the same, where step 2 changed it tinted red
  panel-mask-panel.png   the 1920x720 panel with contour_preview.py's stand-ins
  panel-contour-EDGE.png 1920x720, transparent, two lines: magenta where the
                         map is half visible (alpha 0.5), cyan where it is gone
                         (alpha 0.03); tools/panel_live.js lays it over the panel

Usage: python panel_mask_preview.py [--out DIR] [--edge fullscreen|extended|soft|aura|aura-soft]
                                    [--no-sign-shade]
"""
import argparse
import importlib.util
import os

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
EDGES = ("fullscreen", "extended", "soft", "aura", "aura-soft")
EDGE_UNIFORM = {"fullscreen": "u_panel_edge 1", "soft": "u_panel_edge 2", "extended": "u_panel_edge 3",
                "aura": "AuraContour, u_aura_soft_edge 0", "aura-soft": "AuraContour, u_aura_soft_edge 1"}
SIGN_MASK = os.path.join(HERE, "..", "vehicles", "masks", "ID7-sign-clearance-816x304.r8")

QX, QY, QW, QH = 144, 32, 1632, 608
HS_X, HS_Y = QW / 2.0, QH / 2.0
FPX = 52.0


def smoothstep(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def smin_m(a, b, k):
    h = np.clip(0.5 + 0.5 * (b - a) / k, 0.0, 1.0)
    return b * (1.0 - h) + a * h - k * h * (1.0 - h)


def arc_distance(px, py):
    """cluster_arc_field_at(), fullscreen branch: signed distance, quad px
    (negative inside). px, py: quad-local pixel coordinates."""
    wy = (32.0 if 2.0 * HS_Y < 660.0 else 0.0) + py
    ax = np.abs(px - HS_X)
    u = np.clip((360.0 - wy) * (1.0 / 237.0), 0.0, 1.4)
    half_top = 808.0 + u * (-42.11 + u * (-230.84 + u * (172.68 - 157.64 * u)))
    inv_top = np.clip(0.9935 + u * (-0.4654 - 0.1617 * u), 0.25, 1.0)
    v = np.clip((wy - 360.0) * (1.0 / 239.0), 0.0, 1.4)
    half_bot = 808.0 + v * (-30.44 + v * (-144.06 + 18.44 * v))
    inv_bot = np.clip(1.0045 + v * (-0.3488 + 0.0061 * v), 0.60, 1.0)
    upper = wy <= 360.0
    half_w = np.where(upper, half_top, half_bot)
    inv_sec = np.where(upper, inv_top, inv_bot)
    sd_side = (ax - half_w) * inv_sec
    t_top = np.clip(ax * (1.0 / 560.0), 0.0, 1.4)
    sd_top = 86.0 + 26.0 * t_top * t_top - wy
    t_bot = np.clip(ax * (1.0 / 560.0), 0.0, 1.0)
    sd_bot = wy - (606.0 - 8.0 * t_bot * t_bot)
    f_top = min(max(FPX * 0.85, 24.0), 92.0)
    f_bot = min(max(FPX * 0.85, 28.0), 64.0)
    nd = -smin_m(-(sd_side / FPX), -(sd_top / f_top), 0.45)
    nd = -smin_m(-nd, -(sd_bot / f_bot), 0.45)
    inside = (ax < 620.0 - FPX * 1.4) & (wy > 112.0 + FPX * 1.2) & (wy < 598.0 - FPX)
    nd = np.where(inside, -2.0, nd)
    return nd * FPX


def arc_mask(d):
    """cluster_arc() with the fullscreen branch's feather and z = 1."""
    return np.clip(1.0 - smoothstep(-FPX, 0.0, d), 0.0, 1.0)


def edge_ramp_area(t):
    u = np.clip(t, 0.0, 1.0)
    return u * u * u * (1.0 - 0.5 * u) + np.maximum(t - 1.0, 0.0)


def panel_edge_alpha(x, y, px, py, d, mask, depth):
    """kPanelEdge's panel_edge_alpha(); x, y in panel px, px, py in quad px."""
    lower_left = (x < 530.0) & (y > 375.0) & (y < 620.0)
    near_scale = 1.0 - smoothstep(6.0, 70.0, -d)
    lower_arc = smoothstep(375.0, 429.0, y) * (1.0 - smoothstep(584.0, 620.0, y))
    dim = 1.0 - 0.24 * near_scale * lower_arc * (1.0 - smoothstep(470.0, 530.0, x))
    mask = np.where(lower_left, mask * dim, mask)

    centre = np.abs(x - 960.0)
    dip = (centre < 286.0) & (y > 520.0)
    t = np.clip((286.0 - centre) / 264.0, 0.0, 1.0)
    ramp = 0.20
    along = (edge_ramp_area(t / ramp) - edge_ramp_area((t - 1.0 + ramp) / ramp)) * (ramp / (1.0 - ramp))
    end_y = 606.0 + depth * along
    shift = (depth * along + (end_y - y) * 0.56 * along) * smoothstep(520.0, 562.0, y)
    bent = arc_mask(arc_distance(px, py - shift))
    return np.where(dip, bent, mask)


def panel_badge_clearance(x, y):
    across = 1.0 - smoothstep(56.0, 76.0, np.abs(x - 960.0))
    c = 1.0 * (1.0 - across) + smoothstep(106.0, 128.0, y) * across
    return np.where(y >= 128.0, 1.0, c)


def speedometer_clearance(x, y):
    out = np.ones_like(x)
    b40 = (y > 411.0) & (y < 510.0)
    at_40 = smoothstep(411.0, 438.0, y) * (1.0 - smoothstep(475.0, 510.0, y))
    v40 = 1.0 * (1.0 - at_40) + smoothstep(224.0, 272.0, x) * at_40
    b60 = (y > 298.0) & (y < 366.0)
    at_60 = smoothstep(298.0, 321.0, y) * (1.0 - smoothstep(339.0, 366.0, y))
    v60 = 1.0 - 0.20 * at_60 * (1.0 - smoothstep(172.0, 218.0, x))
    b100 = (y > 173.0) & (y < 237.0)
    at_100 = smoothstep(173.0, 195.0, y) * (1.0 - smoothstep(216.0, 237.0, y))
    v100 = 1.0 - 0.18 * at_100 * (1.0 - smoothstep(270.0, 316.0, x))
    out = np.where(b100, v100, out)
    out = np.where(b60, v60, out)
    out = np.where(b40, v40, out)
    return np.where(x >= 316.0, 1.0, out)


def extend_map_edge(x, y, mask, clear_sign):
    """extend_map_edge()'s alpha (kMapEdge): the colour it continues into the
    added area is not modelled, only how visible the map becomes there."""
    box = (x > 489.0) & (x < 748.0) & (y > 518.0) & (y < 622.0)
    if clear_sign:
        sign_clear = smoothstep(45.0, 51.0, np.hypot(x - 538.0, y - 621.0))
    else:
        sign_clear = np.ones_like(x)
    right = 748.0 - 42.0 * smoothstep(548.0, 622.0, y)
    along = smoothstep(489.0, 504.0, x) * (1.0 - smoothstep(right - 54.0, right, x))
    down = smoothstep(518.0, 535.0, y) * (1.0 - smoothstep(596.0, 622.0, y))
    added = (1.0 - mask) * sign_clear * along * down
    return np.where(box & (added > 0.002), mask + added, mask)


def sign_mask():
    """The r8 mask as the shader samples it: 816x304 stretched over the quad
    with bilinear filtering (MapFeed::make_mask, ao.bilinear)."""
    raw = np.fromfile(SIGN_MASK, np.uint8).reshape(304, 816)
    img = Image.fromarray(raw).resize((QW, QH), Image.BILINEAR)
    return np.asarray(img, np.float64) / 255.0


def default_alpha(edge="fullscreen", sign_shade=True):
    j, i = np.mgrid[0:QH, 0:QW].astype(np.float64)
    px, py = i + 0.5, j + 0.5                  # v_uv * size at pixel centres
    x, y = QX + px, QY + py                    # scene = (144, 32) + v_uv * (1632, 608)
    d = arc_distance(px, py)
    step1 = arc_mask(d)
    if edge == "fullscreen":
        step2 = panel_edge_alpha(x, y, px, py, d, step1, 29.0)
    elif edge == "extended":
        step2 = panel_edge_alpha(x, y, px, py, d, step1, 32.0)
        step2 = extend_map_edge(x, y, step2, sign_shade)
    elif edge in ("aura", "aura-soft"):
        # map_edge_block_shader(), PanelEdge::AuraContour
        sign_clear = smoothstep(45.0, 51.0, np.hypot(x - 538.0, y - 621.0))
        soft = 1.0 - smoothstep(520.0, 601.0, y) if edge == "aura-soft" else 1.0
        step2 = step1 * sign_clear * soft
    else:
        step2 = step1 * sign_mask() if sign_shade else step1
    step2 = step2 * panel_badge_clearance(x, y) * speedometer_clearance(x, y)
    return step1, np.clip(step2, 0.0, 1.0)


def contour_lines(alpha):
    """A transparent 1920x720 RGBA picture with the 0.5 and 0.03 iso-lines of
    the quad's alpha, 2 px wide."""
    out = np.zeros((720, 1920, 4), np.uint8)
    for level, colour in ((0.03, (0, 230, 255, 255)), (0.5, (255, 0, 255, 255))):
        a = alpha >= level
        e = np.zeros_like(a)
        e[1:, :] |= a[1:, :] != a[:-1, :]
        e[:, 1:] |= a[:, 1:] != a[:, :-1]
        e[:-1, :] |= e[1:, :].copy()
        e[:, :-1] |= e[:, 1:].copy()
        out[QY:QY + QH, QX:QX + QW][e] = colour
    return Image.fromarray(out)


def load_contour_preview():
    path = os.path.join(HERE, "contour_preview.py")
    spec = importlib.util.spec_from_file_location("contour_preview", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=".")
    ap.add_argument("--edge", choices=EDGES, default="fullscreen")
    ap.add_argument("--no-sign-shade", action="store_true",
                    help="the speed-limit shade setting off: no sign clearance (extended, soft; "
                         "the aura edges always keep the sign clear)")
    a = ap.parse_args()

    step1, step2 = default_alpha(a.edge, not a.no_sign_shade)
    grey = Image.fromarray((step2 * 255 + 0.5).astype(np.uint8))
    grey.save(os.path.join(a.out, "panel-mask-alpha.png"))

    g = (step2 * 255)[..., None].repeat(3, axis=2)
    changed = np.abs(step2 - step1) > 0.01
    tint = np.array([255.0, 40.0, 40.0])
    k = np.clip(np.abs(step2 - step1) * 4.0, 0.0, 1.0)[..., None]
    steps = np.where(changed[..., None], g * (1.0 - k) + tint * k, g)
    Image.fromarray(steps.astype(np.uint8)).save(os.path.join(a.out, "panel-mask-steps.png"))

    cp = load_contour_preview()
    base = cp.dials()
    base.paste(cp.map_picture(QW, QH), (QX, QY), grey)
    cp.oem_overlay(base)
    base.save(os.path.join(a.out, "panel-mask-panel.png"))
    contour_lines(step2).save(os.path.join(a.out, "panel-contour-%s.png" % a.edge))

    opaque = float((step2 > 0.99).mean())
    soft = float(((step2 > 0.01) & (step2 < 0.99)).mean())
    shade = "on" if a.edge.startswith("aura") or not a.no_sign_shade else "off"
    if a.edge == "fullscreen":
        shade = "not used"
    print("quad %ux%u at %u,%u, %s (%s), sign shade %s" % (QW, QH, QX, QY, a.edge, EDGE_UNIFORM[a.edge], shade))
    print("opaque %.1f%%   feathered %.1f%%   clear %.1f%%   changed by step 2 %.2f%%" %
          (opaque * 100, soft * 100, (1 - opaque - soft) * 100, float(changed.mean()) * 100))
    print("wrote panel-mask-alpha.png, panel-mask-steps.png, panel-mask-panel.png, "
          "panel-contour-%s.png" % a.edge)


if __name__ == "__main__":
    main()
