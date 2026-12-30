"""Resolve Grudgeborn's camps and spawn forms against the real game data.

    python -I tools/resolve_forms.py                     # masters only; rewrites data/camps.json and data/forms.json
    python -I tools/resolve_forms.py --check             # print what would change, write nothing
    python -I tools/resolve_forms.py --plugins "<profile>/plugins.txt" --mods "<MO2>/mods"
                                                         # also read the load order: report locations its plugins
                                                         # add or change (camps.json still uses the masters only)

What it does, reading the plugin files directly (TES4 records and groups, zlib records, localized strings out of
"Skyrim - Interface.bsa"):

* Maps every camp in data/camps.json to a real Location (LCTN): editor ID, form ("Skyrim.esm:01916F", the id local to
  the plugin that defines it), its hold (from the parent chain up to a LocTypeHold location), the map marker and the
  boss container ("strongbox", the BossContainer location ref) where the location or one of its children has one.
* Proposes camps for dungeons the outfits plausibly hold, by the location's own LocType keyword and the outfit's ground:
  Forsworn camps, vampire lairs, warlock lairs (necromancers), Falmer hives, Solstheim's bandit camps (the Reavers).
  Draugr crypts, dragon lairs and dragon priest lairs are never proposed. Mainland bandit camps have no outfit (plain
  bandits are not one); they are listed in data/camp_proposals.json for later.
* Writes data/forms.json: per-outfit leveled actor lists for spawning people the player never met, and the props the
  plugin places (supply cart, barrels, sacks, horses, gold). Every editor ID is looked up in the masters; missing ones
  are dropped and reported, never guessed.
"""
import argparse
import json
import re
import struct
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LORERIM = Path("X:/Modlists/LoreRim")
DATA_DIRS = [LORERIM / "Stock Game/Data", LORERIM / "mods/Official Master Files - Cleaned Plugins"]
MASTERS = ["Skyrim.esm", "Update.esm", "Dawnguard.esm", "HearthFires.esm", "Dragonborn.esm"]
INTERFACE_BSA = LORERIM / "Stock Game/Data/Skyrim - Interface.bsa"

# Location keyword -> outfit that plausibly holds such places (only on its own ground).
PROPOSE = {
    "LocTypeForswornCamp": ["forsworn"],
    "LocTypeVampireLair": ["vampires", "volkihar"],
    "LocTypeWarlockLair": ["necromancers"],
    "LocTypeFalmerHive": ["falmer"],
}
NEVER = {"LocTypeDraugrCrypt", "LocTypeDragonLair", "LocTypeDragonPriestLair", "LocTypePlayerHouse"}
SOLSTHEIM_BANDITS = "reavers"
# Places a main, guild or Daedric quest runs through: never proposed (their occupants belong to the story).
QUEST_PLACES = {"Irkngthand", "Potema's Catacombs", "Bloodskal Barrow", "Nightcaller Temple", "Fellglow Keep", "Haemar's Shame"}
# The dark: the Falmer live under the earth, in their hives and the Dwemer ruins they took. A camp is tagged "dark": "hive"
# (LocTypeFalmerHive) or "ruin" (LocTypeDwarvenAutomatons); "dwellers" outfits hold only dark camps, others hold no hive.
DARK = {"LocTypeFalmerHive": "hive", "LocTypeDwarvenAutomatons": "ruin"}
DWELLERS = ["falmer"]
# Hive-keyword places that are surface buildings with a Falmer tunnel dug under them: not a Falmer camp.
SURFACE_HIVES = {"Frostflow Lighthouse"}
# Places a questline seals or scripts: closed (no one is taken there, nothing is placed there) until that quest is done.
# camp -> (quest editor ID, the quest's name as the game shows it, checked). The stage is the quest's own "Complete
# Quest" stage, read from the masters. Irkngthand (TG08B Blindsighted) is no camp; player-defeat gates it itself.
GATES = {
    "Blackreach": ("MQ205", "Elder Knowledge"),            # the Elder Scroll; the way in is sealed until the sphere
    "Sky Haven Temple": ("MQ203", "Alduin's Wall"),         # the blood-sealed door
    "Thalmor Embassy": ("MQ201", "Diplomatic Immunity"),    # the party, the invitation
    "Dawnstar Sanctuary": ("DB10", "Death Incarnate"),      # the Brotherhood moves in afterwards; door and password
    "Castle Volkihar": ("DLC1VQ02", "Bloodline"),           # the gate opens for Serana
    "Temple of Miraak": ("DLC2MQ02", "The Temple of Miraak"),  # the inner doors open with the quest
}

