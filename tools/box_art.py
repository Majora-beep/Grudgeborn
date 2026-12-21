"""Box-art covers for Grudgeborn's mod page, laid out like an old game box: a worn material, the title, an emblem.

Everything is procedural: Grudgeborn's own emblem (a sword point-down, three claw gouges torn across it) and the bundled OFL fonts
(ui/Magelight/Grudgeborn/fonts). No game art, logos or wordmarks.

  python -I tools/box_art.py [--out dist/nexus/images] [--size 1200x1600] [--looks parchment,cloth,leather,leather_blood]

Writes box_<look>.png for each look.
"""
import argparse
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy import ndimage

ROOT = Path(__file__).resolve().parent.parent
FONTS = ROOT / "ui" / "Magelight" / "Grudgeborn" / "fonts"
TITLE = "GRUDGEBORN"
TAGLINE = "Skyrim Remembers"
RUNES = "ᚷᚱᚢᛞᚷᛖᛒᛟᚱᚾ"
SS = 3  # supersampling of the drawn masks
LAYOUT = {}  # text -> its letter boxes, from the last text_mask

LIGHT = np.array([-0.55, -0.75, 0.9])
LIGHT /= np.linalg.norm(LIGHT)
HALF = LIGHT + np.array([0, 0, 1.0])
HALF /= np.linalg.norm(HALF)


# ---------------------------------------------------------------------------------------------------------- basics
def fnoise(rng, h, w, cell, octaves=6, persist=0.55):
    """Fractal value noise in 0..1, features about `cell` px."""
    out = np.zeros((h, w), np.float32)
    amp, tot = 1.0, 0.0
    for o in range(octaves):
        c = max(2.0, cell / (2 ** o))
        sh, sw = int(h / c) + 3, int(w / c) + 3
        small = rng.random((sh, sw)).astype(np.float32)
        big = np.asarray(Image.fromarray(small, "F").resize((int(sw * c), int(sh * c)), Image.BICUBIC))[:h, :w]
        out += amp * big
        tot += amp
        amp *= persist
    out /= tot
    return (out - out.min()) / (out.max() - out.min() + 1e-6)


def canvas(W, H):
    return Image.new("L", (W * SS, H * SS), 0)


def down(m, W, H):
    return np.asarray(m.resize((W, H), Image.LANCZOS), np.float32) / 255.0


def font(name, px):
    return ImageFont.truetype(str(FONTS / name), int(px))


def text_mask(W, H, text, fname, cx, cy, max_w, max_px, tracking=0.0):
    """Text centred on (cx, cy) (cap height centred), as wide as max_w at most. tracking: em fraction between letters."""
    px = max_px
    while True:
        f = font(fname, px * SS)
        widths = [f.getlength(ch) for ch in text]
        total = sum(widths) + tracking * px * SS * (len(text) - 1)
        if total <= max_w * SS or px < 8:
            break
        px *= 0.97
    m = canvas(W, H)
    d = ImageDraw.Draw(m)
    b = f.getbbox("H", anchor="ls")
    base = cy * SS - (b[1] + b[3]) / 2
    x = cx * SS - total / 2
    boxes = []
    for ch, w in zip(text, widths):
        d.text((x, base), ch, font=f, fill=255, anchor="ls")
        boxes.append((x / SS, (base + b[1]) / SS, (x + w) / SS, base / SS))  # x0, cap top, x1, baseline
        x += w + tracking * px * SS
    LAYOUT[text] = boxes
    return down(m, W, H), total / SS


