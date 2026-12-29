"""Renders the menu's two backdrops with Blender (4.x or 5.x), then grades them with grade.py.

    blender -b -P render.py -- wall WALL.npz,COLOUR.png,NORMAL.png OUT.png [WIDTH] [SAMPLES]
    blender -b -P render.py -- hall BANDS.npy,WORDS.npy OUT.png [WIDTH] [SAMPLES]

wall: Alduin's Wall (wall_mesh.py, and its two textures as PNG) over a stone floor, lit from above, behind the lineups.
      NORMAL.png needs its green channel inverted first: the game's normal maps are DirectX's, Blender reads OpenGL's.
hall: the nave of a Nordic barrow going off into the haze, behind a person's own page.
Both are 8:3 (2.667), so an ultrawide sees all of one and 16:9 its middle. All but the Wall is modelled here.
"""
import math
import sys

import bpy
import numpy as np

args = sys.argv[sys.argv.index("--") + 1:]
what, relief, out = args[:3]
width = int(args[3]) if len(args) > 3 else 3840
samples = int(args[4]) if len(args) > 4 else 128
rng = np.random.default_rng(11)

bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene
sc.render.engine = "CYCLES"
try:
    pref = bpy.context.preferences.addons["cycles"].preferences
    for kind in ("OPTIX", "CUDA", "HIP", "ONEAPI"):
        try:
            pref.compute_device_type = kind
        except TypeError:
            continue
        pref.get_devices()
        if any(d.type == kind for d in pref.devices):
            for d in pref.devices:
                d.use = d.type == kind
            sc.cycles.device = "GPU"
            break
except Exception as e:
    print("CPU:", e)
sc.cycles.samples = samples
sc.cycles.use_denoising = True
sc.cycles.max_bounces = 4
sc.cycles.volume_bounces = 0
sc.render.resolution_x, sc.render.resolution_y = width, width * 3 // 8
sc.render.image_settings.file_format = "PNG"
sc.render.image_settings.color_mode = "RGB"
sc.render.image_settings.color_depth = "16"
sc.view_settings.view_transform = "Standard"
sc.render.filepath = out
world = bpy.data.worlds.new("w")
sc.world = world
world.use_nodes = True
world.node_tree.nodes["Background"].inputs[0].default_value = (.10, .22, .34, 1)
world.node_tree.nodes["Background"].inputs[1].default_value = .025


def stone(name, grey, bump=.4, scale=6.0, rough=.8):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    n, l = m.node_tree.nodes, m.node_tree.links
    b = n["Principled BSDF"]
    b.inputs["Roughness"].default_value = rough
    co = n.new("ShaderNodeTexCoord")
    big, small = n.new("ShaderNodeTexNoise"), n.new("ShaderNodeTexNoise")
    big.inputs["Scale"].default_value, small.inputs["Scale"].default_value = scale * .35, scale * 3
    big.inputs["Detail"].default_value = small.inputs["Detail"].default_value = 9
    ramp = n.new("ShaderNodeMapRange")
    ramp.inputs["From Min"].default_value, ramp.inputs["From Max"].default_value = .3, .7
    ramp.inputs["To Min"].default_value, ramp.inputs["To Max"].default_value = grey * .5, grey * 1.3
    bp = n.new("ShaderNodeBump")
    bp.inputs["Strength"].default_value, bp.inputs["Distance"].default_value = bump, .03
    for t in (big, small):
        l.new(co.outputs["Object"], t.inputs["Vector"])
    l.new(big.outputs[0], ramp.inputs["Value"])
    l.new(ramp.outputs[0], b.inputs["Base Color"])
    l.new(small.outputs[0], bp.inputs["Height"])
    l.new(bp.outputs[0], b.inputs["Normal"])
    return m


def mesh(name, verts, faces, mat, smooth=False):
    me = bpy.data.meshes.new(name)
    me.from_pydata(verts, [], faces)
    me.materials.append(mat)
    o = bpy.data.objects.new(name, me)
    sc.collection.objects.link(o)
    if smooth:
        me.polygons.foreach_set("use_smooth", np.ones(len(me.polygons), bool))
    return o


