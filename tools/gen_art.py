#!/usr/bin/env python3
"""Generate spindle's image assets deterministically (stdlib only).

- data/art/flame.png: a 128 x 256 RGBA flame used for the fire meter, the flames around a circle that is
  on fire, and the little bursts when a needle burns. Compiled into the game.
- The app icons, one per colour theme (the core with its needles, dressed in the theme), at every size
  the builds need. The default icon (render::kDefaultAppIcon in src/render/AppIcon.hpp) is the one
  installed: ios/Assets.xcassets/AppIcon.appiconset and the Android ic_launcher mipmaps. Every theme
  also gets its own: an iOS alternate icon set (AppIcon-<theme>.appiconset), an Android launcher alias's
  icon (ic_launcher_<theme>, see AndroidManifest.xml) and a desktop window icon (data/art/icons/), which
  the game switches to when the app icon follows the theme (docs/SETTINGS.md theme_icon).

Like the sound effects, the PNGs are committed, so building never needs Python.

    python tools/gen_art.py            # writes every image
    python tools/gen_art.py --check    # verifies the committed files match the recipes
"""

from __future__ import annotations

import argparse
import json
import math
import re
import struct
import sys
import zlib
from pathlib import Path

W, H = 128, 256


def smoothstep(e0: float, e1: float, x: float) -> float:
    t = max(0.0, min(1.0, (x - e0) / (e1 - e0)))
    return t * t * (3 - 2 * t)


def lerp(a: tuple[float, ...], b: tuple[float, ...], t: float) -> tuple[float, ...]:
    return tuple(x + (y - x) * t for x, y in zip(a, b))


def flame_distance(x: float, y: float, cx: float, bulb_y: float, radius: float, tip_y: float, flick: float) -> float:
    """Pixels inside the flame outline (negative outside): a round bulb rising into a curled tip."""
    if y >= bulb_y:
        dy = y - bulb_y
        if dy >= radius:
            return -(dy - radius) - abs(x - cx)
        half = math.sqrt(radius * radius - dy * dy)
        return half - abs(x - cx)
    if y <= tip_y:
        return -(tip_y - y) - abs(x - cx)
    k = (bulb_y - y) / (bulb_y - tip_y)  # 0 at the bulb, 1 at the tip
    half = radius * (1 - k) ** 1.15
    centre = cx + flick * math.sin(math.pi * k) * k
    return half - abs(x - centre)


EDGE = (232.0, 64.0, 20.0)
MID = (255.0, 138.0, 28.0)
CORE = (255.0, 236.0, 168.0)
HOT = (255.0, 252.0, 228.0)


def flame_pixel(px: int, py: int) -> tuple[int, int, int, int]:
    x, y = px + 0.5, py + 0.5
    outer = flame_distance(x, y, 64.0, 182.0, 56.0, 10.0, 11.0)
    inner = flame_distance(x, y, 64.0, 198.0, 30.0, 92.0, 6.0)

    if outer < 0:
        # soft halo so the flame glows on black
        a = 0.22 * math.exp(outer / 5.0)
        return (int(EDGE[0]), int(EDGE[1]), int(EDGE[2]), int(round(255 * a)))

    color = lerp(EDGE, MID, smoothstep(0.0, 16.0, outer))
    color = lerp(color, CORE, smoothstep(0.0, 5.0, inner))
    color = lerp(color, HOT, smoothstep(6.0, 22.0, inner))
    alpha = smoothstep(0.0, 2.5, outer) * (0.6 + 0.4 * smoothstep(10.0, 96.0, y))
    alpha = max(alpha, 0.22)  # continuous with the halo at the edge
    alpha = min(1.0, alpha)
    return tuple(int(round(c)) for c in color) + (int(round(255 * alpha)),)  # type: ignore[return-value]


def encode_png(width: int, height: int, rows: list[bytes], color_type: int = 6) -> bytes:
    def chunk(tag: bytes, body: bytes) -> bytes:
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)

    raw = b"".join(b"\x00" + r for r in rows)
    ihdr = struct.pack(">IIBBBBB", width, height, 8, color_type, 0, 0, 0)  # 8-bit RGBA (6) or RGB (2)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")


def flame() -> bytes:
    rows = []
    for py in range(H):
        row = bytearray()
        for px in range(W):
            row += bytes(flame_pixel(px, py))
        rows.append(bytes(row))
    return encode_png(W, H, rows)


# ------------------------------------------------------------------ app icon

def _segment_distance(x, y, ax, ay, bx, by):
    vx, vy = bx - ax, by - ay
    t = max(0.0, min(1.0, ((x - ax) * vx + (y - ay) * vy) / (vx * vx + vy * vy)))
    return math.hypot(x - (ax + vx * t), y - (ay + vy * t))


# ------------------------------------------------------------------ festive app icon (Christmas)

SNOW = (1.0, 0.98, 0.95)
SNOW_SHADE = (0.80, 0.87, 0.92)
SANTA_RED = (0.86, 0.13, 0.17)
SANTA_DARK = (0.58, 0.06, 0.10)
CANDY_RED = (0.92, 0.12, 0.18)
HOLLY = (0.16, 0.62, 0.30)
HOLLY_LIGHT = (0.32, 0.78, 0.42)
HOLLY_DARK = (0.08, 0.36, 0.17)
GOLD = (1.0, 0.82, 0.30)
GLOW = (1.0, 0.88, 0.60)
PINE_TOP = (0.06, 0.24, 0.13)
PINE_BOTTOM = (0.01, 0.07, 0.04)

CANDY_PERIOD = 0.036  # one red and one white stripe along a needle, in art units
PEPPERMINT_SWIRLS = 4
SNOW_FLAKES = 46


def _noise(salt: int, i: int) -> float:
    """A repeatable value in [0, 1) (splitmix64), so the snow lands in the same place on every machine."""
    m = 0xFFFFFFFFFFFFFFFF
    z = (salt * 0x9E3779B97F4A7C15 + i * 0xBF58476D1CE4E5B9 + 0x94D049BB133111EB) & m
    z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & m
    z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & m
    z ^= z >> 31
    return (z >> 11) / float(1 << 53)


def _band(w: float, period: float, px_per_unit: float) -> float:
    """Anti-aliased stripes along w: 1 in the first half of each period, 0 in the second.
    px_per_unit is pixels per unit of w measured across the stripe edges."""
    f = (w / period) % 1.0
    d = min(f, 0.5 - f) if f < 0.5 else -min(f - 0.5, 1.0 - f)
    return max(0.0, min(1.0, 0.5 + d * period * px_per_unit))


def _polygon_distance(x: float, y: float, pts: list[tuple[float, float]]) -> float:
    """Signed distance to a closed polygon, negative inside."""
    best, sign = float("inf"), 1.0
    j = len(pts) - 1
    for i in range(len(pts)):
        xi, yi = pts[i]
        xj, yj = pts[j]
        ex, ey = xj - xi, yj - yi
        wx, wy = x - xi, y - yi
        t = max(0.0, min(1.0, (wx * ex + wy * ey) / (ex * ex + ey * ey)))
        bx, by = wx - ex * t, wy - ey * t
        best = min(best, bx * bx + by * by)
        c1, c2, c3 = y >= yi, y < yj, ex * wy > ey * wx
        if (c1 and c2 and c3) or not (c1 or c2 or c3):
            sign = -sign
        j = i
    return sign * math.sqrt(best)