def emblem_masks(W, H, cx, cy, size):
    """Grudgeborn's emblem: a sword point-down, three claw gouges torn across it.
    Returns (solid, fuller, gouges), each 0..1 at W x H. The gouges reach past the blade into the ground."""
    def P(pts):
        return [((cx + x * size) * SS, (cy + y * size) * SS) for x, y in pts]

    def disc(d, x, y, r, fill):
        d.ellipse([(cx + (x - r) * size) * SS, (cy + (y - r) * size) * SS, (cx + (x + r) * size) * SS,
                   (cy + (y + r) * size) * SS], fill=fill)

    solid, fuller, gouges = canvas(W, H), canvas(W, H), canvas(W, H)
    d = ImageDraw.Draw(solid)
    disc(d, 0, -0.462, 0.038, 255)
    disc(d, 0, -0.462, 0.014, 0)
    d.polygon(P([(-0.016, -0.428), (0.016, -0.428), (0.022, -0.335), (-0.022, -0.335)]), fill=255)
    d.polygon(P([(-0.20, -0.352), (-0.10, -0.338), (0, -0.342), (0.10, -0.338), (0.20, -0.352), (0.222, -0.335),
                 (0.205, -0.295), (0.15, -0.308), (0.05, -0.305), (0, -0.298), (-0.05, -0.305), (-0.15, -0.308),
                 (-0.205, -0.295), (-0.222, -0.335)]), fill=255)
    d.polygon(P([(-0.062, -0.305), (0.062, -0.305), (0.052, 0.33), (0, 0.5), (-0.052, 0.33)]), fill=255)
    ImageDraw.Draw(fuller).polygon(P([(-0.013, -0.27), (0.013, -0.27), (0.009, 0.27), (0, 0.31), (-0.009, 0.27)]),
                                   fill=255)
    dg = ImageDraw.Draw(gouges)
    for i in (-1, 0, 1):
        # a claw stroke: thin in, wide in the middle, thin out, with a slight curve
        x0, y0, x1, y1 = 0.2 + i * 0.012, 0.0 + i * 0.085, -0.2 + i * 0.012, 0.15 + i * 0.085
        pts_l, pts_r = [], []
        for t in np.linspace(0, 1, 24):
            x, y = x0 + (x1 - x0) * t, y0 + (y1 - y0) * t - 0.03 * np.sin(np.pi * t)
            dx, dy = x1 - x0, y1 - y0
            n = np.hypot(dx, dy)
            nx, ny = -dy / n, dx / n
            w = 0.017 * np.sin(np.pi * t) ** 0.7 * (1.0 - 0.35 * t)
            pts_l.append((x + nx * w, y + ny * w))
            pts_r.append((x - nx * w, y - ny * w))
        dg.polygon(P(pts_l + pts_r[::-1]), fill=255)
    return down(solid, W, H), down(fuller, W, H), down(gouges, W, H)


def carve_gouges(rgb, gouges, inner):
    """Cut the gouges into whatever is under them: dark inside, a lit lower lip, a shadowed upper one."""
    hgt = -ndimage.gaussian_filter(gouges, 1.2)
    diff, _ = shade(hgt, 14)
    rgb = rgb * (1 + 1.3 * diff)[..., None]
    return put(rgb, gouges * 0.8, inner)


def bevel(mask, radius):
    """Height of a raised shape: a chamfer `radius` px wide up to a flat top at 1."""
    inside = ndimage.distance_transform_edt(mask > 0.5)
    h = np.clip(inside / max(radius, 1e-3), 0, 1)
    h = ndimage.gaussian_filter(h, radius * 0.25)
    return h * np.clip(mask * 1.5, 0, 1)


def shade(height, strength):
    gy, gx = np.gradient(height)
    nx, ny = -gx * strength, -gy * strength
    n = np.sqrt(nx * nx + ny * ny + 1.0)
    diff = (nx * LIGHT[0] + ny * LIGHT[1] + LIGHT[2]) / n
    spec = np.clip((nx * HALF[0] + ny * HALF[1] + HALF[2]) / n, 0, 1)
    return diff - LIGHT[2], spec   # diff 0 on flat ground


def lerp(a, b, t):
    a, b = np.asarray(a, np.float32), np.asarray(b, np.float32)
    return a + (b - a) * t[..., None]


def drop_shadow(rgb, mask, dx, dy, blur, opacity):
    s = ndimage.gaussian_filter(ndimage.shift(mask, (dy, dx), order=1), blur)
    return rgb * (1 - opacity * np.clip(s, 0, 1))[..., None]


def put(rgb, mask, color):
    return rgb * (1 - mask[..., None]) + color * mask[..., None]


def vignette(W, H, power, amount):
    y, x = np.mgrid[0:H, 0:W].astype(np.float32)
    r = np.sqrt(((x - W / 2) / (W / 2)) ** 2 + ((y - H / 2) / (H / 2)) ** 2) / np.sqrt(2)
    return 1 - amount * np.clip(r, 0, 1) ** power


