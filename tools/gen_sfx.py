#!/usr/bin/env python3
"""Generate spindle's sound effects deterministically (stdlib only).

The resulting 44.1 kHz mono 16-bit WAV files are committed in data/audio/ and compiled into
spindle.exe, so the game build never needs Python. Re-run after changing a recipe:

    python tools/gen_sfx.py            # writes data/audio/*.wav
    python tools/gen_sfx.py --check    # verifies the committed files match the recipes
"""

from __future__ import annotations

import argparse
import io
import math
import sys
import wave
from pathlib import Path

RATE = 44100
PEAK = 0.70


def env(t: float, dur: float, attack: float = 0.002, release: float = 0.01, decay: float | None = None) -> float:
    """Attack / (optional exponential decay) / release envelope, 0..1."""
    if t < 0 or t >= dur:
        return 0.0
    a = min(1.0, t / attack) if attack > 0 else 1.0
    r = min(1.0, (dur - t) / release) if release > 0 else 1.0
    d = math.exp(-t / decay) if decay else 1.0
    return a * r * d


class Noise:
    """Deterministic LCG noise in -1..1."""

    def __init__(self, seed: int) -> None:
        self.state = seed & 0xFFFFFFFF

    def next(self) -> float:
        self.state = (1664525 * self.state + 1013904223) & 0xFFFFFFFF
        return (self.state / 0xFFFFFFFF) * 2.0 - 1.0


def tone(freq_at, dur: float, harmonics=((1, 1.0),), **env_args) -> list[float]:
    out = []
    phase = 0.0
    n = int(dur * RATE)
    for i in range(n):
        t = i / RATE
        f = freq_at(t)
        phase += 2 * math.pi * f / RATE
        s = sum(amp * math.sin(phase * h) for h, amp in harmonics)
        out.append(s * env(t, dur, **env_args))
    return out


def concat(*parts: list[float], gap: float = 0.0) -> list[float]:
    out: list[float] = []
    silence = [0.0] * int(gap * RATE)
    for i, p in enumerate(parts):
        if i:
            out += silence
        out += p
    return out


def mix(*parts: list[float]) -> list[float]:
    n = max(len(p) for p in parts)
    return [sum(p[i] for p in parts if i < len(p)) for i in range(n)]


def needle_hit() -> list[float]:
    body = tone(lambda t: 1250 - 2500 * t, 0.09, ((1, 1.0), (2, 0.25)), attack=0.001, release=0.01, decay=0.022)
    rnd = Noise(7)
    click = [rnd.next() * env(i / RATE, 0.012, attack=0.0005, release=0.004, decay=0.003) * 0.6 for i in range(int(0.012 * RATE))]
    return mix(body, click)


def fail() -> list[float]:
    return tone(lambda t: 220 - 200 * t, 0.45, ((1, 1.0), (3, 0.33), (5, 0.18), (7, 0.1)), attack=0.004, release=0.06, decay=0.25)


def clear() -> list[float]:
    a = tone(lambda t: 660, 0.09, ((1, 1.0), (2, 0.2)), attack=0.003, release=0.02)
    b = tone(lambda t: 990, 0.16, ((1, 1.0), (2, 0.2)), attack=0.003, release=0.05, decay=0.12)
    return concat(a, b, gap=0.02)


def coin() -> list[float]:
    hi = tone(lambda t: 1568, 0.35, ((1, 1.0), (2, 0.15)), attack=0.001, release=0.04, decay=0.11)
    top = tone(lambda t: 2093, 0.30, ((1, 0.6),), attack=0.001, release=0.04, decay=0.08)
    return mix(hi, [0.0] * int(0.045 * RATE) + top)


def join() -> list[float]:
    return tone(lambda t: 500 + 3300 * t, 0.12, ((1, 1.0), (2, 0.2)), attack=0.002, release=0.03)


def menu_move() -> list[float]:
    return tone(lambda t: 1000, 0.03, ((1, 1.0),), attack=0.001, release=0.012)


def menu_select() -> list[float]:
    a = tone(lambda t: 700, 0.04, ((1, 1.0),), attack=0.001, release=0.01)
    b = tone(lambda t: 1050, 0.06, ((1, 1.0),), attack=0.001, release=0.025)
    return concat(a, b, gap=0.01)