def _leaf_distance(x: float, y: float, mx: float, my: float, dx: float, dy: float, half_len: float, half_wide: float) -> float:
    """Signed distance to a pointed leaf (a vesica) centred on (mx, my) with its long axis along (dx, dy)."""
    across = abs(-(x - mx) * dy + (y - my) * dx)
    along = abs((x - mx) * dx + (y - my) * dy)
    r = (half_len * half_len / half_wide + half_wide) / 2
    d = r - half_wide
    if (along - half_len) * d > across * half_len:
        return math.hypot(across, along - half_len)
    return math.hypot(across + d, along) - r


def _bezier(p0, p1, p2, steps: int) -> list[tuple[float, float]]:
    out = []
    for s in range(steps + 1):
        t = s / steps
        out.append(tuple((1 - t) ** 2 * a + 2 * (1 - t) * t * b + t * t * c for a, b, c in zip(p0, p1, p2)))
    return out


class _Canvas:
    """Premultiplied RGBA floats. Shapes are signed distances in art units (negative inside) with the same
    analytic anti-aliasing as the classic icon; scale shrinks the art toward the centre (adaptive icons)."""

    def __init__(self, size: int, scale: float):
        self.size, self.scale = size, scale
        self.ppu = size * scale  # pixels per art unit
        n = size * size
        self.r, self.g, self.b, self.a = [0.0] * n, [0.0] * n, [0.0] * n, [0.0] * n

    def _pixel(self, u: float) -> float:
        return ((u - 0.5) * self.scale + 0.5) * self.size

    def shape(self, sdf, color, box: tuple[float, float, float, float], erase: bool = False) -> None:
        """Composite one shape over the canvas; color(x, y) gives straight (r, g, b, a) in 0..1.
        erase cuts the shape out of what is already there instead (color is ignored)."""
        n = self.size
        px0 = max(0, int(math.floor(self._pixel(box[0]))) - 1)
        px1 = min(n, int(math.ceil(self._pixel(box[2]))) + 1)
        py0 = max(0, int(math.floor(self._pixel(box[1]))) - 1)
        py1 = min(n, int(math.ceil(self._pixel(box[3]))) + 1)
        for py in range(py0, py1):
            uy = 0.5 + ((py + 0.5) / n - 0.5) / self.scale
            for px in range(px0, px1):
                ux = 0.5 + ((px + 0.5) / n - 0.5) / self.scale
                cover = 0.5 - sdf(ux, uy) * self.ppu
                if cover <= 0.0:
                    continue
                if erase:
                    i, keep = py * n + px, 1.0 - min(1.0, cover)
                    self.r[i] *= keep
                    self.g[i] *= keep
                    self.b[i] *= keep
                    self.a[i] *= keep
                    continue
                cr, cg, cb, ca = color(ux, uy)
                k = ca * min(1.0, cover)
                if k <= 0.0:
                    continue
                i, keep = py * n + px, 1.0 - k
                self.r[i] = cr * k + self.r[i] * keep
                self.g[i] = cg * k + self.g[i] * keep
                self.b[i] = cb * k + self.b[i] * keep
                self.a[i] = k + self.a[i] * keep

    def over(self, top: "_Canvas") -> None:
        """Composite another canvas of the same size over this one."""
        for i in range(len(self.a)):
            keep = 1.0 - top.a[i]
            self.r[i] = top.r[i] + self.r[i] * keep
            self.g[i] = top.g[i] + self.g[i] * keep
            self.b[i] = top.b[i] + self.b[i] * keep
            self.a[i] = top.a[i] + self.a[i] * keep

    def png(self, transparent: bool) -> bytes:
        n, rows = self.size, []
        for py in range(n):
            row = bytearray()
            for px in range(n):
                i = py * n + px
                a = self.a[i]
                if transparent:
                    if a <= 0.0:
                        row += bytes((255, 255, 255, 0))
                    else:
                        row += bytes(int(round(255 * min(1.0, c / a))) for c in (self.r[i], self.g[i], self.b[i]))
                        row.append(int(round(255 * a)))
                else:
                    row += bytes(int(round(255 * min(1.0, c))) for c in (self.r[i], self.g[i], self.b[i]))
            rows.append(bytes(row))
        return encode_png(n, n, rows, 6 if transparent else 2)


def _solid(c: tuple[float, float, float], a: float = 1.0):
    return lambda x, y: (c[0], c[1], c[2], a)


def _disc_box(x: float, y: float, r: float) -> tuple[float, float, float, float]:
    return (x - r, y - r, x + r, y + r)


CENTRE = (0.5, 0.46)  # the core, as in icon_shapes()
HAT_ANGLE = math.radians(-102.0)  # the hat sits in the widest gap between needles, up and a little left


def _festive_background(cv: _Canvas) -> None:
    """Pine night: a vertical gradient over the whole canvas, a warm glow behind the core, falling snow and
    a snow bank the next needle rises out of."""
    n = cv.size
    for py in range(n):
        t = smoothstep(0.0, 1.0, (py + 0.5) / n)
        c = lerp(PINE_TOP, PINE_BOTTOM, t)
        for px in range(n):
            i = py * n + px
            cv.r[i], cv.g[i], cv.b[i], cv.a[i] = c[0], c[1], c[2], 1.0
    cx, cy = CENTRE
    cv.shape(lambda x, y: math.hypot(x - cx, y - cy) - 0.42,
             lambda x, y: GLOW + (0.20 * math.exp(-((math.hypot(x - cx, y - cy) / 0.21) ** 2)),),
             _disc_box(cx, cy, 0.42))
    for i in range(SNOW_FLAKES):  # flakes are placed on the canvas, not the art, so they fill every size
        fx, fy = _noise(1, i), _noise(2, i)
        k = _noise(3, i)
        x, y = 0.5 + (fx - 0.5) / cv.scale, 0.5 + (fy - 0.5) / cv.scale
        r = (0.0035 + 0.0085 * k) / cv.scale
        cv.shape(lambda u, v, x=x, y=y, r=r: math.hypot(u - x, v - y) - r, _solid(SNOW, 0.22 + 0.6 * k), _disc_box(x, y, r))
    banks = ((0.22, 1.36, 0.45), (0.80, 1.42, 0.48))

    def bank(x, y):
        return min(math.hypot(x - bx, y - by) - br for bx, by, br in banks)

    cv.shape(bank, lambda x, y: lerp(SNOW, SNOW_SHADE, smoothstep(0.92, 1.05, y)) + (1.0,), (-1.0, 0.88, 2.0, 2.0))