def box(x0, y0, z0, x1, y1, z1, mat, bevel=.03, jitter=0.0):
    v = [(x, y, z) for x in (x0, x1) for y in (y0, y1) for z in (z0, z1)]
    if jitter:
        v = [tuple(np.array(p) + rng.normal(size=3) * jitter) for p in v]
    o = mesh("box", v, [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)], mat)
    if bevel:
        b = o.modifiers.new("b", "BEVEL")
        b.width, b.segments = bevel, 2
    return o


def grid(name, h, x0, x1, z0, z1, depth, mat, y=0.0, step=1, wrap=None):
    """A height map as a wall facing -y (or bent by wrap(u, v, h) -> xyz)."""
    h = h[::step, ::step]
    r, c = h.shape
    u, v = np.meshgrid(np.linspace(0, 1, c), np.linspace(1, 0, r))
    if wrap:
        co = np.stack(wrap(u, v, h), -1)
    else:
        co = np.stack([x0 + (x1 - x0) * u, y - h * depth, z0 + (z1 - z0) * v], -1)
    i = np.arange(r * c).reshape(r, c)
    q = np.stack([i[1:, :-1], i[1:, 1:], i[:-1, 1:], i[:-1, :-1]], -1).reshape(-1, 4)
    me = bpy.data.meshes.new(name)
    me.vertices.add(r * c)
    me.vertices.foreach_set("co", co.astype(np.float32).ravel())
    me.loops.add(q.size)
    me.loops.foreach_set("vertex_index", q.astype(np.int32).ravel())
    me.polygons.add(len(q))
    me.polygons.foreach_set("loop_start", np.arange(0, q.size, 4, dtype=np.int32))
    me.update(calc_edges=True)
    me.polygons.foreach_set("use_smooth", np.ones(len(q), bool))
    me.materials.append(mat)
    o = bpy.data.objects.new(name, me)
    sc.collection.objects.link(o)
    return o


def floor(x0, x1, y0, y1, mat, z=0.0, rows=1.1):
    y = y0
    while y < y1:
        d = rows * rng.uniform(.75, 1.25)
        x = x0 - rng.uniform(0, 1.5)
        while x < x1:
            w = rng.uniform(1.0, 2.4)
            dz = rng.normal() * .012
            box(x + .012, y + .012, z - .4, x + w - .012, y + d - .012, z + dz, mat, .025, .006)
            x += w
        y += d


def area(loc, look, size, power, color, size_y=None, spread=math.pi):
    li = bpy.data.lights.new("a", "AREA")
    li.energy, li.color, li.size, li.spread = power, color, size, spread
    if size_y:
        li.shape, li.size_y = "RECTANGLE", size_y
    o = bpy.data.objects.new("a", li)
    sc.collection.objects.link(o)
    o.location = loc
    aim(o, look)
    return o


def aim(o, look):
    from mathutils import Vector
    o.rotation_euler = (Vector(look) - o.location).to_track_quat("-Z", "Y").to_euler()


def camera(loc, look, lens, shift=(0, 0)):
    c = bpy.data.cameras.new("c")
    c.lens, c.sensor_width = lens, 36
    c.shift_x, c.shift_y = shift
    o = bpy.data.objects.new("c", c)
    sc.collection.objects.link(o)
    o.location = loc
    aim(o, look)
    sc.camera = o


def haze(x0, y0, z0, x1, y1, z1, density, color=(.55, .75, .95)):
    m = bpy.data.materials.new("haze")
    m.use_nodes = True
    n, l = m.node_tree.nodes, m.node_tree.links
    n.remove(n["Principled BSDF"])
    v = n.new("ShaderNodeVolumePrincipled")
    v.inputs["Color"].default_value = (*color, 1)
    v.inputs["Density"].default_value = density
    v.inputs["Anisotropy"].default_value = .25
    l.new(v.outputs[0], n["Material Output"].inputs["Volume"])
    box(x0, y0, z0, x1, y1, z1, m, 0)


cold, pale = (.42, .70, 1.0), (.70, .87, 1.0)
src = relief.split(",")

