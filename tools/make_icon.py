"""Draws the program icon (an original pixel-art pizza slice with a boxing glove
punching up in front of it) and writes assets/icon.png, assets/icon.ico and src/app/icon_data.h.
Run with: python3 tools/make_icon.py"""
import os
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
S = 24  # Shapes are drawn on a 64x64 grid at this scale, then point sampled to pixels.

INK = (44, 14, 16)
CRUST, CRUST_DARK, CRUST_LIGHT = (214, 134, 52), (166, 90, 30), (246, 184, 98)
CHEESE, CHEESE_DARK, CHEESE_LIGHT = (255, 203, 62), (238, 160, 36), (255, 232, 138)
MEAT, MEAT_DARK, MEAT_LIGHT = (176, 62, 30), (124, 36, 20), (214, 104, 60)
RED, RED_DARK, RED_LIGHT, SHINE = (222, 30, 40), (168, 16, 32), (250, 92, 92), (255, 214, 210)
CREASE = (98, 8, 20)
WHITE, WHITE_DARK = (246, 246, 250), (196, 200, 216)


class Layer:
    """One object: flat shapes, clipped to a silhouette where asked."""

    def __init__(self):
        self.img = Image.new("RGBA", (64 * S, 64 * S), (0, 0, 0, 0))

    def _paint(self, color, clip, draw):
        mask = Image.new("L", self.img.size, 0)
        draw(ImageDraw.Draw(mask))
        if clip is not None:
            mask = ImageChops.multiply(mask, clip)
        self.img.paste(color + (255,), (0, 0), mask)
        return mask

    def poly(self, color, pts, clip=None):
        return self._paint(color, clip, lambda d: d.polygon([(x * S, y * S) for x, y in pts], fill=255))

    def oval(self, color, cx, cy, rx, ry, clip=None):
        box = [(cx - rx) * S, (cy - ry) * S, (cx + rx) * S, (cy + ry) * S]
        return self._paint(color, clip, lambda d: d.ellipse(box, fill=255))

    def stroke(self, color, pts, width, clip=None):
        """A thick line with round ends and joints."""
        def draw(d):
            p = [(x * S, y * S) for x, y in pts]
            r = width * S / 2
            d.line(p, fill=255, width=int(width * S))
            for x, y in p:
                d.ellipse([x - r, y - r, x + r, y + r], fill=255)
        return self._paint(color, clip, draw)

    def pixels(self, n, ink=1):
        """Samples to n x n pixels and adds the dark outline."""
        img = self.img.resize((n, n), Image.NEAREST)
        alpha = img.split()[3]
        grown = alpha
        for _ in range(ink):
            # Grow by one pixel up, down, left and right (rounder than a square).
            g = grown
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                moved = Image.new("L", (n, n), 0)
                moved.paste(grown, (dx, dy))
                g = ImageChops.lighter(g, moved)
            grown = g
        out = Image.new("RGBA", (n, n), INK + (255,))
        out.putalpha(grown)
        return Image.alpha_composite(out, img)


def curve(p0, p1, p2, steps=24):
    """Points along a quadratic curve."""
    return [tuple((1 - t) ** 2 * a + 2 * t * (1 - t) * b + t * t * c for a, b, c in zip(p0, p1, p2))
            for t in (i / steps for i in range(steps + 1))]