def _peppermint(cv: _Canvas, bx: float, by: float, r: float, mono: bool) -> None:
    cv.shape(lambda x, y: math.hypot(x - bx, y - by) - r, _solid(SNOW), _disc_box(bx, by, r))
    if mono:
        return
    inner = r * 0.78

    def swirl(x, y):
        dx, dy = x - bx, y - by
        rr = math.hypot(dx, dy)
        turn = math.atan2(dy, dx) / (2 * math.pi) * PEPPERMINT_SWIRLS + rr / inner * 0.85
        k = _band(turn, 1.0, cv.ppu * 2 * math.pi * max(rr, 1e-6) / PEPPERMINT_SWIRLS)
        return CANDY_RED + (k,)

    cv.shape(lambda x, y: math.hypot(x - bx, y - by) - inner, swirl, _disc_box(bx, by, inner))
    cv.shape(lambda x, y: math.hypot(x - bx, y - by) - r * 0.17, _solid(SNOW), _disc_box(bx, by, r * 0.17))


def _festive_art(cv: _Canvas, mono: bool, next_needle: bool = True) -> None:
    """The classic core and needles dressed up: candy-cane needles, peppermint tips, a holly wreath with
    baubles and a Santa hat. mono draws the same silhouette in plain white (Android themed icons)."""
    cx, cy = CENTRE
    core, length, ball, shaft = 0.125, 0.30, 0.042, 0.015
    tips = []
    for i in range(9):
        a = -math.pi / 2 + 2 * math.pi * i / 9 + (0.25 if i % 3 == 0 else 0.0)
        dx, dy = math.cos(a), math.sin(a)
        tx, ty = cx + length * dx, cy + length * dy
        tips.append((tx, ty))

        def candy(x, y, dx=dx, dy=dy):
            along = (x - cx) * dx + (y - cy) * dy
            across = -(x - cx) * dy + (y - cy) * dx
            return lerp(SNOW, CANDY_RED, 1.0 - _band(along + across, CANDY_PERIOD, cv.ppu / math.sqrt(2.0))) + (1.0,)

        cv.shape(lambda x, y, tx=tx, ty=ty: _segment_distance(x, y, cx, cy, tx, ty) - shaft,
                 _solid(SNOW) if mono else candy,
                 (min(cx, tx) - shaft, min(cy, ty) - shaft, max(cx, tx) + shaft, max(cy, ty) + shaft))
    cv.shape(lambda x, y: math.hypot(x - cx, y - cy) - core, _solid(SNOW), _disc_box(cx, cy, core))

    if not mono:  # holly wreath round the core, as the circle wears it during the event
        rw, half = core + 0.026, 0.03
        cv.shape(lambda x, y: abs(math.hypot(x - cx, y - cy) - rw) - half, _solid(HOLLY_DARK), _disc_box(cx, cy, rw + half))
        leaves = 22
        for ring, (radius, tilt) in enumerate(((rw - 0.011, 0.55), (rw + 0.011, -0.55))):
            for i in range(leaves):
                a = 2 * math.pi * (i + 0.5 * ring) / leaves
                mx, my = cx + math.cos(a) * radius, cy + math.sin(a) * radius
                d = a + math.pi / 2 + tilt
                lx, ly = math.cos(d), math.sin(d)
                leaf = (HOLLY, HOLLY_LIGHT, HOLLY)[(i + ring) % 3]
                cv.shape(lambda x, y, mx=mx, my=my, lx=lx, ly=ly: _leaf_distance(x, y, mx, my, lx, ly, 0.026, 0.011),
                         _solid(leaf), _disc_box(mx, my, 0.027))
        # Baubles round the ring, clear of the hat brim (which covers about 200..310 degrees, y down).
        for deg, colour in ((330, SNOW), (30, SANTA_RED), (90, GOLD), (150, SNOW), (188, SANTA_RED)):
            a = math.radians(deg)
            bx, by, br = cx + math.cos(a) * rw, cy + math.sin(a) * rw, 0.024
            cv.shape(lambda x, y, bx=bx, by=by: math.hypot(x - bx, y - by) - br, _solid(colour), _disc_box(bx, by, br))
            gx, gy = bx - br * 0.35, by - br * 0.35
            cv.shape(lambda x, y, gx=gx, gy=gy: math.hypot(x - gx, y - gy) - br * 0.3, _solid(SNOW, 0.8), _disc_box(gx, gy, br * 0.3))

    # Santa hat: a red cone that flops over to the left, a fur brim and a pom-pom.
    ux, uy = math.cos(HAT_ANGLE), math.sin(HAT_ANGLE)  # out of the core
    rx, ry = -uy, ux  # along the brim, to the right
    bcx, bcy = cx + ux * 0.118, cy + uy * 0.118

    def at(along: float, out: float) -> tuple[float, float]:
        return (bcx + rx * along + ux * out, bcy + ry * along + uy * out)

    tip = at(-0.05, 0.215)
    outline = _bezier(at(-0.098, 0.0), at(-0.095, 0.13), tip, 10) + _bezier(tip, at(0.07, 0.17), at(0.098, 0.0), 10)[1:]
    xs, ys = [p[0] for p in outline], [p[1] for p in outline]

    def felt(x, y):
        across = (x - bcx) * rx + (y - bcy) * ry
        return lerp(SANTA_RED, SANTA_DARK, 0.6 * smoothstep(-0.02, 0.11, across)) + (1.0,)

    cv.shape(lambda x, y: _polygon_distance(x, y, outline), _solid(SNOW) if mono else felt, (min(xs), min(ys), max(xs), max(ys)))
    b0, b1, fur = at(-0.112, 0.0), at(0.112, 0.0), 0.03

    def brim(x, y):
        out = (x - bcx) * ux + (y - bcy) * uy
        return lerp(SNOW, SNOW_SHADE, 0.7 * smoothstep(0.0, -fur, out)) + (1.0,)

    brim_box = (min(b0[0], b1[0]) - fur - 0.02, min(b0[1], b1[1]) - fur - 0.02, max(b0[0], b1[0]) + fur + 0.02, max(b0[1], b1[1]) + fur + 0.02)
    if mono:  # one colour: a thin gap round the brim keeps the hat apart from the core
        cv.shape(lambda x, y: _segment_distance(x, y, b0[0], b0[1], b1[0], b1[1]) - fur - 0.014, None, brim_box, erase=True)
    cv.shape(lambda x, y: _segment_distance(x, y, b0[0], b0[1], b1[0], b1[1]) - fur, _solid(SNOW) if mono else brim, brim_box)
    pom = 0.036
    cv.shape(lambda x, y: math.hypot(x - tip[0], y - tip[1]) - pom, _solid(SNOW), _disc_box(tip[0], tip[1], pom))

    for tx, ty in tips:
        _peppermint(cv, tx, ty, ball, mono)
    if next_needle:
        _peppermint(cv, cx, cy + 0.43, ball, mono)  # the next needle on its way up


def _festive_canvas(size: int, layer: str, scale: float) -> _Canvas:
    cv = _Canvas(size, scale)
    if layer in ("full", "background"):
        _festive_background(cv)
    if layer in ("full", "foreground", "monochrome"):
        _festive_art(cv, layer == "monochrome")
    return cv


# ------------------------------------------------------------------ theme app icons (1.3)

# One icon per colour theme (render::ThemeId order). Each is the classic core and needles in the theme's
# own colours over the theme's own sky; festive is the Christmas icon above.
THEME_KEYS = ("classic", "midnight", "paper", "sunset", "phosphor", "festive", "spindle", "platinum", "curtain_call")
APP_ICON_HEADER = Path("src/render/AppIcon.hpp")

