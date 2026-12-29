"""Carvings for the barrow hall behind a person's page, as height maps. Drawn here; nothing is taken from the game's files.

    python relief.py bands|words OUT.npy [PREVIEW.png] [PIXELS PER UNIT, 1300]

bands: the plait and the claw marks that go round the pillars.
words: the far wall, dragon script under a carved dragon's head.

Units: x 0..3 across, y 0..1 down. Shapes are drawn as masks and puffed up like shallow carving. render.py lights it.
"""
import sys

import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage as ndi

WHAT, ARGS = sys.argv[1], sys.argv[1:]
S = int(ARGS[3]) if len(ARGS) > 3 else 1300  # pixels per unit
W, H = 3 * S, S
rng = np.random.default_rng(7)
height = np.zeros((H, W), np.float32)


def spline(pts, n=24, closed=False):
    p = np.asarray(pts, float)
    q = np.vstack([p[-1], p, p[0], p[1]]) if closed else np.vstack([2 * p[0] - p[1], p, 2 * p[-1] - p[-2]])
    out = []
    for i in range(1, len(q) - 2):
        t = np.linspace(0, 1, n, endpoint=False)[:, None]
        a, b, c, d = q[i - 1], q[i], q[i + 1], q[i + 2]
        out.append(.5 * (2 * b + (c - a) * t + (2 * a - 5 * b + 4 * c - d) * t ** 2 + (3 * b - a - 3 * c + d) * t ** 3))
    if not closed:
        out.append(p[-1:])
    return np.vstack(out)


class Mask:
    """One layer's silhouette, cropped to where it is drawn."""

    def __init__(self):
        self.im = Image.new("L", (W, H), 0)
        self.d = ImageDraw.Draw(self.im)

    def poly(self, pts, v=255):
        self.d.polygon([(x * S, y * S) for x, y in pts], fill=v)
        return self

    def limb(self, pts, widths, v=255, n=24):
        """A tapered stroke: `widths` are radii, spread along the curve."""
        c = spline(pts, n)
        r = np.interp(np.linspace(0, 1, len(c)), np.linspace(0, 1, len(widths)), widths)
        for (x0, y0), (x1, y1), r0, r1 in zip(c[:-1], c[1:], r[:-1], r[1:]):
            k = max(1, int(np.hypot(x1 - x0, y1 - y0) * S / max(1.5, min(r0, r1) * S * .3)))
            for t in np.linspace(0, 1, k + 1):
                x, y, q = (x0 + (x1 - x0) * t) * S, (y0 + (y1 - y0) * t) * S, (r0 + (r1 - r0) * t) * S
                self.d.ellipse([x - q, y - q, x + q, y + q], fill=v)
        return self

    def disc(self, x, y, r, v=255):
        self.d.ellipse([(x - r) * S, (y - r) * S, (x + r) * S, (y + r) * S], fill=v)
        return self

    def box(self, x0, y0, x1, y1, v=255):
        self.d.rectangle([x0 * S, y0 * S, x1 * S, y1 * S], fill=v)
        return self

    @property
    def on(self):
        return np.asarray(self.im) > 127


def carve(mask, base, puff, round_=.02, texture=None):
    """Raise the mask out of the wall: `base` high at its edge, `puff` more inside, rounded over `round_`."""
    m = mask.on if isinstance(mask, Mask) else mask
    ys, xs = np.nonzero(m)
    if not len(ys):
        return
    a, b, c, d = max(0, ys.min() - 2), ys.max() + 3, max(0, xs.min() - 2), xs.max() + 3
    sub = m[a:b, c:d]
    t = np.clip(ndi.distance_transform_edt(sub) / (round_ * S), 0, 1)
    h = base + puff * np.sqrt(1 - (1 - t) ** 2)
    if texture is not None:
        h = h + texture[a:b, c:d] * t
    view = height[a:b, c:d]
    view[sub] = np.maximum(view[sub], h[sub])


def cut(mask, depth, round_=.004):
    """Engrave."""
    m = mask.on if isinstance(mask, Mask) else mask
    ys, xs = np.nonzero(m)
    if not len(ys):
        return
    box = np.s_[max(0, ys.min() - 2):ys.max() + 3, max(0, xs.min() - 2):xs.max() + 3]
    height[box] -= depth * np.clip(ndi.distance_transform_edt(m[box]) / (round_ * S), 0, 1)


