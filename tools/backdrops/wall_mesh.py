"""Takes Alduin's Wall out of the player's own Skyrim for render.py: its mesh, flattened to x along, y out, z up.

    blender -b -P wall_mesh.py -- skyhaventempletemplayout01.nif OUT.npz        (needs the PyNifly add-on)

The nif is meshes/architecture/skyhaventemple/ in "Skyrim - Meshes0.bsa"; the textures, skyhavenremanswall02(_n).dds, are
in "Skyrim - Textures1.bsa". Neither is kept in this repository: only the finished picture is.
"""
import sys

import bpy
import numpy as np

nif, out = sys.argv[sys.argv.index("--") + 1:][:2]
bpy.ops.wm.read_homefile(use_empty=True)
bpy.ops.import_scene.pynifly(filepath=nif)
wall = next(o for o in bpy.data.objects if o.type == "MESH" and "remanswall02" in str([dict(o.items())] + [dict(s.material.items()) for s in o.material_slots if s.material]).lower())
me = wall.data
co = np.array([wall.matrix_world @ v.co for v in me.vertices])
me.calc_loop_triangles()
tri = np.array([t.vertices for t in me.loop_triangles])
loop = np.array([t.loops for t in me.loop_triangles])
uv = np.array([d.uv for d in me.uv_layers.active.data])[loop]
# its run: the direction u grows in, level
per = np.zeros((len(co), 2))
per[tri.ravel()] = uv.reshape(-1, 2)
A = np.c_[co[:, :2] - co[:, :2].mean(0), np.ones(len(co))]
along = np.linalg.lstsq(np.c_[per, np.ones(len(co))], co[:, :2], rcond=None)[0][0]
along /= np.linalg.norm(along)
x = co[:, :2] @ along
n = np.array([along[1], -along[0]])
y = co[:, :2] @ n
fn = np.cross(co[tri[:, 1]] - co[tri[:, 0]], co[tri[:, 2]] - co[tri[:, 0]]).sum(0)[:2] @ n
print("faces out along +n" if fn > 0 else "faces out along -n", "size", np.ptp(x), np.ptp(y), np.ptp(co[:, 2]))
if fn < 0:
    y = -y
flip = np.linalg.det(np.array([along, n])) * (1 if fn > 0 else -1)
np.savez(out, x=x - (x.min() + x.max()) / 2, y=y - np.median(y), z=co[:, 2] - co[:, 2].min(), tri=tri, uv=uv)
print("handed", flip)
