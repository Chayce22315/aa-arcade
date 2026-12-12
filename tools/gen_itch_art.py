#!/usr/bin/env python3
"""spindle's itch.io page art (stdlib only, deterministic), drawn with the festive app icon's recipes from
gen_art.py and the game's own stroke font, so the page matches the 1.2.1 icon and the game.

- docs/itch/banner.png (960 x 300) and docs/itch/banner@2x.png (1920 x 600): the page banner
- docs/itch/background.png (640 x 640): a seamless tile for the page background (set it to repeat)
- docs/itch/cover.png (630 x 500): the cover image (itch shows it at 315 x 250 in browse)

    python tools/gen_itch_art.py
"""

from __future__ import annotations

import argparse
import math
import sys
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import gen_art as art  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent

BANNER_W, BANNER_H = 960, 300
COVER_W, COVER_H = 630, 500
TILE = 640

TILE_PINE = (0.035, 0.135, 0.075)
TAGLINE = "throw needles. last one standing wins."
VERSION_LINE = "1.2.1 - online rooms, themes, practice and christmas"


# ------------------------------------------------------------------ canvas in pixels


class Board:
    """Premultiplied RGBA floats, w x h pixels. Shapes are signed distances in pixels (negative inside) with
    the same analytic anti-aliasing as gen_art's icons."""

    def __init__(self, w: int, h: int):
        self.w, self.h = w, h
        n = w * h
        self.r, self.g, self.b, self.a = [0.0] * n, [0.0] * n, [0.0] * n, [0.0] * n

    def fill(self, color_at) -> None:
        """Opaque fill; color_at(x, y) gives (r, g, b) at a pixel centre."""
        for py in range(self.h):
            for px in range(self.w):
                c = color_at(px + 0.5, py + 0.5)
                i = py * self.w + px
                self.r[i], self.g[i], self.b[i], self.a[i] = c[0], c[1], c[2], 1.0

    def shape(self, sdf, color, box, erase: bool = False) -> None:
        px0, py0 = max(0, int(math.floor(box[0])) - 1), max(0, int(math.floor(box[1])) - 1)
        px1, py1 = min(self.w, int(math.ceil(box[2])) + 1), min(self.h, int(math.ceil(box[3])) + 1)
        for py in range(py0, py1):
            y = py + 0.5
            for px in range(px0, px1):
                x = px + 0.5
                cover = 0.5 - sdf(x, y)
                if cover <= 0.0:
                    continue
                i = py * self.w + px
                if erase:
                    keep = 1.0 - min(1.0, cover)
                    self.r[i] *= keep
                    self.g[i] *= keep
                    self.b[i] *= keep
                    self.a[i] *= keep
                    continue
                cr, cg, cb, ca = color(x, y)
                k = ca * min(1.0, cover)
                if k <= 0.0:
                    continue
                keep = 1.0 - k
                self.r[i] = cr * k + self.r[i] * keep
                self.g[i] = cg * k + self.g[i] * keep
                self.b[i] = cb * k + self.b[i] * keep
                self.a[i] = k + self.a[i] * keep

    def png(self) -> bytes:
        rows = []
        for py in range(self.h):
            row = bytearray()
            for px in range(self.w):
                i = py * self.w + px
                row += bytes(int(round(255 * min(1.0, c))) for c in (self.r[i], self.g[i], self.b[i]))
            rows.append(bytes(row))
        return art.encode_png(self.w, self.h, rows, 2)


class Placed:
    """Lets gen_art's icon recipes (art units, 0..1) draw onto a board: the art square's top-left at
    (x0, y0), `size` pixels on a side, with every colour's alpha multiplied by `alpha`."""

    def __init__(self, board: Board, x0: float, y0: float, size: float, alpha: float = 1.0):
        self.board, self.x0, self.y0, self.ppu, self.alpha = board, x0, y0, size, alpha

    def shape(self, sdf, color, box, erase: bool = False) -> None:
        s, x0, y0, k = self.ppu, self.x0, self.y0, self.alpha

        def tint(x, y):
            c = color((x - x0) / s, (y - y0) / s)
            return (c[0], c[1], c[2], c[3] * k)

        self.board.shape(lambda x, y: sdf((x - x0) / s, (y - y0) / s) * s, None if erase else tint,
                         (x0 + box[0] * s, y0 + box[1] * s, x0 + box[2] * s, y0 + box[3] * s), erase)


