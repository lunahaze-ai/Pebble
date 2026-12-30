"""Draws Pebble's icon and writes assets/pebble.ico (needs Pillow and numpy).

One folded ribbon makes a P; the dot in its bowl is the one thing to do now.
Small sizes are not scaled down: each has its own whole-pixel geometry, so edges stay sharp.

    python tools/make-icon.py [preview.png]
"""
import io, struct, sys
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw

# size: left, top, right, bottom of the P, bowl height, tail width, dot radius, corner radius (pixels)
GRID = {
    16: (2, 1, 14, 15, 10, 5, 2.2, 2.5),
    20: (2, 1, 17, 19, 12, 6, 2.9, 3),
    24: (3, 1, 21, 23, 16, 8, 3.4, 4),
    28: (3, 2, 25, 27, 18, 9, 3.8, 4.5),
    32: (4, 2, 28, 30, 20, 11, 4.4, 5),
    40: (5, 2, 35, 38, 26, 13, 5.5, 7),
    48: (6, 3, 42, 45, 30, 16, 6.5, 8),
    64: (8, 4, 56, 60, 42, 21, 8.5, 11),
    96: (11, 5, 85, 91, 64, 32, 12.5, 16),
    128: (15, 7, 113, 121, 84, 43, 16.5, 22),
    256: (30, 14, 226, 242, 168, 86, 33, 44),
}
SS = 8

def rgb(h): return np.array([int(h[i:i + 2], 16) for i in (0, 2, 4)], float)

def ramp(stops, t):
    t = np.clip(t, 0, 1)[..., None]
    out = np.zeros(t.shape[:-1] + (3,)) + rgb(stops[0][1])
    for (a, ca), (b, cb) in zip(stops, stops[1:]):
        k = np.clip((t - a) / (b - a), 0, 1)
        out = np.where(t >= a, rgb(ca) * (1 - k) + rgb(cb) * k, out)
    return out

def draw(n):
    l, t, r, b, bowl, tail, dot, rad = GRID[n]
    N = n * SS
    y, x = (np.mgrid[0:N, 0:N] + 0.5) / SS
    def mask(paint):
        m = Image.new("L", (N, N)); paint(ImageDraw.Draw(m)); return np.asarray(m, float)[..., None] / 255
    box = lambda *c: [c[0] * SS, c[1] * SS, c[2] * SS - 1, c[3] * SS - 1]
    R = bowl / 2; cx, cy = r - R, t + R
    def head(d):
        d.rounded_rectangle(box(l, t, cx, t + bowl), rad * SS, fill=255, corners=(True, False, False, False))
        d.ellipse(box(cx - R, t, r, t + bowl), fill=255)
    def foot(d):
        d.rounded_rectangle(box(l, t + bowl - rad, l + tail, b), min(tail / 2, b - t - bowl + rad) * SS, fill=255,
                            corners=(False, False, True, True))
    H, F = mask(head), mask(foot)
    D = mask(lambda d: d.ellipse(box(cx - dot, cy - dot, cx + dot, cy + dot), fill=255))
    w, h = r - l, b - t
    small = n <= 24
    body = ramp([(0, "FFC48A"), (.45, "FF8258"), (1, "F9423F")], ((x - l) / w + (y - t) / bowl) / 2)
    under = ramp([(0, "C42650"), (1, "E03A5A")] if small else [(0, "8E1546"), (.55, "C52A52"), (1, "DC3A5B")],
                 (y - t - bowl) / (b - t - bowl))
    # A soft light on the upper left, so the ribbon reads as a surface rather than a flat fill.
    if not small:
        glow = np.exp(-(((x - l - .28 * w) / (.42 * w)) ** 2 + ((y - t - .12 * bowl) / (.4 * bowl)) ** 2))[..., None]
        body = body + (255 - body) * glow * .16
    point = ramp([(0, "FFFFFF"), (1, "FFFFFF" if small else "FFEBDD")], (y - cy + dot) / (2 * dot))
    a = np.maximum(H, F)
    c = np.where(H > .5, body, under)
    if not small:  # the dot rests on the ribbon
        d2 = np.sqrt((x - cx) ** 2 + (y - cy - .1 * dot) ** 2) - dot
        c = c * (1 - (.2 * np.exp(-np.clip(d2, 0, None) / (.16 * dot)))[..., None] * H)
    c = c * (1 - D) + point * D
    # Average in premultiplied colour, so the edges keep their hue.
    pm = np.concatenate([c * a, a * 255], 2).reshape(n, SS, n, SS, 4).mean((1, 3))
    al = pm[..., 3:]
    px = np.concatenate([np.where(al > 0, pm[..., :3] / np.maximum(al / 255, 1e-6), rgb("FF7A52")), al], 2)
    return Image.fromarray(np.clip(px + .5, 0, 255).astype("uint8"), "RGBA")

def ico(images):
    head, data = struct.pack("<HHH", 0, 1, len(images)), b""
    for im in images:
        n = im.width
        if n == 256:
            f = io.BytesIO(); im.save(f, "PNG", optimize=True); d = f.getvalue()
        else:  # plain bitmaps for the small sizes, which every part of Windows reads
            bgra = np.asarray(im)[::-1, :, [2, 1, 0, 3]]
            row = (n + 31) // 32 * 4
            bits = np.packbits(bgra[..., 3] == 0, axis=1)
            d = struct.pack("<IiiHHIIiiII", 40, n, n * 2, 1, 32, 0, 0, 0, 0, 0, 0) + bgra.tobytes()
            d += b"".join(b.tobytes().ljust(row, b"\0") for b in bits)
        head += struct.pack("<BBBBHHII", n % 256, n % 256, 0, 0, 1, 32, len(d), 6 + 16 * len(images) + len(data))
        data += d
    return head + data

images = [draw(n) for n in sorted(GRID)]
(Path(__file__).parent.parent / "assets" / "pebble.ico").write_bytes(ico(images))
if len(sys.argv) > 1:  # every size on dark and light, then the small ones enlarged
    s = Image.new("RGB", (1240, 1000), "#1b1d22"); s.paste("#f1f3f6", (0, 330, 1240, 660)); s.paste("#1b1d22", (0, 660, 1240, 1000))
    for y0 in (30, 360):
        x0 = 30
        for im in reversed(images):
            s.paste(im, (x0, y0), im); x0 += im.width + 24
    x0 = 20
    for im in images[:4]:
        z = im.resize((im.width * (300 // im.width),) * 2, Image.NEAREST); s.paste(z, (x0, 680), z); x0 += 305
    s.save(sys.argv[1])