# Camp names whose Location has a different full name in the game.
NAME_OVERRIDES = {
    "Palace of the Kings": "WindhelmPalaceOfTheKingsLocation",
    "The Ragged Flagon": "RiftenRaggedFlagonLocation",
    "Falkreath Sanctuary": "DarkBrotherhoodSanctuaryLocation",
    "Dawnstar Sanctuary": "DawnstarSanctuaryLocation",
    "Bards College": "SolitudeBardsCollegeLocation",
    "Black-Briar Manor": "RiftenBlackBriarManorLocation",
    "Black-Briar Meadery": "RiftenBlackBriarMeaderyLocation",
    "House of Clan Battle-Born": "WhiterunHouseBattleBornLocation",
    "House Gray-Mane": "WhiterunHouseGrayManeLocation",
    "College of Winterhold": "WinterholdCollegeLocation",
    "Shatter-Shield Office": "WindhelmClanShatterShieldOfficesLocation",
    "Driftshade Refuge": "DriftshadeSanctuaryLocation",  # the Silver Hand's name for the fort
}

# Spawn bases per outfit (leveled actor lists), first found wins order. Editor IDs; verified below.
SPAWN = {
    "forsworn": ["LCharForswornMissile", "LCharForswornShaman", "LCharForswornMeleeFemale"],
    "falmer": ["LCharFalmerMelee", "LCharFalmerMissile", "LCharFalmerShaman"],
    "vampires": ["LCharVampire"],
    "necromancers": ["LCharWarlockNecroDarkElfM", "LCharWarlockNecroDarkElfF", "LCharWarlock01Necro"],
    "warlocks": ["LCharWarlock01Conjurer", "LCharWarlock01Fire", "LCharWarlock01Ice", "LCharWarlock01Storm"],
    "thalmor": ["LCharThalmorMagic", "LCharThalmorMissile"],
    "legion": ["LCharSoldierImperialVoiceTypeMaleSoldier"],
    "stormcloaks": ["LCharSoldierSonsVoiceTypeMaleNord", "LCharSoldierSonsVoiceTypeFemaleNord"],
    "vigilants": ["LCharVigilantOfStendarr"],
    "silverhand": ["LvlSilverhandMelee1H", "LvlSilverhandMelee2H", "LvlSilverhandMissile"],
    "afflicted": ["DA13LCharAfflictedMelee1H", "DA13LCharAfflictedMissile", "DA13LCharAfflictedWizard"],
    "hircine": ["DA05_LvlHuntersOfHircine"],
    "volkihar": ["DLC1LCharVampireMaleNordM", "DLC1LCharVampireFVampire"],
    "dawnguard": ["LCharDawnguardMelee1H"],
    "rieklings": ["DLC2LCharRieklingMelee", "DLC2LCharRieklingMissile"],
    "thirsk": ["DLC2LCharRieklingThirskMelee", "DLC2LCharRieklingThirskMissile"],
    "miraakcult": ["DLC2LCharCultist", "DLC2LCharCultistSummoner"],
    "reavers": ["DLC2LCharBanditMissile", "DLC2LCharBanditMagic"],
    "blackblood": ["DLC2LCharBanditMissile", "DLC2LCharBanditMagic"],
}
PROPS = {
    "cart": ("STAT", "VendorCartStatic01"),
    "barrel": ("CONT", "BarrelFood01_NoRespawn"),
    "sack": ("CONT", "MiscSackLarge_NoRespawn"),
    "horse": ("NPC_", "EncHorseSaddledGrey"),
    "packHorse": ("NPC_", "EncHorseBrown"),
    "gold": ("MISC", "Gold001"),
    "bossContainerType": ("LCRT", "BossContainer"),
    "centerMarkerType": ("LCRT", "LocationCenterMarker"),
    "fireKeyword": ("KYWD", "MagicDamageFire"),
}
WANT_EDIDS = {"LVLN", "CONT", "STAT", "NPC_", "MISC", "LCRT", "KYWD", "QUST"}