# ------------------------------------------------------------------ the game's stroke font
# A port of the glyphs this art uses from src/render/StrokeFont.cpp (same units: 6-unit cap height,
# y down, 0 = cap top, 2 = x-height, 6 = baseline, 8 = descender). Keep the two in step.

SPACING_UNITS = 1.45
SPACE_UNITS = 2.6


class _Glyph:
    def __init__(self):
        self.strokes: list[list[tuple[float, float]]] = []

    def line(self, x0, y0, x1, y1):
        self.strokes.append([(x0, y0), (x1, y1)])
        return self

    def poly(self, pts):
        self.strokes.append(list(pts))
        return self

    @staticmethod
    def _arc(cx, cy, rx, ry, a0, a1):
        steps = max(4, int(math.ceil(abs(a1 - a0) / 12.0)))
        out = []
        for i in range(steps + 1):
            a = math.radians(a0 + (a1 - a0) * i / steps)
            out.append((cx + rx * math.cos(a), cy + ry * math.sin(a)))
        return out

    def arc(self, cx, cy, rx, ry, a0, a1):
        self.strokes.append(self._arc(cx, cy, rx, ry, a0, a1))
        return self

    def arc_to(self, cx, cy, rx, ry, a0, a1):
        self.strokes[-1].extend(self._arc(cx, cy, rx, ry, a0, a1))
        return self

    def to(self, x, y):
        self.strokes[-1].append((x, y))
        return self

    def dot(self, x, y):
        return self.line(x, y - 0.05, x, y + 0.05)

    def finish(self):
        xs = [p[0] for s in self.strokes for p in s] or [0.0]
        lo, hi = min(xs), max(xs)
        kept = [s for s in self.strokes if not (len(s) == 2 and s[0] == s[1])]
        self.strokes = [[(x - lo, y) for x, y in s] for s in kept]
        self.width = hi - lo
        return self


def _make_glyph(c: str) -> _Glyph:
    g = _Glyph()
    if c == "a": g.arc(2, 4, 2, 2, 0, 360).line(4, 2, 4, 6)
    elif c == "b": g.line(0, 0, 0, 6).arc(2, 4, 2, 2, 0, 360)
    elif c == "c": g.arc(2, 4, 2, 2, 40, 320)
    elif c == "d": g.line(4, 0, 4, 6).arc(2, 4, 2, 2, 0, 360)
    elif c == "e": g.poly([(0.05, 4), (4, 4)]).arc_to(2, 4, 2, 2, 0, -320)
    elif c == "f": g.poly([(1.2, 6), (1.2, 1.4)]).arc_to(2.4, 1.4, 1.2, 1.2, 180, 300).line(0, 2.4, 2.6, 2.4)
    elif c == "g": g.arc(2, 4, 2, 2, 0, 360).poly([(4, 2), (4, 6.4)]).arc_to(2, 6.4, 2, 1.6, 0, 150)
    elif c == "h": g.line(0, 0, 0, 6).arc(2, 4, 2, 2, 180, 360).to(4, 6)
    elif c == "i": g.line(0, 2, 0, 6).dot(0, 0.55)
    elif c == "k": g.line(0, 0, 0, 6).line(3.2, 2, 0, 4.4).line(1.2, 3.6, 3.4, 6)
    elif c == "l": g.line(0, 0, 0, 6)
    elif c == "m": g.line(0, 2, 0, 6).arc(1.5, 3.6, 1.5, 1.6, 180, 360).to(3, 6).arc(4.5, 3.6, 1.5, 1.6, 180, 360).to(6, 6)
    elif c == "n": g.line(0, 2, 0, 6).arc(2, 4, 2, 2, 180, 360).to(4, 6)
    elif c == "o": g.arc(2, 4, 2, 2, 0, 360)
    elif c == "p": g.line(0, 2, 0, 8).arc(2, 4, 2, 2, 0, 360)
    elif c == "r": g.line(0, 2, 0, 6).arc(2.3, 4.1, 2.3, 2.1, 180, 285)
    elif c == "s": g.arc(1.75, 3, 1.75, 1, 330, 90).arc_to(1.75, 5, 1.75, 1, 270, 510)
    elif c == "t": g.poly([(1.2, 0.6), (1.2, 5)]).arc_to(2.4, 5, 1.2, 1, 180, 60).line(0, 2, 2.8, 2)
    elif c == "u": g.poly([(0, 2), (0, 4)]).arc_to(2, 4, 2, 2, 180, 0).line(4, 2, 4, 6)
    elif c == "v": g.poly([(0, 2), (2, 6), (4, 2)])
    elif c == "w": g.poly([(0, 2), (1.3, 6), (2.6, 2.6), (3.9, 6), (5.2, 2)])
    elif c == "x": g.line(0, 2, 4, 6).line(4, 2, 0, 6)
    elif c == "y": g.line(0, 2, 2.1, 6.2).line(4, 2, 1.1, 8)
    elif c == "z": g.poly([(0, 2), (4, 2), (0, 6), (4, 6)])
    elif c == "1": g.poly([(1.0, 1.2), (2.4, 0), (2.4, 6)])
    elif c == "2": g.arc(2, 1.9, 1.9, 1.9, 195, 400).to(0, 6).to(4, 6)
    elif c == ".": g.dot(0, 5.9)
    elif c == ",": g.line(0.3, 5.6, -0.2, 6.8)
    elif c == "-": g.line(0, 3.4, 2.4, 3.4)
    elif c == " ": pass
    else:
        raise ValueError(f"glyph {c!r} is not ported from StrokeFont.cpp")
    if c.isdigit():
        g.line(0, 6, 0, 6).line(4, 6, 4, 6)  # tabular digits: always 4 units wide
    return g.finish()


