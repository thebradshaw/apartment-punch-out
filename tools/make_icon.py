"""Draws the program icon (original pixel art: a pepperoni pizza slice with a pair of boxing gloves
hung over its crust by the laces) and writes assets/icon.png, assets/icon.ico and src/app/icon_data.h.
Needs Pillow and numpy. Run with: python3 tools/make_icon.py

Every shape is an outline on a 128x128 grid. Each one is puffed up into a rounded surface, lit from
the upper left, and coloured from a short list of flat tones, separately for each icon size."""
import math
import os
import sys

import numpy as np
from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
S = 8  # Outlines are drawn this much larger, then reduced to pixels.
LIGHT = np.array([-0.50, -0.62, 0.60]) / np.linalg.norm([-0.50, -0.62, 0.60])

INK = (38, 10, 18)
# Tones from deep shadow to highlight.
RED = [(92, 8, 26), (134, 12, 32), (176, 20, 36), (212, 30, 42), (236, 56, 56), (250, 104, 94), (255, 170, 156)]
CUFF = [(74, 6, 24), (112, 10, 30), (150, 16, 34), (184, 24, 38), (210, 40, 46), (232, 80, 74), (250, 134, 120)]
CRUST = [(116, 56, 20), (150, 80, 28), (184, 108, 40), (212, 138, 56), (232, 168, 80), (246, 198, 116), (255, 226, 160)]
CHEESE = [(206, 122, 24), (228, 150, 32), (244, 178, 42), (253, 200, 58), (255, 214, 84), (255, 228, 122), (255, 242, 172)]
MEAT = [(92, 22, 16), (122, 32, 20), (152, 44, 26), (180, 60, 34), (202, 82, 48), (224, 116, 74), (242, 158, 112)]
LEAF = [(22, 62, 28), (30, 84, 34), (44, 110, 42), (62, 136, 50), (92, 162, 62), (134, 190, 86), (176, 216, 122)]
LACE = [(120, 96, 88), (158, 132, 116), (196, 172, 150), (226, 208, 184), (244, 232, 212), (252, 246, 234), (255, 255, 250)]
STEPS = (0.10, 0.30, 0.50, 0.72, 0.88, 0.965)


def spline(pts, closed=True, steps=10):
    """A smooth curve through the points."""
    n, out = len(pts), []
    for i in range(n if closed else n - 1):
        p = [pts[(i + k) % n] if closed else pts[min(max(i + k, 0), n - 1)] for k in (-1, 0, 1, 2)]
        for s in range(steps):
            t = s / steps
            out.append(tuple(0.5 * (2 * b + (c - a) * t + (2 * a - 5 * b + 4 * c - d) * t * t +
                                    (3 * b - a - 3 * c + d) * t ** 3) for a, b, c, d in zip(*p)))
    return out if closed else out + [pts[-1]]


def grow(mask):
    g = mask.copy()
    g[1:] |= mask[:-1]
    g[:-1] |= mask[1:]
    g[:, 1:] |= mask[:, :-1]
    g[:, :-1] |= mask[:, 1:]
    return g