def metal(rng, W, H, dark, light, mask_h, strength, gloss, cell=30):
    """A raised metal surface: base between dark and light by its own grain, lit by its bevel."""
    grain = fnoise(rng, H, W, cell)
    col = lerp(dark, light, 0.35 + 0.5 * grain)
    diff, spec = shade(mask_h + 0.02 * grain, strength)
    col = col * (1 + 1.6 * diff)[..., None] + gloss * (spec ** 40)[..., None] * 255
    return col


# ----------------------------------------------------------------------------------------------------------- looks
def look_parchment(W, H, rng):
    """Warm aged parchment inside a dark leather frame with runes, a great rust-brown emblem behind a gold title."""
    blot = fnoise(rng, H, W, 260)
    fine = fnoise(rng, H, W, 18, octaves=4)
    rgb = lerp((118, 64, 24), (236, 178, 98), np.clip(0.25 + 0.75 * blot * (0.85 + 0.3 * fine), 0, 1))
    burn = vignette(W, H, 2.2, 0.75)
    rgb *= burn[..., None]

    # the frame: an inner panel with notched corners, the band outside it darker and raised
    inset, notch = 0.075 * W, 0.06 * W
    panel = canvas(W, H)
    x0, y0, x1, y1 = inset, inset, W - inset, H - inset
    ImageDraw.Draw(panel).polygon([(p[0] * SS, p[1] * SS) for p in [
        (x0 + notch, y0), (W / 2 - 0.13 * W, y0), (W / 2 - 0.1 * W, y0 + 0.022 * H), (W / 2 + 0.1 * W, y0 + 0.022 * H),
        (W / 2 + 0.13 * W, y0), (x1 - notch, y0), (x1, y0 + notch), (x1, H / 2 - 0.12 * H), (x1 - 0.02 * W, H / 2),
        (x1, H / 2 + 0.12 * H), (x1, y1 - notch), (x1 - notch, y1), (W / 2 + 0.13 * W, y1),
        (W / 2 + 0.1 * W, y1 - 0.022 * H), (W / 2 - 0.1 * W, y1 - 0.022 * H), (W / 2 - 0.13 * W, y1),
        (x0 + notch, y1), (x0, y1 - notch), (x0, H / 2 + 0.12 * H), (x0 + 0.02 * W, H / 2),
        (x0, H / 2 - 0.12 * H), (x0, y0 + notch)]], fill=255)
    panel = down(panel, W, H)
    band = 1 - panel
    band_h = bevel(band, 10) * 0.6 + 0.15 * fnoise(rng, H, W, 40)
    diff, _ = shade(band_h, 9)
    band_col = lerp((52, 26, 10), (120, 66, 28), fnoise(rng, H, W, 120)) * (1 + 1.4 * diff)[..., None]
    rgb = drop_shadow(rgb, band, 0, 0, 14, 0.55)
    rgb = put(rgb, band, band_col)
    # runes down the band and on the top and bottom plaques, cut in
    # stacked runes down each side band, one word above the middle notch and one below
    runes = canvas(W, H)
    f = font("NotoSansRunic-Regular.ttf", 0.036 * W * SS)
    d = ImageDraw.Draw(runes)
    step = 0.042 * H
    for x in (inset / 2, W - inset / 2):
        for word, yc in ((RUNES[:5], H / 2 - 0.27 * H), (RUNES[5:], H / 2 + 0.27 * H)):
            for k, ch in enumerate(word):
                d.text((x * SS, (yc + (k - 2) * step) * SS), ch, font=f, fill=255, anchor="mm")
    m = down(runes, W, H)
    rgb = put(rgb, m * 0.85, np.array([225, 170, 95], np.float32) * (0.75 + 0.25 * fnoise(rng, H, W, 30))[..., None])
    for y in (inset / 2 + 0.011 * H, H - inset / 2 - 0.011 * H):
        m, _ = text_mask(W, H, "ᚷᚱᚢᛞᚷ" if y < H / 2 else "ᛖᛒᛟᚱᚾ", "NotoSansRunic-Regular.ttf", W / 2, y, 0.2 * W,
                         0.03 * W)
        rgb = put(rgb, m * 0.85, np.array([225, 170, 95], np.float32))

    # the emblem, big and low-relief, behind the title
    solid, fuller, gouges = emblem_masks(W, H, W / 2, 0.475 * H, 0.66 * H)
    body = solid * (1 - ndimage.grey_dilation(gouges, size=(3, 3)))
    eh = bevel(body, 7) * 0.8 - 0.12 * ndimage.gaussian_filter(fuller, 1.5)
    diff, _ = shade(eh + 0.08 * fnoise(rng, H, W, 25), 8)
    ecol = lerp((92, 38, 14), (150, 72, 30), blot) * (1 + 1.3 * diff)[..., None]
    rgb = drop_shadow(rgb, body, 5, 6, 6, 0.45)
    rgb = put(rgb, body * 0.92, ecol)
    rgb = carve_gouges(rgb, gouges, np.array([70, 34, 12], np.float32))

    # tagline, rule and title
    rgb = title_block(rgb, W, H, rng, 0.44 * H, gold=True)
    return rgb


