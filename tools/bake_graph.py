"""Bake A-Life's road and terrain graph of Skyrim from the masters' navmesh (docs/DESIGN.md, "A-Life").

    python -I tools/bake_graph.py                 # writes data/alife_graph.json
    python -I tools/bake_graph.py --png out_dir   # also a picture of each worldspace's graph, to check it by eye
    python -I tools/bake_graph.py --check         # build and report, write nothing

Needs numpy (and Pillow for --png). Read-only on the game files; reads the masters only (Skyrim, Update, the three DLCs; the
cleaned copies LoreRim ships win, as for resolve_forms.py).

Where it comes from:
* Roads: Skyrim has no road records, but the Creation Kit marks road navmesh triangles "Preferred" (NVNM triangle flag
  0x40). Drawn on a map they are exactly the road network. They are joined through shared edges and edge links,
  clustered on a grid, and chains are collapsed into edges that keep their polyline (every point a triangle centroid,
  so a point on a road edge is on the road).
* Wilds: every walkable (non-water) triangle, clustered per exterior cell and per island in it (a cliff top is not the
  valley under it). Cells join where their triangles do.
* Sites: Locations with a map marker or a centre marker in the worldspace (towns, forts, camps, dens...), joined to the
  nearest wild and road nodes. Some of the masters' Locations are copies that still name the original's marker (all three
  Hearthfire homes name Lakeview Manor's): place_of() sorts those out.
* Holds: each exterior cell's own Location (XLCN), up its parent chain to the hold (resolve_forms.World.hold).
"""
import argparse
import json
import math
import struct
import sys
import time
import zlib
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import resolve_forms as rf  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "data/alife_graph.json"
# (key, plugin that defines the worldspace, its editor ID)
WORLDS = [("tamriel", "Skyrim.esm", "Tamriel"), ("solstheim", "Dragonborn.esm", "DLC2SolstheimWorld")]
CELL = 4096.0
ROAD_GRID = 1024.0          # road triangles are clustered on this grid before chains are collapsed
ROAD_SPLIT = 6000.0         # a long road chain keeps a node about this often (a way on and off the road)
ROAD_SPUR = 1500.0          # dead-end spurs shorter than this are dropped (shoulders, bits of yard)
ROAD_MIN = 4000.0           # road pieces shorter than this in all are dropped (a paved courtyard)
ROAD_GAP = 3000.0           # a dead end this close to another road, over walkable ground, is joined to it
WILD_MIN_TRIS = 1           # islands with fewer walkable triangles are dropped
SITE_ROAD = 8000.0          # a site joins the nearest road node this close
SITE_SNAP = 3000.0          # a site needs walkable ground this close to its marker (else it is not in this worldspace)
SITE_CELLS = 9000.0         # a marker further than this from every cell of its Location is not its own
SITE_CITY_SNAP = 9000.0     # ...a walled city's marker is inside its walls, in its own worldspace
FLAG_PREFERRED = 0x40
FLAG_WATER = 0x200
LINK_BITS = (0x1, 0x2, 0x4)
SITE_TYPES = {  # Location keyword -> site kind (first match wins, in this order)
    "LocTypeCity": "city", "LocTypeTown": "town", "LocTypeSettlement": "settlement", "LocTypeOrcStronghold": "stronghold",
    "LocTypeMilitaryFort": "fort", "LocTypeMilitaryCamp": "camp_military", "LocTypeBanditCamp": "bandit_camp",
    "LocTypeForswornCamp": "forsworn_camp", "LocTypeGiantCamp": "giant_camp", "LocTypeAnimalDen": "den",
    "LocTypeWerewolfLair": "den", "LocTypeWerebearLair": "den", "LocTypeSprigganGrove": "grove",
    "LocTypeHagravenNest": "nest", "LocTypeVampireLair": "vampire_lair", "LocTypeWarlockLair": "warlock_lair",
    "LocTypeFalmerHive": "hive", "LocTypeDwarvenAutomatons": "ruin", "LocTypeDraugrCrypt": "crypt",
    "LocTypeDragonLair": "dragon_lair", "LocTypeDragonPriestLair": "crypt", "LocTypeFarm": "farm",
    "LocTypeLumberMill": "mill", "LocTypeMine": "mine", "LocTypeDwelling": "dwelling", "LocTypeShipwreck": "wreck",
    "DLC2LocTypeRieklingCamp": "riekling_camp", "DLC2LocTypeAshSpawn": "dungeon", "LocTypeDungeon": "dungeon",
    "LocTypeHabitation": "settlement",
}


