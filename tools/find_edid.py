"""Find editor IDs of any record type in Skyrim master files. Read-only.

    python tools/find_edid.py SPEL "<Skyrim>/Data/Skyrim.esm" ... --grep disease
"""
import struct
import sys

sys.path.insert(0, __file__.rsplit("\\", 1)[0].rsplit("/", 1)[0])
from list_factions import iter_records, subrecords  # noqa: E402


def main():
    rtype = sys.argv[1].encode()
    args = [a for a in sys.argv[2:] if not a.startswith("--")]
    words = []
    if "--grep" in sys.argv:
        words = [w.lower() for w in sys.argv[sys.argv.index("--grep") + 1:]]
        args = args[: len(args) - len(words)]
    for path in args:
        with open(path, "rb") as f:
            data = f.read()
        name = path.replace("\\", "/").split("/")[-1]
        pos = 24 + struct.unpack_from("<I", data, 4)[0]
        while pos < len(data):
            size = struct.unpack_from("<I", data, pos + 4)[0]
            if data[pos + 8:pos + 12] == rtype:
                for t, flags, formid, payload in iter_records(data, pos + 24, pos + size):
                    if t != rtype:
                        continue
                    edid = next((s.rstrip(b"\0").decode("cp1252", "replace") for st, s in subrecords(payload) if st == b"EDID"), "")
                    if not words or any(w in edid.lower() for w in words):
                        print(f"{name}\t{formid:08X}\t{edid}")
            pos += size


if __name__ == "__main__":
    main()