def title_block(rgb, W, H, rng, cy, gold=False, iron=False, silver=False, U=None):
    U = U or W
    tag_y = cy - 0.075 * H
    if gold:
        tag, _ = text_mask(W, H, TAGLINE, "PirataOne-Regular.ttf", W / 2, tag_y, 0.5 * W, 0.05 * W, 0.02)
        rgb = drop_shadow(rgb, tag, 2, 3, 2, 0.6)
        rgb = put(rgb, tag, np.array([40, 22, 10], np.float32))
        title, tw = text_mask(W, H, TITLE, "IMFellEnglishSC-Regular.ttf", W / 2, cy, 0.86 * W, 0.2 * W, 0.0)
        rule_y, rule_c = cy - 0.045 * H, np.array([40, 22, 10], np.float32)
    elif iron:
        tag, _ = text_mask(W, H, TAGLINE, "PirataOne-Regular.ttf", W / 2, tag_y, 0.5 * W, 0.05 * W, 0.02)
        rgb = drop_shadow(rgb, tag, 2, 2, 2, 0.4)
        rgb = put(rgb, tag, np.array([52, 40, 34], np.float32))
        title, tw = text_mask(W, H, TITLE, "IMFellEnglishSC-Regular.ttf", W / 2, cy, 0.86 * W, 0.2 * W, 0.0)
        rule_y, rule_c = cy - 0.045 * H, np.array([52, 40, 34], np.float32)
    else:
        tag, _ = text_mask(W, H, TAGLINE, "EBGaramond-Regular.ttf", W / 2, cy - 0.0733 * U, 0.45 * U, 0.034 * U, 0.04)
        rgb = put(rgb, tag, np.array([196, 196, 200], np.float32))
        title, tw = text_mask(W, H, TITLE, "IMFellEnglishSC-Regular.ttf", W / 2, cy, 0.78 * U, 0.13 * U, 0.12)
        rule_y, rule_c = None, None
    if rule_y is not None:
        rule = canvas(W, H)
        ImageDraw.Draw(rule).rectangle([(W / 2 - tw * 0.53) * SS, (rule_y - 1.5) * SS, (W / 2 + tw * 0.53) * SS,
                                        (rule_y + 1.5) * SS], fill=255)
        rule = down(rule, W, H)
        rgb = put(rgb, rule, rule_c)

    th = bevel(title, 5 if not silver else 2.5)
    if gold:
        rgb = drop_shadow(rgb, title, 6, 8, 5, 0.75)
        out = ndimage.grey_dilation(title, size=(7, 7))
        rgb = put(rgb, out, np.array([30, 16, 6], np.float32))
        y = np.linspace(0, 1, H, dtype=np.float32)[:, None] * np.ones((1, W), np.float32)
        band = np.clip((y - (cy / H - 0.04)) / 0.08, 0, 1)
        col = lerp((255, 244, 200), (176, 112, 30), band)
        diff, spec = shade(th, 7)
        col = col * (1 + 1.4 * diff)[..., None] + (spec ** 30)[..., None] * 120
    elif iron:
        rgb = drop_shadow(rgb, title, 6, 8, 6, 0.6)
        col = iron_surface(rng, W, H, th)
    else:
        rgb = drop_shadow(rgb, title, 2, 3, 3, 0.7)
        boxes = LAYOUT[TITLE]
        col = silver_surface(rng, W, H, th, min(b[1] for b in boxes), max(b[3] for b in boxes))
    return put(rgb, title, np.clip(col, 0, 255))