yy, xx = np.mgrid[0:H, 0:W].astype(np.float32) / S


def scales(size, amp):
    """Overlapping scales, pointing down."""
    row = np.floor(yy / size)
    u = (xx / size + .5 * (row % 2)) % 1 - .5
    v = yy / size - row
    return (amp * (1 - np.clip(np.hypot(u * 1.5, v), 0, 1.1))).astype(np.float32)


def claw(x, y, r, a0, base, puff, n=3):
    for a in np.linspace(a0 - .7, a0 + .7, n):
        dx, dy = np.cos(a), np.sin(a)
        carve(Mask().limb([(x, y), (x + dx * r * .6, y + dy * r * .6), (x + dx * r * 1.15, y + dy * r * 1.15 + r * .25)], [r * .24, r * .2, r * .03]), base, puff, r * .18)


def band(y0, y1, kind):
    """A border: plaited knotwork, or cut marks like claws in stone."""
    carve(Mask().box(0, y0, 3, y1), .030, .006, .004)
    for y in (y0, y1):
        carve(Mask().box(0, y - .006, 3, y + .006), .040, .014, .006)
    mid, a = (y0 + y1) / 2, (y1 - y0) * .29
    if kind == "plait":
        n = 60
        x = np.linspace(-.02, 3.02, n * 24)
        for ph in (0, 2 * np.pi / 3, 4 * np.pi / 3):
            for i in range(0, len(x) - 12, 12):
                xs = x[i:i + 14]
                over = np.cos(2 * (xs[7] * 2 * np.pi * 7.5) + ph * 2) * .006
                carve(Mask().limb(list(zip(xs[::4], mid + a * np.sin(xs[::4] * 2 * np.pi * 7.5 + ph))), [a * .22, a * .22], n=5), .036 + over, .016, a * .2)
    else:
        x = .03
        while x < 2.98:
            g = Mask()
            for _ in range(rng.integers(2, 5)):
                dx, l = rng.uniform(-.008, .022), rng.uniform(.5, 1) * a
                sl = rng.choice([-.3, 0, .3, .5])
                g.limb([(x + dx, mid - l), (x + dx + sl * l * .5, mid), (x + dx + sl * l, mid + l * .9)], [.0048, .0034, .0008], n=6)
            cut(g, .022, .003)
            x += rng.uniform(.034, .052)


if WHAT == "bands":
    band(.022, .088, "plait")
    band(.905, .965, "claws")