def winner() -> list[float]:
    notes = [523.25, 659.25, 783.99]
    parts = [tone(lambda t, f=f: f, 0.11, ((1, 1.0), (2, 0.25), (3, 0.1)), attack=0.003, release=0.02) for f in notes]
    last = tone(lambda t: 1046.5, 0.42, ((1, 1.0), (2, 0.25), (3, 0.1)), attack=0.003, release=0.12, decay=0.3)
    return concat(*parts, last, gap=0.015)


def powerup() -> list[float]:
    notes = [988.0, 1319.0, 1760.0]
    parts = [tone(lambda t, f=f: f * (1 + 0.6 * t), 0.06, ((1, 1.0), (3, 0.12)), attack=0.002, release=0.02) for f in notes]
    shimmer = tone(lambda t: 2637.0, 0.22, ((1, 0.7), (2, 0.1)), attack=0.002, release=0.08, decay=0.07)
    return concat(*parts, shimmer, gap=0.008)


def shield() -> list[float]:
    rnd = Noise(23)
    burst = [rnd.next() * env(i / RATE, 0.05, attack=0.0005, release=0.02, decay=0.012) * 0.8 for i in range(int(0.05 * RATE))]
    ring = tone(lambda t: 2300 - 900 * t, 0.3, ((1, 1.0), (2.76, 0.35), (5.4, 0.15)), attack=0.001, release=0.06, decay=0.09)
    return mix(burst, ring)


def ignite() -> list[float]:
    # whoosh: noise through a lowpass that opens up, over a rising roar
    rnd = Noise(41)
    dur = 0.55
    out = []
    low = 0.0
    for i in range(int(dur * RATE)):
        t = i / RATE
        cutoff = 300 + 5200 * min(1.0, t / 0.22)
        k = 1 - math.exp(-2 * math.pi * cutoff / RATE)
        low += k * (rnd.next() - low)
        out.append(low * env(t, dur, attack=0.06, release=0.25, decay=0.35) * 1.6)
    roar = tone(lambda t: 90 + 260 * min(1.0, t / 0.3), dur, ((1, 0.5), (2, 0.3), (3, 0.15)), attack=0.05, release=0.25, decay=0.3)
    return mix(out, roar)


def burn() -> list[float]:
    # crackle: a few short, bright noise pops
    rnd = Noise(57)
    out: list[float] = []
    for start, amp in ((0.0, 1.0), (0.035, 0.7), (0.07, 0.85), (0.11, 0.5)):
        n0 = int(start * RATE)
        out += [0.0] * max(0, n0 - len(out))
        pop = [rnd.next() * env(i / RATE, 0.03, attack=0.0004, release=0.01, decay=0.006) * amp for i in range(int(0.03 * RATE))]
        for i, v in enumerate(pop):
            if n0 + i < len(out):
                out[n0 + i] += v
            else:
                out.append(v)
    hiss = tone(lambda t: 1800 - 1200 * t, 0.16, ((1, 0.25), (2.3, 0.12)), attack=0.001, release=0.05, decay=0.05)
    return mix(out, hiss)


def round_start() -> list[float]:
    return tone(lambda t: 880, 0.12, ((1, 1.0), (2, 0.12)), attack=0.004, release=0.05, decay=0.09)


def tally_tick(step: int) -> list[float]:
    # one digit landing in the circle: a short blip that climbs a little with every digit
    f = 660.0 * (2 ** (step * 3 / 12))
    return tone(lambda t: f, 0.07, ((1, 1.0), (2, 0.2)), attack=0.002, release=0.03, decay=0.03)


def tally_done() -> list[float]:
    # the number is in: a soft two-note "ding-dong" chord
    a = tone(lambda t: 784.0, 0.32, ((1, 0.6), (2, 0.15)), attack=0.003, release=0.12, decay=0.18)
    b = tone(lambda t: 1046.5, 0.32, ((1, 0.5), (2, 0.1)), attack=0.003, release=0.12, decay=0.18)
    return mix(a, [0.0] * int(0.04 * RATE) + b)


def crown() -> list[float]:
    # the crown lands: a quick rising fanfare with a shimmer on top
    notes = [659.25, 830.61, 987.77]
    parts = [tone(lambda t, f=f: f, 0.08, ((1, 1.0), (2, 0.3), (3, 0.12)), attack=0.003, release=0.02) for f in notes]
    last = tone(lambda t: 1318.5, 0.5, ((1, 1.0), (2, 0.25), (4, 0.08)), attack=0.003, release=0.2, decay=0.35)
    shimmer = tone(lambda t: 2637.0 + 40 * math.sin(t * 60), 0.5, ((1, 0.25),), attack=0.05, release=0.25, decay=0.3)
    head = concat(*parts, gap=0.01)
    return concat(head, mix(last, shimmer))


