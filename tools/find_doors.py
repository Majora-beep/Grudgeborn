"""List the load doors of interior cells (and beds/containers inside), for data/actions.json places. Read-only.

    python -I tools/find_doors.py "<Data>/Skyrim.esm" RiverwoodAlvorAndSigridsHouse [more cell editor IDs or words ...]

For each interior cell whose editor ID contains a word: the cell's FormID, each door reference inside it that teleports
(XTEL) with the reference it leads to (the exterior door: what an actor walks up to from outside), its lock (XLOC: level
and whether locked), and the beds and containers inside (by base record type; beds are FURN whose model path has "bed").
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from list_factions import iter_records, subrecords  # noqa: E402


def top_groups(data):
    pos = 24 + struct.unpack_from("<I", data, 4)[0]
    while pos < len(data):
        size = struct.unpack_from("<I", data, pos + 4)[0]
        yield data[pos + 8:pos + 12], pos, size
        pos += size


def main():
    path = sys.argv[1]
    words = [w.lower() for w in sys.argv[2:]]
    data = Path(path).read_bytes()
    bases = {}  # formid -> (type, edid, model)
    for label, pos, size in top_groups(data):
        if label in (b"DOOR", b"FURN", b"CONT"):
            for t, _, fid, payload in iter_records(data, pos + 24, pos + size):
                subs = dict((st, d) for st, d in subrecords(payload))
                edid = subs.get(b"EDID", b"").rstrip(b"\0").decode("cp1252", "replace")
                model = subs.get(b"MODL", b"").rstrip(b"\0").decode("cp1252", "replace")
                bases[fid] = (t.decode(), edid, model)
    for label, pos, size in top_groups(data):
        if label != b"CELL":
            continue
        cell, show = None, False
        for t, rflags, fid, payload in iter_records(data, pos + 24, pos + size):
            if t == b"CELL":
                edid = next((d.rstrip(b"\0").decode("cp1252", "replace") for st, d in subrecords(payload) if st == b"EDID"), "")
                show = any(w in edid.lower() for w in words)
                cell = edid
                if show:
                    print(f"CELL {fid:08X} {edid}")
                continue
            if not show or t != b"REFR":
                continue
            subs = list(subrecords(payload))
            name = next((struct.unpack("<I", d)[0] for st, d in subs if st == b"NAME"), 0)
            base = bases.get(name)
            if not base:
                continue
            btype, bedid, model = base
            xtel = next((d for st, d in subs if st == b"XTEL"), None)
            xloc = next((d for st, d in subs if st == b"XLOC"), None)
            redid = next((d.rstrip(b"\0").decode("cp1252", "replace") for st, d in subs if st == b"EDID"), "")
            lock = ""
            if xloc:
                level, _, key, flags = struct.unpack_from("<B3sIB", xloc)
                lock = f" lock level {level} key {key:08X}{' (locked)' if flags & 0x1 else ''}"
            if btype == "DOOR" and xtel:
                dest = struct.unpack_from("<I", xtel)[0]
                persistent = " persistent" if rflags & 0x400 else ""
                print(f"  door {fid:08X} ({bedid}){persistent} -> leads to {dest:08X}{lock} {redid}")
            elif btype == "FURN" and "bed" in model.lower():
                print(f"  bed  {fid:08X} ({bedid}) {redid}")
            elif btype == "CONT":
                print(f"  cont {fid:08X} ({bedid}){lock} {redid}")


if __name__ == "__main__":
    main()