CORE_R, NEEDLE_LEN, BALL_R, SHAFT_R = 0.125, 0.30, 0.042, 0.011


def _needle_angles() -> list[float]:
    return [-math.pi / 2 + 2 * math.pi * i / 9 + (0.25 if i % 3 == 0 else 0.0) for i in range(9)]


TIPS = [(CENTRE[0] + NEEDLE_LEN * math.cos(a), CENTRE[1] + NEEDLE_LEN * math.sin(a)) for a in _needle_angles()]
NEXT_NEEDLE = (CENTRE[0], CENTRE[1] + 0.43)  # the next needle on its way up


def _motif_sdf(x: float, y: float) -> float:
    """Signed distance to the whole classic motif (core, needles, balls and the next needle)."""
    cx, cy = CENTRE
    d = math.hypot(x - cx, y - cy) - CORE_R
    for tx, ty in TIPS:
        d = min(d, _segment_distance(x, y, cx, cy, tx, ty) - SHAFT_R, math.hypot(x - tx, y - ty) - BALL_R)
    return min(d, math.hypot(x - NEXT_NEEDLE[0], y - NEXT_NEEDLE[1]) - BALL_R)


MOTIF_BOX = (CENTRE[0] - NEEDLE_LEN - BALL_R, CENTRE[1] - NEEDLE_LEN - BALL_R, CENTRE[0] + NEEDLE_LEN + BALL_R, NEXT_NEEDLE[1] + BALL_R)


def _draw_motif(cv: _Canvas, needle_color, core_color=None, next_needle: bool = True) -> None:
    """The classic marks, shape by shape; colours are color(x, y) -> (r, g, b, a) as for _Canvas.shape."""
    cx, cy = CENTRE
    for tx, ty in TIPS:
        cv.shape(lambda x, y, tx=tx, ty=ty: _segment_distance(x, y, cx, cy, tx, ty) - SHAFT_R, needle_color,
                 (min(cx, tx) - SHAFT_R, min(cy, ty) - SHAFT_R, max(cx, tx) + SHAFT_R, max(cy, ty) + SHAFT_R))
        cv.shape(lambda x, y, tx=tx, ty=ty: math.hypot(x - tx, y - ty) - BALL_R, needle_color, _disc_box(tx, ty, BALL_R))
    cv.shape(lambda x, y: math.hypot(x - cx, y - cy) - CORE_R, core_color or needle_color, _disc_box(cx, cy, CORE_R))
    if next_needle:
        nx, ny = NEXT_NEEDLE
        cv.shape(lambda x, y: math.hypot(x - nx, y - ny) - BALL_R, needle_color, _disc_box(nx, ny, BALL_R))


def _fill(cv: _Canvas, color_at) -> None:
    """An opaque background over the whole canvas; color_at(x, y) takes art units (beyond 0..1 on an
    adaptive icon's bleed) and returns (r, g, b)."""
    n = cv.size
    for py in range(n):
        y = 0.5 + ((py + 0.5) / n - 0.5) / cv.scale
        for px in range(n):
            x = 0.5 + ((px + 0.5) / n - 0.5) / cv.scale
            c = color_at(x, y)
            i = py * n + px
            cv.r[i], cv.g[i], cv.b[i], cv.a[i] = c[0], c[1], c[2], 1.0


def _ramp(stops: list[tuple[float, tuple[float, float, float]]], t: float) -> tuple[float, ...]:
    if t <= stops[0][0]:
        return stops[0][1]
    for (t0, c0), (t1, c1) in zip(stops, stops[1:]):
        if t <= t1:
            return lerp(c0, c1, smoothstep(t0, t1, t))
    return stops[-1][1]


def _glow(x: float, y: float, colour: tuple[float, float, float], strength: float, reach: float) -> tuple[float, ...]:
    """A soft round light centred on the core, as an additive amount of colour."""
    k = strength * math.exp(-((math.hypot(x - CENTRE[0], y - CENTRE[1]) / reach) ** 2))
    return tuple(c * k for c in colour)


def _add(a: tuple[float, ...], b: tuple[float, ...]) -> tuple[float, ...]:
    return tuple(min(1.0, p + q) for p, q in zip(a, b))


def _sparkle(cv: _Canvas, x: float, y: float, size: float, colour, alpha: float = 1.0) -> None:
    """A four-point star: two thin pointed leaves crossed."""
    for dx, dy in ((1.0, 0.0), (0.0, 1.0)):
        cv.shape(lambda u, v, dx=dx, dy=dy: _leaf_distance(u, v, x, y, dx, dy, size, size * 0.16), _solid(colour, alpha), _disc_box(x, y, size))


def _mono_classic(cv: _Canvas) -> None:
    _draw_motif(cv, _solid((1.0, 1.0, 1.0)))


# --- classic: white on black, the attract screen's decoration
def _classic_background(cv: _Canvas) -> None:
    _fill(cv, lambda x, y: (0.0, 0.0, 0.0))


def _classic_art(cv: _Canvas) -> None:
    _draw_motif(cv, _solid((1.0, 1.0, 1.0)))


# --- midnight: an ice-blue moon of a core under the stars of a deep navy sky
ICE = (0.86, 0.94, 1.0)
MIDNIGHT_SKY = [(0.0, (0.08, 0.12, 0.27)), (0.6, (0.035, 0.06, 0.15)), (1.0, (0.015, 0.025, 0.07))]
MIDNIGHT_STARS = 40


def _midnight_background(cv: _Canvas) -> None:
    _fill(cv, lambda x, y: _add(_ramp(MIDNIGHT_SKY, y), _glow(x, y, (0.45, 0.62, 0.95), 0.34, 0.30)))
    for i in range(MIDNIGHT_STARS):  # placed on the canvas, so the sky is full at every size
        x, y = 0.5 + (_noise(11, i) - 0.5) / cv.scale, 0.5 + (_noise(12, i) * 0.92 - 0.5) / cv.scale
        if math.hypot(x - CENTRE[0], y - CENTRE[1]) < 0.36 or (abs(x - NEXT_NEEDLE[0]) < 0.07 and y > 0.8):
            continue  # leave the moon's halo and the rising needle clear
        k = _noise(13, i)
        r = (0.003 + 0.006 * k) / cv.scale
        cv.shape(lambda u, v, x=x, y=y, r=r: math.hypot(u - x, v - y) - r, _solid(ICE, 0.25 + 0.65 * k), _disc_box(x, y, r))
    for x, y, s in ((0.15, 0.16, 0.035), (0.86, 0.23, 0.026), (0.80, 0.82, 0.022)):
        _sparkle(cv, 0.5 + (x - 0.5) / cv.scale, 0.5 + (y - 0.5) / cv.scale, s / cv.scale, ICE, 0.85)


def _midnight_art(cv: _Canvas) -> None:
    cx, cy = CENTRE

    def moon(x, y):  # lit from the upper left
        k = smoothstep(-CORE_R, CORE_R, (x - cx) * 0.6 + (y - cy) * 0.8)
        return lerp((0.97, 0.99, 1.0), (0.72, 0.82, 0.95), k) + (1.0,)

    _draw_motif(cv, _solid(ICE), moon)
    for dx, dy, r in ((0.035, -0.04, 0.026), (-0.05, 0.03, 0.018), (0.045, 0.055, 0.014)):
        x, y = cx + dx, cy + dy
        cv.shape(lambda u, v, x=x, y=y, r=r: math.hypot(u - x, v - y) - r, _solid((0.62, 0.72, 0.88), 0.55), _disc_box(x, y, r))


