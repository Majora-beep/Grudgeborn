"""Write Grudgeborn.esp (an ESPFE: an .esp with the light flag) from the spec files in data/plugin/*.json.

    python -I tools/build_plugin.py [--out build/plugin/Grudgeborn.esp] [--check]

Reproducible and diffable: the plugin is never edited by hand. Any branch adds records by adding a spec file
(data/plugin/<topic>.json); see docs/DESIGN.md "The Grudgeborn plugin file" for the format. Every record keeps its FormID
for good: data/plugin/formids.json maps editor IDs to light-range local IDs (0x800-0xFFF) and is updated (never
rewritten) when a new record appears; a removed record's ID is retired, not reused.

Next to the plugin it writes Seq/Grudgeborn.seq (as the Creation Kit does): the Start Game Enabled quests that own
dialogue, which the game needs before their topics are spoken. It ships with the .esp (Data/Seq/Grudgeborn.seq).

The generator also writes plugin/src/plugin_forms.h: the local IDs as C++ constants for the DLL
(TESDataHandler::LookupForm<T>(id, "Grudgeborn.esp")).

Records the writer knows: KYWD, FACT, GLOB, FLST, PACK (on a vanilla package template, layouts copied from Skyrim.esm
into data/plugin/pack_templates.json by tools/extract_pack_templates.py), QUST (aliases with packages and factions,
stages with log entries, objectives with targets), MESG, DIAL (a topic with its INFOs: own responses, or shared ones
that point at a vanilla INFO's recording); and "raw" records for anything else (subrecords as hex), so a
branch is never blocked on the writer. Form references in specs: a Grudgeborn editor ID ("GB_LinkTarget") or
"Plugin.esm:XXXXXX" (a master's local ID). --check also parses the written file back.
"""
import argparse
import json
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SPEC_DIR = ROOT / "data" / "plugin"
ID_MAP = SPEC_DIR / "formids.json"
TEMPLATES = SPEC_DIR / "pack_templates.json"
HEADER = ROOT / "plugin" / "src" / "plugin_forms.h"
PLUGIN_NAME = "Grudgeborn.esp"
FORM_VERSION = 44
LIGHT_MIN, LIGHT_MAX = 0x800, 0xFFF
MASTER_ORDER = ["Skyrim.esm", "Update.esm", "Dawnguard.esm", "HearthFires.esm", "Dragonborn.esm"]

# Top-level group order of Skyrim SE plugins (as the Creation Kit writes them).
GROUP_ORDER = ("GMST KYWD LCRT AACT TXST GLOB CLAS FACT HDPT HAIR EYES RACE SOUN ASPC MGEF SCPT LTEX ENCH SPEL SCRL ACTI "
               "TACT ARMO BOOK CONT DOOR INGR LIGH MISC APPA STAT SCOL MSTT PWAT GRAS TREE CLDC FLOR FURN WEAP AMMO NPC_ "
               "LVLN KEYM ALCH IDLM COBJ PROJ HAZD SLGM LVLI WTHR CLMT SPGD RFCT REGN NAVI CELL WRLD DIAL QUST IDLE PACK "
               "CSTY LSCR LVSP ANIO WATR EFSH EXPL DEBR IMGS IMAD FLST PERK BPTD ADDN AVIF CAMS CPTH VTYP MATT IPCT IPDS "
               "ARMA ECZN LCTN MESG RGDL DOBJ LGTM MUSC FSTP FSTS SMBN SMQN SMEN DLBR MUST DLVW WOOP SHOU EQUP RELA SCEN "
               "ASTP OTFT ARTO MATO MOVT SNDR DUAL SNCT SOPM COLL CLFM REVB").split()

# Condition functions, by name -> index. Each index read from Skyrim.esm's own conditions and SSEDump's decoding of them
# (tools/dump_record.py + SSEDump -dg:QUST); add more the same way, never from memory.
CTDA_FUNCTIONS = {
    "GetDistance": 1, "GetActorValue": 14, "GetCurrentTime": 18, "GetDead": 46, "GetQuestRunning": 56, "GetStage": 58,
    "GetStageDone": 59, "GetInFaction": 71, "GetIsID": 72, "GetFactionRank": 73, "GetGlobalValue": 74,
    "GetIsReference": 136, "GetIsCurrentPackage": 161, "IsInCombat": 289, "IsInInterior": 300, "GetInCurrentLoc": 359,
    "HasKeyword": 560, "GetIsAliasRef": 566, "GetVMQuestVariable": 629,
    "GetIsVoiceType": 426,  # Skyrim.esm: 5208 INFO conditions with a VTYP as parameter 1, all function 426
}
# Which parameter of a function is a form (resolved through refs) - the rest are ints.
CTDA_FORM_PARAMS = {"GetActorValue": (), "GetCurrentTime": (), "GetDead": (), "IsInCombat": (), "IsInInterior": (),
                    "GetStage": (1,), "GetStageDone": (1,), "GetQuestRunning": (1,), "GetInFaction": (1,), "GetIsID": (1,),
                    "GetFactionRank": (1,), "GetGlobalValue": (1,), "GetIsReference": (1,), "GetIsCurrentPackage": (1,),
                    "GetInCurrentLoc": (1,), "HasKeyword": (1,), "GetDistance": (1,), "GetIsAliasRef": (),
                    "GetVMQuestVariable": (1,), "GetIsVoiceType": (1,)}