def letter_shot() -> list[float]:
    # a letter fired into the circle: a falling "pew" then a little thunk
    pew = tone(lambda t: 1400 - 900 * min(1.0, t / 0.06), 0.07, ((1, 0.8), (2, 0.15)), attack=0.001, release=0.02)
    thunk = tone(lambda t: 220, 0.05, ((1, 0.8), (3, 0.2)), attack=0.001, release=0.02, decay=0.02)
    return concat(pew, thunk)


def initials_done() -> list[float]:
    # name saved: a bright little arpeggio
    notes = [523.25, 659.25, 783.99, 1046.5, 1318.5]
    parts = [tone(lambda t, f=f: f, 0.07, ((1, 1.0), (2, 0.2)), attack=0.002, release=0.02) for f in notes[:-1]]
    last = tone(lambda t: notes[-1], 0.3, ((1, 1.0), (2, 0.2)), attack=0.002, release=0.12, decay=0.2)
    return concat(*parts, last, gap=0.008)


def vote_tick() -> list[float]:
    # the cursor hops to the next card: a tiny wooden tick
    return tone(lambda t: 1250.0, 0.03, ((1, 0.7), (3, 0.2)), attack=0.001, release=0.015, decay=0.012)


def vote_cast() -> list[float]:
    # a vote goes in: a firm two-step "ka-chunk"
    a = tone(lambda t: 520.0, 0.06, ((1, 0.8), (2, 0.25)), attack=0.001, release=0.02, decay=0.04)
    b = tone(lambda t: 780.0, 0.1, ((1, 0.8), (2, 0.2)), attack=0.001, release=0.04, decay=0.06)
    return concat(a, b, gap=0.01)


def wheel_tick() -> list[float]:
    # a slice passes the needle: a dry click
    rnd = Noise(73)
    click = [rnd.next() * env(i / RATE, 0.012, attack=0.0003, release=0.006, decay=0.003) for i in range(int(0.012 * RATE))]
    body = tone(lambda t: 1800.0, 0.012, ((1, 0.4),), attack=0.0005, release=0.006, decay=0.004)
    return mix(click, body)


def wheel_stop() -> list[float]:
    # the needle sticks in the winning slice: thunk plus a bright ring
    thunk = tone(lambda t: 140 - 60 * min(1.0, t / 0.08), 0.12, ((1, 1.0), (2, 0.3)), attack=0.001, release=0.05, decay=0.05)
    ring = tone(lambda t: 1568.0, 0.45, ((1, 0.5), (2, 0.15)), attack=0.002, release=0.2, decay=0.25)
    return mix(thunk, ring)


def mode_intro() -> list[float]:
    # the chosen mode's card: a rising swell into a chord
    swell = tone(lambda t: 330 + 330 * min(1.0, t / 0.35), 0.35, ((1, 0.5), (2, 0.2)), attack=0.08, release=0.05)
    chord = mix(*[tone(lambda t, f=f: f, 0.5, ((1, 0.35), (2, 0.1)), attack=0.004, release=0.25, decay=0.35) for f in (659.25, 830.61, 987.77)])
    return concat(swell, chord)


# --- 1.2 -----------------------------------------------------------------------------------------


def noise_burst(seed: int, dur: float, amp: float = 1.0, **env_args) -> list[float]:
    rnd = Noise(seed)
    return [rnd.next() * env(i / RATE, dur, **env_args) * amp for i in range(int(dur * RATE))]


def at(offset: float, part: list[float]) -> list[float]:
    return [0.0] * int(offset * RATE) + part


def filtered_noise(seed: int, dur: float, cutoff_at, amp: float = 1.0, **env_args) -> list[float]:
    """Noise through a one-pole lowpass whose cutoff follows cutoff_at(t)."""
    rnd = Noise(seed)
    out, low = [], 0.0
    for i in range(int(dur * RATE)):
        t = i / RATE
        k = 1 - math.exp(-2 * math.pi * cutoff_at(t) / RATE)
        low += k * (rnd.next() - low)
        out.append(low * env(t, dur, **env_args) * amp)
    return out


