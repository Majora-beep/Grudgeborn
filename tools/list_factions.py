"""List every faction (FACT record) in Skyrim master files: FormID and editor ID.

    python tools/list_factions.py "<Skyrim>/Data/Skyrim.esm" "<Skyrim>/Data/Dawnguard.esm" ... [--grep word]

Reads the plugin format directly (TES4 records and groups, zlib-compressed records), so
outfits.json can use editor IDs that really exist instead of guesses. Read-only.
"""
import struct
import sys
import zlib


def iter_records(data, start, end):
    """Yield (type, flags, formid, payload) for records between start and end, descending into groups."""
    pos = start
    while pos < end:
        rtype = data[pos:pos + 4]
        size = struct.unpack_from("<I", data, pos + 4)[0]
        if rtype == b"GRUP":
            yield from iter_records(data, pos + 24, pos + size)
            pos += size
            continue
        flags, formid = struct.unpack_from("<II", data, pos + 8)
        payload = data[pos + 24:pos + 24 + size]
        if flags & 0x00040000:  # compressed
            payload = zlib.decompress(payload[4:])
        yield rtype, flags, formid, payload
        pos += 24 + size


def subrecords(payload):
    pos = 0
    while pos + 6 <= len(payload):
        stype = payload[pos:pos + 4]
        ssize = struct.unpack_from("<H", payload, pos + 4)[0]
        yield stype, payload[pos + 6:pos + 6 + ssize]
        pos += 6 + ssize


def factions(path):
    with open(path, "rb") as f:
        data = f.read()
    # TES4 header record, then top-level groups; only walk the FACT group.
    hdr_size = struct.unpack_from("<I", data, 4)[0]
    pos = 24 + hdr_size
    while pos < len(data):
        size = struct.unpack_from("<I", data, pos + 4)[0]
        label = data[pos + 8:pos + 12]
        if label == b"FACT":
            for rtype, flags, formid, payload in iter_records(data, pos + 24, pos + size):
                if rtype != b"FACT":
                    continue
                edid = ""
                for stype, sdata in subrecords(payload):
                    if stype == b"EDID":
                        edid = sdata.rstrip(b"\0").decode("cp1252", "replace")
                        break
                yield formid, edid
        pos += size


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    words = []
    if "--grep" in sys.argv:
        words = [w.lower() for w in sys.argv[sys.argv.index("--grep") + 1:]]
        args = args[: len(args) - len(words)]
    for path in args:
        name = path.replace("\\", "/").split("/")[-1]
        for formid, edid in factions(path):
            if words and not any(w in edid.lower() for w in words):
                continue
            print(f"{name}\t{formid:08X}\t{edid}")


if __name__ == "__main__":
    main()