# --- paper: ink on a ruled notebook page
PAPER = (0.96, 0.93, 0.86)
INK = (0.12, 0.11, 0.14)
RULE = (0.60, 0.74, 0.90)
MARGIN = (0.90, 0.42, 0.46)


def _paper_background(cv: _Canvas) -> None:
    ppu = cv.ppu
    line, half = 1.0 / 11.0, 0.0045

    def page(x, y):
        c = lerp(PAPER, (0.90, 0.86, 0.77), 0.5 * smoothstep(0.35, 0.85, math.hypot(x - 0.5, y - 0.5)))
        if y > 0.12:  # the rules, under a blank header strip
            to_rule = line / 2 - abs(((y - 0.04) % line) - line / 2)
            c = lerp(c, RULE, 0.8 * max(0.0, min(1.0, 0.5 - (to_rule - half) * ppu)))
        return lerp(c, MARGIN, 0.85 * max(0.0, min(1.0, 0.5 - (abs(x - 0.155) - half) * ppu)))

    _fill(cv, page)


def _paper_art(cv: _Canvas) -> None:
    _draw_motif(cv, _solid(INK))


# --- sunset: the core sets as a striped sun over a plum sea
SUNSET_SKY = [(0.0, (0.22, 0.05, 0.27)), (0.42, (0.55, 0.13, 0.34)), (0.68, (0.93, 0.38, 0.24)), (0.80, (1.0, 0.64, 0.32))]
SEA_TOP, SEA_BOTTOM = (0.20, 0.05, 0.15), (0.07, 0.02, 0.07)
HORIZON = 0.80  # art units: the rising needle comes up out of the sea
CREAM = (1.0, 0.94, 0.86)


def _sunset_background(cv: _Canvas) -> None:
    ppu = cv.ppu

    def sky(x, y):
        if y < HORIZON:
            return _add(_ramp(SUNSET_SKY, y), _glow(x, y, (1.0, 0.55, 0.25), 0.45, 0.30))
        c = lerp(SEA_TOP, SEA_BOTTOM, smoothstep(HORIZON, 1.2, y))
        # the sun's reflection: bars under the core, narrower and fainter further down
        depth = min(1.0, (y - HORIZON) / 0.35)
        width = 0.15 * (1.0 - 0.6 * depth)
        across = max(0.0, min(1.0, 0.5 - (abs(x - CENTRE[0]) - width) * ppu))
        return lerp(c, (1.0, 0.62, 0.34), 0.55 * (1.0 - depth) * across * _band(y - HORIZON - 0.012, 0.04, ppu))

    _fill(cv, sky)
    cv.shape(lambda x, y: abs(y - HORIZON) - 0.0035, _solid((1.0, 0.80, 0.50), 0.9), (-1.0, HORIZON - 0.01, 2.0, HORIZON + 0.01))


def _sunset_art(cv: _Canvas) -> None:
    cx, cy = CENTRE

    def sun(x, y):
        return lerp((1.0, 0.93, 0.62), (1.0, 0.52, 0.30), smoothstep(cy - CORE_R, cy + CORE_R, y)) + (1.0,)

    _draw_motif(cv, _solid(CREAM), sun)
    for off, half in ((0.030, 0.0065), (0.062, 0.0095), (0.094, 0.0125)):  # the retro sun's stripes
        ys = cy + off
        cv.shape(lambda x, y, ys=ys, half=half: max(math.hypot(x - cx, y - cy) - CORE_R, abs(y - ys) - half), None,
                 (cx - CORE_R, ys - half, cx + CORE_R, ys + half), erase=True)


# --- phosphor: a green-screen monitor, glowing, with scanlines
PHOSPHOR = (0.62, 1.0, 0.66)
PHOSPHOR_BG = (0.012, 0.05, 0.025)
SCANLINES = 72  # across the canvas


def _scan(cv: _Canvas, v: float) -> float:
    """1 on a lit line, down to 0.6 between them; flat where the lines would be under three pixels."""
    period_px = cv.size / SCANLINES
    depth = 0.4 * max(0.0, min(1.0, (period_px - 3.0) / 4.0))
    return 1.0 - depth * (1.0 - _band(v, 1.0 / SCANLINES, cv.size))


def _phosphor_background(cv: _Canvas) -> None:
    def screen(x, y):
        v = 0.5 + (y - 0.5) * cv.scale  # canvas units, for the scanlines
        c = _add(PHOSPHOR_BG, _glow(x, y, (0.2, 0.6, 0.3), 0.16, 0.36))
        c = lerp(c, (0.0, 0.0, 0.0), 0.65 * smoothstep(0.45, 0.78, max(abs(x - 0.5), abs(y - 0.5))))  # the tube's corners
        return tuple(ch * _scan(cv, v) for ch in c)

    _fill(cv, screen)


def _phosphor_art(cv: _Canvas) -> None:
    cx, cy = CENTRE
    reach = 0.05
    box = (MOTIF_BOX[0] - reach, MOTIF_BOX[1] - reach, MOTIF_BOX[2] + reach, MOTIF_BOX[3] + reach)
    last = [0.0]  # the canvas asks for the colour right after the distance of the same pixel

    def near(x, y):
        last[0] = _motif_sdf(x, y)
        return last[0] - reach

    cv.shape(near, lambda x, y: PHOSPHOR + (0.42 * math.exp(-max(0.0, last[0]) / 0.016),), box)

    def lit(colour):
        return lambda x, y: tuple(ch * _scan(cv, 0.5 + (y - 0.5) * cv.scale) for ch in colour) + (1.0,)

    def core(x, y):
        c = lerp((0.92, 1.0, 0.92), PHOSPHOR, smoothstep(0.0, CORE_R, math.hypot(x - cx, y - cy)))
        return lit(c)(x, y)

    _draw_motif(cv, lit(PHOSPHOR), core)


# --- spindle: the SPINDLE rank's chunky pixels, washed lilac to purple, a few bits coming loose
SPINDLE_TOP, SPINDLE_BOTTOM = (0.22, 0.06, 0.36), (0.05, 0.01, 0.10)
LILAC, VIOLET = (0.98, 0.93, 1.0), (0.74, 0.50, 1.0)
PIXEL = 1.0 / 34.0  # art units per chunky pixel; the core's centre is a pixel's centre


def _spindle_background(cv: _Canvas) -> None:
    def sky(x, y):
        c = lerp(SPINDLE_TOP, SPINDLE_BOTTOM, smoothstep(0.0, 1.05, y))
        # Pixelated Studios' checkerboard, faint in the top-left corner
        if (math.floor(x / 0.125) + math.floor(y / 0.125)) % 2 == 0:
            c = lerp(c, (0.85, 0.75, 1.0), 0.09 * (1.0 - smoothstep(0.1, 0.95, x + y)))
        return c

    _fill(cv, sky)