def needle_step(step: int) -> list[float]:
    # the needle tick, climbing a major pentatonic with the combo (step 5 is the burning top)
    semis = (0, 2, 4, 7, 9, 12)[step]
    f0 = 1100.0 * (2 ** (semis / 12))
    body = tone(lambda t: f0 - 2 * f0 * t, 0.09, ((1, 1.0), (2, 0.25)), attack=0.001, release=0.01, decay=0.024)
    click = noise_burst(7 + step, 0.012, 0.6, attack=0.0005, release=0.004, decay=0.003)
    return mix(body, click)


def close_call() -> list[float]:
    # a zing: a fast sweep up with a little vibrato and a shimmering tail
    zing = tone(lambda t: 1700 + 2200 * min(1.0, t / 0.1) + 60 * math.sin(t * 90), 0.26, ((1, 1.0), (2, 0.2)), attack=0.002, release=0.12, decay=0.12)
    air = filtered_noise(91, 0.14, lambda t: 6000.0, 0.25, attack=0.004, release=0.08)
    return mix(zing, air)


def shatter() -> list[float]:
    # glass: a bright noise crack, then a scatter of little inharmonic pings
    crack = noise_burst(101, 0.06, 1.0, attack=0.0003, release=0.03, decay=0.012)
    pings = []
    for i, (start, f, amp) in enumerate(((0.01, 3150.0, 0.5), (0.04, 4420.0, 0.4), (0.07, 2630.0, 0.45), (0.11, 5280.0, 0.3),
                                         (0.15, 3870.0, 0.3), (0.2, 4890.0, 0.2))):
        pings.append(at(start, tone(lambda t, f=f: f * (1 - 0.04 * t), 0.18, ((1, amp), (2.41, amp * 0.4)), attack=0.0005, release=0.06, decay=0.05)))
    return mix(crack, *pings)


def fire_whoosh() -> list[float]:
    # a short whoosh: noise whose lowpass opens and closes
    return filtered_noise(113, 0.22, lambda t: 500 + 4500 * math.sin(math.pi * min(1.0, t / 0.22)), 1.4, attack=0.02, release=0.09)


def ghost_woo(dur: float = 0.45) -> list[float]:
    # "woo": two soft detuned sines bending up and back down, with a wobble
    bend = lambda t: 480 + 220 * math.sin(math.pi * min(1.0, t / dur)) + 12 * math.sin(t * 38)
    a = tone(bend, dur, ((1, 0.8), (2, 0.08)), attack=0.06, release=dur * 0.4)
    b = tone(lambda t: bend(t) * 1.007, dur, ((1, 0.6),), attack=0.06, release=dur * 0.4)
    return mix(a, b)


def ring_shield() -> list[float]:
    ping = tone(lambda t: 1760 + 500 * min(1.0, t / 0.05), 0.32, ((1, 1.0), (2.76, 0.3), (5.4, 0.12)), attack=0.001, release=0.08, decay=0.1)
    return mix(noise_burst(131, 0.03, 0.4, attack=0.0005, release=0.015, decay=0.008), ping)


def ring_skip() -> list[float]:
    a = tone(lambda t: 880.0, 0.06, ((1, 1.0), (3, 0.15)), attack=0.002, release=0.02)
    b = tone(lambda t: 1320.0, 0.12, ((1, 1.0), (3, 0.15)), attack=0.002, release=0.05, decay=0.08)
    return concat(a, b, gap=0.02)


def ring_slim() -> list[float]:
    return tone(lambda t: 2200 - 900 * min(1.0, t / 0.2), 0.26, ((1, 1.0),), attack=0.004, release=0.08, decay=0.15)


def ring_mend() -> list[float]:
    notes = (523.25, 659.25, 783.99)
    parts = [at(0.06 * i, tone(lambda t, f=f: f, 0.4 - 0.06 * i, ((1, 0.7), (2, 0.12)), attack=0.01, release=0.15, decay=0.25))
             for i, f in enumerate(notes)]
    return mix(*parts)


def ring_heat() -> list[float]:
    rise = tone(lambda t: 300 + 900 * min(1.0, t / 0.25), 0.3, ((1, 0.6), (2, 0.3), (3, 0.15)), attack=0.02, release=0.1)
    return mix(rise, [s * 0.8 for s in burn()])


def ring_purge() -> list[float]:
    sweep = filtered_noise(149, 0.3, lambda t: 5000 - 4500 * min(1.0, t / 0.3), 1.2, attack=0.005, release=0.1)
    thump = tone(lambda t: 120 - 50 * min(1.0, t / 0.12), 0.16, ((1, 1.0), (2, 0.2)), attack=0.001, release=0.06, decay=0.06)
    return mix(sweep, thump)


