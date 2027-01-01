"""Write data/plugin/townsfolk.json: the townsfolk's records in Grudgeborn.esp (docs/DESIGN.md "Townsfolk"). Read-only on
the masters.

    python -I tools/resolve_townsfolk.py "<Data>/Skyrim.esm" "<Data>/Dawnguard.esm" "<Data>/Dragonborn.esm" [--check]

For each race and sex, a leveled list of the game's own generic people of that race and sex (non-unique, with their own
face and a voice: world-encounter travellers, hunters, soldiers, farmers...; never bandits, cultists or the dead) and a
citizen (NPC_) that takes only its traits from that list: face, race, sex, voice and build come from a real vanilla
person, everything else (name "Townsperson", the Citizen class, cowardly and unaggressive AI, the townsfolk faction
and packages) is ours. Also checks every outfit editor ID in data/townsfolk.json against the masters. --check only
reports.
"""
import json
import re
import struct
import sys
from collections import defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from list_factions import iter_records, subrecords  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "data" / "plugin" / "townsfolk.json"
TOWNSFOLK = ROOT / "data" / "townsfolk.json"

RACES = {  # sim race name -> (vanilla race, record suffix)
    "Nord": 0x013746, "Imperial": 0x013744, "Breton": 0x013741, "Redguard": 0x013748, "Dunmer": 0x013742,
    "Altmer": 0x013743, "Bosmer": 0x013749, "Orsimer": 0x013747, "Khajiit": 0x013745, "Argonian": 0x013740,
}
CITIZEN_CLASS = "Skyrim.esm:01326B"   # Citizen
DEFAULT_OUTFIT = "Skyrim.esm:02D75E"  # FarmClothesOutfit02
# Donors: the game's generic people whose faces fit a town. Never anyone painted, robed or dead.
# Generic people only (encounter, world-encounter and point-of-interest records): a named character's editor ID is
# his name ("Angvid"), and his face would walk the streets twice. Bandits' faces are plain rugged faces of every race;
# their painted kin (Forsworn), bosses and casters are left out. Thalmor soldiers give the High Elves faces (the game has
# no other generic ones); a donor gives only its face, voice and build, never its robes, factions or AI.
GOOD = re.compile(r"^(DLC[12])?(Enc|WE|POI|WI)", re.I)
BAD = re.compile(r"forsworn|vampire|warlock|necro|draugr|silver|hag|falmer|skeleton|dremora|corpse|dead|"
                 r"ghost|spirit|prisoner|child|cultist|mythic|reaver|riekling|skaal|witch|conjurer|mage|wizard|"
                 r"orcmelee|boss|assassin|dark ?brotherhood|penitus|blade|psijic|test|dummy|template|^dun|^mq|^da\d|^ms\d|"
                 r"cwbattle|cwfieldco|cwmission|wejs|^tg|^db|^mg|^c0|^ff|^sons|^cw0|ulfric|tullius|galmar|rikke|"
                 r"elenwen|ondolemar|treas|sovngarde|alduin|^tes|copy|double|fake|imposter|clone|zombie|thrall",
                 re.I)
MAX_DONORS = 24


def top_groups(data):
    pos = 24 + struct.unpack_from("<I", data, 4)[0]
    while pos < len(data):
        size = struct.unpack_from("<I", data, pos + 4)[0]
        yield data[pos + 8:pos + 12], pos, size
        pos += size


def records(data, rtype):
    for t, pos, size in top_groups(data):
        if t == rtype:
            for rt, flags, formid, payload in iter_records(data, pos + 24, pos + size):
                if rt == rtype:
                    yield flags, formid, payload


def donors(esm, found):
    data = Path(esm).read_bytes()
    # Whose record it is: a DLC also holds its own copies of Skyrim.esm's people, and their form ID says so.
    header = data[24:24 + struct.unpack_from("<I", data, 4)[0]]
    masters = [d.rstrip(b"\0").decode("cp1252") for st, d in subrecords(header) if st == b"MAST"] + [Path(esm).name]
    npcs = {}  # local formid -> (race, takes traits from a template)
    parsed = []
    for flags, formid, payload in records(data, b"NPC_"):
        subs = dict()
        for st, d in subrecords(payload):
            subs.setdefault(st, d)
        acbs, rnam = subs.get(b"ACBS"), subs.get(b"RNAM")
        if acbs and rnam:
            npcs[formid & 0xFFFFFF] = (struct.unpack("<I", rnam)[0], bool(struct.unpack_from("<H", acbs, 18)[0] & 0x1 and b"TPLT" in subs))
        parsed.append((formid, subs))
    for formid, subs in parsed:
        edid = subs.get(b"EDID", b"").rstrip(b"\0").decode("cp1252", "replace")
        acbs, rnam, vtck = subs.get(b"ACBS"), subs.get(b"RNAM"), subs.get(b"VTCK")
        if not edid or not acbs or not rnam or not vtck or not GOOD.match(edid) or BAD.search(edid):
            continue
        aflags, tflags = struct.unpack_from("<I", acbs, 0)[0], struct.unpack_from("<H", acbs, 18)[0]
        if aflags & 0x20:  # unique
            continue
        race = struct.unpack("<I", rnam)[0]
        if b"TPLT" in subs and tflags & 0x1:  # takes its face from a template: a donor only if that is one plain NPC of his race
            tpl = npcs.get(struct.unpack("<I", subs[b"TPLT"])[0] & 0xFFFFFF)
            if not tpl or tpl[0] != race or tpl[1]:
                continue
        for name, rid in RACES.items():
            if race == rid:
                donor = (edid, f"{masters[min(formid >> 24, len(masters) - 1)]}:{formid & 0xFFFFFF:06X}")
                pool = found[(name, bool(aflags & 0x1))]
                if all(fid != donor[1] for _, fid in pool):  # a DLC's copy of someone already in
                    pool.append(donor)


