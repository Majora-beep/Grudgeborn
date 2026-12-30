"""Draws the Paper theme's textures (ui/Magelight/Grudgeborn/themes/paper): parchment, red leather, a dark desk, torn paper.

    python -I tools/backdrops/paper_theme.py            # writes them into the theme's folder

Everything is made here from noise (needs numpy and Pillow); no picture of any other mod or site is used.
"""
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

OUT = Path(__file__).resolve().parents[2] / "ui/Magelight/Grudgeborn/themes/paper"
rng = np.random.default_rng(23)


def noise(h, w, lo, hi, sx=1.0, sy=1.0):
    """Seamless noise, mean 0 and spread 1, made of waves between lo and hi cycles a picture; sx, sy stretch it."""
    fy = np.fft.fftfreq(h)[:, None] * h * sy
    fx = np.fft.fftfreq(w)[None, :] * w * sx
    f = np.hypot(fx, fy)
    amp = np.where((f >= lo) & (f <= hi), 1.0 / np.maximum(f, 1.0), 0.0)
    a = np.fft.ifft2(np.fft.fft2(rng.standard_normal((h, w))) * amp).real
    return (a - a.mean()) / a.std()


def save(rgb, name, q=86):
    Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8)).save(OUT / name, quality=q)


def paper(h, w):
    base = np.array([211, 203, 183], float)
    v = noise(h, w, 1, 7) * 2.6 + noise(h, w, 12, 60) * 1.7 + noise(h, w, 90, 400) * 2.6
    warm = noise(h, w, 1, 5) * 1.3
    img = base + v[..., None] + warm[..., None] * np.array([1.0, .25, -1.1])
    # fibres and flecks, drawn over the seams as well so that the tile still repeats
    f = Image.new("L", (w * 3, h * 3), 0)
    d = ImageDraw.Draw(f)
    for _ in range(420):
        x, y = rng.uniform(0, w), rng.uniform(0, h)
        a, n = rng.uniform(0, 6.28), int(rng.integers(3, 9))
        pts, bend = [(x, y)], rng.uniform(-.35, .35)
        for _ in range(n):
            a += bend
            x, y = x + np.cos(a) * 3.2, y + np.sin(a) * 3.2
            pts.append((x, y))
        for oy in (0, h, 2 * h):
            for ox in (0, w, 2 * w):
                d.line([(p[0] + ox, p[1] + oy) for p in pts], fill=int(rng.integers(40, 120)))
    fib = np.asarray(f.filter(ImageFilter.GaussianBlur(.6)), float)[h:2 * h, w:2 * w] / 255
    img -= fib[..., None] * np.array([46, 50, 54])
    return img


def leather(n):
    # the grain: creases between pebbles are where two noises cross zero
    a, b = noise(n, n, 26, 60), noise(n, n, 26, 60)
    crease = np.exp(-(np.minimum(abs(a), abs(b)) / .2) ** 2)
    height = -crease * 1.2 + noise(n, n, 2, 9) * .25 + noise(n, n, 90, 220) * .16
    light = np.roll(height, 1, 0) - np.roll(height, -1, 0) + .6 * (np.roll(height, 1, 1) - np.roll(height, -1, 1))
    img = np.array([98, 31, 25], float) * (1 + .045 * noise(n, n, 2, 9))[..., None]
    return img * (1 - .16 * crease)[..., None] - light[..., None] * np.array([20, 10, 8])


def desk(h, w):
    grain = noise(h, w, 3, 260, sx=9.0) * .6 + noise(h, w, 30, 500, sx=16.0) * .4
    img = np.array([46, 33, 24], float) * (1 + .2 * grain)[..., None]
    y = np.arange(h) / h * 6
    seam = np.exp(-((y - np.round(y)) * h / 6 / 2.2) ** 2)
    plank = rng.uniform(.82, 1.12, 8)[np.clip(np.floor(y).astype(int), 0, 7)]
    img = img * plank[:, None, None] * (1 - .75 * seam)[:, None, None]
    yy, xx = np.mgrid[-1:1:h * 1j, -1:1:w * 1j]
    img *= np.clip(1.12 - .62 * np.hypot(xx * .95, yy) ** 1.7, .18, 1)[..., None]
    im = Image.fromarray(np.clip(img, 0, 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(1.4))
    im.save(OUT / "desk.jpg", quality=80)


def edge(n, rough, slow, fast):
    e = noise(1, n, 1, slow)[0] * .55 + noise(1, n, slow, fast)[0] * .45
    return (e - e.min()) / (e.max() - e.min()) * rough


def torn(h, w, name, top, right, bottom, left, shade=1.0):
    """A piece of the parchment; each side is torn by that many pixels (0: cut straight)."""
    k = 2
    H, W = h * k, w * k
    img = np.tile(paper(600, 600), (H // 600 + 1, W // 600 + 1, 1))[:H, :W] * shade
    yy, xx = np.mgrid[0:H, 0:W].astype(float)
    dist = np.full((H, W), 1e9)
    for rough, d, n in ((top, yy, W), (bottom, H - 1 - yy, W), (left, xx, H), (right, W - 1 - xx, H)):
        if rough:
            e = edge(n, rough * k, 9, 70)
            dist = np.minimum(dist, d - (e[None, :] if n == W and d is not xx else e[:, None]) - 1)
    alpha = np.clip(dist / k + .5, 0, 1)
    rim = np.exp(-np.clip(dist, 0, None) / (2.2 * k))           # the pale torn fibre at the edge
    soft = np.exp(-np.clip(dist, 0, None) / (11 * k)) * (1 - rim)
    img = img * (1 - .16 * soft)[..., None] + rim[..., None] * np.array([20, 20, 22])
    rgba = np.dstack([np.clip(img, 0, 255), alpha * 255]).astype(np.uint8)
    Image.fromarray(rgba, "RGBA").resize((w, h), Image.LANCZOS).save(OUT / name, optimize=True)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    save(paper(900, 900), "paper.jpg", 84)
    save(leather(420), "leather.jpg", 84)
    desk(900, 1600)
    torn(84, 300, "tab.png", 9, 4, 0, 4)
    torn(84, 300, "tab_dim.png", 9, 4, 0, 4, .8)
    torn(70, 900, "strip.png", 0, 7, 8, 7)
    torn(150, 700, "slip.png", 5, 6, 5, 6)
    for f in sorted(OUT.glob("*.*g")):
        print(f.name, f.stat().st_size // 1024, "KB")


if __name__ == "__main__":
    sys.exit(main())