def u32(b, o):
    return struct.unpack_from("<I", b, o)[0]


# ---- small numpy helpers (no scipy: the tools run with python -I) ----------------------------------------------------

def components(n, a, b):
    """Connected components of n items joined by pairs (a[i], b[i]): (count, label per item 0..count-1)."""
    parent = np.arange(n, dtype=np.int64)
    a = np.asarray(a, dtype=np.int64)
    b = np.asarray(b, dtype=np.int64)
    while len(a):
        pa, pb = parent[a], parent[b]
        lo, hi = np.minimum(pa, pb), np.maximum(pa, pb)
        moving = lo != hi
        if not moving.any():
            break
        np.minimum.at(parent, hi[moving], lo[moving])
        while True:
            pp = parent[parent]
            if np.array_equal(pp, parent):
                break
            parent = pp
    _, labels = np.unique(parent, return_inverse=True)
    return int(labels.max()) + 1 if n else 0, labels


class Points:
    """Nearest-point lookups over 2D points, bucketed on a grid."""
    def __init__(self, pts, bucket=8192.0):
        self.pts = np.asarray(pts, dtype=np.float64).reshape(-1, 2)
        self.bucket = bucket
        self.grid = {}
        for i, (x, y) in enumerate(self.pts):
            self.grid.setdefault((int(x // bucket), int(y // bucket)), []).append(i)

    def within(self, q, r):
        bx, by = int(q[0] // self.bucket), int(q[1] // self.bucket)
        k = int(r // self.bucket) + 1
        out = []
        for gx in range(bx - k, bx + k + 1):
            for gy in range(by - k, by + k + 1):
                for i in self.grid.get((gx, gy), ()):
                    if (self.pts[i, 0] - q[0]) ** 2 + (self.pts[i, 1] - q[1]) ** 2 <= r * r:
                        out.append(i)
        return out

    def nearest(self, q, rmax=1e9):
        r = self.bucket
        while r <= rmax * 2:
            got = self.within(q, min(r, rmax))
            if got:
                d = [(self.pts[i, 0] - q[0]) ** 2 + (self.pts[i, 1] - q[1]) ** 2 for i in got]
                j = int(np.argmin(d))
                return math.sqrt(d[j]), got[j]
            if r >= rmax:
                break
            r *= 2
        return math.inf, -1


# ---- reading the worldspace ---------------------------------------------------------------------------------------

def walk_world_group(p, want_refs, out):
    """Every NAVM, exterior CELL and wanted REFR in plugin p's WRLD group, with the worldspace (key) it belongs to."""
    buf = p.groups.get("WRLD")
    if not buf:
        return

    def walk(start, end, world):
        pos = start
        while pos < end:
            rtype = buf[pos:pos + 4]
            size = u32(buf, pos + 4)
            if rtype == b"GRUP":
                gtype = u32(buf, pos + 12)
                w = p.key(u32(buf, pos + 8)) if gtype == 1 else world
                walk(pos + 24, pos + size, w)
                pos += size
                continue
            flags, fid = struct.unpack_from("<II", buf, pos + 8)
            if rtype in (b"NAVM", b"CELL", b"REFR", b"WRLD"):
                key = p.key(fid)
                if rtype != b"REFR" or key in want_refs or b"NAME\x04\x00\x10\x00\x00\x00" in buf[pos + 24:pos + 24 + min(size, 64)]:
                    payload = buf[pos + 24:pos + 24 + size]
                    if flags & 0x00040000:
                        payload = zlib.decompress(payload[4:])
                    out(rtype, flags, key, payload, world)
            pos += 24 + size

    walk(24, len(buf), None)


class WorldSpace:
    def __init__(self, key):
        self.key = key
        self.navm = {}    # navmesh key -> (verts float32 (n,3), tris structured, links [(navkey, tri)])
        self.cells = {}   # (gx, gy) -> Location key
        self.refs = {}    # ref key -> (x, y, z)
        self.markers = {} # map marker name -> (x, y, z): a Location whose own marker lies in another worldspace (a city)


def parse_nvnm(p, d):
    o = 16
    nv = u32(d, o)
    o += 4
    verts = np.frombuffer(d, dtype="<f4", count=nv * 3, offset=o).reshape(-1, 3)
    o += nv * 12
    nt = u32(d, o)
    o += 4
    tris = np.frombuffer(d, dtype=[("v", "<i2", 3), ("e", "<i2", 3), ("f", "<u2"), ("c", "<u2")], count=nt, offset=o)
    o += nt * 16
    ne = u32(d, o)
    o += 4
    links = []
    for i in range(ne):
        _, mesh, tri = struct.unpack_from("<IIh", d, o + i * 10)
        links.append((p.key(mesh), tri))
    return verts, tris, links


def read(plugins, world):
    """The masters' worldspaces we bake, with their navmeshes, cells and the marker refs Locations name."""
    want_refs = set()
    center = {k for k, e in world.lcrt.items() if e == "LocationCenterMarker"}
    for loc in world.lctn.values():
        if loc["marker"]:
            want_refs.add(loc["marker"])
        for typ, ref in loc["special"]:
            if typ in center:
                want_refs.add(ref)
    spaces = {}
    wrld_edid = {}
    wrld_parent = {}
    strings = {}
    wanted = {f"{Path(p.name).stem.lower()}_english.strings" for p in plugins if p.localized}
    for fname, blob in rf.bsa_strings(rf.INTERFACE_BSA, wanted).items():
        strings[fname.split("_english")[0]] = rf.parse_strings(blob)

    def out(rtype, flags, key, payload, wkey):
        if rtype == b"WRLD":
            for t, d in rf.subrecords(payload):
                if t == b"EDID":
                    wrld_edid[key] = d.rstrip(b"\0").decode("cp1252")
                elif t == b"WNAM" and len(d) == 4:
                    wrld_parent[key] = cur.key(u32(d, 0))  # a walled city: a child worldspace in its parent's coordinates
            return
        if wkey is None:
            return
        ws = spaces.setdefault(wkey, WorldSpace(wkey))
        deleted = bool(flags & 0x20)
        if rtype == b"NAVM":
            if deleted:
                ws.navm.pop(key, None)
                return
            for t, d in rf.subrecords(payload):
                if t == b"NVNM":
                    ws.navm[key] = parse_nvnm(cur, d)
        elif rtype == b"CELL":
            grid = loc = None
            for t, d in rf.subrecords(payload):
                if t == b"XCLC" and len(d) >= 8:
                    grid = struct.unpack_from("<ii", d, 0)
                elif t == b"XLCN" and len(d) == 4:
                    loc = cur.key(u32(d, 0))
            if grid is not None and loc is not None:
                ws.cells[grid] = loc
        elif rtype == b"REFR":
            pos = name = None
            marker = False
            for t, d in rf.subrecords(payload):
                if t == b"DATA" and len(d) >= 12:
                    pos = struct.unpack_from("<3f", d, 0)
                elif t == b"NAME" and len(d) == 4:
                    marker = u32(d, 0) == 0x10  # MapMarker (Skyrim.esm 000010)
                elif t == b"FULL":
                    table = strings.get(Path(cur.name).stem.lower(), {})
                    name = table.get(u32(d, 0), "") if cur.localized and len(d) == 4 else d.rstrip(b"\0").decode("cp1252", "replace")
            if pos is not None:
                ws.refs[key] = pos
                if marker and name:
                    ws.markers.setdefault(name, pos)

    for cur in plugins:
        t0 = time.time()
        walk_world_group(cur, want_refs, out)
        print(f"  {cur.name}: {time.time() - t0:.1f}s")
    # A child worldspace (Whiterun, Solitude...) shares its parent's coordinates: its markers count for the parent.
    for child, parent in wrld_parent.items():
        if child in spaces and parent in spaces:
            ws, cs = spaces[parent], spaces[child]
            for k, v in cs.refs.items():
                ws.refs.setdefault(k, v)
            for k, v in cs.markers.items():
                ws.markers.setdefault(k, v)
    return spaces, wrld_edid


# ---- the graph -----------------------------------------------------------------------------------------------------

class Graph:
    def __init__(self):
        self.nodes = []   # [x, y, z, hold, kind]
        self.edges = []   # [a, b, length, kind, polyline [[x,y,z]...] or None]

    def node(self, x, y, z, kind):
        self.nodes.append([float(x), float(y), float(z), "", kind])
        return len(self.nodes) - 1

    def edge(self, a, b, kind, poly=None):
        if a == b:
            return
        pts = poly if poly else [self.nodes[a][:3], self.nodes[b][:3]]
        length = sum(math.dist(pts[i], pts[i + 1]) for i in range(len(pts) - 1))
        self.edges.append([a, b, length, kind, poly])


def place_of(ws, world):
    """(key) -> where a Location stands, or None. Its own marker comes first, unless that marker is another's: a copied
    Location record keeps the original's. Whose it is, is told by the map marker's name, or else by whose cells it
    stands in; the copy then stands at the map marker of its own name. A part of the owner (a farm's house) stays there."""
    center = {k for k, e in world.lcrt.items() if e == "LocationCenterMarker"}
    cells = {}
    for grid, k in ws.cells.items():
        cells.setdefault(k, []).append(((grid[0] + 0.5) * CELL, (grid[1] + 0.5) * CELL))
    users = {}
    for k, loc in world.lctn.items():
        if loc["marker"] in ws.refs:
            users.setdefault(loc["marker"], []).append(k)

    def off(k, pos):  # how far from its own cells (None: it has none here)
        return min((math.dist(pos[:2], c) for c in cells.get(k, [])), default=None)

    def part_of(k, whole):
        seen = set()
        while k and k not in seen:
            if k == whole:
                return True
            seen.add(k)
            k = world.lctn[k]["parent"] if k in world.lctn else None
        return False

    def named(k):
        name = world.lctn[k]["name"]
        return ws.markers.get(name) if name else None

    owner = {}
    for m, ks in users.items():
        if len(ks) == 1:
            continue
        pos = ws.refs[m]
        near = [(off(k, pos), world.lctn[k]["edid"], k) for k in ks if off(k, pos) is not None and off(k, pos) <= SITE_CELLS]
        by_name = [k for k in ks if named(k) and math.dist(named(k)[:2], pos[:2]) < CELL]
        whole = [k for k in by_name if not any(o != k and part_of(k, o) for o in by_name)]
        if whole:
            owner[m] = whole[0]
        elif near:
            owner[m] = min(near)[2]

    def place(k):
        loc = world.lctn[k]
        m = loc["marker"]
        pos = ws.refs.get(m) if m else None
        copied = pos is not None and m in owner and not part_of(k, owner[m])
        if pos is not None and not copied and (off(k, pos) is None or off(k, pos) <= SITE_CELLS):
            return pos
        wrong = pos is not None
        if wrong and named(k) and (off(k, named(k)) or 0.0) <= SITE_CELLS:
            return named(k)
        for typ, ref in loc["special"]:
            if typ in center and ref in ws.refs and (not wrong or (off(k, ws.refs[ref]) or 0.0) <= SITE_CELLS):
                return ws.refs[ref]
        if wrong:  # no marker of its own at all: the middle one of its cells, or nowhere
            cs = cells.get(k)
            if not cs:
                return None
            mid = (sum(c[0] for c in cs) / len(cs), sum(c[1] for c in cs) / len(cs))
            return (*min(cs, key=lambda c: math.dist(c, mid)), None)
        return named(k)  # its marker is in its own worldspace (a walled city): the map marker here

    return place


def bake(ws, world, name):
    t0 = time.time()
    keys = list(ws.navm)
    index = {k: i for i, k in enumerate(keys)}
    base = np.zeros(len(keys) + 1, dtype=np.int64)
    for i, k in enumerate(keys):
        base[i + 1] = base[i] + len(ws.navm[k][1])
    n = int(base[-1])
    cen = np.zeros((n, 3), dtype=np.float32)
    flags = np.zeros(n, dtype=np.uint16)
    area = np.zeros(n, dtype=np.float32)
    nb = np.full((n, 3), -1, dtype=np.int64)
    for i, k in enumerate(keys):
        verts, tris, links = ws.navm[k]
        if not len(tris):
            continue
        s = slice(base[i], base[i + 1])
        v = verts[tris["v"].astype(np.int64)]
        cen[s] = v.mean(axis=1)
        area[s] = 0.5 * np.linalg.norm(np.cross(v[:, 1] - v[:, 0], v[:, 2] - v[:, 0]), axis=1)
        f = tris["f"]
        flags[s] = f
        e = tris["e"].astype(np.int64)
        link_glob = np.array([base[index[m]] + t if m in index and 0 <= t < base[index[m] + 1] - base[index[m]] else -1
                              for m, t in links] + [-1], dtype=np.int64)
        out = np.full(e.shape, -1, dtype=np.int64)
        for j, bit in enumerate(LINK_BITS):
            col = e[:, j]
            is_link = (f & bit) != 0
            ok = col >= 0
            out[:, j] = np.where(is_link & ok, link_glob[np.clip(col, 0, len(link_glob) - 1)],
                                 np.where(~is_link & ok & (col < len(tris)), base[i] + col, -1))
        nb[s] = out
    walk = (flags & FLAG_WATER) == 0
    pref = walk & ((flags & FLAG_PREFERRED) != 0)
    src = np.repeat(np.arange(n), 3)
    dst = nb.reshape(-1)
    ok = dst >= 0
    src, dst = src[ok], dst[ok]
    print(f"  {name}: {len(keys)} navmeshes, {n} triangles ({walk.sum()} walkable, {pref.sum()} preferred), {time.time() - t0:.1f}s")

    g = Graph()
    nav_of = np.repeat(np.arange(len(keys)), np.diff(base))

    # Wilds: islands of walkable triangles inside each navmesh (an exterior navmesh is one cell; cutting by the
    # triangles' centres instead leaves slivers on the cell borders that break the joins between cells).
    same_cell = (nav_of[src] == nav_of[dst]) & walk[src] & walk[dst]
    ncomp, comp = components(n, src[same_cell], dst[same_cell])
    comp = np.where(walk, comp, -1)
    counts = np.bincount(comp[comp >= 0], minlength=ncomp)
    keep = counts >= WILD_MIN_TRIS
    wild_node = np.full(ncomp, -1, dtype=np.int64)
    order = np.argsort(comp)
    sorted_comp = comp[order]
    starts = np.searchsorted(sorted_comp, np.arange(ncomp))
    ends = np.searchsorted(sorted_comp, np.arange(ncomp), side="right")
    for c in np.nonzero(keep)[0]:
        members = order[starts[c]:ends[c]]
        pts = cen[members]
        w = area[members]
        mean = (pts * w[:, None]).sum(axis=0) / max(w.sum(), 1e-6)
        best = members[np.argmin(((pts[:, :2] - mean[:2]) ** 2).sum(axis=1))]
        wild_node[c] = g.node(*cen[best], "w")
    tri_wild = np.where(comp >= 0, wild_node[np.clip(comp, 0, None)], -1)
    cross = (tri_wild[src] >= 0) & (tri_wild[dst] >= 0) & (tri_wild[src] != tri_wild[dst])
    pairs = np.unique(np.sort(np.stack([tri_wild[src][cross], tri_wild[dst][cross]], axis=1), axis=1), axis=0)
    for a, b in pairs:
        g.edge(int(a), int(b), "wild")
    n_wild = len(g.nodes)
    print(f"  {name}: {n_wild} wild nodes, {len(pairs)} wild edges")

    # Roads: preferred triangles, clustered on a grid (and by island inside a grid square), then chains collapsed.
    rcell = np.floor(cen[:, :2] / ROAD_GRID).astype(np.int64)
    both = pref[src] & pref[dst]
    same_sq = both & (rcell[src] == rcell[dst]).all(axis=1)
    _, rcomp = components(n, src[same_sq], dst[same_sq])
    rcomp = np.where(pref, rcomp, -1)
    ids = np.unique(rcomp[rcomp >= 0])
    remap = {int(c): i for i, c in enumerate(ids)}
    rc = np.array([remap.get(int(c), -1) for c in rcomp], dtype=np.int64) if len(ids) else rcomp
    nclu = len(ids)
    clu_pts = [[] for _ in range(nclu)]
    for t in np.nonzero(rc >= 0)[0]:
        clu_pts[rc[t]].append(t)
    clu_pos = np.zeros((nclu, 3), dtype=np.float32)
    clu_wild = np.full(nclu, -1, dtype=np.int64)
    for c, members in enumerate(clu_pts):
        members = np.array(members)
        mean = cen[members].mean(axis=0)
        best = members[np.argmin(((cen[members][:, :2] - mean[:2]) ** 2).sum(axis=1))]
        clu_pos[c] = cen[best]
        clu_wild[c] = tri_wild[best]
    rcross = both & (rc[src] != rc[dst])
    radj = {}
    for a, b in np.unique(np.sort(np.stack([rc[src][rcross], rc[dst][rcross]], axis=1), axis=1), axis=0):
        radj.setdefault(int(a), set()).add(int(b))
        radj.setdefault(int(b), set()).add(int(a))
    for c in range(nclu):
        radj.setdefault(c, set())

    def length_of(path):
        return sum(float(np.linalg.norm(clu_pos[path[i]] - clu_pos[path[i + 1]])) for i in range(len(path) - 1))

    # Drop short spurs, again until none are left, then whole pieces too small to be a road.
    changed = True
    while changed:
        changed = False
        for c in list(radj):
            if c not in radj or len(radj[c]) != 1:
                continue
            path = [c]
            prev, cur = None, c
            while True:
                nxt = [x for x in radj[cur] if x != prev]
                if len(radj[cur]) > 2 or not nxt or (prev is not None and len(radj[cur]) != 2):
                    break
                prev, cur = cur, nxt[0]
                path.append(cur)
                if len(radj[cur]) != 2:
                    break
            if len(radj[path[-1]]) >= 3 and length_of(path) < ROAD_SPUR:
                for x in path[:-1]:
                    for y in radj.pop(x):
                        if y in radj:
                            radj[y].discard(x)
                changed = True
    seen = set()
    for c in list(radj):
        if c in seen or c not in radj:
            continue
        stack, piece = [c], []
        seen.add(c)
        while stack:
            x = stack.pop()
            piece.append(x)
            for y in radj[x]:
                if y not in seen:
                    seen.add(y)
                    stack.append(y)
        total = sum(float(np.linalg.norm(clu_pos[x] - clu_pos[y])) for x in piece for y in radj[x]) / 2
        if total < ROAD_MIN:
            for x in piece:
                radj.pop(x, None)

    # Collapse chains: junctions and ends stay nodes, and a long chain keeps a node every ROAD_SPLIT.
    road_node = {}

    def rnode(c):
        if c not in road_node:
            road_node[c] = g.node(*clu_pos[c], "r")
            if clu_wild[c] >= 0:
                g.edge(road_node[c], int(clu_wild[c]), "link")
        return road_node[c]

    done = set()
    anchors = [c for c in radj if len(radj[c]) != 2]
    for c in anchors:
        for start in list(radj[c]):
            if (c, start) in done:
                continue
            path = [c, start]
            prev, cur = c, start
            while len(radj[cur]) == 2 and cur not in anchors:
                nxt = next(x for x in radj[cur] if x != prev)
                prev, cur = cur, nxt
                path.append(cur)
                if cur == c:
                    break
            done.add((path[-1], path[-2]))
            done.add((c, start))
            # split long chains
            seg = [path[0]]
            run = 0.0
            for i in range(1, len(path)):
                run += float(np.linalg.norm(clu_pos[path[i]] - clu_pos[path[i - 1]]))
                seg.append(path[i])
                if (run >= ROAD_SPLIT and i < len(path) - 1) or i == len(path) - 1:
                    a, b = rnode(seg[0]), rnode(seg[-1])
                    poly = [[round(float(v), 1) for v in clu_pos[x]] for x in seg]
                    g.edge(a, b, "road", poly)
                    seg = [path[i]]
                    run = 0.0
    # Pure loops (every cluster two-way): anchor on one of them.
    for c in list(radj):
        if c in road_node or len(radj[c]) != 2:
            continue
        loop = [c]
        prev, cur = None, c
        while True:
            nxt = next((x for x in radj[cur] if x != prev and (x not in loop or x == c)), None)
            if nxt is None or nxt == c:
                break
            prev, cur = cur, nxt
            loop.append(cur)
        if len(loop) < 4 or any(x in road_node for x in loop):
            continue
        half = len(loop) // 2
        for seg in (loop[:half + 1], loop[half:] + [loop[0]]):
            g.edge(rnode(seg[0]), rnode(seg[-1]), "road", [[round(float(v), 1) for v in clu_pos[x]] for x in seg])

    road_ids = sorted(road_node.values())
    # Gaps: a dead end close to another road over walkable ground (same or neighbouring wild island) is joined to it.
    deg = {}
    for a, b, _, kind, _ in g.edges:
        if kind in ("road", "gap"):
            deg[a] = deg.get(a, 0) + 1
            deg[b] = deg.get(b, 0) + 1
    wild_adj = {}
    for a, b, _, kind, _ in g.edges:
        if kind == "wild":
            wild_adj.setdefault(a, set()).add(b)
            wild_adj.setdefault(b, set()).add(a)
    node_wild = {}
    for a, b, _, kind, _ in g.edges:
        if kind == "link":
            node_wild[a] = b
    gaps = 0
    if road_ids:
        rpos = np.array([g.nodes[r][:3] for r in road_ids])
        tree = Points(rpos[:, :2])
        comp_of = _components(len(g.nodes), [(a, b) for a, b, _, k, _ in g.edges if k in ("road", "gap")])
        for i, r in enumerate(road_ids):
            if deg.get(r, 0) != 1:
                continue
            for j in tree.within(rpos[i, :2], ROAD_GAP):
                o = road_ids[j]
                if o == r or comp_of[o] == comp_of[r]:
                    continue
                wa, wb = node_wild.get(r), node_wild.get(o)
                if wa is None or wb is None or not (wa == wb or wb in wild_adj.get(wa, ())):
                    continue
                g.edge(r, o, "gap")
                gaps += 1
                break
    print(f"  {name}: {len(road_ids)} road nodes, {sum(1 for e in g.edges if e[3] == 'road')} road edges, {gaps} gaps closed")

    # Sites: Locations with a marker in this worldspace.
    walk_idx = np.nonzero(walk)[0]
    tree_w = Points(cen[walk_idx][:, :2], bucket=2048.0)
    road_tree = Points(np.array([g.nodes[r][:2] for r in road_ids])) if road_ids else None
    place = place_of(ws, world)
    sites = []
    for key, loc in sorted(world.lctn.items(), key=lambda kv: kv[1]["edid"]):
        pos = place(key)
        if pos is None:
            continue
        kws = world.kw(loc)
        kind = next((v for k, v in SITE_TYPES.items() if k in kws), "place")
        _, ti = tree_w.nearest(pos[:2], 8192.0)
        if ti < 0:
            continue
        t = walk_idx[ti]
        wn = int(tri_wild[t])
        if wn < 0 or math.dist(pos[:2], cen[t][:2]) > (SITE_CITY_SNAP if kind == "city" else SITE_SNAP):
            continue  # nowhere to stand near it in this worldspace
        if pos[2] is None:
            pos = (pos[0], pos[1], float(cen[t][2]))
        s = g.node(*pos, "s")
        g.edge(s, wn, "link")
        if road_tree is not None:
            d, ri = road_tree.nearest(pos[:2], SITE_ROAD)
            if ri >= 0:
                g.edge(s, road_ids[ri], "link")
        sites.append({"node": s, "location": loc["edid"], "form": rf.form(key), "kind": kind, "name": loc["name"],
                      "hold": world.hold(key)})
    print(f"  {name}: {len(sites)} sites")

    # Holds: from the cell's own Location; cells without one take their neighbours' (nearest node with a hold).
    hold_of_loc = {}
    for nd in g.nodes:
        grid = (int(math.floor(nd[0] / CELL)), int(math.floor(nd[1] / CELL)))
        lk = ws.cells.get(grid)
        if lk is not None:
            if lk not in hold_of_loc:
                hold_of_loc[lk] = world.hold(lk)
            nd[3] = hold_of_loc[lk]
    have = [i for i, nd in enumerate(g.nodes) if nd[3]]
    if have:
        ht = Points(np.array([g.nodes[i][:2] for i in have]))
        for nd in g.nodes:
            if not nd[3]:
                nd[3] = g.nodes[have[ht.nearest(nd[:2])[1]]][3]
    for s in sites:  # a site's hold is its Location's when it has one
        if s["hold"]:
            g.nodes[s["node"]][3] = s["hold"]
    pieces = _components(len(g.nodes), [(a, b) for a, b, *_ in g.edges])
    sizes = {}
    for c in pieces:
        sizes[c] = sizes.get(c, 0) + 1
    main = max(sizes, key=sizes.get) if sizes else 0
    print(f"  {name}: {len(g.nodes)} nodes, {len(g.edges)} edges; {len(sizes)} pieces, the largest {sizes.get(main, 0)} "
          f"({sum(1 for s in sites if pieces[s['node']] == main)} of {len(sites)} sites on it)")
    return g, sites, pieces, main


def _components(n, pairs):
    if not pairs:
        return np.arange(n)
    a = np.array(pairs)
    return components(n, a[:, 0], a[:, 1])[1]


def prune(g, sites, pieces, main):
    """Keep the largest connected piece only (islands squads could never leave are no use); renumber."""
    keep = [i for i in range(len(g.nodes)) if pieces[i] == main]
    new = {old: i for i, old in enumerate(keep)}
    nodes = [g.nodes[i] for i in keep]
    edges = [[new[a], new[b], ln, k, p] for a, b, ln, k, p in g.edges if a in new and b in new]
    out_sites = []
    for s in sites:
        if s["node"] in new:
            s = dict(s)
            s["node"] = new[s["node"]]
            out_sites.append(s)
    return nodes, edges, out_sites


def picture(name, nodes, edges, sites, path):
    from PIL import Image, ImageDraw
    xs = [n[0] for n in nodes]
    ys = [n[1] for n in nodes]
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    s = 2048 / max(x1 - x0, y1 - y0)
    W, H = int((x1 - x0) * s) + 8, int((y1 - y0) * s) + 8

    def px(p):
        return (4 + (p[0] - x0) * s, H - 4 - (p[1] - y0) * s)

    img = Image.new("RGB", (W, H), (10, 10, 14))
    d = ImageDraw.Draw(img)
    colours = {"wild": (45, 60, 45), "link": (70, 70, 110), "road": (230, 90, 40), "gap": (255, 255, 0)}
    for kind in ("wild", "link", "gap", "road"):
        for a, b, _, k, poly in edges:
            if k != kind:
                continue
            pts = poly or [nodes[a][:3], nodes[b][:3]]
            d.line([px(p) for p in pts], fill=colours[k], width=2 if k == "road" else 1)
    for st in sites:
        x, y = px(nodes[st["node"]])
        c = (90, 200, 255) if st["kind"] in ("city", "town", "settlement") else (255, 60, 200) if "camp" in st["kind"] else (200, 200, 200)
        d.ellipse([x - 3, y - 3, x + 3, y + 3], outline=c)
    img.save(path / f"alife_graph_{name}.png")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--png", help="folder for a picture of each worldspace's graph")
    args = ap.parse_args()
    t0 = time.time()
    plugins = []
    for nm in rf.MASTERS:
        p = rf.find_plugin(nm)
        if not p:
            sys.exit(f"missing master {nm}")
        plugins.append(rf.Plugin(p, {"LCTN", "KYWD", "LCRT", "WRLD"}))
        rf.CASE[p.name.lower()] = p.name
    world = rf.World(plugins)
    print(f"read {len(plugins)} masters, {len(world.lctn)} locations, {time.time() - t0:.0f}s")
    spaces, wrld_edid = read(plugins, world)
    out = {"_note": "Written by tools/bake_graph.py from the masters' navmesh (docs/DESIGN.md, \"A-Life\"). Do not edit: "
                    "rerun the tool. Units are game units; node [x, y, z, hold, kind] (kind r road, w wilds, s site); "
                    "edge [a, b, length, kind, polyline or null] (kind road, gap, wild, link); aliases: a Location with no "
                    "marker of its own -> the site it stands at.",
           "format": 1, "cell": CELL, "worlds": []}
    for key, plugin, edid in WORLDS:
        wkey = next((k for k, e in wrld_edid.items() if e == edid and k[0] == plugin.lower()), None)
        if wkey is None or wkey not in spaces:
            print(f"{edid}: not found in {plugin}")
            continue
        g, sites, pieces, main = bake(spaces[wkey], world, key)
        nodes, edges, sites = prune(g, sites, pieces, main)
        for nd in nodes:
            nd[0], nd[1], nd[2] = round(nd[0]), round(nd[1]), round(nd[2])
        for e in edges:
            e[2] = round(e[2])
            if e[4]:
                e[4] = [[round(v) for v in p] for p in e[4]]
        # A Location with no marker of its own (a house, a hall inside a city) stands at its nearest ancestor that is
        # a site: raids and camps there are placed at the city.
        at = {st["location"]: st["location"] for st in sites}
        by_key = {k: loc for k, loc in world.lctn.items()}
        aliases = {}
        for k, loc in sorted(by_key.items(), key=lambda kv: kv[1]["edid"]):
            if not loc["edid"] or loc["edid"] in at:
                continue
            cur, seen = loc["parent"], set()
            while cur and cur not in seen and cur in by_key:
                seen.add(cur)
                if "LocTypeHold" in world.kw(by_key[cur]):
                    break
                if by_key[cur]["edid"] in at:
                    aliases[loc["edid"]] = by_key[cur]["edid"]
                    break
                cur = by_key[cur]["parent"]
        out["worlds"].append({"key": key, "form": rf.form(wkey), "editorId": edid, "nodes": nodes, "edges": edges,
                              "sites": sites, "aliases": aliases})
        if args.png:
            Path(args.png).mkdir(parents=True, exist_ok=True)
            picture(key, nodes, edges, sites, Path(args.png))
    if args.check:
        print("check only: nothing written")
        return
    text = json.dumps(out, separators=(",", ":"))
    OUT.write_text(text, encoding="utf-8")
    print(f"wrote {OUT.relative_to(ROOT)} ({len(text) // 1024} KiB) in {time.time() - t0:.0f}s")


if __name__ == "__main__":
    main()