if what == "wall":
    w = np.load(src[0])
    k = 27.8 / np.ptp(w["x"])
    foot, wall_h = .90, float(w["z"].max()) * k
    co = np.stack([w["x"] * k, -w["y"] * k, foot + w["z"] * k], -1)      # a little deeper than it is: seen from far off
    m = stone("alduin", .4, 0, 1, .7)
    n, l = m.node_tree.nodes, m.node_tree.links
    for x in [x for x in n if x.type in ("BUMP", "TEX_NOISE", "MAP_RANGE")]:
        n.remove(x)
    col, nor = n.new("ShaderNodeTexImage"), n.new("ShaderNodeTexImage")
    col.image, nor.image = bpy.data.images.load(src[1]), bpy.data.images.load(src[2])
    nor.image.colorspace_settings.name = "Non-Color"
    up = n.new("ShaderNodeMapRange")                       # the carving's own shading is painted on: brought out of near-black stone
    up.inputs["From Min"].default_value, up.inputs["From Max"].default_value = .004, .16
    up.inputs["To Min"].default_value, up.inputs["To Max"].default_value = .01, .80
    grey, nm = n.new("ShaderNodeRGBToBW"), n.new("ShaderNodeNormalMap")
    nm.inputs["Strength"].default_value = .7
    l.new(col.outputs[0], grey.inputs[0])
    l.new(grey.outputs[0], up.inputs["Value"])
    l.new(up.outputs[0], n["Principled BSDF"].inputs["Base Color"])
    l.new(nor.outputs[0], nm.inputs["Color"])
    l.new(nm.outputs[0], n["Principled BSDF"].inputs["Normal"])
    o = mesh("alduin", co.tolist(), w["tri"].tolist(), m, True)
    o.data.uv_layers.new(name="uv").data.foreach_set("uv", w["uv"].astype(np.float32).ravel())
    top = foot + wall_h
    dark = stone("dark", .22, .5, 1.5)
    box(-20, -1.5, -.4, 20, .6, .28, dark, .05)          # two steps up to it, a course of stone over it
    box(-20, -1.0, -.4, 20, .6, .60, dark, .05)
    box(-20, -.55, -.4, 20, .6, foot, dark, .05)
    box(-20, -.45, top, 20, .6, top + .34, dark, .06)
    box(-20, -.60, top + .34, 20, .6, top + .75, dark, .08)
    box(-20, -.50, top + .75, 20, .6, 14, dark, .05)
    floor(-20, 20, -17, -1.5, stone("floor", .20, .5, 1.6, .55))
    for x in (-15.2, 15.2):                              # the hall's own pillars, at the far edges of an ultrawide
        box(x - 1.3, -1.7, 0, x + 1.3, -.2, 14, dark, .12)
        box(x - 1.6, -2.0, 0, x + 1.6, -.1, .9, dark, .1)
    for x in (-19.5, 19.5):
        box(x - 3, -.4, 0, x + 3, .6, 14, dark, .05)
    haze(-23, -18, -1, 23, 3, 14, .012)
    area((0, -9.5, 11.5), (0, 0, 4.2), 15, 1000, cold, 1.2, 1.7)        # the light that rakes down the carving
    area((-9.5, -7, 11), (-9.5, 0, 4), 3.0, 190, pale, .8, 1.5)
    area((9.5, -7, 11), (9.5, 0, 4), 3.0, 190, pale, .8, 1.5)
    area((0, -9, 13), (0, -6.0, 0), 15, 300, cold, 2.0, 1.9)        # and a little on the floor where they stand
    camera((0, -24, 5.0), (0, 0, 5.0), 36 * 24 / 33.0, (0, (3.1 - 5.0) / 33.0))