def silver_surface(rng, W, H, height, y0, y1, along="x"):
    """Skyrim-cover silver: cool, brushed (along x or y), bright at the top of the piece and steel grey at its foot,
    hard glints."""
    brushed = ndimage.gaussian_filter(rng.random((H, W)).astype(np.float32), (0.6, 14) if along == "x" else (14, 0.6))
    brushed = (brushed - brushed.mean()) / (brushed.std() + 1e-6)
    y = np.arange(H, dtype=np.float32)[:, None]
    g = np.clip((y - y0) / max(y1 - y0, 1.0), 0, 1) * np.ones((1, W), np.float32)
    col = lerp((212, 215, 221), (100, 104, 112), g ** 0.9)
    col = col * (1 + 0.05 * brushed)[..., None]
    diff, spec = shade(height, 6)
    return col * (1 + 1.5 * diff)[..., None] + (spec ** 50)[..., None] * 140


def iron_surface(rng, W, H, height):
    """Dark pitted iron with red-hot veins in its cracks."""
    grain = fnoise(rng, H, W, 20)
    vein_n = fnoise(rng, H, W, 55, octaves=5)
    veins = np.clip(1 - np.abs(vein_n - 0.5) / 0.018, 0, 1) * (fnoise(rng, H, W, 90) > 0.45)
    pits = fnoise(rng, H, W, 6, octaves=3)
    hgt = height - 0.15 * veins + 0.05 * pits
    col = lerp((38, 34, 33), (98, 92, 88), 0.3 + 0.6 * grain)
    diff, spec = shade(hgt, 9)
    col = col * (1 + 1.7 * diff)[..., None] + (spec ** 25)[..., None] * 70
    col = put(col, veins * 0.9, np.array([160, 34, 18], np.float32))
    return col


def look_cloth(W, H, rng):
    """Off-white torn cloth over a plaster wall, dark iron letters and emblem with red veins."""
    weave = (np.sin(np.arange(W) * 1.9)[None, :] * np.sin(np.arange(H) * 1.9)[:, None]) * 0.5 + 0.5
    stains = fnoise(rng, H, W, 200)
    fine = fnoise(rng, H, W, 10, octaves=3)
    rgb = lerp((205, 196, 170), (240, 235, 218), np.clip(0.55 + 0.45 * stains - 0.08 * weave - 0.1 * fine, 0, 1))
    rgb *= vignette(W, H, 2.5, 0.25)[..., None]
    # tears: jagged holes with the cloth lifted around them, never under the title or emblem
    keep = np.zeros((H, W), bool)
    keep[int(0.2 * H):int(0.36 * H), int(0.05 * W):int(0.95 * W)] = True
    keep[int(0.38 * H):int(0.78 * H), int(0.3 * W):int(0.7 * W)] = True
    tears = canvas(W, H)
    d = ImageDraw.Draw(tears)
    for _ in range(70):
        x, y = rng.random() * W, rng.random() * H
        if keep[min(int(y), H - 1), min(int(x), W - 1)]:
            continue
        s_ = rng.uniform(3, 11) * (2.2 if rng.random() < 0.12 else 1) * W / 900
        ang = rng.uniform(-0.6, 0.6) + (np.pi / 2 if rng.random() < 0.3 else 0)
        pts = []
        for k in range(16):
            a_ = k / 16 * 2 * np.pi
            rr = s_ * rng.uniform(0.35, 1.0)
            px, py = np.cos(a_) * rr * 1.9, np.sin(a_) * rr * 0.75
            pts.append(((x + px * np.cos(ang) - py * np.sin(ang)) * SS, (y + px * np.sin(ang) + py * np.cos(ang)) * SS))
        d.polygon(pts, fill=255)
    tears = down(tears, W, H)
    rim = np.clip(ndimage.grey_dilation(tears, size=(5, 5)) - tears, 0, 1)
    inner_shadow = np.clip(tears - ndimage.shift(tears, (4, 3), order=1), 0, 1)
    hole = lerp((58, 44, 34), (96, 76, 58), fnoise(rng, H, W, 12))
    rgb = drop_shadow(rgb, tears, -2, -2, 3, 0.25)
    rgb = put(rgb, tears, hole)
    rgb *= (1 - 0.6 * ndimage.gaussian_filter(inner_shadow, 1.5) * tears)[..., None]
    rgb = put(rgb, rim * 0.7, np.array([250, 247, 236], np.float32))
    # soft folds in the cloth
    folds = fnoise(rng, H, W, 260, octaves=3)
    diff, _ = shade(folds * 6, 3)
    rgb *= (1 + 0.6 * diff)[..., None]

    rgb = title_block(rgb, W, H, rng, 0.29 * H, iron=True)
    solid, fuller, gouges = emblem_masks(W, H, W / 2, 0.585 * H, 0.42 * H)
    body = solid * (1 - ndimage.grey_dilation(gouges, size=(3, 3)))
    eh = bevel(body, 6) - 0.12 * ndimage.gaussian_filter(fuller, 1.5)
    rgb = drop_shadow(rgb, body, 8, 10, 7, 0.55)
    rgb = put(rgb, body, np.clip(iron_surface(rng, W, H, eh), 0, 255))
    rgb = carve_gouges(rgb, gouges, np.array([120, 30, 18], np.float32))
    return rgb