# ---- reading plugins ---------------------------------------------------------------------------------------------

def subrecords(payload):
    pos = 0
    big = 0
    while pos + 6 <= len(payload):
        stype = payload[pos:pos + 4]
        ssize = struct.unpack_from("<H", payload, pos + 4)[0]
        if stype == b"XXXX":
            big = struct.unpack_from("<I", payload, pos + 6)[0]
            pos += 6 + ssize
            continue
        if big:
            ssize, big = big, 0
        yield stype, payload[pos + 6:pos + 6 + ssize]
        pos += 6 + ssize


def iter_records(buf, start, end):
    pos = start
    while pos < end:
        rtype = buf[pos:pos + 4]
        size = struct.unpack_from("<I", buf, pos + 4)[0]
        if rtype == b"GRUP":
            yield from iter_records(buf, pos + 24, pos + size)
            pos += size
            continue
        flags, formid = struct.unpack_from("<II", buf, pos + 8)
        payload = buf[pos + 24:pos + 24 + size]
        if flags & 0x00040000:
            payload = zlib.decompress(payload[4:])
        yield rtype.decode("ascii", "replace"), flags, formid, payload
        pos += 24 + size


class Plugin:
    def __init__(self, path, wanted_groups):
        self.path = Path(path)
        self.name = self.path.name
        self.groups = {}
        with open(path, "rb") as f:
            head = f.read(24)
            hsize = struct.unpack_from("<I", head, 4)[0]
            self.flags = struct.unpack_from("<I", head, 8)[0]
            hdr = f.read(hsize)
            self.masters = [d.rstrip(b"\0").decode("cp1252") for t, d in subrecords(hdr) if t == b"MAST"]
            pos = 24 + hsize
            f.seek(0, 2)
            total = f.tell()
            while pos + 24 <= total:
                f.seek(pos)
                g = f.read(24)
                size = struct.unpack_from("<I", g, 4)[0]
                label = g[8:12].decode("ascii", "replace")
                if label in wanted_groups:
                    self.groups[label] = (g + f.read(size - 24))
                pos += size
        self.localized = bool(self.flags & 0x80)
        self.light = bool(self.flags & 0x200) or self.name.lower().endswith(".esl")

    def key(self, formid):
        """Global (plugin, local id) for a form id as written inside this plugin."""
        idx = formid >> 24
        owner = self.masters[idx] if idx < len(self.masters) else self.name
        return owner.lower(), formid & 0xFFFFFF

    def records(self, rtype):
        buf = self.groups.get(rtype)
        if not buf:
            return
        yield from iter_records(buf, 24, len(buf))


def bsa_strings(bsa_path, wanted):
    """Read uncompressed string tables out of a v104/105 BSA (Skyrim - Interface.bsa holds them)."""
    out = {}
    data = Path(bsa_path).read_bytes()
    magic, ver, off, aflags, nfold, nfile, lfold, lfile, _ = struct.unpack_from("<4sIIIIIIII", data, 0)
    if magic != b"BSA\0":
        raise RuntimeError(f"{bsa_path}: not a BSA")
    pos = off
    counts = []
    for _ in range(nfold):
        if ver == 105:
            _, c, _, _ = struct.unpack_from("<QIIQ", data, pos)
            pos += 24
        else:
            _, c, _ = struct.unpack_from("<QII", data, pos)
            pos += 16
        counts.append(c)
    recs = []
    for c in counts:
        n = data[pos]
        folder = data[pos + 1:pos + n].decode("cp1252")
        pos += 1 + n
        for _ in range(c):
            _, size, offset = struct.unpack_from("<QII", data, pos)
            pos += 16
            recs.append((folder, size, offset))
    names = data[pos:pos + lfile].split(b"\0")
    compressed_default = bool(aflags & 4)
    for (folder, size, offset), name in zip(recs, names):
        fname = name.decode("cp1252").lower()
        if fname not in wanted:
            continue
        comp = compressed_default != bool(size & 0x40000000)
        size &= 0x3FFFFFFF
        if comp:
            raise RuntimeError(f"{fname} is compressed in the BSA; extract it by hand")
        out[fname] = data[offset:offset + size]
    return out


