"""Angry clone references per voice type, for lines that must be shouted (the second-wind rally).

    python -I tools/angry_refs.py            -> work/voices/refs_angry/<VoiceType lower>.wav + .txt

The calm references (work/voices/refs) are about 12 s of a voice type's plain talk, so every clone comes out calm.
These are about 10 s of the same voice type's own vanilla lines that Skyrim.esm marks Anger (TRDT emotion 1) at high
intensity, shouted ones first, with their exact words from the strings files. Game-derived: stays in work/.
Reads the BSAs with the OoT bridge's tools/bsa_extract.py (X:/OoTLinkSkyrim, the same author's MIT tool).
"""
import io
import json
import random
import struct
import subprocess
import sys
import tempfile
import wave
import zlib
from pathlib import Path

sys.path.insert(0, "X:/OoTLinkSkyrim/tools")
from bsa_extract import read_bsa, extract  # noqa: E402

DATA = Path("X:/Modlists/LoreRim/Stock Game/Data")
FFMPEG = "C:/Program Files/MediaHuman/Audio Converter/ffmpeg.exe"
ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "work" / "voices" / "refs_angry"
RATE = 24000
TARGET_S = 10.0


def strings() -> dict[int, str]:
    f, entries, comp, embed = read_bsa(DATA / "Skyrim - Interface.bsa")
    table = {}
    for e in entries:
        name = e[3].lower()
        if not name.startswith("skyrim_english.") or not name.endswith("strings"):
            continue
        data = extract(f, e, comp, embed)
        count = struct.unpack_from("<I", data, 0)[0]
        base = 8 + count * 8
        for i in range(count):
            sid, off = struct.unpack_from("<II", data, 8 + i * 8)
            p = base + off
            if name.endswith(".strings"):
                s = data[p:data.index(b"\0", p)]
            else:
                n = struct.unpack_from("<I", data, p)[0]
                s = data[p + 4:p + 4 + n].rstrip(b"\0")
            table.setdefault(sid, s.decode("cp1252", "replace"))
    return table


def records(data: bytes, pos: int, end: int):
    while pos < end:
        typ = data[pos:pos + 4]
        size = struct.unpack_from("<I", data, pos + 4)[0]
        if typ == b"GRUP":
            yield from records(data, pos + 24, pos + size)
            pos += size
            continue
        flags, formid = struct.unpack_from("<II", data, pos + 8)
        payload = data[pos + 24:pos + 24 + size]
        if flags & 0x40000:
            payload = zlib.decompress(payload[4:])
        yield typ, formid, payload
        pos += 24 + size


def subrecords(p: bytes):
    i = 0
    while i + 6 <= len(p):
        t = p[i:i + 4]
        n = struct.unpack_from("<H", p, i + 4)[0]
        yield t, p[i + 6:i + 6 + n]
        i += 6 + n


def angry_responses(text: dict[int, str]) -> list[tuple[str, int, int, str]]:
    """(info hex 8, response number, intensity, words) of every Anger response in Skyrim.esm."""
    data = (DATA / "Skyrim.esm").read_bytes()
    pos = 24 + struct.unpack_from("<I", data, 4)[0]
    out = []
    while pos < len(data):
        size = struct.unpack_from("<I", data, pos + 4)[0]
        if data[pos + 8:pos + 12] == b"DIAL":
            for typ, formid, payload in records(data, pos + 24, pos + size):
                if typ != b"INFO":
                    continue
                cur = None
                for t, d in subrecords(payload):
                    if t == b"TRDT" and len(d) >= 13:
                        emo, val = struct.unpack_from("<II", d, 0)
                        cur = (emo, val, d[12])
                    elif t == b"NAM1" and cur and len(d) == 4:
                        emo, val, n = cur
                        words = text.get(struct.unpack_from("<I", d, 0)[0], "")
                        if emo == 1 and val >= 50 and words:
                            out.append((f"{formid & 0xFFFFFF:08x}", n, val, words))
                        cur = None
        pos += size
    return out


def to_pcm(fuz: bytes) -> bytes:
    lip = struct.unpack_from("<I", fuz, 8)[0]
    with tempfile.TemporaryDirectory() as td:
        src = Path(td) / "a.xwm"
        src.write_bytes(fuz[12 + lip:])
        res = subprocess.run([FFMPEG, "-v", "error", "-i", str(src), "-ac", "1", "-ar", str(RATE), "-f", "s16le", "-"],
                             capture_output=True)
        if res.returncode:
            raise RuntimeError(res.stderr.decode(errors="replace")[-200:])
        return res.stdout


def main() -> None:
    vts = [v.lower() for v in json.loads((ROOT / "data" / "voices.json").read_text(encoding="utf-8"))["voiceTypes"]]
    text = strings()
    angry = angry_responses(text)
    print(f"{len(text)} strings, {len(angry)} Anger responses (intensity >= 50) in Skyrim.esm")
    f, entries, comp, embed = read_bsa(DATA / "Skyrim - Voices_en0.bsa")
    files: dict[tuple[str, str, int], tuple] = {}
    for e in entries:
        folder, name = e[0].lower(), e[3].lower()
        if folder.startswith("sound\\voice\\skyrim.esm\\") and name.endswith(".fuz"):
            parts = name[:-4].split("_")
            if len(parts) < 3:
                continue
            try:
                files[(folder.rsplit("\\", 1)[1], parts[-2], int(parts[-1]))] = e
            except ValueError:
                pass
    OUT.mkdir(parents=True, exist_ok=True)
    gap = b"\0\0" * int(RATE * 0.3)
    for vt in vts:
        mine = [a for a in angry if (vt, a[0], a[1]) in files and len(a[3].split()) >= 2]
        rng = random.Random(vt)
        rng.shuffle(mine)
        # Shouted first ("!"), then the most intense; short barks are fine, long speeches are not.
        mine.sort(key=lambda a: (not a[3].rstrip().endswith("!"), -a[2]))
        pcm, said = b"", []
        for info, n, val, words in mine:
            try:
                clip = to_pcm(extract(f, files[(vt, info, n)], comp, embed))
            except Exception as ex:  # noqa: BLE001
                print(f"  ! {vt} {info}_{n}: {ex}")
                continue
            if not 0.8 <= len(clip) / 2 / RATE <= 6.0:
                continue
            pcm += (gap if pcm else b"") + clip
            said.append(words.strip())
            if len(pcm) / 2 / RATE >= TARGET_S:
                break
        if len(pcm) / 2 / RATE < 4.0:
            print(f"{vt}: only {len(pcm) / 2 / RATE:.1f} s of angry lines ({len(mine)} candidates): keeps the calm reference")
            continue
        with wave.open(str(OUT / f"{vt}.wav"), "wb") as w:
            w.setnchannels(1); w.setsampwidth(2); w.setframerate(RATE); w.writeframes(pcm)
        (OUT / f"{vt}.txt").write_text(" ".join(said), encoding="utf-8")
        print(f"{vt}: {len(pcm) / 2 / RATE:.1f} s from {len(said)} lines: {' | '.join(said)[:120]}")


if __name__ == "__main__":
    main()
