"""Draws the launcher logo and writes src/app/logo_data.h (a PNG as bytes).

The lettering is original: condensed capitals built from bars and arcs, then
stretched towards both ends like old fight posters, yellow over a red shadow.
Usage: python3 tools/make_logo.py [preview.png]
"""
import io
import sys

import numpy as np
from PIL import Image, ImageDraw

H = 1000          # letter height while drawing
YELLOW, RED = (250, 192, 0), (230, 20, 24)


class Glyph:
    """One letter as a filled mask, `w` wide with stems `s` thick."""

    def __init__(self, w, s=150):
        self.w, self.s = w, s
        self.im = Image.new("L", (w, H), 0)
        self.d = ImageDraw.Draw(self.im)

    def bar(self, x0, y0, x1, y1):
        self.d.rectangle([x0, y0, x1 - 1, y1 - 1], fill=255)

    def poly(self, *pts):
        self.d.polygon(pts, fill=255)

    def ring(self, x0, y0, x1, y1, r, s=None, horiz=125):
        """Rounded box outline."""
        s = s or self.s
        self.d.rounded_rectangle([x0, y0, x1 - 1, y1 - 1], r, fill=255)
        self.d.rounded_rectangle([x0 + s, y0 + horiz, x1 - s - 1, y1 - horiz - 1], max(20, r - s + 30), fill=0)


def letter(c):
    s = 150
    if c in "PR":
        g = Glyph(420)
        g.ring(0, 0, 420, 585, 230)
        g.bar(0, 0, s, H)
        g.bar(0, 0, 210, 125)
        g.bar(0, 460, 210, 585)
        if c == "R":
            g.poly((170, 540), (320, 540), (430, H), (272, H))
        return g
    if c == "U":
        g = Glyph(420)
        g.ring(0, -300, 420, H, 200)
        return g
    if c == "O":
        g = Glyph(420)
        g.ring(0, 0, 420, H, 200)
        return g
    if c == "C":
        g = Glyph(400)
        g.ring(0, 0, 420, H, 205)
        g.d.rectangle([250, 330, 420, 670], fill=0)
        return g
    if c == "N":
        g = Glyph(440)
        g.bar(0, 0, 135, H)
        g.bar(305, 0, 440, H)
        g.poly((0, 0), (140, 0), (440, H), (300, H))
        return g
    if c == "M":
        g = Glyph(560)
        g.bar(0, 0, 130, H)
        g.bar(430, 0, 560, H)
        g.poly((0, 0), (145, 0), (345, 760), (215, 760))
        g.poly((560, 0), (415, 0), (215, 760), (345, 760))
        return g
    if c == "H":
        g = Glyph(420)
        g.bar(0, 0, s, H)
        g.bar(270, 0, 420, H)
        g.bar(0, 425, 420, 560)
        return g
    if c == "T":
        g = Glyph(380)
        g.bar(0, 0, 380, 130)
        g.bar(115, 0, 265, H)
        return g
    if c == "E":
        g = Glyph(330)
        g.bar(0, 0, s, H)
        for y in (0, 430, H - 130):
            g.bar(0, y, 330 if y != 430 else 295, y + 130)
        return g
    if c == "A":
        g = Glyph(470)
        g.poly((150, 0), (320, 0), (470, H), (320, H), (235, 260), (150, H), (0, H))
        g.bar(120, 640, 350, 765)
        return g
    if c == "-":
        g = Glyph(130)
        g.bar(0, 425, 130, 560)
        return g
    if c == "!":
        g = Glyph(190)
        g.poly((0, 0), (190, 0), (155, 730), (35, 730))
        g.d.ellipse([12, 790, 177, H - 1], fill=255)
        return g
    raise ValueError(c)


def word(text, gap=42):
    gl = [letter(c) for c in text]
    w = sum(g.w for g in gl) + gap * (len(gl) - 1)
    m = np.zeros((H, w), np.uint8)
    x = 0
    for g in gl:
        m[:, x:x + g.w] = np.maximum(m[:, x:x + g.w], np.asarray(g.im))
        x += g.w + gap
    return m