else:
    # The middle third is what the hall shows: a rounded slab of script, a dragon's head over it, claws holding its sides.
    slab = Mask().poly(spline([(1.06, .97), (1.04, .60), (1.10, .36), (1.27, .25), (1.50, .22), (1.73, .25), (1.90, .36), (1.96, .60), (1.94, .97)], 16))
    carve(slab, .040, .030, .03)
    inner = ndi.binary_erosion(slab.on[::4, ::4], iterations=max(1, int(.045 * S / 4)))
    y = .400
    while y < .93:                                        # the script, line by line
        cut(Mask().limb([(1.12, y + .034), (1.88, y + .034)], [.0012, .0012], n=4), .008, .002)
        x = 1.10
        while x < 1.90:
            if inner[min(int(y * S / 4), inner.shape[0] - 1), int(x * S / 4)] and rng.random() > .14:
                g = Mask()
                for _ in range(rng.integers(2, 5)):
                    dx, l, sl = rng.uniform(-.008, .014), rng.uniform(.010, .021), rng.choice([-.5, 0, .4, .8])
                    g.limb([(x + dx, y - l), (x + dx + sl * l * .5, y), (x + dx + sl * l, y + l)], [.0046, .0032, .0006], n=5)
                cut(g, .034, .003)
            x += rng.uniform(.026, .036)
        y += .072
    # the head, seen from the front
    F = lambda pts: spline([(1.5 + a, b) for a, b in pts], 10, True)
    for q in (-1, 1):
        for x0, y0, l in ((.07, .10, 1.0), (.10, .15, .8), (.105, .205, .55)):
            carve(Mask().limb([(1.5 + q * x0, y0), (1.5 + q * (x0 + .12 * l), y0 - .035 * l), (1.5 + q * (x0 + .24 * l), y0 - .01), (1.5 + q * (x0 + .33 * l), y0 - .10 * l)],
                              [.030, .025, .016, .002]), .070, .050, .024)
    carve(Mask().poly(F([(-.115, .09), (0, .055), (.115, .09), (.125, .18), (.075, .27), (.055, .345), (0, .365), (-.055, .345), (-.075, .27), (-.125, .18)])), .090, .080, .07)
    carve(Mask().limb([(1.5, .075), (1.5, .20), (1.5, .335)], [.022, .018, .030]), .165, .030, .02)
    for q in (-1, 1):
        carve(Mask().limb([(1.5 + q * .115, .125), (1.5 + q * .07, .150), (1.5 + q * .022, .185)], [.018, .018, .008]), .165, .032, .014)
        cut(Mask().limb([(1.5 + q * .092, .172), (1.5 + q * .045, .190)], [.006, .010]), .060, .008)
        cut(Mask().disc(1.5 + q * .024, .325, .008), .035, .006)
        for k, ty in enumerate((.285, .312, .338)):
            carve(Mask().poly([(1.5 + q * (.072 - .009 * k), ty - .008), (1.5 + q * (.060 - .009 * k), ty + .004), (1.5 + q * (.076 - .009 * k), ty + .034)]), .10, .03, .006)
        # claws over the sides of the slab
        carve(Mask().limb([(1.5 + q * .60, .20), (1.5 + q * .53, .30), (1.5 + q * .47, .44)], [.050, .045, .030]), .060, .050, .04, scales(.017, .012))
        claw(1.5 + q * .465, .455, .070, np.pi / 2, .085, .045)

# ---- worn by the ages -----------------------------------------------------------------------------------------------------
height = ndi.gaussian_filter(height, .0011 * S)


def noise(scale, seed):
    r = np.random.default_rng(seed)
    g = r.normal(size=(max(4, int(H / scale)) + 3, max(4, int(W / scale)) + 3)).astype(np.float32)
    n = ndi.zoom(g, (H / (g.shape[0] - 2), W / (g.shape[1] - 2)), order=3)[:H, :W]
    return n / n.std()


rough = sum(noise(s, i) * w for i, (s, w) in enumerate([(320, .0040), (92, .0020), (31, .0009), (9, .0004), (4, .0002)]))
wear = np.clip(noise(200, 50) * .6 + noise(46, 51) * .5 - .9, 0, 1.2)     # where the carving has gone soft
height = height * (1 - .45 * np.clip(wear, 0, 1)) + rough
chips = noise(20, 60) + .7 * noise(7, 61)
height -= .010 * np.clip(chips - 2.35, 0, 1)
for k in range(9):                                                        # cracks
    x, y = rng.uniform(.1, 2.9), rng.uniform(0, .3)
    pts = [(x, y)]
    a = rng.uniform(.9, 2.2)
    for _ in range(rng.integers(20, 60)):
        a += rng.normal() * .35
        a = np.clip(a, .4, 2.7)
        pts.append((pts[-1][0] + np.cos(a) * .012, pts[-1][1] + np.sin(a) * .012))
    cut(Mask().limb(pts, [.0014, .0024, .0006], n=3), .012, .002)
for y in (.30, .50, .70):                                                 # the courses of stone it is cut from
    off = rng.uniform(0, .4)
    cut(Mask().box(0, y - .0011, 3, y + .0011), .006, .002)
    for x in np.arange(off, 3, .46):
        cut(Mask().box(x - .0011, y, x + .0011, y + .2), .006, .002)

np.save(ARGS[1], height.astype(np.float32))
if len(ARGS) > 2:
    gy, gx = np.gradient(height * S)
    n = 1 / np.sqrt(1 + gx ** 2 + gy ** 2)
    ao = np.clip(1 - 9 * np.clip(ndi.gaussian_filter(height, 14) - height, 0, 1), 0, 1)
    lit = np.clip((gy * .75 + gx * .25 + .55) * n, 0, 1.6) * ao
    Image.fromarray((np.clip(lit * 150, 0, 255)).astype(np.uint8)).resize((W // 2, H // 2), Image.LANCZOS).save(ARGS[2])