def look_leather(W, H, rng, blood=False):
    """Black leather, a silver title with wide tracking, the sword in silver below (no claw marks). Any shape: on a wide image the
    cover's middle keeps its 3:4 proportions (unit U) and the leather runs on to the sides."""
    U = min(W, 0.75 * H)
    if W > H:  # a wide thumbnail: everything a size up
        U *= 1.2
        tcy, ecy, esize = 0.25 * H, 0.62 * H, 0.5 * U
    else:
        tcy, ecy, esize = 0.255 * H, 0.55 * H, 0.34 * H
    grain = fnoise(rng, H, W, 7, octaves=3)
    cells = ndimage.gaussian_filter((fnoise(rng, H, W, 4, octaves=2) > 0.55).astype(np.float32), 1.2)
    scuff = fnoise(rng, H, W, 180)
    rgb = lerp((14, 14, 15), (44, 44, 46), np.clip(0.25 * grain + 0.25 * cells + 0.5 * scuff, 0, 1))
    hgt = 0.4 * cells + 0.2 * grain
    diff, spec = shade(hgt, 3)
    rgb = rgb * (1 + 0.8 * diff)[..., None] + (spec ** 60)[..., None] * 18
    rgb *= (vignette(W, H, 1.6, 0.55) * 1.15)[..., None]
    # worn binding edge
    edge = np.zeros((H, W), np.float32)
    e = int(0.03 * U)
    edge[:e, :], edge[-e:, :], edge[:, :e], edge[:, -e:] = 1, 1, 1, 1
    edge = ndimage.gaussian_filter(edge, e * 0.6)
    rgb *= (1 - 0.5 * edge)[..., None]

    rgb = title_block(rgb, W, H, rng, tcy, silver=True, U=U)
    if blood:  # blood lies on the silver of the letters and the sword, never on the leather
        letters, _ = text_mask(W, H, TITLE, "IMFellEnglishSC-Regular.ttf", W / 2, tcy, 0.78 * U, 0.13 * U, 0.12)
        title_spots, sword_spots = leather_blood_spots(W, H, U, ecy, esize)
        rgb = apply_blood(rgb, blood_mask(W, H, rng, title_spots) * letters, rng, W, H)
    solid, fuller, _ = emblem_masks(W, H, W / 2, ecy, esize)  # no claw marks on this cover
    body = solid
    eh = bevel(body, 4) - 0.35 * ndimage.gaussian_filter(fuller, 1.5)
    rgb = drop_shadow(rgb, body, 3, 4, 4, 0.8)
    col = silver_surface(rng, W, H, eh, ecy - 0.5 * esize, ecy + 0.5 * esize, along="y")
    rgb = put(rgb, body, np.clip(col, 0, 255))
    if blood:
        rgb = apply_blood(rgb, blood_mask(W, H, rng, sword_spots) * body, rng, W, H)
    return rgb