def _pixel_motif_sdf(x: float, y: float) -> float:
    """The motif as pixel art draws it: lines a pixel wide whatever their angle, balls a touch rounder."""
    cx, cy = CENTRE
    d = math.hypot(x - cx, y - cy) - CORE_R
    for tx, ty in TIPS:
        d = min(d, _segment_distance(x, y, cx, cy, tx, ty) - PIXEL * 0.55, math.hypot(x - tx, y - ty) - BALL_R * 1.1)
    return min(d, math.hypot(x - NEXT_NEEDLE[0], y - NEXT_NEEDLE[1]) - BALL_R * 1.1)


def _spindle_pixels() -> tuple[set[tuple[int, int]], list[tuple[float, float, float]]]:
    """The grid cells the motif lights, and the loose bits: (x, y, half size) of a few cells near the
    lower right that came off and drifted down-right, smaller (some leave a hole behind)."""
    cx, cy = CENTRE
    lit, loose = set(), []
    i0, i1 = int(math.floor((MOTIF_BOX[0] - cx) / PIXEL)) - 1, int(math.ceil((MOTIF_BOX[2] - cx) / PIXEL)) + 1
    j0, j1 = int(math.floor((MOTIF_BOX[1] - cy) / PIXEL)) - 1, int(math.ceil((MOTIF_BOX[3] - cy) / PIXEL)) + 1
    n = 0
    for j in range(j0, j1):
        for i in range(i0, i1):
            x, y = cx + i * PIXEL, cy + j * PIXEL
            if _pixel_motif_sdf(x, y) > 0.0:
                continue
            n += 1
            if x + y > 1.3 and y < 0.8 and _noise(21, n) < 0.5:  # the lower-right needles, not the rising one
                k = _noise(22, n)
                drift = 0.025 + 0.085 * k
                loose.append((x + drift, y + drift, PIXEL * (0.42 - 0.2 * k)))
                if _noise(23, n) < 0.4:
                    continue
            lit.add((i, j))
    return lit, loose


def _spindle_draw(cv: _Canvas, mono: bool) -> None:
    cx, cy = CENTRE
    lit, loose = _spindle_pixels()

    def cells(x, y):
        """Distance to the lit cells' outline in pixels of the grid (edges between two lit cells are no
        edge: no seams inside)."""
        fi, fj = (x - cx) / PIXEL + 0.5, (y - cy) / PIXEL + 0.5
        i, j = math.floor(fi), math.floor(fj)
        lx, ly = fi - i, fj - j
        inside = (i, j) in lit
        d = 2.0
        for (di, dj), gap in (((-1, 0), lx), ((1, 0), 1 - lx), ((0, -1), ly), ((0, 1), 1 - ly)):
            if ((i + di, j + dj) in lit) != inside:
                d = min(d, gap)
        if not inside:  # a lit cell touching only at a corner
            for di, dj in ((-1, -1), (1, -1), (-1, 1), (1, 1)):
                if (i + di, j + dj) in lit:
                    d = min(d, math.hypot(lx if di < 0 else 1 - lx, ly if dj < 0 else 1 - ly))
        return (-d if inside else d) * PIXEL

    def wash(x, y):
        return ((1.0, 1.0, 1.0) if mono else lerp(LILAC, VIOLET, smoothstep(0.12, 0.92, y))) + (1.0,)

    cv.shape(cells, wash, MOTIF_BOX)
    for x, y, h in loose:
        cv.shape(lambda u, v, x=x, y=y, h=h: max(abs(u - x), abs(v - y)) - h, wash, (x - h, y - h, x + h, y + h))


def _spindle_art(cv: _Canvas) -> None:
    _spindle_draw(cv, False)


def _spindle_mono(cv: _Canvas) -> None:
    _spindle_draw(cv, True)


# --- platinum: brushed silver on graphite, with a medal's rim and a glint
GRAPHITE_TOP, GRAPHITE_BOTTOM = (0.19, 0.20, 0.23), (0.035, 0.04, 0.05)
SILVER_DARK, SILVER_LIGHT = (0.66, 0.70, 0.76), (0.98, 0.99, 1.0)


def _platinum_background(cv: _Canvas) -> None:
    _fill(cv, lambda x, y: _add(lerp(GRAPHITE_TOP, GRAPHITE_BOTTOM, smoothstep(0.0, 1.05, y)), _glow(x, y, (0.70, 0.78, 0.92), 0.16, 0.34)))


def _platinum_art(cv: _Canvas) -> None:
    cx, cy = CENTRE

    def brushed(x, y):  # bright and dark bands across the needles, like light on polished metal
        k = 0.5 + 0.5 * math.sin((x - y) * 7.0 + 0.9)
        return lerp(SILVER_DARK, SILVER_LIGHT, smoothstep(0.1, 0.9, k)) + (1.0,)

    def disc(x, y):  # a turned medal: the sheen goes round with the angle
        a = math.atan2(y - cy, x - cx)
        k = 0.5 + 0.5 * math.cos(2.0 * (a + 0.8))
        r = math.hypot(x - cx, y - cy)
        c = lerp((0.62, 0.66, 0.72), SILVER_LIGHT, smoothstep(0.0, 1.0, k))
        if r > CORE_R - 0.018:  # the rim
            c = lerp(c, (1.0, 1.0, 1.0), 0.7)
        elif r > CORE_R - 0.03:
            c = lerp(c, (0.40, 0.44, 0.50), 0.6)
        return c + (1.0,)

    _draw_motif(cv, brushed, disc)
    _sparkle(cv, cx + 0.07, cy - 0.08, 0.052, (1.0, 1.0, 1.0))
    _sparkle(cv, cx + 0.115, cy - 0.035, 0.026, (1.0, 1.0, 1.0), 0.85)


# --- curtain call: 1.3's last bow. The motif in gold, alone in a spotlight on a stage, the red velvet
# curtains tied back on both sides under a scalloped valance with a gold fringe.
WALL_TOP, WALL_BOTTOM = (0.13, 0.025, 0.05), (0.05, 0.01, 0.02)
VELVET_DEEP, VELVET_LIT = (0.20, 0.015, 0.05), (0.78, 0.10, 0.17)
FLOOR_BACK, FLOOR_FRONT = (0.20, 0.09, 0.05), (0.36, 0.18, 0.09)
STAGE_LIGHT = (1.0, 0.84, 0.58)
STAGE_GOLD_DEEP, STAGE_GOLD, STAGE_GOLD_LIGHT = (0.70, 0.45, 0.12), (1.0, 0.79, 0.30), (1.0, 0.95, 0.70)
STAGE_FLOOR = 0.80  # art units: the stage's front edge line runs here, under the core's lowest needles
TIE_Y = 0.60        # the curtains are tied back at this height
DRAPE_FOLDS = 3.5   # folds across a drape


def _drape_edge(y: float) -> float:
    """How far a drape reaches in from its side at height y: wide under the valance, gathered at the
    tie-back, flaring a little to the floor."""
    if y < TIE_Y:
        t = (TIE_Y - y) / TIE_Y
        return 0.085 + 0.12 * t * t
    return 0.085 + 0.06 * smoothstep(0.0, 1.0, (y - TIE_Y) / (1.0 - TIE_Y))