_GLYPHS: dict[str, _Glyph] = {}


def glyph(c: str) -> _Glyph:
    if c not in _GLYPHS:
        _GLYPHS[c] = _make_glyph(c)
    return _GLYPHS[c]


def _advance(c: str) -> float:
    return SPACE_UNITS if c == " " else glyph(c).width + SPACING_UNITS


def measure(text: str, cap: float) -> float:
    w = sum(_advance(c) for c in text)
    if text and text[-1] != " ":
        w -= SPACING_UNITS
    return w * cap / 6.0


def text_strokes(text: str, cap: float, x0: float, y0: float):
    """(char, strokes in pixels) per character, cap top-left at (x0, y0)."""
    k, pen, out = cap / 6.0, 0.0, []
    for c in text:
        out.append((c, [[(x0 + (pen + x) * k, y0 + y * k) for x, y in s] for s in glyph(c).strokes], x0 + pen * k))
        pen += _advance(c)
    return out


def draw_strokes(board: Board, strokes, half: float, color, dy: float = 0.0) -> None:
    """One shape per glyph, so the joins inside a letter blend once."""
    segs = [(a[0], a[1] + dy, b[0], b[1] + dy) for s in strokes for a, b in zip(s, s[1:]) if a != b]
    if not segs:
        return
    xs = [v for s in segs for v in (s[0], s[2])]
    ys = [v for s in segs for v in (s[1], s[3])]
    board.shape(lambda x, y: min(art._segment_distance(x, y, *s) for s in segs) - half, color,
                (min(xs) - half, min(ys) - half, max(xs) + half, max(ys) + half))


def draw_text(board: Board, text: str, cap: float, cx: float, top: float, half: float, color, shadow: float = 0.0) -> None:
    """A line centred on cx; a dark offset copy underneath when shadow > 0."""
    x0 = cx - measure(text, cap) / 2
    for _, strokes, _ in text_strokes(text, cap, x0, top):
        if shadow > 0.0:
            draw_strokes(board, strokes, half * 1.3, art._solid((0.0, 0.03, 0.01), shadow), dy=cap * 0.06)
        draw_strokes(board, strokes, half, color)


# ------------------------------------------------------------------ banner


def _snow(board: Board, flakes: int, salt: int, s: float, wrap: bool = False, quiet=None) -> None:
    """Flakes over the board; inside the quiet box (x0, y0, x1, y1) they are fainter, behind text."""
    for i in range(flakes):
        x, y = art._noise(salt, i) * board.w, art._noise(salt + 1, i) * board.h
        k = art._noise(salt + 2, i)
        r = (1.2 + 3.4 * k) * s
        a = 0.18 + 0.55 * k
        if quiet and quiet[0] <= x <= quiet[2] and quiet[1] <= y <= quiet[3]:
            a *= 0.3
        shifts = (-board.w, 0, board.w) if wrap else (0,)
        for ox in shifts:
            for oy in ((-board.h, 0, board.h) if wrap else (0,)):
                fx, fy = x + ox, y + oy
                board.shape(lambda u, v, fx=fx, fy=fy, r=r: math.hypot(u - fx, v - fy) - r,
                            art._solid(art.SNOW, a), (fx - r, fy - r, fx + r, fy + r))