def ring_swift() -> list[float]:
    up = lambda: tone(lambda t: 600 + 1800 * min(1.0, t / 0.07), 0.08, ((1, 0.9), (2, 0.15)), attack=0.002, release=0.02)
    return concat(up(), up(), gap=0.02)


def ring_gold() -> list[float]:
    bell = lambda f, d: tone(lambda t: f, d, ((1, 1.0), (2.0, 0.3), (3.01, 0.15), (4.2, 0.08)), attack=0.001, release=0.1, decay=d * 0.5)
    sparkle = tone(lambda t: 3520 + 200 * math.sin(t * 70), 0.35, ((1, 0.18),), attack=0.03, release=0.2, decay=0.2)
    return mix(bell(1975.5, 0.4), at(0.07, bell(2637.0, 0.45)), at(0.05, sparkle))


def ring_ghost() -> list[float]:
    return ghost_woo(0.3)


def count_tone(f: float) -> list[float]:
    return tone(lambda t: f, 0.14, ((1, 1.0), (2, 0.2), (3, 0.06)), attack=0.003, release=0.05, decay=0.1)


def count_go() -> list[float]:
    chord = [tone(lambda t, f=f: f, 0.42, ((1, 0.6), (2, 0.18), (3, 0.06)), attack=0.003, release=0.18, decay=0.3) for f in (1046.5, 1318.5, 1568.0)]
    return mix(*chord)


def achievement() -> list[float]:
    notes = (783.99, 1046.5, 1318.5, 1568.0)
    parts = [at(0.065 * i, tone(lambda t, f=f: f, 0.5 - 0.06 * i, ((1, 0.8), (2, 0.2), (3, 0.05)), attack=0.002, release=0.2, decay=0.25))
             for i, f in enumerate(notes)]
    sparkle = at(0.2, tone(lambda t: 4186.0 + 150 * math.sin(t * 80), 0.4, ((1, 0.15),), attack=0.02, release=0.25, decay=0.2))
    return mix(*parts, sparkle)


def drumroll() -> list[float]:
    # sudden death: a snare roll that speeds up and swells, then a crash
    out: list[float] = []
    t, i = 0.0, 0
    while t < 1.0:
        hit = noise_burst(161 + i, 0.05, 0.25 + 0.6 * t, attack=0.0005, release=0.02, decay=0.014)
        body = tone(lambda u: 200.0, 0.04, ((1, 0.25 + 0.4 * t),), attack=0.0005, release=0.02, decay=0.012)
        out = mix(out, at(t, mix(hit, body)))
        t += 0.07 - 0.045 * t
        i += 1
    crash = at(1.0, filtered_noise(199, 0.6, lambda u: 7000.0, 1.0, attack=0.001, release=0.3, decay=0.25))
    boom = at(1.0, tone(lambda u: 70 - 25 * min(1.0, u / 0.2), 0.35, ((1, 1.0), (2, 0.25)), attack=0.001, release=0.15, decay=0.15))
    return mix(out, crash, boom)


def winner_sting() -> list[float]:
    # game over, someone won: two stabs and a held major chord over a low root
    stab = lambda fs, d: mix(*[tone(lambda t, f=f: f, d, ((1, 0.5), (2, 0.2), (3, 0.1)), attack=0.003, release=0.04) for f in fs])
    s1 = stab((392.0, 493.88, 587.33), 0.12)
    s2 = stab((440.0, 554.37, 659.25), 0.12)
    hold = mix(*[tone(lambda t, f=f: f * (1 + 0.003 * math.sin(t * 30)), 0.9, ((1, 0.5), (2, 0.2), (3, 0.08)), attack=0.004, release=0.4, decay=0.7)
                 for f in (523.25, 659.25, 783.99, 1046.5)])
    root = tone(lambda t: 130.81, 0.9, ((1, 0.8), (2, 0.3)), attack=0.004, release=0.4, decay=0.6)
    return concat(s1, s2, mix(hold, root), gap=0.04)


def rank_up() -> list[float]:
    a = tone(lambda t: 988.0, 0.06, ((1, 1.0), (3, 0.3), (5, 0.12)), attack=0.001, release=0.02)
    b = tone(lambda t: 1480.0, 0.14, ((1, 1.0), (3, 0.3), (5, 0.12)), attack=0.001, release=0.06, decay=0.08)
    return concat(a, b, gap=0.01)


