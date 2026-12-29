"""Turns a render into a backdrop: the deep navy of the menu, low contrast, dark edges.

    python grade.py wall|hall RENDER.png OUT.jpg [WIDTH]
"""
import sys

import numpy as np
from PIL import Image
from scipy import ndimage as ndi

what, src, out = sys.argv[1:4]
im = Image.open(src).convert("RGB")
if len(sys.argv) > 4:
    w = int(sys.argv[4])
    im = im.resize((w, w * 3 // 8), Image.LANCZOS)
a = np.asarray(im).astype(np.float32) / 255
h, w = a.shape[:2]
v, u = np.mgrid[0:h, 0:w].astype(np.float32)
v, u = v / h, (u / w - .5) * 2.667          # u in page heights from the middle
lum = a @ np.array([.25, .5, .25], np.float32)
lum = .82 * lum + .18 * ndi.gaussian_filter(lum, h * .02)   # a breath of haze over the detail
if what == "wall":
    light = np.exp(-((np.abs(u) / 1.12) ** 3)) * (1 - .45 * np.clip((v - .62) / .38, 0, 1)) * (.35 + .65 * np.clip((v - .04) / .16, 0, 1))
    t = 1.02 * (1 - np.exp(-2.0 * lum ** 1.15)) * light
else:
    light = .55 + .45 * np.exp(-(((u - .50) / .75) ** 2))
    light *= (1 - .35 * np.clip((v - .7) / .3, 0, 1)) * (.7 + .3 * np.clip(v / .2, 0, 1))
    t = np.clip(lum / .72, 0, 1.2) ** 1.15 * light
stops = np.array([0, .25, .55, 1.0])
ramp = np.array([[5, 8, 12], [11, 19, 26], [20, 34, 45], [46, 70, 84]], np.float32)
rgb = np.stack([np.interp(t, stops, ramp[:, c]) for c in range(3)], -1)
rgb += np.random.default_rng(3).normal(0, .9, (h, w, 1))     # grain: no bands in the dark
Image.fromarray(np.clip(rgb + .5, 0, 255).astype(np.uint8)).save(out, quality=90, subsampling=0, optimize=True)
print(out, rgb.mean((0, 1)).round(1))