def outfit_ids(esm):
    data = Path(esm).read_bytes()
    out = set()
    for _, _, payload in records(data, b"OTFT"):
        for st, d in subrecords(payload):
            if st == b"EDID":
                out.add(d.rstrip(b"\0").decode("cp1252", "replace"))
    return out


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    check = "--check" in sys.argv
    esm = args[0]  # Skyrim.esm first; the DLC masters after it add their own generic people
    found = defaultdict(list)  # (race, female) -> [(edid, "Plugin.esm:XXXXXX")]
    for m in args:
        donors(m, found)
    records_out = [
        {"type": "FACT", "edid": "GB_TownsfolkFaction", "name": "Grudgeborn townsfolk", "flags": ["HiddenFromPC"],
         "_comment": "rank = what he is doing: 1 walking to his next spot, 2 milling about at it (GB_LinkTarget: the spot's door)"},
        {"type": "PACK", "edid": "GB_TownWalk", "template": "Travel", "speed": "walk",
         "conditions": [{"function": "GetFactionRank", "param1": "GB_TownsfolkFaction", "op": "==", "value": 1}],
         "inputs": {"Place to Travel": {"type": "linkedRef", "keyword": "GB_LinkTarget", "radius": 256}}},
        {"type": "PACK", "edid": "GB_TownSandbox", "template": "Sandbox",
         "conditions": [{"function": "GetFactionRank", "param1": "GB_TownsfolkFaction", "op": "==", "value": 2}],
         "inputs": {"Location": {"type": "linkedRef", "keyword": "GB_LinkTarget", "radius": 900},
                    "Allow Sleeping": False, "Allow Wandering": True}},
        {"type": "PACK", "edid": "GB_TownStay", "template": "StayAtCurrentLocation",
         "_comment": "no rank yet (just placed) or the game lost his link: stay where he is"},
    ]
    report = []
    for race in RACES:
        for female in (False, True):
            sx = "F" if female else "M"
            pool = sorted(found.get((race, female), []))[:MAX_DONORS]
            report.append(f"{race}{sx}: {len(pool)} donors" + (f" ({', '.join(e for e, _ in pool[:4])}...)" if pool else ""))
            if not pool:
                continue
            lvl = f"GB_TownFaces{race}{sx}"
            records_out.append({"type": "LVLN", "edid": lvl, "flags": ["AllLevels"],
                                "entries": [[1, fid, 1] for _, fid in pool],
                                "_comment": "donors: " + ", ".join(e for e, _ in pool)})
            records_out.append({"type": "NPC_", "edid": f"GB_Townsfolk{race}{sx}", "name": "Townsperson",
                                "template": lvl, "race": f"Skyrim.esm:{RACES[race]:06X}", "class": CITIZEN_CLASS,
                                "outfit": DEFAULT_OUTFIT,
                                "factions": [{"faction": "GB_TownsfolkFaction", "rank": 0}],
                                "packages": ["GB_TownWalk", "GB_TownSandbox", "GB_TownStay"]})
    print("\n".join(report))
    # Every trade outfit must exist.
    have = outfit_ids(esm)
    text = TOWNSFOLK.read_text(encoding="utf-8")
    want = set()
    for m in re.finditer(r'"outfits"\s*:\s*\[([^\]]*)\]', text):
        want |= set(re.findall(r'"([^"]+)"', m.group(1)))
    missing = sorted(want - have)
    print(f"outfits: {len(want)} named, {len(missing)} missing{': ' + ', '.join(missing) if missing else ''}")
    if check:
        return 1 if missing else 0
    spec = {"_comment": ["Townsfolk (docs/DESIGN.md 'Townsfolk'): written by tools/resolve_townsfolk.py from Skyrim.esm.",
                         "Citizens take face, race, sex and voice from a leveled list of the game's own generic people;",
                         "plugin/src/townsfolk.cpp places them, names them, dresses them by trade and walks them between spots."],
            "records": records_out}
    OUT.write_text(json.dumps(spec, indent=1) + "\n", encoding="utf-8")
    print(f"wrote {OUT} ({len(records_out)} records)")
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main())