def pizza(detail):
    s = Layer()
    tip, left, right, bulge = (20, 60), (5, 17), (50, 10), (25, 3)
    edge = curve(left, bulge, right)
    # Cheese, with drips over the left side.
    body = s.poly(CHEESE, edge + [tip])
    if detail:
        drip = s.stroke(CHEESE, [(12, 36), (12, 46)], 4.6)
        body = ImageChops.lighter(body, drip)
        s.stroke(CHEESE_LIGHT, [(9.5, 25), (13, 38)], 1.6, body)
    # Shade under the crust, then the crust itself.
    s.stroke(CHEESE_DARK, [(x + 0.8, y + 5.2) for x, y in edge], 5, body)
    for (x, y, r) in ((17.5, 25.5, 5.6), (21, 42.5, 5), (31.5, 20, 4.6)) if detail else ((19, 27, 6.5), (20, 44, 5)):
        s.oval(MEAT_DARK, x, y, r, r, body)
        s.oval(MEAT, x - 0.5, y - 0.6, r - 1.1, r - 1.1, body)
        if detail:
            s.oval(MEAT_LIGHT, x - 1.8, y - 2, 1.5, 1.2, body)
    if detail:
        for x, y in ((25.5, 32), (15, 34.5), (20, 52)):  # basil
            s.oval((74, 142, 52), x, y, 1.6, 1.1, body)
    crust = s.stroke(CRUST, edge, 9)
    s.stroke(CRUST_DARK, [(x + 0.5, y + 3.4) for x, y in edge], 2.6, crust)
    s.stroke(CRUST_LIGHT, [(x, y - 2.0) for x, y in edge[3:-3]], 1.8, crust)
    return s


def glove(detail):
    s = Layer()
    # Cuff.
    cuff = s.poly(WHITE, [(33, 47), (55, 47), (57, 61), (32, 61)])
    s.poly(WHITE_DARK, [(50, 47), (58, 47), (58, 62), (51, 62)], cuff)
    s.poly(RED, [(30, 52.5), (59, 52.5), (59, 56.8), (30, 56.8)], cuff)
    s.poly(RED_DARK, [(50.5, 52.5), (59, 52.5), (59, 56.8), (50.7, 56.8)], cuff)
    # Fist: a big round top that narrows to the wrist.
    outline = (curve((33, 48), (30, 40), (30, 32)) + curve((30, 32), (30, 18), (45.5, 18)) +
               curve((45.5, 18), (61, 18), (61, 32)) + curve((61, 32), (61, 42), (56, 48)))
    fist = s.poly(RED, outline)
    s.poly(RED_DARK, curve((58, 18), (57, 38), (43, 44)) + [(43, 50), (64, 50), (64, 18)], fist)
    # Thumb folded across the front (only a smudge at small sizes, so left out there).
    if detail:
        s.stroke(CREASE, [(32, 38), (35, 40), (46, 35)], 11.6, fist)
        s.stroke(RED, [(31.5, 37.6), (35, 39.6), (45.5, 34.8)], 8.6)
        s.stroke(RED_LIGHT, [(32.5, 36), (35.5, 37.4), (42, 34.4)], 1.8)
    # Shine.
    s.stroke(RED_LIGHT, curve((35.5, 28), (36.5, 23), (43.5, 21.8)), 3.6)
    s.stroke(SHINE, curve((37, 25.8), (38, 23.6), (41, 22.6)), 1.8)
    return s


def icon(n):
    detail = n >= 32
    ink = 2 if n >= 128 else 1
    return Image.alpha_composite(pizza(detail).pixels(n, ink), glove(detail).pixels(n, ink))


base = icon(64)
# Small sizes are drawn on their own pixel grid, because shrinking the big one blurs it.
sizes = {16: icon(16), 24: icon(24), 32: icon(32), 48: icon(48), 64: base,
         128: base.resize((128, 128), Image.NEAREST), 256: base.resize((256, 256), Image.NEAREST)}

assets = os.path.join(ROOT, "assets")
os.makedirs(assets, exist_ok=True)
sizes[256].save(os.path.join(assets, "icon.png"))
sizes[256].save(os.path.join(assets, "icon.ico"), sizes=[(n, n) for n in sizes],
                append_images=[img for n, img in sizes.items() if n != 256])

# Window icon for SDL (64x64 RGBA).
px = base.tobytes()
with open(os.path.join(ROOT, "src", "app", "icon_data.h"), "w") as f:
    f.write("// Generated by tools/make_icon.py. Do not edit.\n#pragma once\n#include <cstdint>\n\n")
    f.write("namespace apo {\ninline constexpr int kIconSize = 64;\n")
    f.write("inline constexpr uint8_t kIconRgba[64 * 64 * 4] = {\n")
    for i in range(0, len(px), 32):
        f.write("  " + ",".join(str(b) for b in px[i:i + 32]) + ",\n")
    f.write("};\n}  // namespace apo\n")
print("icon written", file=sys.stderr)