else:
    H, far = np.load(src[0]), np.load(src[1])
    st, trim = stone("st", .30, 1.0, 1.5), stone("trim", .36, .7, 2.0)
    floor(-13, 13, -5, 46, stone("floor", .20, .5, 1.6, .5), rows=1.4)
    plait, claws = H[int(H.shape[0] * .010):int(H.shape[0] * .100)], H[int(H.shape[0] * .893):int(H.shape[0] * .975)]
    third = H.shape[1] // 3

    def drum(x, y, z0, z1, r, strip, k):
        s = strip[:, (k * 211) % third:(k * 211) % third + third]
        grid("drum", s, 0, 0, 0, 0, 0, trim, step=2, wrap=lambda u, v, h: (
            x + (r + h * 2.2) * np.cos(2 * np.pi * u), y + (r + h * 2.2) * np.sin(2 * np.pi * u), z0 + (z1 - z0) * v))

    def pillar(x, y, k):
        n = 10
        for i, (z0, z1, r) in enumerate([(0, .55, 1.35), (.55, 1.0, 1.15), (6.9, 7.35, 1.15), (7.35, 7.9, 1.42)]):
            a = np.linspace(0, 2 * np.pi, n, endpoint=False) + np.pi / n
            v = [(x + r * math.cos(t), y + r * math.sin(t), z) for z in (z0, z1) for t in a]
            o = mesh("cap", v, [tuple(range(n))[::-1], tuple(range(n, 2 * n))] + [(j, (j + 1) % n, n + (j + 1) % n, n + j) for j in range(n)], st)
            b = o.modifiers.new("b", "BEVEL")
            b.width, b.segments = .05, 2
        drum(x, y, 1.0, 2.3, .92, claws, k)
        drum(x, y, 5.6, 6.9, .92, plait, k + 3)
        z = 2.3
        while z < 5.59:                                  # rough drums of stone between
            d = min(1.1, 5.6 - z)
            v = [(x + .90 * math.cos(t), y + .90 * math.sin(t), q) for q in (z + .015, z + d - .015) for t in np.linspace(0, 2 * np.pi, 40, endpoint=False)]
            o = mesh("d", v, [tuple(range(40))[::-1], tuple(range(40, 80))] + [(j, (j + 1) % 40, 40 + (j + 1) % 40, 40 + j) for j in range(40)], st)
            b = o.modifiers.new("b", "BEVEL")
            b.width, b.segments = .03, 2
            z += d

    def rib(y, span, spring, rise, t, dep):
        """A pointed arch over the nave."""
        for q in (-1, 1):
            R = (span ** 2 + rise ** 2) / (2 * span)
            a1 = math.asin(min(1, rise / R))
            n = 9
            for i in range(n):
                b0, b1 = a1 * i / n + .006, a1 * (i + 1) / n - .006
                p = [(q * max(.01, span - R + r * math.cos(b)), spring + r * math.sin(b)) for b in (b0, b1) for r in (R - t, R)]
                v = [(px, y + s * dep, pz) for s in (-1, 1) for px, pz in p]
                o = mesh("rib", v, [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)], trim)
                b = o.modifiers.new("b", "BEVEL")
                b.width, b.segments = .05, 2

    ys = [1.5 + 6.2 * i for i in range(7)]
    for k, y in enumerate(ys):
        for q in (-1, 1):
            pillar(q * 5.4, y, k * 2 + (q > 0))
            box(q * 9.6 - .7, y - .7, 0, q * 9.6 + .7, y + .7, 14, st, .1)
        rib(y, 5.4, 7.9, 6.2, .75, .55)
    for q in (-1, 1):
        box(q * 5.4 - .5, -4, 7.9, q * 5.4 + .5, 44, 8.6, st, .06)
        box(q * 10.6 - .4, -4, -1, q * 10.6 + .4, 46, 15, st, .06)
        for i in range(6):                               # the dead on their shelves, down the aisles
            for z in (1.0, 2.9, 4.8):
                box(q * 9.5 - .9, ys[i] + 1.1, z, q * 9.5 + .9, ys[i] + 5.1, z + .22, trim, .05, .01)
    # the far wall: a word wall, with steps before it
    c0, c1 = int(far.shape[1] * .335), int(far.shape[1] * .665)
    grid("far", far[:, c0:c1], -5.2, 5.2, .9, 10.9, 6.5, trim, y=43.5, step=2)
    box(-12, 43.4, -1, 12, 45, 16, st, 0)
    for i in range(4):
        box(-5.6 + i * .3, 40.2 + i * .7, -.2, 5.6 - i * .3, 45, .25 * (i + 1), st, .04)
    haze(-14, -5, -1, 14, 47, 16, .030)
    area((0, 39.5, 13), (0, 43.2, 3), 6, 2600, cold, 1.5, 2.2)      # light on the far wall
    for i, p in ((1, 420), (3, 620), (5, 800)):
        area((0, ys[i] + 3.1, 14.5), (0, ys[i] + 3.1, 0), 2.2, p, pale, 1.0, .75)   # shafts from the roof
    area((0, -3.5, 12), (0, 2.0, 0), 5, 260, cold, 2, 1.6)
    # the nave stands right of the middle, behind the figure; his page's text has the dark pillars on the left
    camera((1.5, -8.5, 2.3), (1.5, 20, 2.3), 24, (-.215, .085))

bpy.ops.render.render(write_still=True)
