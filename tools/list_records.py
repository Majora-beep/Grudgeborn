"""List records of one type (SPEL, WTHR, NPC_, LVLN, MISC, ALCH...) in master files: FormID and editor ID.

    python -I tools/list_records.py SPEL "<Data>/Skyrim.esm" [more.esm ...] [--grep word ...]

Read-only; used to check editor IDs the data names (spells, weathers, creatures) before the plugin looks them up.
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from list_factions import iter_records, subrecords  # noqa: E402


def records(path, rtype):
    data = Path(path).read_bytes()
    pos = 24 + struct.unpack_from("<I", data, 4)[0]
    while pos < len(data):
        size = struct.unpack_from("<I", data, pos + 4)[0]
        if data[pos + 8:pos + 12] == rtype:
            for t, _, formid, payload in iter_records(data, pos + 24, pos + size):
                if t == rtype:
                    edid = next((d.rstrip(b"\0").decode("cp1252", "replace") for st, d in subrecords(payload) if st == b"EDID"), "")
                    yield formid, edid
        pos += size


def main():
    rtype = sys.argv[1].encode()
    rest = sys.argv[2:]
    words = []
    if "--grep" in rest:
        i = rest.index("--grep")
        words = [w.lower() for w in rest[i + 1:]]
        rest = rest[:i]
    for path in rest:
        name = Path(path).name
        for formid, edid in records(path, rtype):
            if not words or any(w in edid.lower() for w in words):
                print(f"{name}\t{formid:08X}\t{edid}")


if __name__ == "__main__":
    main()
