"""List Locations (LCTN) and location ref types (LCRT) in Skyrim master files, so data can use editor IDs
that really exist instead of guesses. Read-only.

    python tools/list_locations.py "<Skyrim>/Data/Skyrim.esm" ... [--types] [--refs] [--grep word ...]

    --types  list LCRT records (LocationCenterMarker, Boss, BossContainer...) instead of locations
    --refs   with each location, its special refs (LCSR): ref type editor ID and reference FormID
"""
import struct
import sys
import zlib

sys.path.insert(0, __file__.rsplit("\\", 1)[0].rsplit("/", 1)[0])
from list_factions import iter_records, subrecords  # noqa: E402


def records(path, label):
    with open(path, "rb") as f:
        data = f.read()
    hdr_size = struct.unpack_from("<I", data, 4)[0]
    pos = 24 + hdr_size
    while pos < len(data):
        size = struct.unpack_from("<I", data, pos + 4)[0]
        if data[pos + 8:pos + 12] == label:
            for rtype, flags, formid, payload in iter_records(data, pos + 24, pos + size):
                if rtype == label:
                    yield formid, payload
        pos += size


def edid_of(payload):
    for stype, sdata in subrecords(payload):
        if stype == b"EDID":
            return sdata.rstrip(b"\0").decode("cp1252", "replace")
    return ""


def main():
    flags = {a for a in sys.argv[1:] if a.startswith("--")}
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    words = []
    if "--grep" in sys.argv:
        words = [w.lower() for w in sys.argv[sys.argv.index("--grep") + 1:]]
        args = args[: len(args) - len(words)]
    types = {}
    for path in args:
        for formid, payload in records(path, b"LCRT"):
            types[formid & 0x00FFFFFF] = edid_of(payload)
    for path in args:
        name = path.replace("\\", "/").split("/")[-1]
        if "--types" in flags:
            for formid, payload in records(path, b"LCRT"):
                e = edid_of(payload)
                if not words or any(w in e.lower() for w in words):
                    print(f"{name}\t{formid:08X}\t{e}")
            continue
        for formid, payload in records(path, b"LCTN"):
            e = edid_of(payload)
            if words and not any(w in e.lower() for w in words):
                continue
            line = f"{name}\t{formid:08X}\t{e}"
            if "--refs" in flags:
                refs = []
                for stype, sdata in subrecords(payload):
                    if stype == b"LCSR":
                        for i in range(0, len(sdata) - 15, 16):
                            lt, ref, loc, grid = struct.unpack_from("<IIII", sdata, i)
                            refs.append(f"{types.get(lt & 0x00FFFFFF, hex(lt))}={ref:08X}")
                    if stype == b"MNAM":
                        refs.append(f"worldMarker={struct.unpack_from('<I', sdata)[0]:08X}")
                line += "\t" + " ".join(refs)
            print(line)


if __name__ == "__main__":
    main()
