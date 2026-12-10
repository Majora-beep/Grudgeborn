"""Find the real places where an outfit at war can set up a checkpoint, from the masters' own references.

    python -I tools/resolve_checkpoints.py            # rewrites data/checkpoint_sites.json
    python -I tools/resolve_checkpoints.py --check    # print what it found, write nothing
    python -I tools/resolve_checkpoints.py --list     # also print every site

Read-only on the game data (the masters stay on X:). What it reads, plugin by plugin (Skyrim.esm, Dragonborn.esm):

* Gates. Each walled city's main gate is a CWMainGateExterior location reference (the civil war's sieges use it):
  Solitude, Markarth, Riften, Windhelm, Whiterun. The other hold seats have no wall: their "gate" is the signpost on the
  road into town nearest the town's map marker (or the map marker itself).
* Junctions: every RoadSignPost reference (the signposts at the road forks), with the towns its arrows name
  (RoadSign<Town>01L/R within a few metres of the post).
* Bridges: the road bridge statics (BridgeLong01, BridgeShort01, BridgeNarrow01, DragonBridge01...) within reach of a
  signpost or a gate, so footbridges in the wilds are left out; pieces of one bridge count once.
* The hold of each place: its cell's Location up the parent chain to a LocTypeHold location; a cell with no Location
  takes the hold of the nearest cell that has one. "border" is how many cells it is from another hold's ground: the
  roads into a hold are the places near its border.
* Names: the nearest named map marker ("the bridge below Valtheim Towers").
* Places the game's quests use are marked: the city gates are where the civil war's sieges are fought ("quests":
  CWSiege, CWAttackCity...); places within reach of a civil war camp or Helgen are left out.

Each site: key, name, kind (gate/junction/bridge), hold, world and ref ("Plugin.esm:XXXXXX", the reference the game
places the post beside), pos [x, y, z], angle (the reference's z rotation, radians), roads, near, border, quests.
"""
import argparse
import json
import math
import re
import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from resolve_forms import CASE, INTERFACE_BSA, Plugin, World, bsa_strings, find_plugin, form, parse_strings, subrecords  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "data/checkpoint_sites.json"
PLUGINS = ["Skyrim.esm", "Dawnguard.esm", "Dragonborn.esm"]
# Strongholds whose own gate is a post of their outfit (on its approaches): one "approach" site at the camp's map marker.
APPROACH_CAMPS = ["Largashbur", "Dushnikh Yal", "Mor Khazgur", "Narzulbur", "Fort Dawnguard"]
CAMP_REACH = 16000.0  # a camp whose map marker is this near counts as near the site: its outfit guards its approaches
WORLDS = {"Tamriel", "DLC2SolstheimWorld"}
APPROACH_WORLDS = {"DLC1HunterHQWorld"}  # Fort Dawnguard's valley is a worldspace of its own
BRIDGES = {"Bridge01", "Bridge01FallForestDirt01", "Bridge01ReachDirt01", "ImpExtBridge01", "Windhelmbridge", "BridgeLong01", "BridgeShort01", "BridgeNarrow01", "BridgeLong01ReachDirt01", "BridgeShort01FallForestDirt01",
           "BridgeNarrow01_FallForestDirt01", "DragonBridge01", "Bridge01Snow"}
# Unwalled hold seats (and Solstheim's town): the gate post stands on the road into town.
SEATS = {"Falkreath": "FalkreathLocation", "Morthal": "MorthalLocation", "Dawnstar": "DawnstarLocation",
         "Winterhold": "WinterholdLocation", "Raven Rock": "RavenRockLocation"}
# Quests that use a city gate: while one runs, no post is placed there (the game checks).
GATE_QUESTS = ["CWSiege", "CWAttackCity", "CWFortSiegeCapital"]
# Places a quest stages its own soldiers or scenes around: no post within KEEP_OFF units.
KEEP_OFF_LOCATIONS = re.compile(r"^(MilitaryCamp|Helgen)")
KEEP_OFF = 4000.0
BRIDGE_REACH = 4500.0  # a bridge this near a signpost or a gate is on a road
SIGN_REACH = 600.0     # arrows within this of a post belong to it
CELL = 4096.0