def _glow(board: Board, gx: float, gy: float, gr: float, ga: float) -> None:
    board.shape(lambda x, y: math.hypot(x - gx, y - gy) - gr,
                lambda x, y: art.GLOW + (ga * math.exp(-((math.hypot(x - gx, y - gy) / (gr * 0.5)) ** 2)),),
                (gx - gr, gy - gr, gx + gr, gy + gr))


def _snow_bank(board: Board, hills, ground: float, shade_from: float, shade_to: float) -> None:
    """Drifts (circles rising from below) joined by a flat bank from `ground` down; bluer lower down."""
    top = min([ground] + [hy - hr for _, hy, hr in hills])
    board.shape(lambda x, y: min(ground - y, min(math.hypot(x - hx, y - hy) - hr for hx, hy, hr in hills)),
                lambda x, y: art.lerp(art.SNOW, art.SNOW_SHADE, art.smoothstep(shade_from, shade_to, y)) + (1.0,),
                (0, top, board.w, board.h))


def _title(board: Board, cx: float, top: float, cap: float, half: float) -> None:
    """"spindle" in the game's stroke font, centred on cx, with a peppermint for the dot of the i."""
    x0 = cx - measure("spindle", cap) / 2
    white = art._solid(art.SNOW)
    for ch, strokes, pen in text_strokes("spindle", cap, x0, top):
        if ch == "i":
            strokes = [st for st in strokes if math.hypot(st[-1][0] - st[0][0], st[-1][1] - st[0][1]) > cap * 0.05]
        draw_strokes(board, strokes, half * 1.35, art._solid((0.0, 0.03, 0.01), 0.45), dy=cap * 0.05)
        draw_strokes(board, strokes, half, white)
        if ch == "i":
            r = cap * 0.13
            px, py = pen, top + 0.55 * cap / 6.0 - cap * 0.02
            art._peppermint(Placed(board, px - r, py - r, 2 * r), 0.5, 0.5, 0.5, mono=False)


def _pine(board: Board) -> None:
    h = board.h
    board.fill(lambda x, y: art.lerp(art.PINE_TOP, art.PINE_BOTTOM, art.smoothstep(0.0, 1.0, y / h)))


def _spindle(board: Board, core_x: float, core_y: float, size: float, next_needle: bool = True) -> None:
    """The festive app icon's art with its core at (core_x, core_y), the art square `size` pixels across."""
    cx, cy = art.CENTRE
    art._festive_art(Placed(board, core_x - cx * size, core_y - cy * size, size), mono=False, next_needle=next_needle)


def banner(scale: int) -> bytes:
    """The page banner at 960 x 300 times scale: the festive spindle on the left, the title in the game's
    own stroke font on the right, snow over a pine night."""
    s = float(scale)
    board = Board(BANNER_W * scale, BANNER_H * scale)
    _pine(board)
    core_x, core_y, size = 190 * s, 142 * s, 318 * s
    title_cx = 640 * s
    _glow(board, core_x, core_y, 170 * s, 0.20)
    _glow(board, title_cx, 120 * s, 260 * s, 0.07)
    _snow(board, 90, 11, s, quiet=(370 * s, 40 * s, 915 * s, 250 * s))
    hills = [(x * s, y * s, r * s) for x, y, r in ((40, 470, 200), (300, 520, 250), (610, 500, 225), (900, 470, 205))]
    _snow_bank(board, hills, 291 * s, 268 * s, 300 * s)
    _spindle(board, core_x, core_y, size)
    _title(board, title_cx, 52 * s, 92 * s, 6.6 * s)
    white = art._solid(art.SNOW)
    draw_text(board, TAGLINE, 19 * s, title_cx, 196 * s, 1.45 * s, white, shadow=0.5)
    draw_text(board, VERSION_LINE, 13 * s, title_cx, 232 * s, 1.1 * s, art._solid(art.GOLD), shadow=0.5)
    return board.png()