CTDA_OPS = {"==": 0, "!=": 1, ">": 2, ">=": 3, "<": 4, "<=": 5}
CTDA_RUN_ON = {"subject": 0, "target": 1, "reference": 2, "combatTarget": 3, "linkedRef": 4, "alias": 5,
               "packageData": 6, "eventData": 7}

# Package general flags (PKDT), checked on vanilla packages (Always Sneak on E3PatrolSneak, Unlock Doors at Start on the
# ...SleepHome packages) and SSEDump's decoding of ours.
PACK_FLAGS = {"OffersServices": 0x1, "MustComplete": 0x4, "MaintainSpeedAtGoal": 0x8, "UnlockDoorsAtStart": 0x40,
              "UnlockDoorsAtEnd": 0x80, "ContinueIfPCNear": 0x200, "OncePerDay": 0x400, "PreferredSpeed": 0x2000,
              "AlwaysSneak": 0x20000, "AllowSwimming": 0x40000, "IgnoreCombat": 0x100000, "WeaponsUnequipped": 0x200000,
              "WeaponDrawn": 0x800000, "NoCombatAlert": 0x8000000, "WearSleepOutfit": 0x20000000}
PACK_SPEEDS = {"walk": 0, "jog": 1, "run": 2, "fastWalk": 3}
# Location (PLDT) and target (PTDA) kinds.
PLDT_TYPES = {"nearReference": 0, "inCell": 1, "nearPackageStart": 2, "nearEditorLocation": 3, "objectId": 4,
              "objectType": 5, "linkedRef": 6, "atPackageLocation": 7, "refAlias": 8, "locationAlias": 9, "nearSelf": 12}
PTDA_TYPES = {"reference": 0, "objectId": 1, "objectType": 2, "linkedRef": 3, "refAlias": 4, "self": 6}
QUST_FLAGS = {"StartGameEnabled": 0x1, "AllowRepeatedStages": 0x8, "StartsEnabled": 0x10, "RunOnce": 0x100,
              "ExcludeFromDialogueExport": 0x200, "WarnOnAliasFillFailure": 0x400}
QUST_TYPES = {"None": 0, "MainQuest": 1, "MagesGuild": 2, "ThievesGuild": 3, "DarkBrotherhood": 4, "CompanionsQuest": 5,
              "Miscellaneous": 6, "Daedric": 7, "SideQuest": 8, "CivilWar": 9, "Dawnguard": 10, "Dragonborn": 11}
ALIAS_FLAGS = {"ReservesReference": 0x1, "Optional": 0x2, "QuestObject": 0x4, "AllowReuse": 0x8, "AllowDead": 0x10,
               "InLoadedArea": 0x20, "Essential": 0x40, "AllowDisabled": 0x80, "StoresText": 0x100,
               "AllowReserved": 0x200, "Protected": 0x400, "AllowDestroyed": 0x1000, "Closest": 0x2000,
               "UsesStoredText": 0x4000, "InitiallyDisabled": 0x8000, "AllowCleared": 0x10000,
               "ClearNameWhenRemoved": 0x20000}
FACT_FLAGS = {"HiddenFromPC": 0x1, "SpecialCombat": 0x2, "TrackCrime": 0x40, "IgnoreMurder": 0x80,
              "IgnoreAssault": 0x100, "IgnoreStealing": 0x200, "IgnoreTrespass": 0x400, "DoNotReportCrimesAgainstMembers": 0x800,
              "CrimeGoldUseDefaults": 0x1000, "IgnorePickpocket": 0x2000, "Vendor": 0x4000, "CanBeOwner": 0x8000,
              "IgnoreWerewolf": 0x10000}


class SpecError(Exception):
    pass


def zstr(s):
    return s.encode("cp1252") + b"\0"


def sub(tag, data):
    if len(data) > 0xFFFF:
        raise SpecError(f"subrecord {tag} too large ({len(data)} bytes)")
    return tag.encode() + struct.pack("<H", len(data)) + data


def flags_of(names, table, what):
    v = 0
    for n in names or []:
        if n not in table:
            raise SpecError(f"unknown {what} flag {n!r} (known: {', '.join(table)})")
        v |= table[n]
    return v