def fit(mask, width, top, bottom, height):
    """Resize to `width` and give column u (0..1) the span top(u)..bottom(u)."""
    m = np.asarray(Image.fromarray(mask).resize((width, H), Image.LANCZOS), np.float32)
    out = np.zeros((height, width), np.float32)
    ys = np.arange(height)
    for x in range(width):
        u = x / (width - 1)
        t, b = top(u), bottom(u)
        src = (ys + 0.5 - t) / (b - t) * H - 0.5
        out[:, x] = np.interp(src, np.arange(H), m[:, x], left=0, right=0)
    return out


def main():
    k = 3                                  # drawn 3x, reduced at the end
    W, HT = 1200 * k, 520 * k
    pad, depth = 20 * k, 11 * k
    layer = np.zeros((HT, W), np.float32)
    bow = lambda u: (2 * u - 1) ** 2       # 1 at both ends, 0 in the middle

    big_w = W - 2 * pad - depth
    big = fit(word("PUNCH-OUT!!"), big_w,
              lambda u: (212 - 52 * bow(u)) * k, lambda u: (438 + 62 * bow(u)) * k, HT)
    layer[:, pad:pad + big_w] = big
    small_w = int(W * 0.60)
    x0 = (W - small_w) // 2
    # The small word follows the curve above the big one.
    edge = lambda u: (212 - 52 * bow((x0 + u * small_w - pad) / big_w)) * k
    small = fit(word("APARTMENT", 60), small_w, lambda u: edge(u) - 142 * k, lambda u: edge(u) - 24 * k, HT)
    layer[:, x0:x0 + small_w] = np.maximum(layer[:, x0:x0 + small_w], small)

    top = Image.fromarray(layer.clip(0, 255).astype(np.uint8))
    shadow = Image.new("L", top.size, 0)
    for i in range(0, depth + 1, k):       # a solid block of shadow, not a copy
        shadow.paste(255, (i, i), top)
    im = Image.new("RGBA", top.size, RED + (0,))
    im.paste(RED + (255,), (0, 0), shadow)
    im.paste(YELLOW + (255,), (0, 0), top)
    # Premultiplied while shrinking, so edges keep their colour.
    a = np.asarray(im, np.float32)
    a = np.dstack([a[..., :3] * a[..., 3:] / 255, a[..., 3]])
    small_im = [np.asarray(Image.fromarray(a[..., c]).resize((W // k, HT // k), Image.BOX)) for c in range(4)]
    al = np.maximum(small_im[3], 1e-3)
    rgb = [np.where(small_im[3] > 0.5, small_im[c] * 255 / al, RED[c]) for c in range(3)]
    out = Image.fromarray(np.dstack(rgb + [small_im[3]]).clip(0, 255).round().astype(np.uint8), "RGBA")
    box = out.getchannel("A").getbbox()
    out = out.crop(box).quantize(64, method=Image.Quantize.FASTOCTREE)
    buf = io.BytesIO()
    out.save(buf, "PNG", optimize=True)
    data = buf.getvalue()
    if len(sys.argv) > 1:
        bg = Image.new("RGBA", out.size, (4, 37, 66, 255))
        bg.alpha_composite(out.convert("RGBA"))
        bg.save(sys.argv[1])
    with open("src/app/logo_data.h", "w") as f:
        f.write("// Generated by tools/make_logo.py. A PNG, %d x %d.\n#pragma once\n\nnamespace apo {\n" % out.size)
        f.write("inline constexpr unsigned char kLogoPng[] = {\n")
        for i in range(0, len(data), 24):
            f.write("  " + ",".join(map(str, data[i:i + 24])) + ",\n")
        f.write("};\n}  // namespace apo\n")
    print(out.size, len(data), "bytes")


main()
