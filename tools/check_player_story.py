"""Check data/player_story.json against the masters, and against a load order's overrides. Read-only.

    python -I tools/check_player_story.py                      # the masters only
    python -I tools/check_player_story.py --profile Ultra      # plus that LoreRim profile's active plugins

Every rule's quest must exist (in its "plugin", or a later master that overrides it) and have the stage(s) or the
objective named; every global (GLOB) and cell (CELL) must exist; every deadRef must be an actor reference in its plugin.
With --profile, every active plugin that overrides one of the rules' quests is listed, and any that drops a stage or
objective the table relies on is flagged (an override that keeps them is harmless: the stage still means the same).
"""
import json
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from resolve_forms import Plugin, iter_records, subrecords, find_plugin  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
LORERIM = Path("X:/Modlists/LoreRim")
DATA = [LORERIM / "Stock Game/Data", LORERIM / "mods/Official Master Files - Cleaned Plugins"]
MASTERS = ["Skyrim.esm", "Update.esm", "Dawnguard.esm", "HearthFires.esm", "Dragonborn.esm"]


def jsonc(path):
    """JSON with // comments (outside strings)."""
    out, text, i = [], Path(path).read_text(encoding="utf-8"), 0
    in_str = False
    while i < len(text):
        c = text[i]
        if in_str:
            out.append(c)
            if c == "\\":
                out.append(text[i + 1])
                i += 1
            elif c == '"':
                in_str = False
        elif c == '"':
            in_str = True
            out.append(c)
        elif text.startswith("//", i):
            while i < len(text) and text[i] != "\n":
                i += 1
            continue
        else:
            out.append(c)
        i += 1
    return json.loads("".join(out))


def master_path(name):
    for d in DATA:
        p = d / name
        if p.exists():
            return p
    return None


def quest_info(subs):
    stages = {struct.unpack_from("<H", d, 0)[0] for t, d in subs if t == b"INDX" and len(d) >= 2}
    objectives = {struct.unpack_from("<H", d, 0)[0] for t, d in subs if t == b"QOBJ" and len(d) >= 2}
    return stages, objectives


def edid_of(payload):
    return next((d.rstrip(b"\0").decode("cp1252", "replace") for t, d in subrecords(payload) if t == b"EDID"), "")


def walk(buf, start, end):
    """Every record in a group, nested groups included (cells sit three groups deep)."""
    pos = start
    while pos + 24 <= end:
        rtype = buf[pos:pos + 4]
        size = struct.unpack_from("<I", buf, pos + 4)[0]
        if rtype == b"GRUP":
            yield from walk(buf, pos + 24, pos + size)
            pos += size
            continue
        flags, formid = struct.unpack_from("<II", buf, pos + 8)
        payload = buf[pos + 24:pos + 24 + size]
        if flags & 0x00040000:
            import zlib
            payload = zlib.decompress(payload[4:])
        yield rtype, formid, payload
        pos += 24 + size