class Builder:
    def __init__(self, specs, id_map, templates):
        self.specs = specs            # [(file, record dict)]
        self.id_map = id_map          # {"next": int, "ids": {edid: int}, "retired": {edid: int}}
        self.templates = templates
        self.masters = self._masters()
        self.own_index = len(self.masters)
        self.edids = {}
        for file, r in specs:
            e = r.get("edid")
            if not e:
                raise SpecError(f"{file}: a record without an edid")
            if e in self.edids:
                raise SpecError(f"{file}: editor ID {e} defined twice (also in {self.edids[e]})")
            self.edids[e] = file
            for info in r.get("infos", []) if r.get("type") == "DIAL" else []:  # INFOs: own FormIDs, inside the topic
                ie = info.get("edid")
                if not ie or ie in self.edids:
                    raise SpecError(f"{file}: INFO of {e} without an edid, or one used twice ({ie})")
                self.edids[ie] = file
        self.new_ids = self._assign_ids()

    # ---- ids and references ----
    def _masters(self):
        used = {"Skyrim.esm"}
        for _, r in self.specs:
            for m in re.findall(r"([A-Za-z0-9 _'-]+\.es[mpl]):[0-9A-Fa-f]{1,6}", json.dumps(r)):
                if m == PLUGIN_NAME:
                    raise SpecError(f"reference own records by editor ID, not {m}:id")
                used.add(m)
        unknown = used - set(MASTER_ORDER)
        if unknown:
            raise SpecError(f"masters must be Skyrim.esm, Update.esm or the DLCs, not {sorted(unknown)}")
        return [m for m in MASTER_ORDER if m in used]

    def _assign_ids(self):
        ids = self.id_map["ids"]
        retired = self.id_map.setdefault("retired", {})
        new = []
        for e in self.edids:
            if e in ids:
                continue
            if e in retired:  # brought back: it gets its old ID again
                ids[e] = retired.pop(e)
                continue
            nid = self.id_map["next"]
            if nid > LIGHT_MAX:
                raise SpecError("out of light-range FormIDs (0x800-0xFFF): time to make Grudgeborn a full ESM")
            ids[e] = nid
            self.id_map["next"] = nid + 1
            new.append(e)
        for e in list(ids):
            if e not in self.edids:
                retired[e] = ids.pop(e)
        return new

    def own(self, edid):
        return (self.own_index << 24) | self.id_map["ids"][edid]

    def ref(self, v, what="form"):
        """A form reference: a Grudgeborn editor ID, "Master.esm:XXXXXX", 0/None/"" (none) or "Player"."""
        if v in (None, 0, "", "NULL"):
            return 0
        if v == "Player":
            return 0x14
        if isinstance(v, int):
            return v
        m = re.fullmatch(r"(.+\.es[mpl]):([0-9A-Fa-f]{1,6})", v)
        if m:
            return (self.masters.index(m.group(1)) << 24) | int(m.group(2), 16)
        if v in self.edids:
            return self.own(v)
        raise SpecError(f"unknown {what} reference {v!r}")

    # ---- shared pieces ----
    def ctda(self, c):
        fn = c["function"]
        if fn not in CTDA_FUNCTIONS:
            raise SpecError(f"condition function {fn} not in the verified table (CTDA_FUNCTIONS)")
        op = CTDA_OPS[c.get("op", "==")]
        flags = (op << 5) | (0x1 if c.get("or") else 0)
        value = c.get("value", 1)
        if isinstance(value, str):  # a global
            flags |= 0x4
            vbytes = struct.pack("<I", self.ref(value, "global"))
        else:
            vbytes = struct.pack("<f", float(value))
        params = []
        for i, key in enumerate(("param1", "param2"), start=1):
            p = c.get(key, 0)
            if i in CTDA_FORM_PARAMS.get(fn, ()):
                params.append(self.ref(p, f"{fn} parameter"))
            else:
                params.append(int(p) & 0xFFFFFFFF)
        run_on = CTDA_RUN_ON[c.get("runOn", "subject")]
        reference = self.ref(c.get("reference")) if run_on == 2 else 0
        if run_on == 5:
            reference = int(c.get("alias", 0))
        return sub("CTDA", struct.pack("<B3s", flags, b"\0\0\0") + vbytes +
                   struct.pack("<HH II I I i", CTDA_FUNCTIONS[fn], 0, params[0], params[1], run_on, reference,
                               int(c.get("param3", -1))))

    def conditions(self, conds):
        return b"".join(self.ctda(c) for c in conds or [])

    # ---- records ----
    def rec_KYWD(self, r):
        out = sub("EDID", zstr(r["edid"]))
        if "color" in r:
            out += sub("CNAM", bytes(r["color"]) + b"\0")
        return out

    def rec_GLOB(self, r):
        t = {"short": b"s", "long": b"l", "float": b"f"}[r.get("valueType", "float")]
        return sub("EDID", zstr(r["edid"])) + sub("FNAM", t) + sub("FLTV", struct.pack("<f", float(r.get("value", 0))))

    def rec_FLST(self, r):
        return sub("EDID", zstr(r["edid"])) + b"".join(sub("LNAM", struct.pack("<I", self.ref(f))) for f in r.get("forms", []))

    def rec_FACT(self, r):
        out = sub("EDID", zstr(r["edid"]))
        if r.get("name"):
            out += sub("FULL", zstr(r["name"]))
        for rel in r.get("relations", []):  # XNAM: faction, modifier, combat reaction (0 neutral 1 enemy 2 ally 3 friend)
            out += sub("XNAM", struct.pack("<IiI", self.ref(rel["faction"]), int(rel.get("modifier", 0)),
                                           {"neutral": 0, "enemy": 1, "ally": 2, "friend": 3}[rel.get("reaction", "neutral")]))
        out += sub("DATA", struct.pack("<I", flags_of(r.get("flags"), FACT_FLAGS, "faction")))
        # crime values and vendor values exactly as vanilla non-crime factions carry them (WINeverFillAliasesFaction)
        out += sub("CRVA", bytes.fromhex("0101000000000000000000000000000000000000"))
        for i, rank in enumerate(r.get("ranks", [])):
            out += sub("RNAM", struct.pack("<I", i))
            if rank:
                out += sub("MNAM", zstr(rank)) + sub("FNAM", zstr(rank))
        # vendor values as ServicesSpouseWhiterunMiscVendor (Skyrim.esm 000C645D) carries them
        v = r.get("vendor")
        if v:
            out += sub("VEND", struct.pack("<I", self.ref(v["buys"])))
            out += sub("VENV", struct.pack("<HHIBBBB", *v.get("hours", [0, 24]), 0, 0, 1, 0, 0))  # 1: the list is what he will not take
        else:
            out += sub("VENV", bytes(12))
        return out

    def rec_MESG(self, r):
        out = sub("EDID", zstr(r["edid"])) + sub("DESC", zstr(r.get("text", "")))
        if r.get("title"):
            out += sub("FULL", zstr(r["title"]))
        out += sub("INAM", struct.pack("<I", 0))
        msg_flags = (0x1 if r.get("box", True) else 0) | (0x2 if r.get("autoDisplay") else 0)
        out += sub("DNAM", struct.pack("<I", msg_flags))
        if not r.get("box", True):
            out += sub("TNAM", struct.pack("<I", int(r.get("seconds", 2))))
        for b in r.get("buttons", []):
            out += sub("ITXT", zstr(b if isinstance(b, str) else b["text"]))
            if isinstance(b, dict):
                out += self.conditions(b.get("conditions"))
        return out

    def rec_KEYM(self, r):
        # The layout of Skyrim.esm's own jail keys (MorthalJailKey, tools/dump_record.py): the key model, the key
        # pick-up and put-down sounds, VendorItemKey.
        out = sub("EDID", zstr(r["edid"])) + sub("OBND", bytes(12)) + sub("FULL", zstr(r.get("name", "")))
        out += sub("MODL", zstr(r.get("model", "Clutter\\Key01.nif")))
        out += sub("YNAM", struct.pack("<I", self.ref(r.get("pickUp", "Skyrim.esm:03ED75"))))
        out += sub("ZNAM", struct.pack("<I", self.ref(r.get("putDown", "Skyrim.esm:03ED78"))))
        kws = [self.ref(k) for k in r.get("keywords", ["Skyrim.esm:0914EF"])]
        if kws:
            out += sub("KSIZ", struct.pack("<I", len(kws))) + sub("KWDA", b"".join(struct.pack("<I", k) for k in kws))
        out += sub("DATA", struct.pack("<if", int(r.get("value", 0)), float(r.get("weight", 0))))
        return out

    def rec_PACK(self, r):
        t = self.templates.get(r["template"])
        if not t:
            raise SpecError(f"{r['edid']}: no package template {r['template']!r} in pack_templates.json")
        pkdt = bytearray(bytes.fromhex(t["pkdt"]))
        flags = flags_of(r.get("flags"), PACK_FLAGS, "package")
        speed = r.get("speed")
        if speed is not None:
            flags |= PACK_FLAGS["PreferredSpeed"]
            pkdt[6] = PACK_SPEEDS[speed]
        struct.pack_into("<I", pkdt, 0, flags)
        pkdt[4] = 0x12  # a package (templates are 0x13)
        if "interruptOverride" in r:
            pkdt[5] = int(r["interruptOverride"])
        if "interruptFlags" in r:
            struct.pack_into("<H", pkdt, 8, int(r["interruptFlags"]))
        sched = r.get("schedule", {})
        psdt = struct.pack("<bbBbb3si", sched.get("month", -1), sched.get("dayOfWeek", -1), sched.get("date", 0),
                           sched.get("hour", -1), sched.get("minute", -1), b"\0\0\0", int(sched.get("minutes", 0)))
        out = sub("EDID", zstr(r["edid"])) + sub("PKDT", bytes(pkdt)) + sub("PSDT", psdt)
        out += self.conditions(r.get("conditions"))
        out += sub("PKCU", struct.pack("<III", len(t["inputs"]), self.ref(t["form"]), t["version"]))
        given = dict(r.get("inputs", {}))
        for inp in t["inputs"]:
            name = inp["name"]
            data = bytes.fromhex(inp["default"])
            if name in given:
                data = self.pack_input(r["edid"], inp, given.pop(name))
            out += sub("ANAM", zstr(inp["type"])) + sub(inp["sub"], data)
        if given:
            raise SpecError(f"{r['edid']}: template {r['template']} has no input(s) {sorted(given)}; "
                            f"its inputs are {[i['name'] for i in t['inputs']]}")
        for inp in t["inputs"]:
            out += sub("UNAM", bytes([inp["unam"]]))
        out += sub("XNAM", bytes([t["xnam"]]))
        for tag in ("POBA", "POEA", "POCA"):  # begin, end, change: no idle, no topic (as vanilla instances)
            out += sub(tag, b"") + sub("INAM", struct.pack("<I", 0)) + sub("PDTO", bytes(8))
        return out

    def pack_input(self, edid, inp, v):
        kind = inp["type"]
        if kind == "Bool":
            return bytes([1 if v else 0])
        if kind == "Float":
            return struct.pack("<f", float(v))
        if kind == "Int":
            return struct.pack("<i", int(v))
        if kind == "Location":
            if not isinstance(v, dict):
                raise SpecError(f"{edid}: {inp['name']} wants {{type, ...}}")
            lt = PLDT_TYPES[v["type"]]
            if lt == 6:
                data = self.ref(v.get("keyword"), "keyword")
            elif lt in (8, 9):
                data = int(v.get("alias", 0))
            elif lt == 5:
                data = int(v.get("objectType", 0))
            elif lt in (2, 3, 7, 12):
                data = 0
            else:
                data = self.ref(v.get("form"))
            return struct.pack("<iIi", lt, data, int(v.get("radius", 0)))
        if kind in ("SingleRef", "TargetSelector"):
            if not isinstance(v, dict):
                raise SpecError(f"{edid}: {inp['name']} wants {{type, ...}}")
            tt = PTDA_TYPES[v["type"]]
            if tt == 3:
                data = self.ref(v.get("keyword"), "keyword")
            elif tt == 4:
                data = int(v.get("alias", 0))
            elif tt == 2:
                data = int(v.get("objectType", 0))
            elif tt == 6:
                data = 0
            else:
                data = self.ref(v.get("form"))
            return struct.pack("<iIi", tt, data, int(v.get("count", 0)))
        raise SpecError(f"{edid}: input {inp['name']} of type {kind} can't be set from a spec yet")

    def rec_QUST(self, r):
        out = sub("EDID", zstr(r["edid"]))
        if r.get("name"):
            out += sub("FULL", zstr(r["name"]))
        dflags = flags_of(r.get("flags"), QUST_FLAGS, "quest")
        out += sub("DNAM", struct.pack("<HBBII", dflags, int(r.get("priority", 50)), 0, 0,
                                       QUST_TYPES[r.get("questType", "None")]))
        if r.get("filter"):
            out += sub("FLTR", zstr(r["filter"]))
        out += self.conditions(r.get("dialogueConditions"))
        out += sub("NEXT", b"")
        out += self.conditions(r.get("storyConditions"))
        for st in r.get("stages", []):
            sflags = (0x2 if st.get("startUp") else 0) | (0x4 if st.get("shutDown") else 0) | (0x8 if st.get("keepInstance") else 0)
            out += sub("INDX", struct.pack("<HBB", int(st["index"]), sflags, 0))
            for log in st.get("log", []):
                lflags = (0x1 if log.get("complete") else 0) | (0x2 if log.get("fail") else 0)
                out += sub("QSDT", bytes([lflags]))
                out += self.conditions(log.get("conditions"))
                if log.get("text"):
                    out += sub("CNAM", zstr(log["text"]))
                if log.get("next"):
                    out += sub("NAM0", struct.pack("<I", self.ref(log["next"])))
        names = {}
        aliases = self.expand_aliases(r)
        for a in aliases:
            names[a["name"]] = a["id"]
        for ob in r.get("objectives", []):
            out += sub("QOBJ", struct.pack("<H", int(ob["index"])))
            out += sub("FNAM", struct.pack("<I", 0x1 if ob.get("orWithPrevious") else 0))
            out += sub("NNAM", zstr(ob["text"]))
            for tg in ob.get("targets", []):
                aid = names[tg["alias"]] if isinstance(tg["alias"], str) else int(tg["alias"])
                out += sub("QSTA", struct.pack("<iI", aid, 0x1 if tg.get("ignoreLocks") else 0))
                out += self.conditions(tg.get("conditions"))
        out += sub("ANAM", struct.pack("<I", max([a["id"] for a in aliases], default=-1) + 1))
        for a in aliases:
            out += self.alias(r["edid"], a, names)
        return out

    def expand_aliases(self, r):
        """aliases: [{name, ...}] plus "repeat": n (Actor00..Actor{n-1}) for a pool of identical slots."""
        out, nid = [], 0
        for a in r.get("aliases", []):
            count = int(a.get("repeat", 1))
            for i in range(count):
                b = dict(a)
                b["name"] = f"{a['name']}{i:02d}" if count > 1 else a["name"]
                b["id"] = nid
                nid += 1
                out.append(b)
        return out

    def alias(self, qedid, a, names):
        kind = a.get("kind", "ref")
        out = sub("ALST" if kind == "ref" else "ALLS", struct.pack("<I", a["id"]))
        out += sub("ALID", zstr(a["name"]))
        out += sub("FNAM", struct.pack("<I", flags_of(a.get("flags"), ALIAS_FLAGS, "alias")))
        fill = a.get("fill")
        if fill:
            ft = fill["type"]
            if ft == "forced":       # a specific reference (ref aliases) or location (location aliases)
                out += sub("ALFR" if kind == "ref" else "ALFL", struct.pack("<I", self.ref(fill["form"])))
            elif ft == "uniqueActor":
                out += sub("ALUA", struct.pack("<I", self.ref(fill["form"])))
            elif ft == "external":   # from another alias of this quest
                out += sub("ALFA", struct.pack("<i", names[fill["alias"]]))
            else:
                raise SpecError(f"{qedid}: alias {a['name']} fill type {ft} not supported (use raw subrecords)")
        out += self.conditions(a.get("conditions"))
        for f in a.get("factions", []):
            out += sub("ALFC", struct.pack("<I", self.ref(f, "faction")))
        for p in a.get("packages", []):
            out += sub("ALPC", struct.pack("<I", self.ref(p, "package")))
        if kind == "ref":
            out += sub("VTCK", struct.pack("<I", 0))
        out += sub("ALED", b"")
        return out

    # Topic: as vanilla custom topics (Skyrim.esm DIAL 0001360E: EDID PNAM QNAM DATA SNAM=CUST TIFC); its INFOs go
    # in the topic's child group (written by build()).
    def rec_DIAL(self, r):
        out = sub("EDID", zstr(r["edid"]))
        if r.get("name"):
            out += sub("FULL", zstr(r["name"]))
        out += sub("PNAM", struct.pack("<f", float(r.get("priority", 50))))
        if r.get("branch"):  # between PNAM and QNAM, as Skyrim.esm's WIAddItem03SayTopic (0010FDFD)
            out += sub("BNAM", struct.pack("<I", self.ref(r["branch"], "branch")))
        out += sub("QNAM", struct.pack("<I", self.ref(r["quest"], "quest")))
        out += sub("DATA", struct.pack("<BBH", 0, 0, 0)) + sub("SNAM", b"CUST")
        out += sub("TIFC", struct.pack("<I", len(r.get("infos", []))))
        return out

    DLBR_FLAGS = {"TopLevel": 0x1, "Blocking": 0x2, "Exclusive": 0x4}

    # A dialogue branch, as Skyrim.esm's WIAddItem03SayBranch (0010FE02): EDID QNAM TNAM(0) DNAM(flags) SNAM(start
    # topic). ObjectReference.Say on a Topic-category topic does nothing unless the topic sits in a branch (found in the
    # OoT bridge, 2026-12-16: no kTopicBegin, no error). Not TopLevel: it never shows as a player dialogue option.
    def rec_DLBR(self, r):
        out = sub("EDID", zstr(r["edid"])) + sub("QNAM", struct.pack("<I", self.ref(r["quest"], "quest")))
        out += sub("TNAM", struct.pack("<I", 0))
        out += sub("DNAM", struct.pack("<I", flags_of(r.get("flags"), self.DLBR_FLAGS, "branch")))
        out += sub("SNAM", struct.pack("<I", self.ref(r["topic"], "topic")))
        return out

    EMOTIONS = {"Neutral": 0, "Anger": 1, "Disgust": 2, "Fear": 3, "Sad": 4, "Happy": 5, "Surprise": 6, "Puzzled": 7}

    # A response: as vanilla INFOs (Skyrim.esm INFO 00000E3D: ENAM CNAM TRDT NAM1 NAM2 NAM3 CTDA...), one response
    # (number 1: the voice file ends _1). "shared": a vanilla INFO whose recording it borrows instead (DNAM, as
    # Skyrim.esm's own shared-response INFOs, e.g. 00013629: ENAM CNAM DNAM CTDA...).
    def rec_INFO(self, r):
        out = sub("EDID", zstr(r["edid"])) + sub("ENAM", struct.pack("<HH", 0, 0)) + sub("CNAM", b"\0")
        if r.get("shared"):
            out += sub("DNAM", struct.pack("<I", self.ref(r["shared"], "shared INFO")))
        else:
            emotion = self.EMOTIONS[r.get("emotion", "Neutral")]
            out += sub("TRDT", struct.pack("<II I B3s I B3s", emotion, int(r.get("emotionValue", 50)), 0, 1, b"\0" * 3, 0,
                                           0, b"\0" * 3))
            out += sub("NAM1", zstr(r["text"])) + sub("NAM2", b"\0") + sub("NAM3", b"\0")
        out += self.conditions(r.get("conditions"))
        return out

    def rec_LVLN(self, r):
        """A leveled actor list: "entries" [[level, form, count], ...], "flags" (AllLevels 1, Each 2), "chanceNone".
        Layout copied from Skyrim.esm's LCharBanditMeleeOrcM (tools/dump_record.py)."""
        entries = r.get("entries", [])
        if not entries or len(entries) > 255:
            raise SpecError(f"{r['edid']}: a leveled list needs 1-255 entries")
        out = sub("EDID", zstr(r["edid"])) + sub("OBND", bytes(12))
        out += sub("LVLD", struct.pack("<B", int(r.get("chanceNone", 0))))
        out += sub("LVLF", struct.pack("<B", flags_of(r.get("flags", ["AllLevels", "Each"]), {"AllLevels": 1, "Each": 2}, "leveled")))
        out += sub("LLCT", struct.pack("<B", len(entries)))
        for level, form, count in entries:
            out += sub("LVLO", struct.pack("<HHIHH", int(level), 0, self.ref(form), int(count), 0))
        return out

    def rec_NPC_(self, r):
        """An actor that takes its traits (race, sex, face, voice, height) from "template" (a leveled list) and keeps its own
        name, class, AI data, factions, packages and outfit. Subrecord order and the values a vanilla commoner carries
        (AIDT, DNAM, ZNAM, NAM5-8) copied from Skyrim.esm's WEFarmerMale (tools/dump_record.py)."""
        out = sub("EDID", zstr(r["edid"]))
        out += sub("OBND", bytes.fromhex("eafff2ff000016000e008000"))
        # ACBS: flags (AutoCalcStats 0x10 | PCLevelMult 0x80), magicka/stamina offsets, level mult 0.5, calc 1..10,
        # speed 100, disposition 35, template flags (UseTraits 0x1), health offset, bleedout
        out += sub("ACBS", struct.pack("<IhhHHHHhHhH", 0x90, 0, 0, 500, 1, 10, 100, 35, 0x0001, 0, 0))
        for f in r.get("factions", []):
            out += sub("SNAM", struct.pack("<Ib3s", self.ref(f["faction"]), int(f.get("rank", 0)), b"\0\0\0"))
        out += sub("TPLT", struct.pack("<I", self.ref(r["template"])))
        out += sub("RNAM", struct.pack("<I", self.ref(r["race"])))
        # AIDT: aggression 0 (unaggressive), confidence 0 (cowardly), energy 50, morality 3 (no crime), mood 0,
        # assistance 2 (helps friends and allies), then flags and warn values 0 (20 bytes)
        out += sub("AIDT", bytes.fromhex("0000320300020000") + bytes(12))
        for p in r.get("packages", []):
            out += sub("PKID", struct.pack("<I", self.ref(p)))
        out += sub("CNAM", struct.pack("<I", self.ref(r["class"])))
        out += sub("FULL", zstr(r.get("name", "")))
        out += sub("DATA", b"")
        out += sub("DNAM", bytes.fromhex("1c220f1a14121a0f0f0f0f140f0f0f0f0f0f0000000000000000000000000000000000004f001900290000000000000001001e00"))
        out += sub("ZNAM", struct.pack("<I", self.ref(r.get("combatStyle", "Skyrim.esm:03BE1B"))))
        out += sub("NAM5", bytes.fromhex("ff00"))
        out += sub("NAM6", struct.pack("<f", 1.0))
        out += sub("NAM7", struct.pack("<f", 75.0))
        out += sub("NAM8", struct.pack("<I", 1))
        if r.get("outfit"):
            out += sub("DOFT", struct.pack("<I", self.ref(r["outfit"])))
        return out

    def rec_raw(self, r):
        out = sub("EDID", zstr(r["edid"]))
        for tag, hexdata in r.get("subrecords", []):
            out += sub(tag, bytes.fromhex(hexdata))
        return out

    # ---- the file ----
    def record(self, r):
        rtype = r["type"]
        body = getattr(self, f"rec_{rtype}", None)
        data = body(r) if body else (self.rec_raw(r) if "subrecords" in r else None)
        if data is None:
            raise SpecError(f"{r['edid']}: record type {rtype} needs a writer or raw subrecords")
        rflags = 0
        return (rtype.encode() + struct.pack("<IIIIHH", len(data), rflags, self.own(r["edid"]), 0, FORM_VERSION, 0) + data)

    def build(self, description):
        groups = {}
        for _, r in self.specs:
            if r["type"] not in GROUP_ORDER:
                raise SpecError(f"{r['edid']}: unknown record type {r['type']}")
            groups.setdefault(r["type"], []).append(r)
        body = b""
        nrec = 0
        for g in GROUP_ORDER:
            if g not in groups:
                continue
            recs = sorted(groups[g], key=lambda x: self.id_map["ids"][x["edid"]])
            content = b""
            for x in recs:
                content += self.record(x)
                if x["type"] == "DIAL" and x.get("infos"):  # topic children: group type 7, labelled with the topic
                    infos = b"".join(self.record({**i, "type": "INFO"}) for i in x["infos"])
                    content += b"GRUP" + struct.pack("<IIiHHI", 24 + len(infos), self.own(x["edid"]), 7, 0, 0, 0) + infos
                    nrec += len(x["infos"]) + 1
            body += b"GRUP" + struct.pack("<I4sIHHI", 24 + len(content), g.encode(), 0, 0, 0, 0) + content
            nrec += len(recs) + 1
        hedr = struct.pack("<fiI", 1.7, nrec, self.id_map["next"])
        tes4 = sub("HEDR", hedr) + sub("CNAM", zstr("Grudgeborn")) + sub("SNAM", zstr(description))
        for m in self.masters:
            tes4 += sub("MAST", zstr(m)) + sub("DATA", bytes(8))
        light = 0x200
        header = b"TES4" + struct.pack("<IIIIHH", len(tes4), light, 0, 0, FORM_VERSION, 0) + tes4
        return header + body


    def seq(self):
        """Seq\\<plugin>.seq, which the Creation Kit writes and the game needs before a Start Game Enabled quest's
        dialogue plays (without it NPCs told to Say a topic of ours said nothing, in the OoT bridge 2026-12-16): one
        little-endian u32 per such quest that owns a topic, its file-relative FormID (index = number of masters)."""
        talking = {self.ref(r["quest"], "quest") for _, r in self.specs if r["type"] == "DIAL"}
        ids = sorted(self.own(r["edid"]) for _, r in self.specs
                     if r["type"] == "QUST" and self.own(r["edid"]) in talking
                     and flags_of(r.get("flags"), QUST_FLAGS, "quest") & QUST_FLAGS["StartGameEnabled"])
        return b"".join(struct.pack("<I", i) for i in ids)