def leather_blood_spots(W, H, U, ecy, esize):
    """Where the blood landed: the feet of B, O, R and N, the guard right of the grip, the blade's right edge by the
    claw marks, and near its point. Returns (title spots, sword spots)."""
    boxes = LAYOUT[TITLE]
    spots = []
    s = U / 1200
    for i, (r, n, drip) in zip(range(6, 10), ((18, 28, 0.6), (21, 34, 0.8), (17, 26, 0.5), (22, 36, 0.9))):
        x0, top, x1, base = boxes[i]
        spots.append((x0 + (x1 - x0) * 0.62, base - (base - top) * 0.15, r * s, n, drip))
        spots.append((x0 + (x1 - x0) * 0.35, base - (base - top) * 0.55, r * 0.45 * s, n // 2, 0.3))
    ex = lambda x: W / 2 + x * esize
    ey = lambda y: ecy + y * esize
    sword = [(ex(0.06), ey(-0.322), 14 * s, 26, 0.3),   # the guard, right of the grip
              (ex(0.015), ey(-0.235), 6 * s, 12, 0.0),   # flecks on the blade's root
              (ex(0.055), ey(0.06), 15 * s, 24, 0.7),    # the right edge, between the claw marks
              (ex(0.06), ey(0.15), 17 * s, 28, 0.8),
              (ex(0.045), ey(0.36), 16 * s, 22, 1.0)]    # near the point, running down to it
    return spots, sword  # the sword's blood is kept to the metal


# ----------------------------------------------------------------------------------------------------------- blood
SPRAY = np.array([-0.78, 0.62])  # the way the spray flew: from the upper right, down to the left


def blood_mask(W, H, rng, spots):
    """A spatter: for each spot (x, y, r px, drops, drip chance) a lumpy pool, a spray of drops strung out along
    SPRAY with tails, and now and then a drip running down. Returns 0..1."""
    m = canvas(W, H)
    d = ImageDraw.Draw(m)

    def drop(x, y, r, tail):
        d.ellipse([(x - r) * SS, (y - r) * SS, (x + r) * SS, (y + r) * SS], fill=255)
        if tail > 0:
            nx, ny = -SPRAY[1], SPRAY[0]
            tip = (x + SPRAY[0] * tail, y + SPRAY[1] * tail)
            d.polygon([((x + nx * r * 0.9) * SS, (y + ny * r * 0.9) * SS), (tip[0] * SS, tip[1] * SS),
                       ((x - nx * r * 0.9) * SS, (y - ny * r * 0.9) * SS)], fill=255)

    for x, y, r, n, drip in spots:
        for _ in range(int(rng.integers(6, 10))):         # the pool: overlapping blobs, strung along the spray
            t, side = rng.normal(0, 0.45) * r, rng.normal(0, 0.25) * r
            drop(x + SPRAY[0] * t - SPRAY[1] * side, y + SPRAY[1] * t + SPRAY[0] * side,
                 r * rng.uniform(0.22, 0.45), 0)
        ang0 = np.arctan2(SPRAY[1], SPRAY[0])
        for _ in range(int(rng.integers(5, 10))):         # spikes thrown out of the pool, mostly with the spray
            a = ang0 + rng.normal(0, 0.7)
            L = r * rng.uniform(0.6, 1.6)
            w = r * rng.uniform(0.05, 0.11)
            bx, by = x + np.cos(a) * r * 0.25, y + np.sin(a) * r * 0.25
            nx, ny = -np.sin(a), np.cos(a)
            tx, ty = bx + np.cos(a) * L, by + np.sin(a) * L
            d.polygon([((bx + nx * w) * SS, (by + ny * w) * SS), (tx * SS, ty * SS),
                       ((bx - nx * w) * SS, (by - ny * w) * SS)], fill=255)
            drop(tx + np.cos(a) * w * 2, ty + np.sin(a) * w * 2, w * rng.uniform(0.7, 1.3), 0)
        for _ in range(n):                                   # the spray, flung on along SPRAY and to the sides
            t = rng.gamma(1.6, 1.1) * r
            side = rng.normal(0, 0.8) * r
            dx = x + SPRAY[0] * t - SPRAY[1] * side
            dy = y + SPRAY[1] * t + SPRAY[0] * side
            rr = max(1.0, r * 0.2 * rng.uniform(0.2, 1.0) * np.exp(-t / (3.0 * r)))
            drop(dx, dy, rr, rr * rng.uniform(1.0, 3.5))
        for _ in range(n * 4):                               # the mist: fine flecks well past the pool
            t = rng.gamma(1.3, 1.6) * r
            side = rng.normal(0, 1.4) * r
            rr = rng.uniform(0.5, 1.6)
            drop(x + SPRAY[0] * t - SPRAY[1] * side, y + SPRAY[1] * t + SPRAY[0] * side, rr,
                 rr * rng.uniform(0.5, 4.0))
        for _ in range(int(rng.integers(2, 5))):             # long flung streaks, thin, ending in a fleck
            a = np.arctan2(SPRAY[1], SPRAY[0]) + rng.normal(0, 0.35)
            L, w = r * rng.uniform(1.5, 3.2), rng.uniform(0.8, 1.6)
            bx, by = x + np.cos(a) * r * 0.4, y + np.sin(a) * r * 0.4
            nx, ny = -np.sin(a), np.cos(a)
            tx, ty = bx + np.cos(a) * L, by + np.sin(a) * L
            d.polygon([((bx + nx * w) * SS, (by + ny * w) * SS), ((tx + nx * w * 0.5) * SS, (ty + ny * w * 0.5) * SS),
                       ((tx - nx * w * 0.5) * SS, (ty - ny * w * 0.5) * SS), ((bx - nx * w) * SS, (by - ny * w) * SS)],
                      fill=255)
            drop(tx, ty, w * 1.6, 0)
        if rng.random() < drip:                              # a drip running down from the pool
            w = r * rng.uniform(0.09, 0.14)
            x0, y0, L = x + rng.uniform(-0.2, 0.2) * r, y + 0.2 * r, r * rng.uniform(1.2, 2.6)
            pts_l, pts_r = [], []
            for t in np.linspace(0, 1, 20):
                xx = x0 + 0.04 * r * np.sin(t * 5)
                ww = w * (1 - 0.35 * t)
                pts_l.append(((xx - ww) * SS, (y0 + L * t) * SS))
                pts_r.append(((xx + ww) * SS, (y0 + L * t) * SS))
            d.polygon(pts_l + pts_r[::-1], fill=255)
            drop(x0, y0 + L, w * 1.5, 0)
    mask = down(m, W, H)
    # ragged, organic edges
    mask = np.clip((ndimage.gaussian_filter(mask, 0.6) - 0.5 + 0.1 * (fnoise(rng, H, W, 3, octaves=2) - 0.5)) * 4 + 0.5,
                   0, 1)
    return mask


def apply_blood(rgb, mask, rng, W, H):
    """Wet blood: deep red where it pools thick, brighter red at thin edges, a dark rim and glints of light."""
    thick = ndimage.gaussian_filter(mask, 2.0)
    H_ = np.clip(thick, 0, 1) ** 0.7
    col = lerp((150, 12, 14), (62, 2, 5), np.clip(thick * 1.3, 0, 1))
    col *= (0.85 + 0.3 * fnoise(rng, H, W, 14, octaves=3))[..., None]
    diff, spec = shade(H_ * 1.2, 5)
    col = col * (1 + 0.5 * diff)[..., None] + ((spec ** 90) * 120)[..., None]
    rim = np.clip(mask - ndimage.grey_erosion(mask, size=(3, 3)), 0, 1)
    col = col * (1 - 0.35 * rim)[..., None]
    rgb = drop_shadow(rgb, mask, 1, 1.5, 1.2, 0.5)
    return put(rgb, mask * 0.95, np.clip(col, 0, 255))


LOOKS = {"parchment": look_parchment, "cloth": look_cloth, "leather": look_leather}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=str(ROOT / "dist" / "nexus" / "images"))
    ap.add_argument("--size", default="1200x1600")
    ap.add_argument("--looks", default=",".join(LOOKS))
    ap.add_argument("--seed", type=int, default=7)
    a = ap.parse_args()
    W, H = (int(v) for v in a.size.lower().split("x"))
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    for name in a.looks.split(","):
        rng = np.random.default_rng(a.seed)
        if name == "leather_blood":
            rgb = look_leather(W, H, rng, blood=True)
        else:
            rgb = LOOKS[name](W, H, rng)
        path = out / f"box_{name}{'_wide' if W > H else ''}.png"
        Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8)).save(path)
        print(path)


if __name__ == "__main__":
    main()