def rank_down() -> list[float]:
    a = tone(lambda t: 740.0, 0.07, ((1, 1.0), (2, 0.3)), attack=0.002, release=0.02)
    b = tone(lambda t: 494.0 - 60 * t, 0.16, ((1, 1.0), (2, 0.3)), attack=0.002, release=0.07, decay=0.1)
    return concat(a, b, gap=0.01)


def spindle_sting() -> list[float]:
    # SPINDLE: a riser into a wide detuned chord with a sub drop and sparkle
    riser = mix(tone(lambda t: 220 + 1100 * (t / 0.32) ** 2, 0.32, ((1, 0.5), (2, 0.25), (3, 0.12)), attack=0.05, release=0.02),
                filtered_noise(211, 0.32, lambda t: 800 + 7000 * (t / 0.32), 0.5, attack=0.1, release=0.02))
    chord = []
    for f in (440.0, 554.37, 659.25, 880.0):
        for det in (0.996, 1.004):
            chord.append(tone(lambda t, f=f * det: f, 0.85, ((1, 0.32), (2, 0.16), (3, 0.1), (4, 0.06)), attack=0.004, release=0.4, decay=0.55))
    sub = tone(lambda t: 90 - 45 * min(1.0, t / 0.3), 0.5, ((1, 1.0),), attack=0.002, release=0.2, decay=0.25)
    sparkle = tone(lambda t: 3520 + 400 * math.sin(t * 50), 0.7, ((1, 0.12), (1.5, 0.08)), attack=0.03, release=0.35, decay=0.35)
    return concat(riser, mix(*chord, sub, sparkle))


def spindle_end() -> list[float]:
    fall = tone(lambda t: 1320 - 900 * min(1.0, t / 0.4), 0.45, ((1, 0.6), (2, 0.25), (3, 0.1)), attack=0.004, release=0.2, decay=0.25)
    air = filtered_noise(223, 0.4, lambda t: 6000 - 5000 * min(1.0, t / 0.4), 0.35, attack=0.01, release=0.2)
    return mix(fall, air)


def ring_magnet() -> list[float]:
    # a magnetic hum pulled into a click
    hum = tone(lambda t: 220 + 30 * math.sin(t * 60), 0.22, ((1, 0.6), (2, 0.35), (3, 0.2)), attack=0.03, release=0.04)
    click = at(0.2, mix(noise_burst(233, 0.02, 0.7, attack=0.0003, release=0.01, decay=0.004),
                        tone(lambda t: 1760.0, 0.12, ((1, 0.6), (2, 0.2)), attack=0.001, release=0.05, decay=0.05)))
    return mix(hum, click)


def ring_twin() -> list[float]:
    # the same note twice, an octave apart, one on each side of a beat
    a = tone(lambda t: 1046.5, 0.14, ((1, 0.9), (2, 0.2)), attack=0.002, release=0.06, decay=0.08)
    b = tone(lambda t: 2093.0, 0.18, ((1, 0.8), (2, 0.15)), attack=0.002, release=0.08, decay=0.1)
    return mix(a, at(0.09, b))


def boss_round() -> list[float]:
    # a boss round: two low hits and a dark brass-like swell
    hit = lambda: mix(tone(lambda t: 65 - 20 * min(1.0, t / 0.2), 0.3, ((1, 1.0), (2, 0.3)), attack=0.001, release=0.12, decay=0.15),
                      noise_burst(241, 0.08, 0.5, attack=0.0005, release=0.04, decay=0.02))
    swell = mix(*[tone(lambda t, f=f: f * (1 + 0.004 * math.sin(t * 25)), 0.9, ((1, 0.4), (2, 0.25), (3, 0.15), (4, 0.08)), attack=0.25, release=0.3)
                  for f in (110.0, 130.81, 164.81)])
    return mix(hit(), at(0.32, hit()), at(0.5, swell))


# 1.2.1
def achievement_flip() -> list[float]:
    # the medal turning over: an airy rising sweep with a flutter of ticks, then a bright ting
    sweep = filtered_noise(251, 0.3, lambda t: 1200 + 6000 * (t / 0.3), 0.45, attack=0.04, release=0.08)
    ticks = mix(*[at(0.035 * i, tone(lambda t, f=1800 + 220 * i: f, 0.025, ((1, 0.35),), attack=0.001, release=0.015)) for i in range(7)])
    ting = at(0.26, tone(lambda t: 2637.0, 0.3, ((1, 0.7), (2.76, 0.18)), attack=0.001, release=0.15, decay=0.1))
    return mix(sweep, ticks, ting)


