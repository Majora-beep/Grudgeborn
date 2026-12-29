"""The actor bases of the game's own leaders (data/outfits.json "loreLeader"), for "loreLeaderBase".

    python -I tools/resolve_leaders.py <Data dir> <strings dir>

Prints every NPC_ record that bears a leader's name: form, editor ID, unique, whether his looks come from a template, and
how many references in the masters use it. Read-only; the pick is made by hand (the one who stands in the game).
"""
import re
import struct
import sys
from collections import Counter
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from list_factions import iter_records, subrecords  # noqa: E402
from list_npc_names import MASTERS, load_strings  # noqa: E402


def main():
    data_dir, strings = Path(sys.argv[1]), Path(sys.argv[2])
    text = (Path(__file__).resolve().parent.parent / "data/outfits.json").read_text(encoding="utf-8")
    want = list(dict.fromkeys(re.findall(r'"loreLeader": *"([^"]+)"', text)))
    found, uses = {}, Counter()
    for m in MASTERS:
        path = data_dir / m
        if not path.exists():
            continue
        data, table = path.read_bytes(), load_strings(strings, path.stem)
        masters = [d.rstrip(b"\0").decode("latin1") for t, d in subrecords(data[24:24 + struct.unpack_from("<I", data, 4)[0]]) if t == b"MAST"]

        def form(i):
            f = i >> 24
            return f"{masters[f] if f < len(masters) else m}:{i & 0xFFFFFF:06X}"

        pos = 24 + struct.unpack_from("<I", data, 4)[0]
        while pos < len(data):
            size, label = struct.unpack_from("<I", data, pos + 4)[0], data[pos + 8:pos + 12]
            if label in (b"NPC_", b"CELL", b"WRLD"):
                for t, flags, fid, payload in iter_records(data, pos + 24, pos + size):
                    if t not in (b"NPC_", b"ACHR"):
                        continue
                    sub = list(subrecords(payload))
                    one = dict(reversed(sub))
                    if t == b"ACHR":
                        uses[form(struct.unpack("<I", one[b"NAME"])[0])] += 1
                        continue
                    if b"FULL" not in one or len(one[b"FULL"]) != 4:
                        continue
                    name = table.get(struct.unpack("<I", one[b"FULL"])[0], "")
                    if isinstance(name, bytes):
                        name = name.decode("cp1252", "replace")
                    if name in want:
                        acbs = one[b"ACBS"]
                        fl, tpl = struct.unpack_from("<I", acbs, 0)[0], struct.unpack_from("<H", acbs, 18)[0]
                        found.setdefault(name, []).append((form(fid), one.get(b"EDID", b"").rstrip(b"\0").decode("latin1"), bool(fl & 0x20),
                                                          b"TPLT" in one and bool(tpl & 1), bool(fl & 1)))
            pos += size
    for n in want:
        print(n + (" - NONE" if n not in found else ""))
        for f, e, u, t, fem in found.get(n, []):
            print(f"    {f}  {e}{'  unique' if u else ''}{'  looks from a template' if t else ''}  {'F' if fem else 'M'}  {uses[f]} placed")


main()