def parse_strings(blob):
    table = {}
    count, _ = struct.unpack_from("<II", blob, 0)
    base = 8 + count * 8
    for i in range(count):
        sid, off = struct.unpack_from("<II", blob, 8 + i * 8)
        p = base + off
        end = blob.index(b"\0", p)
        table[sid] = blob[p:end].decode("cp1252", "replace")
    return table


# ---- the game's locations ---------------------------------------------------------------------------------------

class World:
    def __init__(self, plugins):
        self.plugins = plugins
        self.edid = {}       # (rtype, edid) -> (plugin, local)
        self.kywd = {}       # key -> edid
        self.lcrt = {}       # key -> edid
        self.lctn = {}       # key -> dict (last override wins)
        self.lctn_src = {}   # key -> plugin name that last touched it
        strings = {}
        wanted = {f"{Path(p.name).stem.lower()}_english.strings" for p in plugins if p.localized}
        if wanted:
            for fname, blob in bsa_strings(INTERFACE_BSA, wanted).items():
                strings[fname.split("_english")[0]] = parse_strings(blob)
        for p in plugins:
            table = strings.get(Path(p.name).stem.lower(), {})
            for rtype in WANT_EDIDS:
                for _, _, fid, payload in p.records(rtype):
                    for t, d in subrecords(payload):
                        if t == b"EDID":
                            e = d.rstrip(b"\0").decode("cp1252")
                            k = p.key(fid)
                            self.edid[(rtype, e)] = k
                            if rtype == "KYWD":
                                self.kywd[k] = e
                            if rtype == "LCRT":
                                self.lcrt[k] = e
                            break
            for _, _, fid, payload in p.records("LCTN"):
                k = p.key(fid)
                loc = {"key": k, "edid": "", "name": "", "parent": None, "keywords": [], "special": [], "marker": None}
                for t, d in subrecords(payload):
                    if t == b"EDID":
                        loc["edid"] = d.rstrip(b"\0").decode("cp1252")
                    elif t == b"FULL":
                        if p.localized and len(d) == 4:
                            loc["name"] = table.get(struct.unpack("<I", d)[0], "")
                        else:
                            loc["name"] = d.rstrip(b"\0").decode("cp1252")
                    elif t == b"PNAM" and len(d) == 4:
                        loc["parent"] = p.key(struct.unpack("<I", d)[0])
                    elif t == b"KWDA":
                        loc["keywords"] = [p.key(x) for x in struct.unpack(f"<{len(d) // 4}I", d)]
                    elif t == b"LCSR":
                        for i in range(0, len(d) - 15, 16):
                            typ, ref, where = struct.unpack_from("<III", d, i)
                            loc["special"].append((p.key(typ), p.key(ref)))
                    elif t == b"MNAM" and len(d) == 4:
                        loc["marker"] = p.key(struct.unpack("<I", d)[0])
                self.lctn[k] = loc
                self.lctn_src[k] = p.name
        self.children = {}
        for k, loc in self.lctn.items():
            if loc["parent"]:
                self.children.setdefault(loc["parent"], []).append(k)
        self.by_edid = {loc["edid"]: k for k, loc in self.lctn.items()}
        # Quests: name and the stages whose log entry completes the quest (QSDT flag 0x01). Last override wins.
        self.qust = {}
        for p in plugins:
            table = strings.get(Path(p.name).stem.lower(), {})
            for _, _, fid, payload in p.records("QUST"):
                q = {"key": p.key(fid), "edid": "", "name": "", "complete": []}
                stage = None
                for t, d in subrecords(payload):
                    if t == b"EDID":
                        q["edid"] = d.rstrip(b"\0").decode("cp1252")
                    elif t == b"FULL":
                        q["name"] = table.get(struct.unpack("<I", d)[0], "") if p.localized and len(d) == 4 else d.rstrip(b"\0").decode("cp1252")
                    elif t == b"INDX" and len(d) >= 2:
                        stage = struct.unpack_from("<H", d, 0)[0]
                    elif t == b"QSDT" and d and stage is not None and d[0] & 0x01 and stage not in q["complete"]:
                        q["complete"].append(stage)
                if q["edid"]:
                    self.qust[q["edid"]] = q

    def kw(self, loc):
        return {self.kywd.get(k, "") for k in loc["keywords"]}

    def hold(self, key):
        seen = set()
        while key and key not in seen:
            seen.add(key)
            loc = self.lctn.get(key)
            if not loc:
                break
            if "LocTypeHold" in self.kw(loc):
                name = loc["name"]
                if name.lower().startswith("the "):
                    name = name[4:]
                if name.endswith(" Hold"):
                    name = name[:-5]
                return name
            if "Solstheim" in loc["edid"]:
                return "Solstheim"
            key = loc["parent"]
        return ""

    def strongbox(self, key, depth=0):
        loc = self.lctn.get(key)
        if not loc:
            return None
        for typ, ref in loc["special"]:
            if self.lcrt.get(typ) == "BossContainer":
                return ref
        if depth < 2:
            for child in sorted(self.children.get(key, []), key=lambda c: self.lctn[c]["edid"]):
                box = self.strongbox(child, depth + 1)
                if box:
                    return box
        return None


