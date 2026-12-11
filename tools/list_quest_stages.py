"""List a quest's stages and objectives with their journal text, straight from the masters.

    python -I tools/list_quest_stages.py <Skyrim.esm> <strings dir> <QuestEditorID> [...]
    python -I tools/list_quest_stages.py --list <Skyrim.esm> <strings dir> <EditorIDPrefix>
    python -I tools/list_quest_stages.py <Skyrim.esm> <strings dir> --list      (every quest: editor ID and name)

<strings dir> holds Skyrim_English.STRINGS/.DLSTRINGS/.ILSTRINGS (inside "Skyrim - Interface.bsa").
Used to find which stage of a quest means which outcome (outfits.json "quest" rules). Read-only.
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from list_factions import iter_records, subrecords  # noqa: E402


def load_strings(folder):
    table = {}
    for path in Path(folder).iterdir():
        ext = path.suffix.lower()
        if ext not in (".strings", ".dlstrings", ".ilstrings"):
            continue
        data = path.read_bytes()
        count, _ = struct.unpack_from("<II", data, 0)
        base = 8 + count * 8
        for i in range(count):
            sid, off = struct.unpack_from("<II", data, 8 + i * 8)
            p = base + off
            if ext == ".strings":
                end = data.index(b"\0", p)
                s = data[p:end]
            else:
                n = struct.unpack_from("<I", data, p)[0]
                s = data[p + 4:p + 4 + n].rstrip(b"\0")
            table.setdefault(sid, s.decode("cp1252", "replace"))
    return table


def quests(path, wanted):
    data = Path(path).read_bytes()
    hdr = struct.unpack_from("<I", data, 4)[0]
    pos = 24 + hdr
    while pos < len(data):
        size = struct.unpack_from("<I", data, pos + 4)[0]
        if data[pos + 8:pos + 12] == b"QUST":
            for rtype, _, formid, payload in iter_records(data, pos + 24, pos + size):
                if rtype != b"QUST":
                    continue
                subs = list(subrecords(payload))
                edid = next((d.rstrip(b"\0").decode() for t, d in subs if t == b"EDID"), "")
                if wanted is None or edid in wanted:
                    yield formid, edid, subs
        pos += size


def list_names(esm, text, prefix):
    data = Path(esm).read_bytes()
    hdr = struct.unpack_from("<I", data, 4)[0]
    pos = 24 + hdr
    while pos < len(data):
        size = struct.unpack_from("<I", data, pos + 4)[0]
        if data[pos + 8:pos + 12] == b"QUST":
            for rtype, _, formid, payload in iter_records(data, pos + 24, pos + size):
                if rtype != b"QUST":
                    continue
                subs = list(subrecords(payload))
                edid = next((d.rstrip(b"\0").decode() for t, d in subs if t == b"EDID"), "")
                full = next((d for t, d in subs if t == b"FULL"), None)
                if edid.startswith(prefix) and full is not None and len(full) == 4:
                    print(f"{edid}\t{formid:08X}\t{text.get(struct.unpack('<I', full)[0], '?')}")
        pos += size


def main():
    if sys.argv[1] == "--list":  # --list <esm> <strings dir> <prefix>: quest editor IDs with their journal names
        list_names(sys.argv[2], load_strings(sys.argv[3]), sys.argv[4])
        return
    esm, strings = sys.argv[1], sys.argv[2]
    text = load_strings(strings)
    if "--list" in sys.argv:
        for formid, edid, subs in quests(esm, None):
            name = next((text.get(struct.unpack("<I", d)[0], "?") for t, d in subs if t == b"FULL" and len(d) == 4), "")
            print(f"{formid:08X}	{edid}	{name}")
        return
    wanted = set(sys.argv[3:])
    for formid, edid, subs in quests(esm, wanted):
        print(f"== {edid} {formid:08X}")
        for t, d in subs:
            if t == b"INDX" and len(d) >= 2:
                print(f"  stage {struct.unpack_from('<H', d, 0)[0]}")
            elif t == b"QSDT" and len(d) >= 1 and d[0] & 3:  # the log entry's flags: 1 completes, 2 fails the quest
                print(f"      [{'completes the quest' if d[0] & 1 else 'fails the quest'}]")
            elif t == b"CNAM" and len(d) == 4:
                print(f"      log: {text.get(struct.unpack('<I', d)[0], '?')}")
            elif t == b"QOBJ":
                print(f"  objective {struct.unpack_from('<H', d, 0)[0]}")
            elif t == b"NNAM" and len(d) == 4:
                print(f"      text: {text.get(struct.unpack('<I', d)[0], '?')}")


if __name__ == "__main__":
    main()