def seq_path(esp):
    return esp.parent / "Seq" / (esp.stem + ".seq")


def write_if_changed(path, text):
    """Leave unchanged files alone (no rebuilds of the DLL when nothing moved)."""
    if path.exists() and path.read_text(encoding="utf-8") == text:
        return
    path.write_text(text, encoding="utf-8", newline="\n")


def load_specs():
    specs = []
    for path in sorted(SPEC_DIR.glob("*.json")):
        if path.name in (ID_MAP.name, TEMPLATES.name):
            continue
        doc = json.loads(path.read_text(encoding="utf-8"))
        for r in doc.get("records", []):
            specs.append((path.name, r))
    return specs


def write_header(builder):
    lines = ["// Generated by tools/build_plugin.py from data/plugin/*.json. Do not edit by hand.",
             "// Local FormIDs of Grudgeborn.esp's records: TESDataHandler::LookupForm<T>(id, kPlugin).",
             "#pragma once", "#include <cstdint>", "", "namespace grudge::forms {", "",
             f'inline constexpr const char* kPlugin = "{PLUGIN_NAME}";', ""]
    by_type = {}
    for file, r in builder.specs:
        by_type.setdefault(r["type"], []).append(r["edid"])
    for t in GROUP_ORDER:
        for e in sorted(by_type.get(t, []), key=lambda x: builder.id_map["ids"][x]):
            lines.append(f"inline constexpr std::uint32_t {e} = 0x{builder.id_map['ids'][e]:03X};  // {t}")
    # Package modes (a package's "mode": the rank in its mode faction that selects it), for the DLL's enum
    modes = [(r["mode"], r["edid"]) for _, r in builder.specs if r["type"] == "PACK" and "mode" in r]
    if modes:
        lines.append("")
        for m, e in sorted(modes):
            lines.append(f"inline constexpr int kMode_{e} = {m};")
    # Quest alias ids, for BGSRefAlias lookups by id
    for file, r in builder.specs:
        if r["type"] != "QUST":
            continue
        lines.append("")
        for a in builder.expand_aliases(r):
            lines.append(f"inline constexpr std::uint32_t {r['edid']}_{a['name']} = {a['id']};  // alias id")
    lines += ["", "}  // namespace grudge::forms", ""]
    write_if_changed(HEADER, "\n".join(lines))