def _valance_bottom(x: float) -> float:
    """The valance's lower edge: five swags, each sagging in its middle."""
    return 0.075 + 0.04 * math.sin(math.pi * ((x * 5.0) % 1.0))


def _velvet(u: float, y: float) -> tuple[float, ...]:
    """Velvet at fold phase u (one fold per unit), lit from the stage light above."""
    k = 0.5 + 0.5 * math.cos(2.0 * math.pi * u)
    light = 0.55 + 0.45 * (1.0 - smoothstep(0.0, 1.2, y))
    return lerp(VELVET_DEEP, VELVET_LIT, (k ** 1.6) * light)


def _curtain_background(cv: _Canvas) -> None:
    ppu = cv.ppu
    cx = CENTRE[0]

    def edge_cover(d: float) -> float:  # d > 0 inside, in art units; a pixel of anti-aliasing
        return max(0.0, min(1.0, 0.5 + d * ppu))

    def stage(x, y):
        # The back wall, and the spotlight's beam coming down from above onto the core and the floor.
        c = lerp(WALL_TOP, WALL_BOTTOM, smoothstep(0.0, 1.0, y))
        half = 0.07 + 0.25 * max(0.0, y + 0.1)
        beam = smoothstep(0.0, 0.09, half - abs(x - cx)) * (0.55 + 0.45 * smoothstep(-0.1, 0.9, y))
        c = _add(c, tuple(ch * 0.22 * beam for ch in STAGE_LIGHT))
        # The floor: boards running to the back, and the light's pool where the beam lands.
        if y > STAGE_FLOOR:
            t = (y - STAGE_FLOOR) / (1.2 - STAGE_FLOOR)
            f = lerp(FLOOR_BACK, FLOOR_FRONT, smoothstep(0.0, 1.0, t))
            seam = abs(((x - cx) / (0.6 + 2.0 * t) * 9.0) % 1.0 - 0.5)  # board seams fan out toward the front
            f = lerp(f, (0.10, 0.04, 0.02), 0.5 * max(0.0, 1.0 - seam * 14.0))
            pool = math.exp(-(((x - cx) / 0.30) ** 2 + ((y - 0.90) / 0.07) ** 2))
            f = _add(f, tuple(ch * 0.45 * pool for ch in STAGE_LIGHT))
            k = edge_cover(y - STAGE_FLOOR)
            c = lerp(c, f, k)
            c = lerp(c, STAGE_GOLD_DEEP, 0.85 * max(0.0, 1.0 - abs(y - STAGE_FLOOR - 0.004) * ppu / 2.0))  # the stage's lip
        # The drapes, one each side, with folds that gather at the tie-back.
        for side in (-1.0, 1.0):
            d = x if side < 0 else 1.0 - x
            reach = _drape_edge(y)
            k = edge_cover(reach - d)
            if k <= 0.0:
                continue
            v = _velvet(d / reach * DRAPE_FOLDS, y)
            v = lerp(v, VELVET_DEEP, 0.45 * smoothstep(reach - 0.025, reach, d))  # the inner edge turns away
            c = lerp(c, v, k)
        # The valance across the top, its gold fringe below it.
        bottom = _valance_bottom(x)
        fringe = edge_cover(bottom + 0.016 - y) * (0.75 + 0.25 * math.cos(x * 260.0))
        c = lerp(c, lerp(STAGE_GOLD_DEEP, STAGE_GOLD, smoothstep(bottom, bottom + 0.016, y)), fringe)
        k = edge_cover(bottom - y)
        if k > 0.0:
            c = lerp(c, _velvet(x * 10.0 + 0.5, y * 3.0), k)
        return c

    _fill(cv, stage)
    # The gold tie-backs: a twisted rope round each drape where it is gathered, a tassel hanging inside.
    reach = _drape_edge(TIE_Y)

    def rope(u, v):
        twist = 0.5 + 0.5 * math.sin((u * 0.6 + v) * 230.0)
        return lerp(STAGE_GOLD_DEEP, STAGE_GOLD_LIGHT, 0.25 + 0.75 * twist) + (1.0,)

    for side in (-1.0, 1.0):
        def at(d, side=side):  # a distance in from this side
            return d if side < 0 else 1.0 - d
        x0, x1 = at(-0.02), at(reach + 0.012)
        y0, y1 = TIE_Y - 0.012, TIE_Y + 0.008
        cv.shape(lambda u, v, x0=x0, x1=x1: _segment_distance(u, v, x0, y0, x1, y1) - 0.013, rope,
                 (min(x0, x1) - 0.02, y0 - 0.02, max(x0, x1) + 0.02, y1 + 0.02))
        tx = at(reach + 0.004)
        cv.shape(lambda u, v, tx=tx: _segment_distance(u, v, tx, y1, tx, y1 + 0.028) - 0.004, rope, (tx - 0.01, y1 - 0.01, tx + 0.01, y1 + 0.04))
        cv.shape(lambda u, v, tx=tx: _leaf_distance(u, v, tx, y1 + 0.05, 0.0, 1.0, 0.026, 0.011),
                 lambda u, v: lerp(STAGE_GOLD, STAGE_GOLD_DEEP, smoothstep(y1 + 0.03, y1 + 0.075, v)) + (1.0,), (tx - 0.02, y1 + 0.02, tx + 0.02, y1 + 0.08))


def _curtain_art(cv: _Canvas) -> None:
    cx, cy = CENTRE

    def gilt(x, y):  # gold, lighter where the spotlight falls from above
        k = 0.75 * smoothstep(cy + 0.32, cy - 0.32, y) + 0.25 * smoothstep(0.3, -0.3, x - cx - (y - cy) * 0.3)
        c = lerp(STAGE_GOLD_DEEP, STAGE_GOLD, smoothstep(0.0, 0.55, k)) if k < 0.55 else lerp(STAGE_GOLD, STAGE_GOLD_LIGHT, smoothstep(0.55, 1.0, k))
        return c + (1.0,)

    def spot(x, y):  # the core: lit full by the spotlight, a gold rim
        r = math.hypot(x - cx, y - cy)
        if r > CORE_R - 0.016:
            return lerp(STAGE_GOLD, STAGE_GOLD_LIGHT, smoothstep(cy + CORE_R, cy - CORE_R, y)) + (1.0,)
        return lerp((1.0, 0.98, 0.92), (0.98, 0.86, 0.66), smoothstep(-CORE_R, CORE_R, (y - cy) + (x - cx) * 0.3)) + (1.0,)

    _draw_motif(cv, gilt, spot)
    _sparkle(cv, cx - 0.07, cy - 0.085, 0.045, (1.0, 1.0, 0.94), 0.95)


# key -> (background, foreground, monochrome silhouette)
THEME_ART = {
    "classic": (_classic_background, _classic_art, _mono_classic),
    "midnight": (_midnight_background, _midnight_art, _mono_classic),
    "paper": (_paper_background, _paper_art, _mono_classic),
    "sunset": (_sunset_background, _sunset_art, _mono_classic),
    "phosphor": (_phosphor_background, _phosphor_art, _mono_classic),
    "spindle": (_spindle_background, _spindle_art, _spindle_mono),
    "platinum": (_platinum_background, _platinum_art, _mono_classic),
    "curtain_call": (_curtain_background, _curtain_art, _mono_classic),
}
# Backgrounds that frame the motif (the stage around it) rather than fill behind it: Android draws
# their adaptive layer at the motif's own scale, so the drapes stay beside it inside the mask.
FRAMING_BACKGROUNDS = {"curtain_call"}