class Canvas:
    def __init__(self, n):
        self.n, self.k = n, n / 128
        self.rgb = np.zeros((n, n, 3), np.uint8)
        self.on = np.zeros((n, n), bool)

    def _mask(self, draw):
        img = Image.new("L", (self.n * S, self.n * S), 0)
        draw(ImageDraw.Draw(img), self.k * S)
        return np.asarray(img.resize((self.n, self.n), Image.BOX)) > 118

    def area(self, pts):
        return self._mask(lambda d, k: d.polygon([(x * k, y * k) for x, y in pts], fill=255))

    def line(self, pts, width):
        def draw(d, k):
            r = max(width * k, S * 1.02) / 2  # never thinner than one pixel
            p = [(x * k, y * k) for x, y in pts]
            d.line(p, fill=255, width=round(2 * r))
            for x, y in p:
                d.ellipse([x - r, y - r, x + r, y + r], fill=255)
        return self._mask(draw)

    def flat(self, mask, color, clip=None):
        if clip is not None:
            mask = mask & clip
        self.rgb[mask] = color
        self.on |= mask

    def puff(self, mask, tones, clip=None, round_=1.0, bias=0.0, edge=None, bumps=None):
        """Paints mask as a rounded, lit surface. edge: colour of a line drawn around it."""
        u = np.zeros((self.n + 2, self.n + 2))
        inside = np.pad(mask, 1)
        for _ in range(int(500 * self.k * self.k) + 60):
            u = np.where(inside, (np.roll(u, 1, 0) + np.roll(u, -1, 0) + np.roll(u, 1, 1) + np.roll(u, -1, 1) + 1) / 4, 0)
        h = np.sqrt(u) * 1.7 * round_
        if bumps is not None:
            h = h + np.pad(bumps, 1) * self.k
        gy, gx = np.gradient(h)
        gx, gy = gx[1:-1, 1:-1], gy[1:-1, 1:-1]
        lit = (-gx * LIGHT[0] - gy * LIGHT[1] + LIGHT[2]) / np.sqrt(gx ** 2 + gy ** 2 + 1) + bias
        tone = np.digitize(lit, STEPS)
        if edge is not None:
            ring = grow(mask) & ~mask
            if clip is not None:
                ring &= clip
            self.flat(ring, edge)
        if clip is not None:
            mask = mask & clip
        self.rgb[mask] = np.array(tones, np.uint8)[tone][mask]
        self.on |= mask

    def darken(self, mask, amount=0.72):
        m = mask & self.on
        self.rgb[m] = (self.rgb[m] * np.array([amount, amount * 0.9, amount])).astype(np.uint8)

    def over(self, other):
        """Puts another canvas on top, with the dark outline around it and its shadow below it."""
        shadow = np.zeros_like(other.on)
        d = max(1, round(3 * self.k))
        shadow[d:, d:] = other.on[:-d, :-d]
        self.darken(shadow)
        ring = grow(other.on) & ~other.on
        self.flat(ring, INK)
        self.rgb[other.on] = other.rgb[other.on]
        self.on |= other.on


def oval(cx, cy, rx, ry, turn=0.0, wobble=0.0):
    out = []
    for i in range(40):
        a = i / 40 * math.tau
        r = 1 + wobble * math.sin(3 * a + cx)
        x, y = rx * r * math.cos(a), ry * r * math.sin(a)
        out.append((cx + x * math.cos(turn) - y * math.sin(turn), cy + x * math.sin(turn) + y * math.cos(turn)))
    return out


