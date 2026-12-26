"""Clone references by emotion: each voice type's own vanilla lines that Skyrim.esm marks Anger or Fear.

    python -I tools/emotion_refs.py --out <folder> [--emotion fear]   -> <folder>/<emotion>/<VoiceType lower>.wav + .txt

About 9 s each, the most intense lines first (those with a "!"), with their exact words. A clone takes
its delivery from the reference, so data/voice_emotions.json says which one each line gets. Game-derived: stays in work/.
"""
import argparse
import json
import random
import re
import struct
import sys
import wave
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import angry_refs as A  # noqa: E402
from bsa_extract import extract, read_bsa  # noqa: E402

EMOTIONS = {"anger": 1, "fear": 3}  # TRDT emotion types
TARGET_S, MIN_S = 9.0, 4.0
# The game marks alarm Fear as well ("It's a werewolf! To arms!"). A man begging in that voice sounds like a machine (user,
# 2026-12-24, who took the same lines cloned from pleading alone): pleading first, dread to fill up, alarm never.
PLEA = re.compile(r"please|mercy|\bbeg\b|don't (hurt|kill)|not hurt|leave me|yield|surrender|submit|help me|to die|no more|didn't mean|spare me|get me home|lose her|hurt me|do to me", re.I)
ALARM = re.compile(r"to arms|beware|serpent|dragon|turn back|miasma|daedra|prisoners|the pit|pocketbook|intruder|attacked|werewolf|rebel|no{4,}|fall back"
                   r"|reyda|murder|wait a second|guards|going on|never mind|look out|run!|fire!|behind you|they're coming|it's a |vampire|invad", re.I)


def responses(text: dict[int, str]) -> dict[int, list]:
    """TRDT emotion -> [(info hex 8, response number, intensity, words)] over Skyrim.esm."""
    data = (A.DATA / "Skyrim.esm").read_bytes()
    out = {e: [] for e in EMOTIONS.values()}
    pos = 24 + struct.unpack_from("<I", data, 4)[0]
    while pos < len(data):
        size = struct.unpack_from("<I", data, pos + 4)[0]
        if data[pos + 8:pos + 12] == b"DIAL":
            for typ, formid, payload in A.records(data, pos + 24, pos + size):
                if typ != b"INFO":
                    continue
                cur = None
                for t, d in A.subrecords(payload):
                    if t == b"TRDT" and len(d) >= 13:
                        cur = (*struct.unpack_from("<II", d, 0), d[12])
                    elif t == b"NAM1" and cur and len(d) == 4:
                        emo, val, n = cur
                        words = text.get(struct.unpack_from("<I", d, 0)[0], "").strip()
                        if emo in out and val >= 50 and len(words.split()) >= 2:
                            out[emo].append((f"{formid & 0xFFFFFF:08x}", n, val, words))
                        cur = None
        pos += size
    return out


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--emotion", choices=list(EMOTIONS))
    a = ap.parse_args()
    vts = [v.lower() for v in json.loads((A.ROOT / "data" / "voices.json").read_text(encoding="utf-8"))["voiceTypes"]]
    said_by = responses(A.strings())
    f, entries, comp, embed = read_bsa(A.DATA / "Skyrim - Voices_en0.bsa")
    files = {}
    for e in entries:
        folder, name = e[0].lower(), e[3].lower()
        parts = name[:-4].split("_")
        if folder.startswith("sound\\voice\\skyrim.esm\\") and name.endswith(".fuz") and len(parts) >= 3 and parts[-1].isdigit():
            files[(folder.rsplit("\\", 1)[1], parts[-2], int(parts[-1]))] = e
    gap = b"\0\0" * int(A.RATE * 0.2)
    for emotion in [a.emotion] if a.emotion else EMOTIONS:
        out = Path(a.out) / emotion
        out.mkdir(parents=True, exist_ok=True)
        for vt in vts:
            mine = [r for r in said_by[EMOTIONS[emotion]] if (vt, r[0], r[1]) in files]
            random.Random(vt).shuffle(mine)
            mine.sort(key=lambda r: ("!" not in r[3], -r[2]))
            if emotion == "fear":
                mine = sorted((r for r in mine if not ALARM.search(r[3])), key=lambda r: not PLEA.search(r[3]))
            pcm, said = b"", []
            for info, n, _, words in mine:
                if words in said:
                    continue
                clip = A.to_pcm(extract(f, files[(vt, info, n)], comp, embed))
                if not 0.9 <= len(clip) / 2 / A.RATE <= 6.0:
                    continue
                pcm += (gap if pcm else b"") + clip
                said.append(words)
                if len(pcm) / 2 / A.RATE >= TARGET_S:
                    break
            secs = len(pcm) / 2 / A.RATE
            if secs < MIN_S:
                print(f"! {emotion} {vt}: only {secs:.1f} s ({len(mine)} lines): no reference")
                continue
            with wave.open(str(out / f"{vt}.wav"), "wb") as w:
                w.setnchannels(1); w.setsampwidth(2); w.setframerate(A.RATE); w.writeframes(pcm)
            (out / f"{vt}.txt").write_text(" ".join(said), encoding="utf-8")
            print(f"{emotion} {vt}: {secs:.1f} s | {' | '.join(said)}")


if __name__ == "__main__":
    main()