def check(path, builder):
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from list_factions import iter_records, subrecords
    data = path.read_bytes()
    assert data[:4] == b"TES4"
    flags = struct.unpack_from("<I", data, 8)[0]
    assert flags & 0x200, "light flag missing"
    hsize = struct.unpack_from("<I", data, 4)[0]
    seen = 0
    for rtype, _, formid, payload in iter_records(data, 24 + hsize, len(data)):
        local = formid & 0xFFFFFF
        assert formid >> 24 == builder.own_index, f"{rtype} {formid:08X}: not one of ours"
        assert LIGHT_MIN <= local <= LIGHT_MAX, f"{rtype} {formid:08X}: outside the light range"
        consumed = sum(6 + len(d) for _, d in subrecords(payload))
        assert consumed == len(payload), f"{rtype} {formid:08X}: subrecords don't fill the record"
        seen += 1
    want = len(builder.specs) + sum(len(r.get("infos", [])) for _, r in builder.specs if r["type"] == "DIAL")
    assert seen == want, f"{seen} records written, {want} specified"
    # Every topic sits in a branch of its own quest that starts with it (Say needs it), and every branch's start topic
    # is one of ours pointing back at it.
    fields = {}
    for rtype, _, formid, payload in iter_records(data, 24 + hsize, len(data)):
        if rtype in (b"DIAL", b"DLBR"):  # iter_records and subrecords give types as bytes
            fields[formid] = (rtype.decode(), {t.decode(): d for t, d in subrecords(payload)})
    for formid, (rtype, f) in fields.items():
        u32 = lambda tag: struct.unpack("<I", f[tag])[0] if tag in f else None
        if rtype == "DIAL":
            branch = fields.get(u32("BNAM"), (None, {}))
            assert branch[0] == "DLBR", f"DIAL {formid:08X}: no dialogue branch (BNAM), so Say would never play it"
            assert struct.unpack("<I", branch[1]["SNAM"])[0] == formid, f"DIAL {formid:08X}: its branch starts elsewhere"
            assert branch[1]["QNAM"] == f["QNAM"], f"DIAL {formid:08X}: its branch belongs to another quest"
        else:
            topic = fields.get(u32("SNAM"), (None, {}))
            assert topic[0] == "DIAL" and topic[1].get("BNAM") == struct.pack("<I", formid), \
                f"DLBR {formid:08X}: its start topic doesn't name it"
    topics = sum(t == "DIAL" for t, _ in fields.values())
    want_topics = sum(r["type"] == "DIAL" for _, r in builder.specs)
    assert topics == want_topics, f"{topics} topics checked for a branch, {want_topics} specified"
    seq_file = seq_path(path)
    seq = seq_file.read_bytes() if seq_file.exists() else b""
    assert seq == builder.seq(), f"{seq_file} doesn't list the dialogue quests"
    quests = [f"{i:08X}" for i in struct.unpack(f"<{len(seq) // 4}I", seq)]
    print(f"check: {seen} records, light flag, IDs 0x{LIGHT_MIN:X}-0x{LIGHT_MAX:X}, masters {builder.masters}, "
          f"{topics} topic(s) in branches, Seq {quests}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=str(ROOT / "build" / "plugin" / PLUGIN_NAME))
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--no-header", action="store_true", help="don't rewrite plugin/src/plugin_forms.h")
    args = ap.parse_args()
    id_map = json.loads(ID_MAP.read_text(encoding="utf-8")) if ID_MAP.exists() else {"next": LIGHT_MIN, "ids": {}}
    id_map["ids"] = {k: int(v, 16) if isinstance(v, str) else v for k, v in id_map["ids"].items()}
    id_map["retired"] = {k: int(v, 16) if isinstance(v, str) else v for k, v in id_map.get("retired", {}).items()}
    id_map["next"] = int(id_map["next"], 16) if isinstance(id_map["next"], str) else id_map["next"]
    templates = json.loads(TEMPLATES.read_text(encoding="utf-8"))["templates"]
    try:
        b = Builder(load_specs(), id_map, templates)
        data = b.build("Grudgeborn: template packages, keywords and quests the Grudgeborn SKSE plugin drives at runtime.")
    except SpecError as e:
        print(f"build_plugin: {e}", file=sys.stderr)
        sys.exit(1)
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(data)
    seq, seq_file = b.seq(), seq_path(out)
    if seq:
        seq_file.parent.mkdir(parents=True, exist_ok=True)
        seq_file.write_bytes(seq)
    elif seq_file.exists():
        seq_file.unlink()
    saved = {"_comment": "Grudgeborn.esp FormIDs (light range 0x800-0xFFF), kept by tools/build_plugin.py: a record "
                         "never changes its ID; removed records are retired, not reused.",
             "next": f"0x{id_map['next']:03X}",
             "ids": {k: f"0x{v:03X}" for k, v in sorted(id_map["ids"].items(), key=lambda kv: kv[1])},
             "retired": {k: f"0x{v:03X}" for k, v in sorted(id_map["retired"].items(), key=lambda kv: kv[1])}}
    write_if_changed(ID_MAP, json.dumps(saved, indent=1) + "\n")
    if not args.no_header:
        write_header(b)
    print(f"wrote {out} ({len(data)} bytes, {len(b.specs)} records{', new: ' + ', '.join(b.new_ids) if b.new_ids else ''})")
    if args.check:
        check(out, b)


if __name__ == "__main__":
    main()
