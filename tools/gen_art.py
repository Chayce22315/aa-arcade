#!/usr/bin/env python3
"""Generate spindle's image assets deterministically (stdlib only).

- data/art/flame.png: a 128 x 256 RGBA flame used for the fire meter, the flames around a circle that is
  on fire, and the little bursts when a needle burns. Compiled into the game.
- The app icon (a core with its needles, white on black) at every size the phone builds need:
  ios/Assets.xcassets/AppIcon.appiconset/icon-1024.png and the Android launcher icons under
  android/app/src/main/res/ (legacy squares plus the adaptive-icon foreground).

Like the sound effects, the PNGs are committed, so building never needs Python.

    python tools/gen_art.py            # writes every image
    python tools/gen_art.py --check    # verifies the committed files match the recipes
"""

from __future__ import annotations

import argparse
import math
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

def icon_shapes():
    """The attract-mode decoration in unit coordinates (0..1, y down): a core, nine needles, one in flight."""
    cx, cy = 0.5, 0.46
    core, length, ball, needle = 0.125, 0.30, 0.042, 0.011
    shapes = [("disc", cx, cy, core)]
    for i in range(9):
        a = -math.pi / 2 + 2 * math.pi * i / 9 + (0.25 if i % 3 == 0 else 0.0)
        px, py = cx + length * math.cos(a), cy + length * math.sin(a)
        shapes.append(("capsule", cx, cy, px, py, needle))
        shapes.append(("disc", px, py, ball))
    shapes.append(("disc", cx, cy + 0.43, ball))  # the next needle on its way up
    return shapes


def _segment_distance(x, y, ax, ay, bx, by):
    vx, vy = bx - ax, by - ay
    t = max(0.0, min(1.0, ((x - ax) * vx + (y - ay) * vy) / (vx * vx + vy * vy)))
    return math.hypot(x - (ax + vx * t), y - (ay + vy * t))


def icon(size: int, transparent: bool, scale: float = 1.0) -> bytes:
    """White marks with analytic anti-aliasing; scale shrinks the art toward the centre (adaptive icons)."""
    shapes = icon_shapes()
    reach = 0.5 * scale * 1.02
    rows = []
    for py in range(size):
        row = bytearray()
        for px in range(size):
            # pixel centre in unit art coordinates
            ux = 0.5 + ((px + 0.5) / size - 0.5) / scale
            uy = 0.5 + ((py + 0.5) / size - 0.5) / scale
            cover = 0.0
            if abs((px + 0.5) / size - 0.5) <= reach and abs((py + 0.5) / size - 0.5) <= reach:
                d = 1e9
                for sh in shapes:
                    if sh[0] == "disc":
                        d = min(d, math.hypot(ux - sh[1], uy - sh[2]) - sh[3])
                    else:
                        d = min(d, _segment_distance(ux, uy, sh[1], sh[2], sh[3], sh[4]) - sh[5])
                d_px = d * size * scale
                cover = max(0.0, min(1.0, 0.5 - d_px))
            v = int(round(255 * cover))
            if transparent:
                row += bytes((255, 255, 255, v))
            else:
                row += bytes((v, v, v))
        rows.append(bytes(row))
    return encode_png(size, size, rows, 6 if transparent else 2)


def solid_png(size: int, color: tuple[int, int, int]) -> bytes:
    return encode_png(size, size, [bytes(color) * size for _ in range(size)], 2)


# ------------------------------------------------------------------ festive app icon (Christmas)

# Which app icon the phone builds get. 1.2.1 ships "festive"; set "classic" after the season, run this
# script and commit the icons.
APP_ICON = "festive"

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


def festive_icon(size: int, layer: str, scale: float = 1.0) -> bytes:
    """layer: "full" (opaque, background and art), "background", "foreground" or "monochrome" (transparent)."""
    cv = _Canvas(size, scale)
    if layer in ("full", "background"):
        _festive_background(cv)
    if layer in ("full", "foreground", "monochrome"):
        _festive_art(cv, layer == "monochrome")
    return cv.png(layer in ("foreground", "monochrome"))


ANDROID_DENSITIES = {"mdpi": 1.0, "hdpi": 1.5, "xhdpi": 2.0, "xxhdpi": 3.0, "xxxhdpi": 4.0}
ADAPTIVE_SCALE = 66.0 / 108.0  # adaptive icons: a 108 dp canvas with the art inside the 66 dp safe circle

ROOT = Path(__file__).resolve().parent.parent


def app_icon(size: int, layer: str) -> bytes:
    """The app icon picked by APP_ICON: "full" for iOS and the legacy Android squares, the rest for the
    Android adaptive icon (mipmap-anydpi-v26/ic_launcher.xml)."""
    if APP_ICON == "festive":
        return festive_icon(size, layer, 1.0 if layer == "full" else ADAPTIVE_SCALE)
    if layer == "full":
        return icon(size, False)
    if layer == "background":
        return solid_png(size, (0, 0, 0))
    return icon(size, True, ADAPTIVE_SCALE)


def outputs():
    """(path relative to the repository, recipe) for every generated image."""
    out = [(Path("data/art/flame.png"), flame)]
    # iOS: one 1024 x 1024 opaque icon (the App Store refuses an alpha channel).
    out.append((Path("ios/Assets.xcassets/AppIcon.appiconset/icon-1024.png"), lambda: app_icon(1024, "full")))
    res = Path("android/app/src/main/res")
    for name, k in ANDROID_DENSITIES.items():
        legacy, adaptive = int(48 * k), int(108 * k)
        out.append((res / f"mipmap-{name}" / "ic_launcher.png", lambda n=legacy: app_icon(n, "full")))
        for layer in ("background", "foreground", "monochrome"):
            out.append((res / f"mipmap-{name}" / f"ic_launcher_{layer}.png", lambda n=adaptive, l=layer: app_icon(n, l)))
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