def achievement_land() -> list[float]:
    # the medal dropping into the trophy counter: a soft thump and two rising chimes
    thump = mix(tone(lambda t: 140 - 60 * min(1.0, t / 0.12), 0.16, ((1, 1.0), (2, 0.2)), attack=0.001, release=0.06, decay=0.06),
                noise_burst(257, 0.03, 0.35, attack=0.0005, release=0.015, decay=0.008))
    chime = lambda f, d: tone(lambda t: f, d, ((1, 0.7), (2, 0.2), (3, 0.06)), attack=0.002, release=0.12, decay=0.14)
    return mix(thump, at(0.03, chime(1318.5, 0.22)), at(0.1, chime(1975.5, 0.32)))


def theme_switch() -> list[float]:
    # a paint wipe: a soft swish under a quick upward glide
    swish = filtered_noise(263, 0.24, lambda t: 500 + 4000 * math.sin(math.pi * t / 0.24), 0.5, attack=0.03, release=0.08)
    glide = tone(lambda t: 660 * 2 ** (t / 0.2), 0.2, ((1, 0.5), (2, 0.12)), attack=0.01, release=0.08)
    return mix(swish, at(0.03, glide))


def menu_back() -> list[float]:
    # the select blip turned around: high then low
    a = tone(lambda t: 1050, 0.04, ((1, 1.0),), attack=0.001, release=0.01)
    b = tone(lambda t: 700, 0.06, ((1, 1.0),), attack=0.001, release=0.025)
    return concat(a, b, gap=0.01)


def pause_open() -> list[float]:
    # the pause menu slides in: a soft falling two-note chime over a short airy swish
    a = tone(lambda t: 880.0, 0.12, ((1, 0.8), (2, 0.15)), attack=0.004, release=0.05, decay=0.09)
    b = tone(lambda t: 659.25, 0.22, ((1, 0.8), (2, 0.15)), attack=0.004, release=0.1, decay=0.14)
    swish = filtered_noise(331, 0.16, lambda t: 5000 - 22000 * t, 0.25, attack=0.02, release=0.08)
    return mix(a, at(0.07, b), swish)


def pause_close() -> list[float]:
    # back to the game: the same two notes rising
    a = tone(lambda t: 659.25, 0.1, ((1, 0.8), (2, 0.15)), attack=0.004, release=0.04, decay=0.08)
    b = tone(lambda t: 987.77, 0.2, ((1, 0.8), (2, 0.15)), attack=0.004, release=0.09, decay=0.12)
    swish = filtered_noise(337, 0.14, lambda t: 1500 + 24000 * t, 0.22, attack=0.03, release=0.06)
    return mix(a, at(0.06, b), swish)


def jingle(seed: int, base: float) -> list[float]:
    # one shake of sleigh bells: a few inharmonic high partials over a short metallic hiss
    bells = [tone(lambda t, f=base * r: f, 0.16, ((1, 0.5), (2.76, 0.2), (5.4, 0.08)), attack=0.0008, release=0.06, decay=0.045)
             for r in (1.0, 1.19, 1.47)]
    hiss = filtered_noise(seed, 0.06, lambda t: 9000.0, 0.3, attack=0.0005, release=0.03)
    return mix(*bells, hiss)


def ring_present() -> list[float]:
    # Christmas: a present ring opens: a paper rustle, a bell shake and a rising two-note chime
    rustle = filtered_noise(347, 0.16, lambda t: 2500 + 3000 * math.sin(t * 90), 0.45, attack=0.01, release=0.05)
    chime = lambda f, d: tone(lambda t: f, d, ((1, 0.7), (2, 0.2), (3, 0.08)), attack=0.002, release=0.12, decay=0.15)
    return mix(rustle, at(0.1, jingle(349, 2350.0)), at(0.12, chime(1046.5, 0.25)), at(0.2, chime(1568.0, 0.35)))


def sleigh() -> list[float]:
    # Christmas: sleigh bells passing by, swelling in and fading out
    shakes = []
    for i in range(12):
        when = 0.075 * i
        level = math.sin(math.pi * (i + 0.5) / 12)
        shakes.append(at(when, [v * level for v in jingle(353 + i, 2200.0 + 90 * (i % 3))]))
    return mix(*shakes)