def _layer_scale(key: str, layer: str) -> float:
    return ADAPTIVE_SCALE if layer != "background" or key in FRAMING_BACKGROUNDS else 1.0


def theme_canvas(key: str, size: int, layer: str, scale: float = 1.0) -> _Canvas:
    """layer: "full" (opaque, background and art), "background", "foreground" or "monochrome" (transparent)."""
    if key == "festive":
        return _festive_canvas(size, layer, scale)
    background, foreground, mono = THEME_ART[key]
    cv = _Canvas(size, scale)
    if layer == "monochrome":
        mono(cv)
        return cv
    if layer in ("full", "background"):
        background(cv)
    if layer in ("full", "foreground"):
        art = _Canvas(size, scale)
        foreground(art)
        cv.over(art)
    return cv


def theme_icon(key: str, size: int, layer: str, scale: float = 1.0) -> bytes:
    return theme_canvas(key, size, layer, scale).png(layer in ("foreground", "monochrome"))


def desktop_icon(key: str, size: int) -> bytes:
    """The window icon: the full icon in a rounded square, transparent outside (desktops draw icons as
    they are, phones mask their own)."""
    cv = theme_canvas(key, size, "full")
    half, radius = 0.5 - 0.02, 0.2
    for py in range(size):
        v = (py + 0.5) / size - 0.5
        for px in range(size):
            u = (px + 0.5) / size - 0.5
            qx, qy = max(abs(u) - (half - radius), 0.0), max(abs(v) - (half - radius), 0.0)
            keep = max(0.0, min(1.0, 0.5 - (math.hypot(qx, qy) - radius) * size))
            if keep < 1.0:
                i = py * size + px
                cv.r[i] *= keep
                cv.g[i] *= keep
                cv.b[i] *= keep
                cv.a[i] *= keep
    return cv.png(True)


ANDROID_DENSITIES = {"mdpi": 1.0, "hdpi": 1.5, "xhdpi": 2.0, "xxhdpi": 3.0, "xxxhdpi": 4.0}
ADAPTIVE_SCALE = 66.0 / 108.0  # adaptive icons: a 108 dp canvas with the art inside the 66 dp safe circle
DESKTOP_ICON = 256

ROOT = Path(__file__).resolve().parent.parent


def default_icon_theme() -> str:
    """render::kDefaultAppIcon, read from the header so the game and the installed icon never disagree."""
    text = (ROOT / APP_ICON_HEADER).read_text()
    m = re.search(r"kDefaultAppIcon\s*=\s*ThemeId::(\w+)\s*;", text)
    key = m.group(1).lower() if m else ""
    if key not in THEME_KEYS:
        sys.exit(f"{APP_ICON_HEADER}: no 'kDefaultAppIcon = ThemeId::<Theme>;' naming one of {', '.join(THEME_KEYS)}")
    return key


def _ios_contents() -> bytes:
    body = {"images": [{"filename": "icon-1024.png", "idiom": "universal", "platform": "ios", "size": "1024x1024"}],
            "info": {"author": "xcode", "version": 1}}
    return (json.dumps(body, indent=2) + "\n").encode()


def _adaptive_xml(key: str) -> bytes:
    return (f"""<?xml version="1.0" encoding="utf-8"?>
<!-- The {key} theme's launcher icon (Android 8+), for its activity-alias in AndroidManifest.xml.
     Written by tools/gen_art.py. -->
<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">
    <background android:drawable="@mipmap/ic_launcher_{key}_background" />
    <foreground android:drawable="@mipmap/ic_launcher_{key}_foreground" />
    <monochrome android:drawable="@mipmap/ic_launcher_{key}_monochrome" />
</adaptive-icon>
""").encode()


def outputs():
    """(path relative to the repository, recipe) for every generated image (and the few text files that
    go with them)."""
    default = default_icon_theme()
    out = [(Path("data/art/flame.png"), flame)]
    # iOS: one 1024 x 1024 opaque icon per set (the App Store refuses an alpha channel). AppIcon is the
    # installed one; AppIcon-<theme> are the alternates UIApplication.setAlternateIconName switches to.
    out.append((Path("ios/Assets.xcassets/AppIcon.appiconset/icon-1024.png"), lambda: theme_icon(default, 1024, "full")))
    for key in THEME_KEYS:
        folder = Path(f"ios/Assets.xcassets/AppIcon-{key}.appiconset")
        out.append((folder / "Contents.json", _ios_contents))
        out.append((folder / "icon-1024.png", lambda k=key: theme_icon(k, 1024, "full")))
    # Android: the installed ic_launcher at every density (legacy squares and the adaptive layers) ...
    res = Path("android/app/src/main/res")
    for name, k in ANDROID_DENSITIES.items():
        legacy, adaptive = int(48 * k), int(108 * k)
        out.append((res / f"mipmap-{name}" / "ic_launcher.png", lambda n=legacy: theme_icon(default, n, "full")))
        for layer in ("background", "foreground", "monochrome"):
            out.append((res / f"mipmap-{name}" / f"ic_launcher_{layer}.png",
                        lambda n=adaptive, l=layer: theme_icon(default, n, l, _layer_scale(default, l))))
    # ... and one icon per theme for the launcher aliases, at the largest density only (Android scales
    # down): an adaptive icon and a legacy square for Android 7.
    xxx = ANDROID_DENSITIES["xxxhdpi"]
    for key in THEME_KEYS:
        out.append((res / "mipmap-anydpi-v26" / f"ic_launcher_{key}.xml", lambda k=key: _adaptive_xml(k)))
        out.append((res / "mipmap-xxxhdpi" / f"ic_launcher_{key}.png", lambda k=key: theme_icon(k, int(48 * xxx), "full")))
        for layer in ("background", "foreground", "monochrome"):
            out.append((res / "mipmap-xxxhdpi" / f"ic_launcher_{key}_{layer}.png",
                        lambda k=key, l=layer: theme_icon(k, int(108 * xxx), l, _layer_scale(k, l))))
    # Desktops: the window icon, embedded in the game.
    for key in THEME_KEYS:
        out.append((Path(f"data/art/icons/{key}.png"), lambda k=key: desktop_icon(k, DESKTOP_ICON)))
    return out


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--root", type=Path, default=ROOT, help="repository root to write into")
    parser.add_argument("--check", action="store_true", help="verify committed files instead of writing")
    args = parser.parse_args()
    mismatches = 0
    for rel, recipe in outputs():
        data = recipe()
        path = args.root / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        if args.check:
            if not path.exists() or path.read_bytes() != data:
                print(f"MISMATCH {path}")
                mismatches += 1
            else:
                print(f"ok       {path} ({len(data)} bytes)")
        else:
            path.write_bytes(data)
            print(f"wrote    {path} ({len(data)} bytes)")
    return 1 if mismatches else 0


if __name__ == "__main__":
    sys.exit(main())