def main():
    table = jsonc(ROOT / "data/player_story.json")
    rules = table["rules"]
    masters = {}
    for name in MASTERS:
        p = master_path(name)
        if p:
            masters[name] = Plugin(p, {"QUST", "GLOB", "CELL"})
    # quest EDID -> (form key, stages, objectives, plugin that last defined it)
    quests, globs, cells = {}, set(), {}
    for name, pl in masters.items():
        for _, _, fid, payload in pl.records("QUST"):
            subs = list(subrecords(payload))
            e = edid_of(payload)
            st, ob = quest_info(subs)
            quests[e] = (pl.key(fid), st, ob, name)
        for _, _, fid, payload in pl.records("GLOB"):
            globs.add(edid_of(payload))
        buf = pl.groups.get("CELL")
        if buf:
            for rtype, fid, payload in walk(buf, 24, len(buf)):
                if rtype == b"CELL":
                    cells[edid_of(payload)] = pl.key(fid)
    bad = 0
    keys = set()
    for r in rules:
        k = r["key"]
        if k in keys:
            print(f"DUPLICATE key {k}")
            bad += 1
        keys.add(k)
        plugin = r.get("plugin", "Skyrim.esm")
        if plugin not in masters:
            print(f"{k}: master {plugin} not found")
            bad += 1
            continue
        if "quest" in r:
            q = quests.get(r["quest"])
            if not q:
                print(f"{k}: no quest {r['quest']}")
                bad += 1
                continue
            for s in r.get("stages", [r["stage"]] if "stage" in r else []):
                if s not in q[1]:
                    print(f"{k}: {r['quest']} has no stage {s} (in {q[3]})")
                    bad += 1
            if "objective" in r and r["objective"] not in q[2]:
                print(f"{k}: {r['quest']} has no objective {r['objective']}")
                bad += 1
        if "global" in r and r["global"] not in globs:
            print(f"{k}: no global {r['global']}")
            bad += 1
        if "cell" in r:
            want = (plugin.lower(), int(r.get("form", "0"), 16))
            if r["cell"] not in cells:
                print(f"{k}: no cell {r['cell']}")
                bad += 1
            elif cells[r["cell"]] != want:
                print(f"{k}: cell {r['cell']} is {cells[r['cell']]}, the rule says {want}")
                bad += 1
        if "deadRef" in r:
            local = int(r["deadRef"], 16)
            found = False
            pl = masters[plugin]
            data = Path(pl.path).read_bytes()
            # cheap: the ACHR header with this form id somewhere in the file
            for m in re.finditer(re.escape(struct.pack("<I", local)), data):
                if data[m.start() - 12:m.start() - 8] == b"ACHR":
                    found = True
                    break
            if not found:
                print(f"{k}: no actor reference {r['deadRef']} in {plugin}")
                bad += 1
        for dep in r.get("requires", []) + r.get("requiresAny", []) + r.get("unless", []):
            if dep not in {x["key"] for x in rules}:
                print(f"{k}: depends on unknown key {dep}")
                bad += 1
    print(f"{len(rules)} rules, {len(table.get('stats', []))} stat lines checked against {', '.join(masters)}: {bad} problem(s)")

    if "--profile" in sys.argv:
        profile = sys.argv[sys.argv.index("--profile") + 1]
        order = [l[1:].strip() for l in (LORERIM / "profiles" / profile / "plugins.txt").read_text(encoding="utf-8", errors="replace").splitlines() if l.startswith("*")]
        index = {}
        for d in (LORERIM / "mods").iterdir():
            if d.is_dir():
                for f in d.iterdir():
                    if f.suffix.lower() in (".esp", ".esm", ".esl"):
                        index.setdefault(f.name.lower(), f)
        wanted = {}
        for r in rules:
            if "quest" in r and r["quest"] in quests:
                q = quests[r["quest"]]
                need = set(r.get("stages", [r["stage"]] if "stage" in r else []))
                obj = {r["objective"]} if "objective" in r else set()
                w = wanted.setdefault(q[0], [r["quest"], set(), set()])
                w[1] |= need
                w[2] |= obj
        hits, dropped, unreadable = 0, 0, 0
        for name in order:
            if name in MASTERS:
                continue
            path = index.get(name.lower()) or find_plugin(name)
            if not path:
                continue
            try:
                pl = Plugin(path, {"QUST"})
            except Exception:
                unreadable += 1
                continue
            for _, _, fid, payload in pl.records("QUST"):
                key = pl.key(fid)
                if key not in wanted:
                    continue
                edid, need, obj = wanted[key]
                st, ob = quest_info(list(subrecords(payload)))
                hits += 1
                lost = sorted(need - st) + [f"objective {o}" for o in sorted(obj - ob)]
                if lost:  # an override replaces the whole record: a stage it lacks is gone
                    dropped += 1
                    print(f"  {edid} in {name}: drops {lost}")
                else:
                    print(f"  {edid} in {name}: keeps the stages used")
        print(f"load order {profile}: {len(order)} active plugins, {hits} overrides of these quests, {dropped} drop a stage used, {unreadable} unreadable")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