def room_join() -> list[float]:
    # someone sits down in the room: three quick rising notes, bright and friendly
    a = tone(lambda t: 587.33, 0.09, ((1, 0.8), (2, 0.2)), attack=0.003, release=0.04, decay=0.07)
    b = tone(lambda t: 739.99, 0.09, ((1, 0.8), (2, 0.2)), attack=0.003, release=0.04, decay=0.07)
    c = tone(lambda t: 880.0, 0.2, ((1, 0.8), (2, 0.2), (3, 0.06)), attack=0.003, release=0.1, decay=0.13)
    return mix(a, at(0.07, b), at(0.14, c))


def room_leave() -> list[float]:
    # someone gets up: two soft falling notes, a little hollow
    a = tone(lambda t: 698.46, 0.12, ((1, 0.7), (3, 0.1)), attack=0.004, release=0.05, decay=0.09)
    b = tone(lambda t: 523.25 - 40.0 * t, 0.26, ((1, 0.7), (3, 0.1)), attack=0.004, release=0.12, decay=0.16)
    return mix(a, at(0.09, b))


def emote() -> list[float]:
    # an emote pops up over a lane: a short bubbly blip with a tiny upward bend
    blip = tone(lambda t: 1046.5 + 2600.0 * t, 0.07, ((1, 0.75), (2, 0.18)), attack=0.002, release=0.03, decay=0.05)
    pop = tone(lambda t: 1568.0, 0.1, ((1, 0.5),), attack=0.002, release=0.05, decay=0.06)
    return mix(blip, at(0.05, pop))


RECIPES = {
    "needle_hit": needle_hit,
    "fail": fail,
    "clear": clear,
    "coin": coin,
    "join": join,
    "menu_move": menu_move,
    "menu_select": menu_select,
    "winner": winner,
    "round_start": round_start,
    "powerup": powerup,
    "shield": shield,
    "ignite": ignite,
    "burn": burn,
    "tally_tick_1": lambda: tally_tick(0),
    "tally_tick_2": lambda: tally_tick(1),
    "tally_tick_3": lambda: tally_tick(2),
    "tally_tick_4": lambda: tally_tick(3),
    "tally_done": tally_done,
    "crown": crown,
    "letter_shot": letter_shot,
    "initials_done": initials_done,
    "vote_tick": vote_tick,
    "vote_cast": vote_cast,
    "wheel_tick": wheel_tick,
    "wheel_stop": wheel_stop,
    "mode_intro": mode_intro,
    # 1.2
    **{f"needle_{k + 1}": (lambda k=k: needle_step(k)) for k in range(6)},
    "close_call": close_call,
    "shatter": shatter,
    "fire_whoosh": fire_whoosh,
    "ghost_woo": ghost_woo,
    "ring_shield": ring_shield,
    "ring_skip": ring_skip,
    "ring_slim": ring_slim,
    "ring_mend": ring_mend,
    "ring_heat": ring_heat,
    "ring_purge": ring_purge,
    "ring_swift": ring_swift,
    "ring_gold": ring_gold,
    "ring_ghost": ring_ghost,
    "count_3": lambda: count_tone(523.25),
    "count_2": lambda: count_tone(587.33),
    "count_1": lambda: count_tone(659.25),
    "count_go": count_go,
    "achievement": achievement,
    "achievement_flip": achievement_flip,
    "achievement_land": achievement_land,
    "theme_switch": theme_switch,
    "menu_back": menu_back,
    "drumroll": drumroll,
    "winner_sting": winner_sting,
    "rank_up": rank_up,
    "rank_down": rank_down,
    "spindle": spindle_sting,
    "spindle_end": spindle_end,
    "ring_magnet": ring_magnet,
    "ring_twin": ring_twin,
    "boss_round": boss_round,
    # 1.2.1
    "pause_open": pause_open,
    "pause_close": pause_close,
    "ring_present": ring_present,
    "sleigh": sleigh,
    "room_join": room_join,
    "room_leave": room_leave,
    "emote": emote,
}


def render(samples: list[float]) -> bytes:
    peak = max((abs(s) for s in samples), default=0.0) or 1.0
    gain = PEAK / peak
    frames = bytearray()
    for s in samples:
        v = int(round(max(-1.0, min(1.0, s * gain)) * 32767))
        frames += v.to_bytes(2, "little", signed=True)
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(bytes(frames))
    return buf.getvalue()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=Path, default=Path(__file__).resolve().parent.parent / "data" / "audio")
    parser.add_argument("--check", action="store_true", help="verify committed files instead of writing")
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    mismatches = 0
    for name, recipe in RECIPES.items():
        data = render(recipe())
        path = args.out / f"{name}.wav"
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
