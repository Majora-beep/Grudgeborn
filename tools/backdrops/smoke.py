"""The Reputation page's smoke: soft billows as see-through PNGs that repeat sideways, so the page can let them drift.

    python smoke.py OUTDIR        smoke.png (white), soot.png (black), mist.png (white, lying on the ground)
"""
import sys
from pathlib import Path

import numpy as np
from PIL import Image
from scipy import ndimage as ndi

W, H = 1024, 640
rng = np.random.default_rng(5)


def field(beta, seed):
    """Noise that repeats both ways."""
    r = np.random.default_rng(seed)
    fy, fx = np.fft.fftfreq(H)[:, None] * H, np.fft.rfftfreq(W)[None] * W * (H / W)
    k = np.hypot(fx, fy)
    k[0, 0] = 1
    amp = k ** -beta * (k > 1.2)
    n = np.fft.irfft2(np.fft.rfft2(r.normal(size=(H, W))) * amp, s=(H, W))
    return n / n.std()


yy, xx = np.mgrid[0:H, 0:W].astype(float)
n = field(2.15, 1)
for s in (2, 3):                                    # folded over itself: billows, not clouds
    dx, dy = field(2.3, s * 10) * 20, field(2.3, s * 10 + 1) * 16
    n = ndi.map_coordinates(n, [(yy + dy) % H, (xx + dx) % W], order=1, mode="wrap")
n = ndi.gaussian_filter(n, 3, mode="wrap")
n = (n - n.mean()) / n.std()
billow = np.clip(.42 + .30 * n, 0, 1) ** 1.35
out = Path(sys.argv[1])


def save(name, grey, a):
    a = np.clip(a * 255 + rng.uniform(-.5, .5, a.shape), 0, 255).astype(np.uint8)
    Image.merge("LA", (Image.fromarray(np.full(a.shape, grey, np.uint8)), Image.fromarray(a))).save(out / name, optimize=True)


v = yy / H
save("smoke.png", 255, billow * .8)
save("soot.png", 0, np.clip(billow * 1.25 - .12, 0, 1))
rise = np.clip((v - .10 - .30 * (1 - billow)) / .55, 0, 1)      # its top is torn, its foot is thick
save("mist.png", 255, rise * rise * (3 - 2 * rise) * (.62 + .38 * billow))
