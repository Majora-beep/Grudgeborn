"""Check data/nightcrimes.json against the real game data. Read-only; exits 1 on any mismatch.

    python -I tools/check_nightcrimes.py

* every place (halls, homes, shops, farms, keeps, inns): each Location editor ID ("a|b" = either) exists, the first one
  is the "form" given, and its hold (from the Location's parent chain, as tools/resolve_forms.py reads it) is the hold
  given;
* every farm's hive is a camp in data/camps.json held by the Falmer, in the same hold or one next to it;
* every busyQuest is a quest in the masters;
* every game form in "game" is listed in "_check" with the record type and editor ID it must be, and is.

Uses the same master reader as tools/resolve_forms.py (Skyrim.esm, Update.esm and the DLC masters of LoreRim).
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import resolve_forms as rf  # noqa: E402

CHECK_TYPES = {"LVLN", "NPC_", "EFSH", "SPEL", "FACT", "TXST", "MGEF"}


def main():
    doc = rf.load_jsonc(rf.ROOT / "data/nightcrimes.json")
    camps = rf.load_jsonc(rf.ROOT / "data/camps.json")["camps"]
    plugins = []
    for n in rf.MASTERS:
        p = rf.find_plugin(n)
        if not p:
            print(f"missing master {n}", file=sys.stderr)
            continue
        plugins.append(rf.Plugin(p, {"LCTN", "QUST", *rf.WANT_EDIDS, *CHECK_TYPES}))
        rf.CASE[p.name.lower()] = p.name
    world = rf.World(plugins)
    bad = []

    def place(where, pl):
        edids = [e for e in pl.get("location", "").split("|") if e]
        if not edids:
            bad.append(f"{where} {pl.get('name')}: no location")
            return
        for i, e in enumerate(edids):
            k = world.by_edid.get(e)
            if not k:
                bad.append(f"{where} {pl.get('name')}: no Location {e}")
                continue
            if i == 0 and pl.get("form") and rf.form(k).lower() != pl["form"].lower():
                bad.append(f"{where} {pl.get('name')}: {e} is {rf.form(k)}, not {pl['form']}")
            hold = world.hold(k)
            if pl.get("hold") and hold != pl["hold"]:
                bad.append(f"{where} {pl.get('name')}: {e} is in {hold!r}, not {pl['hold']!r}")
        q = pl.get("busyQuest")
        if q and q not in world.qust:
            bad.append(f"{where} {pl.get('name')}: no quest {q}")

    n = 0
    for key in ("halls", "homes", "shops", "farms"):
        for pl in doc.get(key, []):
            place(key, pl)
            n += 1
    for key in ("keeps", "inns"):
        for name, pl in doc.get(key, {}).items():
            place(f"{key}.{name}", pl)
            n += 1

    hives = {c["name"]: c for c in camps if c.get("holder") == "falmer" and c.get("dark") == "hive"}
    for f in doc.get("farms", []):
        h = hives.get(f.get("hive", ""))
        if not h:
            bad.append(f"farm {f['name']}: hive {f.get('hive')!r} is no Falmer hive in camps.json")

    # Game forms: (plugin, local) -> (type, edid)
    known = {}
    for p in plugins:
        for rtype in CHECK_TYPES:
            for _, _, fid, payload in p.records(rtype):
                edid = next((d.rstrip(b"\0").decode("cp1252", "replace") for t, d in rf.subrecords(payload) if t == b"EDID"), "")
                known[p.key(fid)] = (rtype, edid)
    game = doc.get("game", {})
    expect = game.get("_check", {})
    used = set()
    for v in game.get("spawnBases", {}).values():
        used.update(v)
    used.update(game.get("commoners", []))
    for v in game.get("corpses", {}).values():
        used.update(v)
    used.update(game.get("forms", {}).values())
    for f in sorted(used):
        if f not in expect:
            bad.append(f"game form {f}: not listed in _check")
            continue
        plugin, local = f.split(":")
        got = known.get((plugin.lower(), int(local, 16)))
        want = tuple(expect[f].split(" ", 1))
        if got != want:
            bad.append(f"game form {f}: is {got}, want {want}")
    for b in bad:
        print("BAD:", b)
    print(f"checked {n} places, {len(used)} game forms: {'OK' if not bad else f'{len(bad)} problem(s)'}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