def pizza(n):
    c = Canvas(n)
    full, mid = n >= 96, n >= 48
    edge = spline([(9, 33), (30, 22), (56, 16), (82, 15), (106, 20)], closed=False)
    drips = [(11, 40), (15, 58), (16, 71), (20, 74), (23, 68), (25, 76), (28, 92), (32, 95), (35, 90),
             (38, 104), (43, 119), (48, 120), (54, 108)]
    body = c.area(edge + [(100, 40), (76, 78), (60, 100)] + spline(drips, closed=False)[::-1])
    yy, xx = np.mgrid[0:n, 0:n] / c.k
    bumps = 0.9 * np.sin(xx * 0.33 + 1.1 * np.sin(yy * 0.21)) * np.sin(yy * 0.29 + 0.8) if mid else None
    c.puff(body, CHEESE, round_=0.55, bias=0.12, bumps=bumps)
    # Sauce peeking out below the crust.
    c.flat(c.line([(x + 1, y + 10) for x, y in edge], 5), (222, 128, 30), body)
    if mid:
        c.flat(c.line([(x + 1, y + 8.5) for x, y in edge], 3), (178, 48, 24), body)
    # Toasted cheese spots.
    if full:
        for x, y, r in ((22, 62, 2.2), (47, 57, 2.6), (56, 44, 2), (37, 88, 2), (50, 104, 1.8), (17, 46, 1.6)):
            c.flat(c.area(oval(x, y, r * 1.4, r, 0.5)), CHEESE[1], body)
            c.flat(c.area(oval(x + 0.6, y + 0.4, r * 0.7, r * 0.5, 0.5)), CHEESE[0], body)
    # Pepperoni with a raised rim, spots of fat and an oily shine.
    slices = ((33, 49, 11), (41, 78, 10), (64, 37, 9.5), (45, 108, 5)) if mid else ((34, 54, 13), (43, 88, 11))
    for x, y, r in slices:
        c.darken(c.area(oval(x + 1.5, y + 2, r + 0.6, r + 0.4)) & body, 0.84)
        c.puff(c.area(oval(x, y, r, r * 0.94, 0, 0.03)), MEAT, body, edge=MEAT[0] if mid else None)
        if full:
            c.puff(c.area(oval(x + 0.3, y + 0.4, r - 2.6, r - 2.9, 0, 0.04)), MEAT[1:6] + [MEAT[5]] * 2, body, round_=-0.35)
            for i in range(5 if r > 6 else 2):
                a = i * 2.4 + x
                px, py = x + r * 0.45 * math.cos(a), y + r * 0.42 * math.sin(a)
                c.flat(c.area(oval(px, py, 1.1, 0.9)), MEAT[5] if i % 2 else MEAT[1], body)
        if mid:
            c.flat(c.line([(x - r * 0.55, y - r * 0.42), (x - r * 0.2, y - r * 0.66)], 1.5), (255, 196, 150), body)
    # Basil and an olive ring.
    if mid:
        for x, y, t in ((50, 64, -0.6), (24, 67, 0.9), (77, 45, 0.3)):
            leaf = c.area(oval(x, y, 5.6, 2.9, t))
            c.puff(leaf, LEAF, body, edge=LEAF[0])
            dx, dy = 4 * math.cos(t), 4 * math.sin(t)
            if full:
                c.flat(c.line([(x - dx, y - dy), (x + dx, y + dy)], 0.8), LEAF[5], leaf & body)
    if full:
        x, y = 48, 36
        c.puff(c.area(oval(x, y, 4.4, 4.0)), [(20, 16, 26), (30, 24, 36), (44, 36, 50), (62, 52, 68), (92, 82, 98)] +
               [(150, 140, 156)] * 2, body)
        c.flat(c.area(oval(x + 0.2, y + 0.2, 1.8, 1.5)), CHEESE[1], body)
        # Shiny melted edge.
        c.flat(c.line([(14, 47), (17.5, 60)], 1.2), CHEESE[6], body)
        c.flat(c.line([(28, 80), (31, 89)], 1.2), CHEESE[6], body)
    # Crust: a fat roll with toasted blisters.
    roll = c.line(edge, 17)
    c.puff(roll, CRUST, edge=(96, 40, 16), bumps=0.8 * np.sin(xx * 0.45) * np.sin(yy * 0.5 + xx * 0.13) if full else None)
    if full:
        for i, (off, r) in enumerate(((2, 2.0), (-2, 1.6), (3, 1.5), (0.5, 2.3), (4, 1.8), (-1, 1.5), (3, 2.1))):
            x, y = edge[3 + i * 5]
            c.flat(c.area(oval(x, y + off, r * 1.7, r, -0.2)), CRUST[2], roll)
            c.flat(c.area(oval(x + 0.4, y + off + 0.3, r, r * 0.55, -0.2)), CRUST[1], roll)
        for x, y in ((24, 20.5), (43, 14.5), (66, 11.5), (92, 13)):  # flour
            c.flat(c.area(oval(x, y, 1.9, 0.9, -0.2)), CRUST[6], roll)
    return c