def form(key):
    plugin, local = key
    return f"{CASE.get(plugin, plugin)}:{local:06X}"


CASE = {}


def norm(s):
    return re.sub(r"[^a-z0-9]", "", s.lower())


def load_jsonc(path):
    text = Path(path).read_text(encoding="utf-8")
    text = re.sub(r"^\s*//.*$", "", text, flags=re.M)
    return json.loads(text)


def find_plugin(name, extra_dirs=()):
    for d in reversed([*DATA_DIRS, *extra_dirs]):
        p = Path(d) / name
        if p.exists():
            return p
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--plugins", help="a profile's plugins.txt, to report the load order's own locations")
    ap.add_argument("--mods", help="MO2 mods folder for --plugins")
    args = ap.parse_args()

    outfits = load_jsonc(ROOT / "data/outfits.json")["outfits"]
    ground = {o["key"]: o.get("holds", []) for o in outfits if o.get("enabled", True)}
    requires = {o.get("requires", "") for o in outfits} - {""}

    names = list(MASTERS) + sorted(requires)
    plugins = []
    for n in names:
        p = find_plugin(n)
        if not p:
            print(f"missing master {n}", file=sys.stderr)
            continue
        plugins.append(Plugin(p, {"LCTN", *WANT_EDIDS}))
        CASE[p.name.lower()] = p.name
    world = World(plugins)
    print(f"read {len(plugins)} masters: {len(world.lctn)} locations")

    camps_doc = load_jsonc(ROOT / "data/camps.json")
    camps = [c for c in camps_doc["camps"] if not c.get("proposed")]
    used = set()
    unresolved = []
    for c in camps:
        key = None
        want = c.get("location") or NAME_OVERRIDES.get(c["name"])
        if want:
            key = world.by_edid.get(want)
        if not key:
            cands = [k for k, loc in world.lctn.items() if norm(loc["name"]) == norm(c["name"])]
            if len(cands) > 1:
                # Prefer the one with a boss container, then a clearable one, then the shortest editor ID.
                cands.sort(key=lambda k: (world.strongbox(k) is None, "LocTypeClearable" not in world.kw(world.lctn[k]),
                                          len(world.lctn[k]["edid"])))
            key = cands[0] if cands else None
        if not key:
            unresolved.append(c["name"])
            continue
        loc = world.lctn[key]
        used.add(key)
        hold = world.hold(key)
        if c.get("hold") and hold and c["hold"] != hold:
            print(f"  hold: {c['name']}: data says {c['hold']}, the game says {hold} - using the game's")
        c["hold"] = hold or c.get("hold", "")
        c["location"] = loc["edid"]
        c["form"] = form(key)
        box = world.strongbox(key)
        if box:
            c["strongbox"] = form(box)
        else:
            c.pop("strongbox", None)
        if loc["marker"]:
            c["marker"] = form(loc["marker"])
        gate = GATES.get(c["name"])
        q = world.qust.get(gate[0]) if gate else None
        if gate and (not q or q["name"] != gate[1] or not q["complete"]):
            print(f"  gate: {c['name']}: quest {gate[0]} is not \"{gate[1]}\" with a completion stage in the masters")
            unresolved.append(f"{c['name']} (gate)")
            q = None
        if q:
            c["gate"] = {"quest": q["edid"], "form": form(q["key"]), "stage": min(q["complete"])}
        else:
            c.pop("gate", None)

    def dark(key):
        loc = world.lctn.get(key)
        if not loc or loc["name"] in SURFACE_HIVES:
            return None
        kws = world.kw(loc)
        return next((v for k, v in DARK.items() if k in kws), None)

    dwellers = camps_doc.get("dwellers", DWELLERS)
    for c in camps:
        if not c.get("form"):
            continue
        d = dark(world.by_edid.get(c["location"]))
        if d:
            c["dark"] = d
        else:
            c.pop("dark", None)
        if c.get("holder") in dwellers and not d:
            print(f"  dark: {c['name']} is held by {c['holder']} but is no hive or Dwemer ruin")
            unresolved.append(f"{c['name']} (not under the earth)")

    proposed, wild = [], []
    for key, loc in sorted(world.lctn.items(), key=lambda kv: kv[1]["edid"]):
        if key in used or not loc["name"] or loc["name"] in QUEST_PLACES:
            continue
        kws = world.kw(loc)
        if kws & NEVER or not (kws & {"LocTypeClearable", "LocTypeDungeon"}):
            continue
        hold = world.hold(key)
        holder = None
        for kwname, keys in PROPOSE.items():
            if kwname in kws:
                holder = next((k for k in keys if hold in ground.get(k, [])), None)
                break
        if not holder and "LocTypeBanditCamp" in kws:
            if hold == "Solstheim" and SOLSTHEIM_BANDITS in ground:
                holder = SOLSTHEIM_BANDITS
            else:
                wild.append({"name": loc["name"], "hold": hold, "location": loc["edid"], "form": form(key)})
                continue
        if not holder:
            continue
        d = dark(key)
        if holder in dwellers and not d:
            continue
        entry = {"name": loc["name"], "hold": hold, "holder": holder, "location": loc["edid"], "form": form(key), "proposed": True}
        if d:
            entry["dark"] = d
        box = world.strongbox(key)
        if box:
            entry["strongbox"] = form(box)
        if loc["marker"]:
            entry["marker"] = form(loc["marker"])
        proposed.append(entry)

    # Keep one camp per name (a few places have several locations sharing a name, e.g. exterior and interior).
    seen_names = {norm(c["name"]) for c in camps}
    deduped = []
    for e in proposed:
        if norm(e["name"]) in seen_names:
            continue
        seen_names.add(norm(e["name"]))
        deduped.append(e)
    proposed = deduped

    spawn = {}
    for outfit, edids in SPAWN.items():
        if outfit not in ground:
            continue
        got = [form(world.edid[("LVLN", e)]) for e in edids if ("LVLN", e) in world.edid]
        missing = [e for e in edids if ("LVLN", e) not in world.edid]
        if missing:
            print(f"  spawn: {outfit}: not in the masters: {', '.join(missing)}")
        if got:
            spawn[outfit] = got
    props = {}
    for name, (rtype, e) in PROPS.items():
        if (rtype, e) in world.edid:
            props[name] = form(world.edid[(rtype, e)])
        else:
            print(f"  props: {name}: {rtype} {e} not in the masters")

    print(f"camps: {len(camps) - len(unresolved)} of {len(camps)} resolved, {len(proposed)} proposed, {len(wild)} bandit camps without an outfit")
    for n in unresolved:
        print(f"  unresolved: {n}")
    for c in camps:
        if c.get("location"):
            print(f"  {c['name']:<28} {c['holder']:<16} {c['hold']:<11} {c['location']:<40} {c['form']}{'  box ' + c['strongbox'] if c.get('strongbox') else ''}")
    by_holder = {}
    for e in proposed:
        by_holder.setdefault(e["holder"], []).append(e["name"])
    for h, ns in sorted(by_holder.items()):
        print(f"  proposed for {h} ({len(ns)}): {', '.join(ns)}")

    if args.plugins:
        report_load_order(args.plugins, args.mods, world)

    if args.check:
        return
    header = (
        "  // Camps and hideouts. Written by tools/resolve_forms.py from the masters: \"location\" is the Skyrim Location editor ID,\n"
        "  // \"form\" its plugin and local form ID, \"strongbox\" the location's boss container (BossContainer ref), \"marker\" its map\n"
        "  // marker. \"proposed\" camps come from the location's own LocType keyword on the outfit's ground. Hand edits to names,\n"
        "  // holders and \"outlaws\" survive a rerun; locations are looked up again.\n"
        "  // \"outlaws\": outfits whose men may be killed without a bounty; lawful outfits raid their camps.\n"
        "  // \"dark\": the camp is under the earth, a Falmer \"hive\" or a Dwemer \"ruin\" (the location's LocType keyword).\n"
        "  // \"dwellers\": outfits that keep to the dark: they hold only dark camps, and no one else holds a hive.\n"
        "  // \"gate\": a questline seals or scripts the place: closed until that quest is complete (its stage from the masters).\n"
        "  // \"clears\": false: a home, a guild or a questline's own ground, which Skyrim never marks cleared: no job is to clear it.\n"
    )
    out = {"outlaws": camps_doc.get("outlaws", []), "camps": camps + proposed}
    lines = ["{", header.rstrip("\n"), f'  "outlaws": {json.dumps(out["outlaws"])},', f'  "dwellers": {json.dumps(dwellers)},',
             '  "camps": [']
    allc = out["camps"]
    for i, c in enumerate(allc):
        lines.append("    " + json.dumps(c, ensure_ascii=False) + ("," if i + 1 < len(allc) else ""))
    lines += ["  ]", "}", ""]
    (ROOT / "data/camps.json").write_text("\n".join(lines), encoding="utf-8")
    (ROOT / "data/camp_proposals.json").write_text(json.dumps({
        "_note": "Bandit camps with no outfit to hold them (plain bandits are not an outfit). Written by tools/resolve_forms.py.",
        "banditCamps": wild}, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    (ROOT / "data/forms.json").write_text(json.dumps({
        "_note": "Written by tools/resolve_forms.py from the masters. plugin:localID. spawnBases are leveled actor lists per outfit.",
        "spawnBases": spawn, "props": props}, indent=1) + "\n", encoding="utf-8")
    print("wrote data/camps.json, data/camp_proposals.json, data/forms.json")


def report_load_order(plugins_txt, mods_dir, world):
    """Locations the load order's own plugins add or change (by keyword), for review. Reads only LCTN groups."""
    order = []
    for line in Path(plugins_txt).read_text(encoding="utf-8", errors="replace").splitlines():
        line = line.strip()
        if line.startswith("*"):
            order.append(line[1:])
    index = {}
    if mods_dir:
        for d in Path(mods_dir).iterdir():
            if d.is_dir():
                for f in d.iterdir():
                    if f.suffix.lower() in (".esp", ".esm", ".esl"):
                        index.setdefault(f.name.lower(), f)
    added, changed, unreadable = [], [], 0
    base_names = {p.name.lower() for p in world.plugins}
    for name in order:
        if name.lower() in base_names:
            continue
        path = index.get(name.lower()) or find_plugin(name)
        if not path:
            continue
        try:
            p = Plugin(path, {"LCTN"})
        except Exception:
            unreadable += 1
            continue
        for _, _, fid, payload in p.records("LCTN"):
            k = p.key(fid)
            edid = next((d.rstrip(b"\0").decode("cp1252") for t, d in subrecords(payload) if t == b"EDID"), "")
            (changed if k in world.lctn else added).append((name, edid))
    print(f"load order: {len(order)} active plugins, {len(added)} new locations, {len(changed)} location overrides, {unreadable} unreadable")
    for name, edid in added[:60]:
        print(f"  new  {edid:<44} {name}")
    touched = {}
    for name, edid in changed:
        touched.setdefault(name, []).append(edid)
    for name, edids in sorted(touched.items(), key=lambda kv: -len(kv[1]))[:25]:
        print(f"  overrides {len(edids):>4} in {name}")


if __name__ == "__main__":
    main()