def walk(p, buf, start, end, ctx, out):
    pos = start
    while pos < end:
        rtype = buf[pos:pos + 4]
        size = struct.unpack_from("<I", buf, pos + 4)[0]
        if rtype == b"GRUP":
            label = struct.unpack_from("<I", buf, pos + 8)[0]
            gtype = struct.unpack_from("<i", buf, pos + 12)[0]
            c = dict(ctx)
            if gtype == 1:
                c["world"] = p.key(label)
            elif gtype in (6, 8, 9):
                c["cell"] = p.key(label)
            walk(p, buf, pos + 24, pos + size, c, out)
            pos += size
            continue
        flags, fid = struct.unpack_from("<II", buf, pos + 8)
        payload = buf[pos + 24:pos + 24 + size]
        pos += 24 + size
        if rtype not in (b"CELL", b"REFR", b"WRLD"):
            continue
        if flags & 0x00040000:
            payload = zlib.decompress(payload[4:])
        out(rtype.decode(), p.key(fid), payload, ctx, flags)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--list", action="store_true")
    args = ap.parse_args()

    plugins = []
    for n in PLUGINS:
        path = find_plugin(n)
        if not path:
            print(f"missing master {n}", file=sys.stderr)
            continue
        plugins.append(Plugin(path, {"LCTN", "WRLD", "STAT", "LCRT", "KYWD", "QUST", "LVLN", "CONT", "NPC_", "MISC"}))
        CASE[plugins[-1].name.lower()] = plugins[-1].name
    world = World(plugins)
    strings = {}
    for fname, blob in bsa_strings(INTERFACE_BSA, {f"{Path(p.name).stem.lower()}_english.strings" for p in plugins if p.localized}).items():
        strings[fname.split("_english")[0]] = parse_strings(blob)
    stat = {v: e for (t, e), v in world.edid.items() if t == "STAT"}
    qust = {e for (t, e) in world.edid if t == "QUST"}
    for q in GATE_QUESTS:
        if q not in qust:
            sys.exit(f"quest {q} is not in the masters")

    # Location references the sites need: gates, and where to keep off.
    # (Every plugin's version of the location: a DLC's override may carry them as ACSR or not at all.)
    gate_refs = {}
    for p in plugins:
        for _, _, fid, payload in p.records("LCTN"):
            for t, d in subrecords(payload):
                if t in (b"LCSR", b"ACSR"):
                    for i in range(0, len(d) - 15, 16):
                        typ, ref = struct.unpack_from("<II", d, i)
                        if world.lcrt.get(p.key(typ)) == "CWMainGateExterior":
                            gate_refs[p.key(ref)] = p.key(fid)
    keep_off_locs = {k for k, loc in world.lctn.items() if KEEP_OFF_LOCATIONS.match(loc["edid"])}

    worlds = {}     # key -> edid
    cells = {}      # key -> (world, gx, gy, location)
    refs = {}       # key -> dict
    markers = {}    # ref key -> dict (map markers)
    bridge_count = {}

    for p in plugins:
        table = strings.get(Path(p.name).stem.lower(), {})

        def out(rtype, key, payload, ctx, flags):
            if rtype == "WRLD":
                for t, d in subrecords(payload):
                    if t == b"EDID":
                        worlds[key] = d.rstrip(b"\0").decode("cp1252")
                return
            if rtype == "CELL":
                grid, loc = None, None
                for t, d in subrecords(payload):
                    if t == b"XCLC":
                        grid = struct.unpack_from("<ii", d)
                    elif t == b"XLCN":
                        loc = p.key(struct.unpack("<I", d)[0])
                if grid and ctx.get("world"):
                    cells[key] = (ctx["world"], grid[0], grid[1], loc)
                return
            base, data, marker, name = None, None, False, ""
            for t, d in subrecords(payload):
                if t == b"NAME":
                    base = p.key(struct.unpack("<I", d)[0])
                elif t == b"DATA":
                    data = struct.unpack("<6f", d[:24])
                elif t == b"XMRK":
                    marker = True
                elif t == b"FULL" and marker:
                    name = table.get(struct.unpack("<I", d)[0], "") if p.localized and len(d) == 4 else d.rstrip(b"\0").decode("cp1252")
            if data is None or flags & 0x20:  # deleted
                return
            w = ctx.get("world")
            e = stat.get(base, "")
            if marker and name:
                markers[key] = {"name": name, "pos": data[:3], "world": w}
            if e in BRIDGES:
                bridge_count[e] = bridge_count.get(e, 0) + 1
            if e == "RoadSignPost" or e.startswith("RoadSign") or e in BRIDGES or key in gate_refs:
                refs[key] = {"base": e, "pos": data[:3], "angle": data[5], "world": w, "cell": ctx.get("cell")}

        walk(p, p.groups.get("WRLD", b""), 24, len(p.groups.get("WRLD", b"")), {}, out)

    wanted_worlds = {k for k, e in worlds.items() if e in WORLDS}
    if args.list:
        print("  worlds:", {form(k): e for k, e in worlds.items() if e in WORLDS | APPROACH_WORLDS})
    print(f"read {len(plugins)} masters: {len(cells)} exterior cells, {len(refs)} road references, {len(markers)} map markers")

    # The hold of every exterior cell: its Location's, else the nearest located cell's.
    located = {}
    for key, (w, gx, gy, loc) in cells.items():
        if w in wanted_worlds and loc:
            h = world.hold(loc)
            if h:
                located[(w, gx, gy)] = h
    by_world = {}
    for (w, gx, gy), h in located.items():
        by_world.setdefault(w, []).append((gx, gy, h))

    def hold_at(w, x, y):
        gx, gy = math.floor(x / CELL), math.floor(y / CELL)
        if (w, gx, gy) in located:
            return located[(w, gx, gy)]
        best, bd = "", 1e18
        for cx, cy, h in by_world.get(w, []):
            d = (cx - gx) ** 2 + (cy - gy) ** 2
            if d < bd:
                best, bd = h, d
        return best

    def border(w, x, y, h):
        gx, gy = math.floor(x / CELL), math.floor(y / CELL)
        bd = 99
        for cx, cy, other in by_world.get(w, []):
            if other != h:
                bd = min(bd, max(abs(cx - gx), abs(cy - gy)))
        return bd

    def dist(a, b):
        return math.hypot(a[0] - b[0], a[1] - b[1])

    def nearest_marker(w, pos, skip=()):
        best, bd = None, 1e18
        for m in markers.values():
            if m["world"] != w or m["name"] in skip:
                continue
            d = dist(m["pos"], pos)
            if d < bd:
                best, bd = m, d
        return (best["name"] if best else ""), bd

    keep_off = []
    for k in keep_off_locs:
        loc = world.lctn[k]
        if loc["marker"] and loc["marker"] in markers:
            keep_off.append((markers[loc["marker"]]["world"], markers[loc["marker"]]["pos"], loc["edid"]))
    # A cell inside such a location counts too.
    for key, (w, gx, gy, loc) in cells.items():
        if loc in keep_off_locs:
            keep_off.append((w, ((gx + 0.5) * CELL, (gy + 0.5) * CELL), world.lctn[loc]["edid"]))

    def kept_off(w, pos):
        return next((e for kw, kp, e in keep_off if kw == w and dist(kp, pos) < KEEP_OFF), None)

    signs = {k: r for k, r in refs.items() if r["base"] == "RoadSignPost" and r["world"] in wanted_worlds}
    arrows = [r for r in refs.values() if r["base"].startswith("RoadSign") and r["base"] != "RoadSignPost" and r["world"] in wanted_worlds]

    def town_of_arrow(e):
        m = re.match(r"RoadSign(.+?)01[LR]?$", e)
        t = m.group(1) if m else e
        return {"DragonBridge": "Dragon Bridge", "ShorsStone": "Shor's Stone"}.get(t, t)

    sites, skipped = [], []

    def add(kind, key, r, name, roads=(), quests=(), hold=None):
        w = r["world"]
        h = hold or hold_at(w, r["pos"][0], r["pos"][1])
        why = kept_off(w, r["pos"])
        if why and kind != "gate":
            skipped.append(f"{kind} {name} ({h}): near {why}")
            return
        near, nd = nearest_marker(w, r["pos"])
        sites.append({
            "kind": kind, "name": name, "hold": h, "world": form(w), "ref": form(key),
            "pos": [round(r["pos"][0], 1), round(r["pos"][1], 1), round(r["pos"][2], 1)], "angle": round(r["angle"], 4),
            "roads": sorted(set(roads)), "near": near if nd < 12000 else "", "border": border(w, r["pos"][0], r["pos"][1], h),
            "quests": list(quests),
        })

    # Gates of the walled cities.
    used = set()
    for ref, lockey in sorted(gate_refs.items()):
        r = refs.get(ref)
        if not r:
            skipped.append(f"gate of {world.lctn[lockey]['name']}: reference {form(ref)} not found")
            continue
        add("gate", ref, r, f"the gate of {world.lctn[lockey]['name']}", quests=GATE_QUESTS)
    # Towns: the road in, by the town's map marker (where travellers arrive), or a signpost right by it. The unwalled
    # hold seats are a "gate"; every other town a "town" post (the walled cities have their gate above).
    marker_by_name = {}
    for k, m in markers.items():
        if m["world"] in wanted_worlds:
            marker_by_name.setdefault(m["name"], (k, m))
    walled = {world.lctn[l]["name"] for l in gate_refs.values()}
    for lk, loc in sorted(world.lctn.items(), key=lambda kv: kv[1]["edid"]):
        if (not world.kw(loc) & {"LocTypeTown", "LocTypeCity"} or loc["name"] in walled or "Sanctuary" in loc["edid"]
                or KEEP_OFF_LOCATIONS.match(loc["edid"]) or loc["edid"] == "WindhelmLocation"):
            continue
        hit = marker_by_name.get(loc["name"])
        if not hit:
            skipped.append(f"town {loc['name']}: no map marker of that name")
            continue
        mk, m = hit
        kind = "gate" if loc["edid"] in SEATS.values() else "town"
        best = min(((dist(r["pos"], m["pos"]), k) for k, r in signs.items() if r["world"] == m["world"]), default=(1e18, None))
        if best[1] and best[0] < 2500:
            used.add(best[1])
            r = signs[best[1]]
            roads = [town_of_arrow(a["base"]) for a in arrows if a["world"] == r["world"] and dist(a["pos"], r["pos"]) < SIGN_REACH]
            add(kind, best[1], r, f"the road into {loc['name']}", roads)
        else:
            add(kind, mk, {"pos": m["pos"], "angle": 0.0, "world": m["world"]}, f"the road into {loc['name']}")
    # Junctions.
    for k, r in signs.items():
        if k in used:
            continue
        roads = [town_of_arrow(a["base"]) for a in arrows if a["world"] == r["world"] and dist(a["pos"], r["pos"]) < SIGN_REACH]
        near, nd = nearest_marker(r["world"], r["pos"])
        add("junction", k, r, f"the crossroads by {near}" if near and nd < 8000 else "a crossroads", roads)
    # Bridges on the roads; one per bridge.
    anchors = [s["pos"] for s in sites]
    if args.list:
        print("  bridge references:", bridge_count)
    taken = []
    for k, r in sorted(refs.items(), key=lambda kv: kv[0]):
        if r["base"] not in BRIDGES or r["base"] == "Windhelmbridge" or r["world"] not in wanted_worlds:
            continue
        if not any(dist(a, r["pos"]) < BRIDGE_REACH for a in anchors) or any(dist(a, r["pos"]) < 1200 for a in anchors):
            continue
        if any(dist(t, r["pos"]) < 2000 for t in taken):
            continue
        taken.append(r["pos"])
        near, nd = nearest_marker(r["world"], r["pos"])
        add("bridge", k, r, f"the bridge by {near}" if near and nd < 8000 else "a bridge")

    # Camps near each site (data/camps.json, by their map marker or a map marker of the camp's name): an outfit that
    # guards its own approaches (an orc stronghold, Fort Dawnguard) posts men only at sites near its camps.
    camps = json.loads(re.sub(r"^\s*//.*$", "", (ROOT / "data/camps.json").read_text(encoding="utf-8"), flags=re.M))["camps"]
    by_key = {form(k).lower(): m for k, m in markers.items()}
    camp_pos = {}
    for c in camps:
        m = by_key.get(c.get("marker", "").lower()) or (marker_by_name.get(c["name"]) or (None, None))[1]
        if m:
            camp_pos[c["name"]] = (m["world"], m["pos"])
    for name in APPROACH_CAMPS:
        hit = next(((k, m) for k, m in markers.items() if m["name"] == name and (m["world"] in wanted_worlds or worlds.get(m["world"]) in APPROACH_WORLDS)), None)
        camp = next((c for c in camps if c["name"] == name), None)
        if not hit or not camp:
            print("  markers like it:", [(m["name"], worlds.get(m["world"]), m["world"]) for m in markers.values() if name.split()[-1].lower() in m["name"].lower()][:10]); sys.exit(f"no map marker for {name}")
        add("approach", hit[0], {"pos": hit[1]["pos"], "angle": 0.0, "world": hit[1]["world"]}, f"the approach to {name}", hold=camp["hold"])
        sites[-1]["camps"] = [name]
    for st in sites:
        here = (st["pos"][0], st["pos"][1])
        wk = next((k for k, e in worlds.items() if form(k) == st["world"]), None)
        if st["kind"] != "approach":
            st["camps"] = sorted(n for n, (w, pos) in camp_pos.items() if w == wk and dist(pos, here) < CAMP_REACH)

    # Keys: hold_kind_n, stable by position.
    sites.sort(key=lambda s: (s["hold"], ["gate", "town", "approach", "junction", "bridge"].index(s["kind"]), s["ref"]))
    count = {}
    for s in sites:
        base = f"{s['hold'].lower().replace(' ', '')}_{s['kind']}"
        count[base] = count.get(base, 0) + 1
        s["key"] = f"{base}{count[base]}"
    per = {}
    for s in sites:
        per.setdefault(s["hold"], {}).setdefault(s["kind"], 0)
        per[s["hold"]][s["kind"]] += 1
    for h, kinds in sorted(per.items()):
        print(f"  {h or '(no hold)'}: " + ", ".join(f"{n} {k}" for k, n in kinds.items()))
    for s in skipped:
        print(f"  skipped: {s}")
    if args.list:
        for s in sites:
            print(f"  {s['key']:<22} {s['ref']:<20} {s['name']:<44} border {s['border']:>2} roads {', '.join(s['roads'])}")

    doc = {
        "_comment": [
            "Generated by tools/resolve_checkpoints.py from the masters; do not edit by hand (rerun the tool).",
            "Places an outfit at war may set up a checkpoint (docs/DESIGN.md 'Checkpoints'). ref: the vanilla reference the",
            "post stands beside (a city gate's CWMainGateExterior marker, a signpost, a bridge); pos/angle: its position and",
            "z rotation in its world; border: cells from another hold's ground (the roads into the hold are the low ones);",
            "camps: data/camps.json camps within reach (an outfit guarding its own approaches posts men only there);",
            "quests: while one of them runs the game places no post there.",
        ],
        "sites": [{k: s[k] for k in ("key", "name", "kind", "hold", "world", "ref", "pos", "angle", "roads", "near", "border", "camps", "quests")} for s in sites],
    }
    text = json.dumps(doc, indent=1, ensure_ascii=False) + "\n"
    if args.check:
        old = OUT.read_text(encoding="utf-8") if OUT.exists() else ""
        print("unchanged" if old == text else f"{OUT.name} would change ({len(sites)} sites)")
        return
    OUT.write_text(text, encoding="utf-8")
    print(f"wrote {OUT.relative_to(ROOT)}: {len(sites)} sites")


if __name__ == "__main__":
    main()