def glove(n, x0, y0, size, turn, flip):
    """A glove hanging by its cuff. Its own grid has the cuff opening at (0, 0) and the fist below."""
    c = Canvas(n)
    full, mid = n >= 96, n >= 48

    def at(pts):
        ca, sa = math.cos(turn), math.sin(turn)
        return [(x0 + size * (flip * x * ca - y * sa), y0 + size * (flip * x * sa + y * ca)) for x, y in pts]

    hand = c.area(at(spline([(-10, 15), (0, 13), (11, 15), (18, 24), (21, 37), (18, 50), (8, 58), (-5, 58), (-15, 51),
                             (-17, 38), (-14, 26)])))
    cuff = c.area(at(spline([(-10, 1), (0, 0), (10, 1), (11, 9), (12, 18), (0, 20), (-12, 18), (-11, 9)])))
    thumb = c.area(at(spline([(-9, 19), (-16, 21), (-22, 29), (-23, 39), (-18, 45), (-11, 43), (-8, 35), (-6, 26)])))
    c.puff(cuff, CUFF)
    c.puff(hand, RED, edge=RED[0])
    if mid:
        # The fold where the fingers curl in, and the seam along the outer side.
        c.flat(c.line(at(spline([(-8, 47), (0, 50), (9, 48), (17, 42)], False)), 1.0), RED[1], hand)
        if full:
            c.flat(c.line(at(spline([(-6, 48.7), (1, 51.4), (9, 49.4)], False)), 0.9), RED[4], hand)
            seam = spline([(8, 17), (13, 26), (15, 37)], False)
            c.flat(c.line(at(seam), 0.9), RED[2], hand)
            for i in range(2, len(seam), 4):  # stitches
                c.flat(c.line(at([seam[i], (seam[i][0] + 0.4, seam[i][1] + 0.5)]), 0.8), RED[5], hand)
            for a, b in (((-3, 21), (-2, 26)), ((3, 20.5), (4, 24))):  # creases at the wrist
                c.flat(c.line(at([a, b]), 0.9), RED[2], hand)
    c.puff(thumb, RED, edge=RED[0])
    # Shine. The mirrored glove hangs behind the other, so only its thumb catches it.
    if mid:
        if flip > 0:
            body = hand & ~grow(thumb)
            c.flat(c.line(at(spline([(-4, 27), (-5.5, 32), (-5, 37)], False)), 2.6), RED[5], body)
            c.flat(c.line(at([(-4.6, 29), (-5.2, 32)]), 1.5), (255, 226, 216), body)
        c.flat(c.line(at([(-18.5, 30), (-19.5, 35)] if flip > 0 else [(-13, 26), (-15, 30)]), 1.5), RED[6], thumb)
    # Rolled rim and white trim band, then the laces.
    if mid:
        c.puff(c.line(at(spline([(-11.5, 15.5), (0, 17.5), (11.5, 15.5)], False)), 3.0 * size), LACE, edge=CUFF[0])
    c.puff(c.line(at([(-9.5, 2.2), (0, 1.4), (9.5, 2.2)]), 5 * size), CUFF, edge=CUFF[0])
    if full:
        c.flat(c.line(at([(0, 5), (0, 13)]), 3.6), CUFF[0], cuff)
        for y in (5.5, 9.5):
            for s in (-1, 1):
                c.flat(c.line(at([(-3.6 * s, y), (3.6 * s, y + 3.2)]), 1.2), LACE[5 if s > 0 else 3])
            for s in (-1, 1):
                c.flat(c.area(oval(*at([(4.4 * s, y)])[0], 0.8, 0.8)), LACE[1])
    elif mid:
        c.flat(c.line(at([(-3, 6), (3, 10)]), 1.2), LACE[5], cuff)
    return c


def lace(n, pts, width=2.6):
    c = Canvas(n)
    path = spline(pts, closed=False)
    m = c.line(path, width)
    c.flat(m, LACE[4])
    if n >= 96:  # twisted cord
        for i in range(0, len(path) - 2, 3):
            (x, y), (x2, y2) = path[i], path[i + 1]
            c.flat(c.line([(x - 1, y + 0.6), (x + 1, y - 0.6)], 0.7), LACE[2], m)
    return c


def icon(n):
    c = Canvas(n)
    c.over(pizza(n))
    if n >= 32:
        # One cord over the crust, holding a glove at each end.
        c.over(lace(n, [(102, 62), (98, 40), (93, 20), (87, 8)]))
        c.over(glove(n, 99.5, 58, 0.95, -0.12, -1))
        c.over(lace(n, [(74, 48), (77, 30), (82, 14), (87, 7), (91, 10)]))
        c.over(glove(n, 74, 45, 1.12, 0.10, 1))
    else:
        c.over(glove(n, 86, 34, 1.4, 0.08, 1))
    alpha = (c.on * 255).astype(np.uint8)
    return Image.fromarray(np.dstack([c.rgb, alpha]), "RGBA")


# Every size is drawn on its own pixel grid, because shrinking the big one blurs it.
sizes = {n: icon(n) for n in (16, 24, 32, 48, 64, 128)}
sizes[256] = sizes[128].resize((256, 256), Image.NEAREST)

assets = os.path.join(ROOT, "assets")
os.makedirs(assets, exist_ok=True)
sizes[256].save(os.path.join(assets, "icon.png"))
sizes[256].save(os.path.join(assets, "icon.ico"), sizes=[(n, n) for n in sizes],
                append_images=[img for n, img in sizes.items() if n != 256])

# Window icon for SDL (64x64 RGBA).
px = sizes[64].tobytes()
with open(os.path.join(ROOT, "src", "app", "icon_data.h"), "w") as f:
    f.write("// Generated by tools/make_icon.py. Do not edit.\n#pragma once\n#include <cstdint>\n\n")
    f.write("namespace apo {\ninline constexpr int kIconSize = 64;\n")
    f.write("inline constexpr uint8_t kIconRgba[64 * 64 * 4] = {\n")
    for i in range(0, len(px), 32):
        f.write("  " + ",".join(str(b) for b in px[i:i + 32]) + ",\n")
    f.write("};\n}  // namespace apo\n")
print("icon written", file=sys.stderr)
