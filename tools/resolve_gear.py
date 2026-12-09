"""Check every item and keyword data/gear.json names against the masters and write data/gear_forms.json.

    python -I tools/resolve_gear.py            # rewrites data/gear_forms.json; exit 1 if anything is missing
    python -I tools/resolve_gear.py --check    # report only

Items (ARMO / WEAP editor IDs, "A|B" alternatives) and material keywords (KYWD) are looked up in Skyrim.esm, Update.esm,
Dawnguard.esm, HearthFires.esm and Dragonborn.esm as LoreRim ships them. A tier's "requires" master must be the one
that defines its items. Pieces written as "Plugin.esp:01ABCD" (a mod's item) are left alone. Nothing is guessed: a
missing editor ID is an error.

gear_forms.json maps editor ID -> "Plugin.esm:localID" so the plugin can find the items without editor-ID lookups.
"""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from resolve_forms import MASTERS, ROOT, Plugin, find_plugin, load_jsonc  # noqa: E402

CASE = {m.lower(): m for m in MASTERS}


def main():
    check = "--check" in sys.argv
    plugins = []
    for m in MASTERS:
        p = find_plugin(m)
        if not p:
            print(f"missing master {m}")
            return 2
        plugins.append(Plugin(p, {"ARMO", "WEAP", "KYWD"}))
    from resolve_forms import subrecords  # noqa: E402

    edids = {}  # (rtype, edid) -> (plugin, local); later masters override earlier ones, as in the game
    for p in plugins:
        for rtype in ("ARMO", "WEAP", "KYWD"):
            for _, _, formid, payload in p.records(rtype):
                edid = next((d.rstrip(b"\0").decode("cp1252", "replace") for t, d in subrecords(payload) if t == b"EDID"), "")
                if edid:
                    edids[(rtype, edid)] = p.key(formid)

    def find(edid, kinds=("ARMO", "WEAP")):
        for k in kinds:
            if (k, edid) in edids:
                return edids[(k, edid)]
        return None

    gear = load_jsonc(ROOT / "data/gear.json")
    out, missing, wrong_master = {}, [], []
    for key, line in gear["lines"].items():
        for ti, tier in enumerate(line["tiers"]):
            pieces = list(tier.get("items", []))
            for race, alt in tier.get("byRace", {}).items():
                pieces += alt
            for piece in pieces:
                for item in piece.split("|"):
                    if ":" in item:
                        continue  # a mod's form, written by plugin and local id
                    k = find(item)
                    if not k:
                        missing.append(f"{key}[{ti}] {item}")
                        continue
                    out[item] = f"{CASE.get(k[0], k[0])}:{k[1]:06X}"
                    req = tier.get("requires", "")
                    if k[0] not in ("skyrim.esm", "update.esm") and req.lower() != k[0]:
                        wrong_master.append(f"{key}[{ti}] {item} is from {CASE.get(k[0], k[0])} but the tier requires '{req}'")
            if line.get("uniform") and tier.get("materials"):
                missing.append(f"{key}[{ti}] is a uniform line: no materials")
            for kw in tier.get("materials", []):
                if not find(kw, ("KYWD",)):
                    missing.append(f"{key}[{ti}] keyword {kw}")
        for si, sp in enumerate(line.get("spoils", [])):
            k = find(sp["item"])
            if not k:
                missing.append(f"{key} spoils[{si}] {sp['item']}")
            else:
                out[sp["item"]] = f"{CASE.get(k[0], k[0])}:{k[1]:06X}"
    for kw in gear.get("materialRanks", {}):
        k = find(kw, ("KYWD",))
        if not k:
            missing.append(f"materialRanks keyword {kw}")
        else:
            out[kw] = f"{CASE.get(k[0], k[0])}:{k[1]:06X}"
    lines = set(gear["lines"])
    for name, rule in [*gear.get("outfits", {}).items(), *gear.get("kinds", {}).items(), ("holdGuards", gear.get("holdGuards", {})), ("loner", gear.get("loner", {}))]:
        if not rule.get("none") and rule.get("line") not in lines:
            missing.append(f"{name}: no line '{rule.get('line')}'")
        for race, ln in rule.get("races", {}).items():
            if ln not in lines:
                missing.append(f"{name}: races {race}: no line '{ln}'")
    for m in missing:
        print("missing:", m)
    for w in wrong_master:
        print("requires:", w)
    print(f"{len(out)} forms resolved, {len(missing)} missing, {len(wrong_master)} with a wrong 'requires'")
    if missing or wrong_master:
        return 1
    if not check:
        doc = {"_note": "Written by tools/resolve_gear.py from the masters: editor ID -> plugin:localID for data/gear.json.", "forms": dict(sorted(out.items()))}
        (ROOT / "data/gear_forms.json").write_text(json.dumps(doc, indent=1) + "\n", encoding="utf-8", newline="\n")
        print("wrote data/gear_forms.json")
    return 0


if __name__ == "__main__":
    sys.exit(main())
