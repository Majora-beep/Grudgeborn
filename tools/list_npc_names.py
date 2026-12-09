"""List the names of every NPC (NPC_ record FULL) in Skyrim's masters, so generated names never copy one.

    python -I tools/list_npc_names.py <Data dir> <strings dir>            (one full name per line, sorted)
    python -I tools/list_npc_names.py <Data dir> <strings dir> --words    (every word of those names, sorted)
    python -I tools/list_npc_names.py <Data dir> <strings dir> --words > tests/vanilla_npc_names.txt

<Data dir> holds Skyrim.esm, Update.esm, Dawnguard.esm, HearthFires.esm and Dragonborn.esm (missing ones are skipped).
<strings dir> holds <master>_English.STRINGS/.DLSTRINGS/.ILSTRINGS (inside "Skyrim - Interface.bsa"); each master's
FULL fields index its own string tables. CamelCase placeholders of audio-template and test actors are skipped. --words splits names on spaces only ("Brand-Shei" stays one word) and drops
words that are no name ("the", "Guard", "Bandit"...: anything in lower case or in the generic list below), so the test
can check every pool name in data/names.json against it. Read-only.
"""
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from list_factions import iter_records, subrecords  # noqa: E402

MASTERS = ["Skyrim.esm", "Update.esm", "Dawnguard.esm", "HearthFires.esm", "Dragonborn.esm"]


def load_strings(folder, stem):
    table = {}
    for path in Path(folder).iterdir():
        ext = path.suffix.lower()
        if ext not in (".strings", ".dlstrings", ".ilstrings") or not path.stem.lower().startswith(stem.lower() + "_"):
            continue
        data = path.read_bytes()
        count, _ = struct.unpack_from("<II", data, 0)
        base = 8 + count * 8
        for i in range(count):
            sid, off = struct.unpack_from("<II", data, 8 + i * 8)
            p = base + off
            if ext == ".strings":
                s = data[p:data.index(b"\0", p)]
            else:
                n = struct.unpack_from("<I", data, p)[0]
                s = data[p + 4:p + 4 + n].rstrip(b"\0")
            table.setdefault(sid, s.decode("cp1252", "replace"))
    return table


def npc_names(esm, text):
    data = Path(esm).read_bytes()
    pos = 24 + struct.unpack_from("<I", data, 4)[0]
    while pos < len(data):
        size = struct.unpack_from("<I", data, pos + 4)[0]
        if data[pos + 8:pos + 12] == b"NPC_":
            for rtype, _, _, payload in iter_records(data, pos + 24, pos + size):
                if rtype != b"NPC_":
                    continue
                for t, d in subrecords(payload):
                    if t == b"FULL":
                        name = text.get(struct.unpack("<I", d)[0], "") if len(d) == 4 else d.rstrip(b"\0").decode("cp1252", "replace")
                        name = name.strip()
                        if name and not PLACEHOLDER.search(name):
                            yield name
                        break
        pos += size


# Developer placeholders some NPC_ records carry instead of a name ("AudioTemplateBear", "TestJeremyBig"): CamelCase.
PLACEHOLDER = re.compile(r"[a-z][A-Z]")

# Words in NPC names that are titles, jobs or creatures, not names.
GENERIC = set("""
Guard Bandit Soldier Imperial Stormcloak Thug Hunter Hired Thalmor Justiciar Vampire Necromancer Warlock Mage Conjurer
Forsworn Briarheart Draugr Wolf Bear Spider Skeever Chaurus Falmer Dragon Priest Lord Lady Jarl Thane Housecarl Steward
Courier Child Boy Girl Man Woman Beggar Farmer Miner Merchant Innkeeper Bard Blacksmith Prisoner Captain Commander General
Legate Legion Legionnaire Officer Sergeant Master Apprentice Adept Expert Novice Elder Old Young Silver Hand Vigilant Stendarr
Dawnguard Dremora Atronach Skeleton Ghost Spectral Wisp Spriggan Hagraven Witch Giant Mammoth Troll Frost Fire Storm Ice
Blood Horker Mudcrab Slaughterfish Sabre Cat Elk Deer Goat Cow Horse Dog Chicken Fox Hare Mudcrab Netch Riekling Ash
Spawn Seeker Lurker Gargoyle Death Hound Thrall Cultist Miraak Warrior Assassin Agent Thief Smuggler Pirate Highwayman
Marauder Outlaw Raider Fugitive Hostage Worker Servant Maid Cook Guide Hermit Pilgrim Monk Nun Acolyte Initiate Scholar
Student Teacher Healer Alchemist Vendor Trader Hunter Fisherman Lumberjack Woodcutter Courier Messenger Dead Corpse
Dwarven Centurion Sphere Spider Ancient Nord Breton Redguard Dunmer Altmer Bosmer Orc Khajiit Argonian High Dark Wood Elf
Of And The A An
""".split())


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    words = "--words" in sys.argv
    data_dir, strings_dir = Path(args[0]), args[1]
    names = set()
    for m in MASTERS:
        esm = data_dir / m
        if esm.exists():
            names.update(npc_names(esm, load_strings(strings_dir, esm.stem)))
    if not words:
        print("\n".join(sorted(names)))
        return
    out = set()
    for n in names:
        for w in n.replace(",", " ").replace("(", " ").replace(")", " ").split():
            w = w.strip(".'\"")
            if len(w) > 2 and w[0].isupper() and w not in GENERIC and not any(c.isdigit() for c in w):
                out.add(w)
    print("# Words of every NPC name in Skyrim's masters (tools/list_npc_names.py --words). Generated pool names must not use one.")
    print("\n".join(sorted(out, key=str.lower)))


if __name__ == "__main__":
    main()
