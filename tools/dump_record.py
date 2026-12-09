"""Dump records' subrecords (type, size, hex, and a guess at text/ints) from a plugin. Read-only.

    python -I tools/dump_record.py "<Data>/Skyrim.esm" PACK 0001A0B0 [more FormIDs or editor IDs ...]
    python -I tools/dump_record.py "<Data>/Skyrim.esm" PACK --grep travel --limit 5

Used to copy the layout of real vanilla records (PACK, QUST...) into tools/build_plugin.py instead of guessing, and to
read back what the generator wrote (also works on build/plugin/Grudgeborn.esp).
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from list_factions import iter_records, subrecords  # noqa: E402


def records(data, rtype):
    pos = 24 + struct.unpack_from("<I", data, 4)[0]
    while pos < len(data):
        size = struct.unpack_from("<I", data, pos + 4)[0]
        if data[pos + 8:pos + 12] == rtype:
            for t, flags, formid, payload in iter_records(data, pos + 24, pos + size):
                if t == rtype:
                    yield flags, formid, payload
        pos += size


def show(sub):
    t, d = sub
    txt = ""
    if d and all(32 <= b < 127 for b in d.rstrip(b"\0")) and d.rstrip(b"\0"):
        txt = repr(d.rstrip(b"\0").decode())
    ints = ""
    if len(d) % 4 == 0 and 0 < len(d) <= 64:
        ints = " ".join(f"{v:08X}" for v in struct.unpack(f"<{len(d) // 4}I", d))
    hx = d[:96].hex(" ")
    return f"  {t.decode()} [{len(d)}] {txt or ints}\n      {hx}{' ...' if len(d) > 96 else ''}"


def main():
    path, rtype = sys.argv[1], sys.argv[2].encode()
    rest = sys.argv[3:]
    words, limit = [], 1 << 30
    if "--limit" in rest:
        i = rest.index("--limit")
        limit = int(rest[i + 1])
        del rest[i:i + 2]
    if "--grep" in rest:
        i = rest.index("--grep")
        words = [w.lower() for w in rest[i + 1:]]
        rest = rest[:i]
    wanted = {r.upper() for r in rest}
    data = Path(path).read_bytes()
    n = 0
    for flags, formid, payload in records(data, rtype):
        subs = list(subrecords(payload))
        edid = next((d.rstrip(b"\0").decode("cp1252", "replace") for t, d in subs if t == b"EDID"), "")
        hit = (f"{formid:08X}" in wanted or edid.upper() in wanted) if wanted else True
        if words:
            hit = hit and any(w in edid.lower() for w in words)
        if not hit:
            continue
        print(f"{rtype.decode()} {formid:08X} {edid} flags={flags:08X}")
        for s in subs:
            print(show(s))
        n += 1
        if n >= limit:
            break


if __name__ == "__main__":
    main()