def cover() -> bytes:
    """The cover image at itch's recommended 630 x 500 (shown at 315 x 250 in browse): the festive
    spindle big on top and the title underneath, bold enough to read at thumbnail size. The rising
    needle is left out here so it does not crowd the peppermint on the i."""
    board = Board(COVER_W, COVER_H)
    _pine(board)
    core_x, core_y, size = 315.0, 158.0, 350.0
    _glow(board, core_x, core_y, 220.0, 0.24)
    _snow(board, 60, 41, 1.0, quiet=(110.0, 300.0, 520.0, 450.0))
    _snow_bank(board, [(10.0, 610.0, 165.0), (620.0, 615.0, 160.0), (315.0, 760.0, 290.0)], 478.0, 455.0, 500.0)
    _spindle(board, core_x, core_y, size, next_needle=False)
    _title(board, core_x, 318.0, 84.0, 6.4)
    return board.png()


# ------------------------------------------------------------------ background tile


FROST = 0.085  # alpha of the tone-on-tone motifs on the background tile


def _mini_spindle(board: Board, x: float, y: float, r: float, angle: float) -> None:
    """A frosted little spindle (core, needles, balls) as one shape, so the translucent parts never
    double up where they overlap."""
    core, ball, half = r * 0.3, r * 0.13, r * 0.04
    parts = []
    for i in range(7):
        a = angle + 2 * math.pi * i / 7 + (0.3 if i % 3 == 0 else 0.0)
        parts.append((x + math.cos(a) * r, y + math.sin(a) * r))

    def sdf(u, v):
        d = math.hypot(u - x, v - y) - core
        for tx, ty in parts:
            d = min(d, art._segment_distance(u, v, x, y, tx, ty) - half, math.hypot(u - tx, v - ty) - ball)
        return d

    reach = r + ball
    board.shape(sdf, art._solid(art.SNOW, FROST), (x - reach, y - reach, x + reach, y + reach))


def _holly(board: Board, x: float, y: float, angle: float, size: float) -> None:
    """Two frosted holly leaves and three red berries."""
    leaves = []
    for side in (-1.0, 1.0):
        a = angle + side * 0.55
        lx, ly = math.cos(a), math.sin(a)
        leaves.append((x + lx * size * 0.55, y + ly * size * 0.55, lx, ly))
    board.shape(lambda u, v: min(art._leaf_distance(u, v, mx, my, lx, ly, size * 0.55, size * 0.22) for mx, my, lx, ly in leaves),
                art._solid(art.SNOW, FROST), (x - size * 1.2, y - size * 1.2, x + size * 1.2, y + size * 1.2))
    for ox, oy in ((-0.12, 0.05), (0.12, 0.08), (0.0, -0.12)):
        bx, by, br = x + ox * size, y + oy * size, size * 0.12
        board.shape(lambda u, v, bx=bx, by=by, br=br: math.hypot(u - bx, v - by) - br,
                    art._solid(art.SANTA_RED, 0.55), (bx - br, by - br, bx + br, by + br))


def background() -> bytes:
    """A seamless tile: pine with snow, frosted little spindles and holly with red berries on a jittered
    grid. Every element is drawn at its wrapped copies too, so the edges meet."""
    board = Board(TILE, TILE)
    board.fill(lambda x, y: TILE_PINE)
    cells = 4
    step = TILE / cells
    for row in range(cells):
        for col in range(cells):
            i = row * cells + col
            x = (col + 0.25 + 0.5 * art._noise(31, i)) * step
            y = (row + 0.25 + 0.5 * art._noise(32, i)) * step
            angle = art._noise(33, i) * 2 * math.pi
            for ox in (-TILE, 0, TILE):
                for oy in (-TILE, 0, TILE):
                    if (row + col) % 2 == 0:
                        _mini_spindle(board, x + ox, y + oy, 30.0 + 14.0 * art._noise(34, i), angle)
                    else:
                        _holly(board, x + ox, y + oy, angle, 24.0)
    _snow(board, 80, 21, 1.0, wrap=True)
    return board.png()


def outputs():
    out = Path("docs/itch")
    return [(out / "banner.png", lambda: banner(1)), (out / "banner@2x.png", lambda: banner(2)),
            (out / "background.png", background), (out / "cover.png", cover)]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--root", type=Path, default=ROOT, help="repository root to write into")
    args = parser.parse_args()
    for rel, recipe in outputs():
        path = args.root / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        data = recipe()
        path.write_bytes(data)
        print(f"wrote    {path} ({len(data)} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
