"""Voiced lines for Grudgeborn: the catalogue, the plugin records and the clips (docs/DESIGN.md "Voices").

Grudgeborn's own written lines (data/taunts.json, the downed-man tables in core/src/rules.h) are recorded in each
speaker's Skyrim voice type with VoiceStudio (github.com/debpalash/VoiceStudio, a local voice-cloning backend), and
spoken in game through Skyrim's own dialogue (voice, lip sync, subtitles) by one topic of Grudgeborn.esp.

  python -I tools/voice_lines.py lines
      Reads the written lines and data/voice_rewrites.json and writes
        data/voices.json          the catalogue: every voiced line (id, category, the written text it answers, the
                                  spoken text, the voice types meant to record it); ids never change or get reused
        data/plugin/voices.json   the plugin spec: quest GB_Voices, global GB_VoicePick, topic GB_VoiceLine with one
                                  INFO per line (conditioned on GB_VoicePick == its id)
      A line with no placeholder is voiced as written. A finite placeholder ({hold} {meeting} {defeats} {wins}
      {scar}) becomes one line per value. Free text ({player} {kin} {leader}...) needs a spoken rewrite in
      data/voice_rewrites.json; lines without one are listed and stay text only. "male"/"female" and race tags limit
      the voice types.

  python -I tools/voice_lines.py refs --from <folder>
      Copies clone references (<voicetype>.wav + .txt: about 12 s of the voice type's own calm vanilla lines and
      their text) into work/voices/refs. Game-derived: they stay in work/.

  python -I tools/voice_lines.py gen [--types malenord,femalenord] [--ids 1,2] [--limit N] [--workers 2] [--force]
      For every catalogue line and voice type without a current clip, asks the running VoiceStudio backend
      (POST http://127.0.0.1:3900/generate with the reference clip, effect preset raw) for the spoken text and writes
      work/voices/wav/<voicetype>/<id>.wav (44.1 kHz mono, loudness matched to the reference) + .txt (what it says).
      A clip whose .txt no longer matches the catalogue is made again. Most common voice types first.

  python -I tools/voice_lines.py build [--loose]
      Run tools/build_plugin.py first (the INFOs' FormIDs name the voice files). Stages in work/voices/stage:
        Sound/Voice/Grudgeborn.esp/<VoiceType>/GB_Voices_GB_VoiceLine_00000XXX_1.fuz   (.lip from the Creation
                                  Kit's LipGenerator, kept next to the clip; xWMA from its xwmaencode)
        SKSE/Plugins/Grudgeborn/voice_clips.json   line id -> the voice types that have a clip (read by the DLL;
                                  without it nothing is voiced)
        Seq/Grudgeborn.seq        copied from build_plugin.py's output (--esp): without it GB_Voices' topic is silent
      --loose writes .wav + .lip instead of .fuz.

Nothing game-derived is written into the repo: references, clips and the stage stay in work/ (ignored).
"""
import argparse
import io
import itertools
import json
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import urllib.request
import uuid
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
from list_factions import iter_records, subrecords  # noqa: E402

TAUNTS = ROOT / "data" / "taunts.json"
RULES = ROOT / "core" / "src" / "rules.h"
MINDS = ROOT / "data" / "minds.json"
REWRITES = ROOT / "data" / "voice_rewrites.json"
CATALOGUE = ROOT / "data" / "voices.json"
SPEC = ROOT / "data" / "plugin" / "voices.json"
FORMIDS = ROOT / "data" / "plugin" / "formids.json"
WORK = ROOT / "work" / "voices"
REFS = WORK / "refs"
WAVS = WORK / "wav"
# Categories cloned from another reference set than the calm one: shouted lines from the voice type's own angry
# vanilla lines (work/voices/refs_angry, made by tools/angry_refs.py). A voice type without one keeps the calm reference.
REF_SETS = {"taunt.rally": WORK / "refs_angry"}
STAGE = WORK / "stage"
API = "http://127.0.0.1:3900"
PLUGIN = "Grudgeborn.esp"
# Short enough that the voice file name never truncates them (the engine cuts quest IDs at 10, topic IDs at 15).
QUEST, TOPIC, PICK, BRANCH = "GB_Voices", "GB_VoiceLine", "GB_VoicePick", "GB_VoiceBranch"
DATA = Path("X:/Modlists/LoreRim/Stock Game/Data")
TOOLS = Path("X:/SteamLibrary/steamapps/common/Skyrim Special Edition/Tools")  # LipGen, Audio (Creation Kit)
FFMPEG = Path("C:/Program Files/MediaHuman/Audio Converter/ffmpeg.exe")

# The generic adult voice types (children never threaten anyone), most common among Skyrim's bandits, soldiers and
# townsfolk first: gen makes them in this order, so a stopped run has voiced the most people.
VOICE_TYPES = [
    "malenord", "maleeventoned", "malebrute", "malecommoner", "maleyoungeager", "femalenord", "femaleeventoned",
    "femalecommander", "malecondescending", "maleslycynical", "malesoldier", "maleguard", "malenordcommander",
    "malecommander", "femaleyoungeager", "femalecommoner", "femalesultry", "maledarkelf", "femaledarkelf", "maleorc",
    "femaleorc", "malekhajiit", "femalekhajiit", "maleargonian", "femaleargonian", "maleelfhaughty",
    "femaleelfhaughty", "femalecondescending", "malecommoneraccented", "maleeventonedaccented", "maledrunk",
    "malecoward", "femalecoward", "maleoldgrumpy", "femaleoldgrumpy", "maleoldkindly", "femaleoldkindly",
    "femaleshrill",
]
RACE_TYPES = {
    "khajiit": {"malekhajiit", "femalekhajiit"},
    "argonian": {"maleargonian", "femaleargonian"},
    "orsimer": {"maleorc", "femaleorc"},
    "dunmer": {"maledarkelf", "femaledarkelf"},
    "altmer": {"maleelfhaughty", "femaleelfhaughty", "malecondescending", "femalecondescending", "maleeventoned",
               "femaleeventoned"},
}
RACE_TYPES["bosmer"] = RACE_TYPES["altmer"]
RACE_TYPES["outfit:thalmor"] = RACE_TYPES["fallen:thalmor"] = {"maleelfhaughty", "femaleelfhaughty", "malecondescending", "femalecondescending"}
NON_HUMAN = set().union(RACE_TYPES["khajiit"], RACE_TYPES["argonian"], RACE_TYPES["orsimer"], RACE_TYPES["dunmer"],
                        {"maleelfhaughty", "femaleelfhaughty"})
HUMAN = set(VOICE_TYPES) - NON_HUMAN
for _race in ("nord", "imperial", "breton", "redguard", "outfit:forsworn", "fallen:forsworn"):
    RACE_TYPES[_race] = HUMAN

# Values a finite placeholder takes (core/src/world_taunts.cpp, core/src/rules.h, data/world.json holds). A written line
# whose value isn't here simply finds no recording and stays text.
HOLDS = ["Haafingar", ("Reach", "the Reach"), "Falkreath", "Whiterun", "Hjaalmarch", ("Pale", "the Pale"),
         "Winterhold", "Eastmarch", ("Rift", "the Rift"), "Solstheim"]  # (as the sim writes it, as it's said)
TIMES_OFTEN = ["twice", "three times", "four times", "five times", "more times than I can count"]
FINITE = {
    "{hold}": HOLDS,
    "{meeting}": ["fourth", "fifth", "sixth", "seventh", "eighth", "ninth", "tenth", "umpteenth"],  # "often": 4+
    "{defeats}": TIMES_OFTEN,  # "beatenOften": 2+
    "{wins}": TIMES_OFTEN,     # "beatPlayerOften": 2+
    "{scar}": ["a scar across the face", "the loss of an eye", "a limp", "a maimed hand", "a jaw that healed crooked",
               "burns that never healed", "these scars"],
}
FREE = ["{player}", "{name}", "{full}", "{epithet}", "{outfit}", "{leader}", "{rank}", "{kin}", "{item}", "{god}",
        "{master}", "{brother}", "{title}"]
# Facial emotion of the response (TRDT): Neutral 0, Anger 1, Disgust 2, Fear 3, Sad 4, Happy 5, Surprise 6, Puzzled 7.
EMOTION = {"taunt.intro": "Anger", "taunt.join": "Anger", "taunt.hurt": "Anger", "taunt.yield": "Fear",
           "taunt.lastWords": "Sad", "downed.plea": "Fear", "downed.hate": "Anger", "downed.again": "Fear",
           "downed.kicked": "Anger", "taunt.rally": "Anger", "taunt.won": "Anger"}
# The only passing remarks with a recording: those about the player's titles, the one worn ("greet") and the others
# ("hear": talk of someone they don't know is standing there). Who can say one narrows its voices.
PASSING = ("greet.title.", "hear.title.")
GUARDS = {"maleguard", "malenordcommander", "malecommander", "malesoldier", "femalecommander", "malenord", "femalenord", "maleeventoned", "femaleeventoned"}


def read_jsonc(path: Path):
    """JSON with // comment lines (data/taunts.json)."""
    text = "\n".join(l for l in path.read_text(encoding="utf-8").splitlines() if not l.lstrip().startswith("//"))
    return json.loads(text)


def written_lines() -> list[dict]:
    """Every written line Grudgeborn says aloud: {cat, text, when}."""
    out = []
    for moment, lines in read_jsonc(TAUNTS)["lines"].items():
        for l in lines:
            l = {"text": l} if isinstance(l, str) else l
            out.append({"cat": f"taunt.{moment}", "text": l["text"], "when": l.get("when", [])})
    for key, lines in read_jsonc(MINDS)["lines"].items():
        if key.startswith(PASSING) and not key.endswith(".child"):  # no child's voice is ever cloned
            out += [{"cat": key[:key.index(".title") + 6], "text": t, "when": ["guard"] if key.endswith(".guard") else []} for t in lines]
    src = RULES.read_text(encoding="utf-8")
    for table, cats in (("kDownedLines", ("downed.plea", "downed.hate")), ("kDownedAgain", ("downed.again",)),
                        ("kDownedKicked", ("downed.kicked",))):
        m = re.search(table + r"\{(.*?)\};", src, re.S)
        if not m:
            sys.exit(f"voice_lines: {table} not found in {RULES}")
        texts = re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(1))
        if table == "kDownedLines":  # [temper][hates][3]: 3 plea, 3 hate, per temper
            for i, t in enumerate(texts):
                out.append({"cat": cats[(i // 3) % 2], "text": t, "when": []})
        else:
            out += [{"cat": cats[0], "text": t, "when": []} for t in texts]
    return out


def types_for(when: list[str]) -> list[str]:
    allowed = set(VOICE_TYPES)
    for tag in when:
        if tag == "male":
            allowed = {v for v in allowed if v.startswith("male")}
        elif tag == "female":
            allowed = {v for v in allowed if v.startswith("female")}
        elif tag == "guard":
            allowed &= GUARDS
        elif tag in RACE_TYPES:
            allowed &= RACE_TYPES[tag]
    return [v for v in VOICE_TYPES if v in allowed]


def expand(match: str, say: str) -> list[tuple[str, str]]:
    """One (match, say) per combination of the finite placeholders the spoken text keeps."""
    keys = [k for k in FINITE if k in say]
    if not keys:
        return [(match, say)]
    out = []
    for values in itertools.product(*(FINITE[k] for k in keys)):
        m, s = match, say
        for k, v in zip(keys, values):
            written, said = v if isinstance(v, tuple) else (v, v)
            m, s = m.replace(k, written), s.replace(k, said)
        out.append((m, s))
    return out


def voice_type_forms() -> dict[str, tuple[int, str]]:
    """Skyrim.esm's VTYP records: lower-case editor ID -> (FormID, editor ID as written; the voice folder's name)."""
    data = (DATA / "Skyrim.esm").read_bytes()
    out = {}
    for t, _, fid, payload in iter_records(data, 24 + struct.unpack_from("<I", data, 4)[0], len(data)):
        if t == b"VTYP":
            e = next(d for tg, d in subrecords(payload) if tg == b"EDID")[:-1].decode()
            out[e.lower()] = (fid, e)
    return out


def load_catalogue() -> dict:
    return json.loads(CATALOGUE.read_text(encoding="utf-8")) if CATALOGUE.exists() else {"next": 1, "lines": []}


def cmd_lines(a) -> None:
    rewrites = json.loads(REWRITES.read_text(encoding="utf-8"))["rewrites"]
    vtypes = voice_type_forms()
    missing = [v for v in VOICE_TYPES if v not in vtypes]
    if missing:
        sys.exit(f"voice_lines: not Skyrim.esm voice types: {missing}")
    old = load_catalogue()
    ids = {l.get("match", l["say"]): l["id"] for l in old["lines"]}
    ids.update({k: v for k, v in old.get("retired", {}).items()})
    nxt = old.get("next", 1)

    lines, by_match, text_only, used_rewrites = [], {}, [], set()
    for w in written_lines():
        text = w["text"]
        if any(p in text for p in FREE):
            say = rewrites.get(text)
            used_rewrites.add(text)
            if say is None:
                if text not in rewrites:
                    text_only.append(f"{w['cat']}: {text}")
                continue
        else:
            say = text
        if any(p in say for p in FREE):
            sys.exit(f"voice_lines: the rewrite of {text!r} still has a free placeholder")
        for match, spoken in expand(text, say):
            types = types_for(w["when"])
            if match in by_match:  # the same words elsewhere: one recording, every voice type that may say it
                l = by_match[match]
                l["types"] = [v for v in VOICE_TYPES if v in set(l["types"]) | set(types)]
                continue
            if match not in ids:
                ids[match] = nxt
                nxt += 1
            l = {"id": ids[match], "cat": w["cat"], "say": spoken, "types": types}
            if match != spoken:
                l["match"] = match
            by_match[match] = l
            lines.append(l)
    lines.sort(key=lambda l: l["id"])
    live = {l.get("match", l["say"]) for l in lines}
    retired = {k: v for k, v in ids.items() if k not in live}
    stale = [k for k in rewrites if k not in used_rewrites]

    cat = {
        "_comment": ["Grudgeborn's voiced lines, written by tools/voice_lines.py lines from data/taunts.json, core/src/rules.h",
                     "and data/voice_rewrites.json; do not edit. docs/DESIGN.md 'Voices'. 'match' is the written line it",
                     "answers when that differs from 'say' ({placeholders} match any text); 'types' the voice types meant",
                     "to record it (the clips that exist are listed by voice_clips.json, next to the clips)."],
        "voiceTypes": {vtypes[v][1]: f"Skyrim.esm:{vtypes[v][0] & 0xFFFFFF:06X}" for v in VOICE_TYPES},
        "next": nxt,
        "lines": [{**l, "types": [vtypes[v][1] for v in l["types"]]} for l in lines],
        "retired": dict(sorted(retired.items(), key=lambda kv: kv[1])),
    }
    write(CATALOGUE, json.dumps(cat, indent=1, ensure_ascii=False) + "\n")

    infos = [{"edid": f"GB_VL{l['id']:04d}", "text": l["say"], "emotion": EMOTION.get(l["cat"], "Neutral"),
              "conditions": [{"function": "GetGlobalValue", "param1": PICK, "value": l["id"]}]} for l in lines]
    spec = {
        "_comment": ["Voiced lines (docs/DESIGN.md 'Voices'), written by tools/voice_lines.py lines from data/voices.json; do",
                     "not edit. The DLL sets GB_VoicePick to a line's id and has the speaker Say GB_VoiceLine: the one",
                     "INFO whose condition holds plays Sound/Voice/Grudgeborn.esp/<VoiceType>/GB_Voices_GB_VoiceLine_<INFO>_1."],
        "records": [
            {"type": "QUST", "edid": QUEST, "flags": ["StartGameEnabled"], "priority": 50,
             "_comment": "owns the voiced topic; no stages, no aliases"},
            {"type": "GLOB", "edid": PICK, "valueType": "short", "value": 0,
             "_comment": "the line to say next (data/voices.json id), set by the DLL right before Say"},
            {"type": "DLBR", "edid": BRANCH, "quest": QUEST, "topic": TOPIC,
             "_comment": "Say plays a topic only from a dialogue branch; not top-level (never a player option)"},
            {"type": "DIAL", "edid": TOPIC, "quest": QUEST, "branch": BRANCH, "priority": 50, "infos": infos},
        ],
    }
    write(SPEC, json.dumps(spec, indent=1, ensure_ascii=False) + "\n")

    clips = sum(len(l["types"]) for l in lines)
    print(f"{len(lines)} voiced lines ({clips} clips planned), {len(text_only)} text only, next id {nxt}")
    for t in text_only:
        print(f"  text only (no rewrite in voice_rewrites.json): {t}")
    for t in stale:
        print(f"  ! rewrite for a line that no longer exists: {t}")


def write(path: Path, text: str) -> None:
    if not path.exists() or path.read_text(encoding="utf-8") != text:
        path.write_text(text, encoding="utf-8", newline="\n")


# ---- clone references ----
def cmd_refs(a) -> None:
    src = Path(a.src)
    REFS.mkdir(parents=True, exist_ok=True)
    n = 0
    for v in VOICE_TYPES:
        wav, txt = src / f"{v}.wav", src / f"{v}.txt"
        if wav.exists() and txt.exists():
            shutil.copy2(wav, REFS / wav.name)
            shutil.copy2(txt, REFS / txt.name)
            n += 1
        else:
            print(f"  ! {v}: no reference in {src}")
    print(f"{n} references in {REFS}")


# ---- generation (VoiceStudio) ----
def multipart(fields: dict, files: dict) -> tuple[bytes, str]:
    b = uuid.uuid4().hex
    out = io.BytesIO()
    for k, v in fields.items():
        out.write(f"--{b}\r\nContent-Disposition: form-data; name=\"{k}\"\r\n\r\n{v}\r\n".encode())
    for k, (name, data, ctype) in files.items():
        out.write(f"--{b}\r\nContent-Disposition: form-data; name=\"{k}\"; filename=\"{name}\"\r\n"
                  f"Content-Type: {ctype}\r\n\r\n".encode())
        out.write(data)
        out.write(b"\r\n")
    out.write(f"--{b}--\r\n".encode())
    return out.getvalue(), f"multipart/form-data; boundary={b}"


def refs_for(cat: str, vt: str) -> Path:
    alt = REF_SETS.get(cat)
    return alt if alt and (alt / f"{vt}.wav").exists() else REFS


def generate(text: str, vt: str, a, refs: Path = REFS) -> bytes:
    fields = {"text": text, "language": "English", "ref_text": (refs / f"{vt}.txt").read_text(encoding="utf-8"),
              "seed": a.seed, "effect_preset": "raw", "speed": a.speed, "max_chunk_chars": 0}
    body, ctype = multipart(fields, {"ref_audio": (f"{vt}.wav", (refs / f"{vt}.wav").read_bytes(), "audio/wav")})
    req = urllib.request.Request(f"{API}/generate", data=body, headers={"Content-Type": ctype}, method="POST")
    with urllib.request.urlopen(req, timeout=600) as r:
        data, kind = r.read(), r.headers.get("Content-Type", "")
    if kind.startswith("audio/") or data[:4] == b"RIFF":
        return data
    meta = json.loads(data)
    name = meta.get("audio_path") or meta.get("filename") or meta.get("audio_url")
    if not name:
        raise RuntimeError(f"no audio in the answer: {str(meta)[:300]}")
    url = name if name.startswith("http") else f"{API}/audio/{Path(name).name}"
    with urllib.request.urlopen(url, timeout=120) as r:
        return r.read()


def loudness(wav: Path) -> float:
    """Integrated loudness (LUFS), from ffmpeg's ebur128 summary."""
    res = subprocess.run([str(FFMPEG), "-hide_banner", "-nostats", "-i", str(wav), "-af", "ebur128", "-f", "null", "-"],
                         capture_output=True, text=True, errors="replace")
    for line in reversed(res.stderr.splitlines()):
        line = line.strip()
        if line.startswith("I:") and "LUFS" in line:
            return float(line.split()[1])
    raise RuntimeError(f"no loudness for {wav}")


def finish(raw: bytes, out: Path, lufs: float) -> None:
    """The backend's take -> 44.1 kHz mono 16-bit wav at the reference's loudness (vanilla voices' level)."""
    with tempfile.TemporaryDirectory() as td:
        src = Path(td) / "take.wav"
        src.write_bytes(raw)
        res = subprocess.run([str(FFMPEG), "-v", "error", "-y", "-i", str(src), "-af",
                              f"loudnorm=I={lufs:.1f}:TP=-1.5:LRA=11", "-ar", "44100", "-ac", "1", "-c:a", "pcm_s16le",
                              str(out)], capture_output=True, text=True)
        if res.returncode:
            raise RuntimeError(res.stderr[-300:])


def current(vt: str, line: dict) -> bool:
    base = WAVS / vt / f"{line['id']:04d}"
    txt = base.with_suffix(".txt")
    return base.with_suffix(".wav").exists() and txt.exists() and txt.read_text(encoding="utf-8") == line["say"]


def cmd_gen(a) -> None:
    cat = load_catalogue()
    want_t = set(a.types.split(",")) if a.types else None
    want_i = {int(i) for i in a.ids.split(",")} if a.ids else None
    todo = []
    for vt in VOICE_TYPES:  # most common voice types first
        if want_t and vt not in want_t:
            continue
        if not (REFS / f"{vt}.wav").exists():
            print(f"  ! {vt}: no reference (run refs)")
            continue
        for l in cat["lines"]:
            if vt not in {t.lower() for t in l["types"]} or (want_i and l["id"] not in want_i):
                continue
            if a.force or not current(vt, l):
                todo.append((vt, l))
    if a.limit:
        todo = todo[:a.limit]
    print(f"{len(todo)} clips to make", flush=True)
    lufs = {}

    def one(job) -> None:
        vt, l = job
        refs = refs_for(l["cat"], vt)
        if (refs, vt) not in lufs:
            lufs[(refs, vt)] = loudness(refs / f"{vt}.wav")
        t = time.time()
        raw = generate(l["say"], vt, a, refs)
        base = WAVS / vt / f"{l['id']:04d}"
        base.parent.mkdir(parents=True, exist_ok=True)
        tmp = base.with_name(base.name + ".part.wav")
        finish(raw, tmp, lufs[(refs, vt)])
        base.with_suffix(".lip").unlink(missing_ok=True)  # made for the old take
        tmp.replace(base.with_suffix(".wav"))  # a stopped run never leaves a half-written clip that counts as done
        base.with_suffix(".txt").write_text(l["say"], encoding="utf-8")
        print(f"{vt}/{l['id']:04d}: {time.time() - t:.1f} s  {l['say'][:70]}", flush=True)

    from concurrent.futures import ThreadPoolExecutor
    failed = 0
    with ThreadPoolExecutor(a.workers) as pool:
        for fut in [pool.submit(one, j) for j in todo]:
            try:
                fut.result()
            except Exception as ex:  # noqa: BLE001
                failed += 1
                print(f"  ! {ex}", flush=True)
    print(f"{len(todo) - failed} clips written, {failed} failed")


# ---- staging (lip, fuz, clip list) ----
def make_lip(wav: Path, text: str, lip: Path) -> bool:
    gen = TOOLS / "LipGen" / "LipGenerator" / "LipGenerator.exe"
    if not gen.exists():
        return False
    wav, lip = wav.resolve(), lip.resolve()  # it runs in a scratch folder
    with tempfile.TemporaryDirectory() as td:  # it writes tmp16khz.wav into its working folder: one each
        res = subprocess.run([str(gen), str(wav), text, f"-OutputFileName:{lip}"], cwd=td, capture_output=True, text=True)
    if not lip.exists():
        alt = wav.with_suffix(".lip")
        if alt.exists() and alt != lip:
            alt.replace(lip)
    if not lip.exists():
        print(f"  ! LipGenerator made no .lip for {wav}: {res.stdout.strip()[-200:]} {res.stderr.strip()[-200:]}")
    return lip.exists()


def pack_fuz(wav: Path, lip: Path, fuz: Path) -> bool:
    """wav + lip -> .fuz as vanilla ships voices: 'FUZE', version 1, lip size, lip, xWMA (xwmaencode)."""
    enc = TOOLS / "Audio" / "xwmaencode.exe"
    xwm = fuz.with_suffix(".xwm")
    res = subprocess.run([str(enc), str(wav), str(xwm)], capture_output=True, text=True)
    if res.returncode or not xwm.exists():
        print(f"  ! xwmaencode failed for {wav}: {res.stdout.strip()[-200:]} {res.stderr.strip()[-200:]}")
        return False
    lip_data = lip.read_bytes() if lip.exists() else b""
    fuz.write_bytes(b"FUZE" + struct.pack("<II", 1, len(lip_data)) + lip_data + xwm.read_bytes())
    xwm.unlink()
    return True


def cmd_build(a) -> None:
    cat = load_catalogue()
    formids = {k: int(v, 16) for k, v in json.loads(FORMIDS.read_text(encoding="utf-8"))["ids"].items()}
    folders = {k.lower(): k for k in cat["voiceTypes"]}
    esp = Path(a.esp)
    seq = esp.parent / "Seq" / (esp.stem + ".seq")  # the Creation Kit's Seq file: GB_Voices is Start Game Enabled
    if not seq.exists():
        sys.exit(f"voice_lines: {seq} is missing: run tools/build_plugin.py --out {esp}")
    if STAGE.exists():
        shutil.rmtree(STAGE)
    (STAGE / "Seq").mkdir(parents=True)
    shutil.copy2(seq, STAGE / "Seq" / seq.name)
    jobs, have = [], {}
    for l in cat["lines"]:
        edid = f"GB_VL{l['id']:04d}"
        if edid not in formids:
            sys.exit(f"voice_lines: {edid} has no FormID yet: run tools/build_plugin.py first")
        stem = f"{QUEST[:10]}_{TOPIC[:15]}_{formids[edid]:08X}_1"
        for t in l["types"]:
            if current(t.lower(), l):
                jobs.append((l, t, stem))
                have.setdefault(str(l["id"]), []).append(t)

    def stage(job) -> int:
        l, t, stem = job
        base = WAVS / t.lower() / f"{l['id']:04d}"
        wav, lip = base.with_suffix(".wav"), base.with_suffix(".lip")
        made = 0 if lip.exists() else int(make_lip(wav, l["say"], lip))
        folder = STAGE / "Sound" / "Voice" / PLUGIN / folders[t.lower()]
        folder.mkdir(parents=True, exist_ok=True)
        if a.loose or not pack_fuz(wav, lip, folder / f"{stem}.fuz"):
            shutil.copy2(wav, folder / f"{stem}.wav")
            if lip.exists():
                shutil.copy2(lip, folder / f"{stem}.lip")
        return made

    from concurrent.futures import ThreadPoolExecutor
    with ThreadPoolExecutor(8) as pool:
        lips = sum(pool.map(stage, jobs))
    out = STAGE / "SKSE" / "Plugins" / "Grudgeborn"
    out.mkdir(parents=True, exist_ok=True)
    (out / "voice_clips.json").write_text(json.dumps({
        "_comment": "Which voice types have a clip of each voiced line (data/voices.json ids); tools/voice_lines.py build.",
        "lines": have}, indent=1) + "\n", encoding="utf-8")
    print(f"staged {STAGE}: {len(have)} of {len(cat['lines'])} lines voiced, {len(jobs)} clips ({lips} .lip made)")


def main() -> None:
    global DATA, TOOLS, FFMPEG
    ap = argparse.ArgumentParser()
    ap.add_argument("--data", default=str(DATA), help="Skyrim's Data folder (Skyrim.esm: the voice types)")
    ap.add_argument("--tools", default=str(TOOLS), help="the Creation Kit's Tools folder (LipGen, Audio)")
    ap.add_argument("--ffmpeg", default=str(FFMPEG))
    sp = ap.add_subparsers(dest="cmd", required=True)
    sp.add_parser("lines")
    r = sp.add_parser("refs")
    r.add_argument("--from", dest="src", required=True)
    g = sp.add_parser("gen")
    g.add_argument("--types")
    g.add_argument("--ids")
    g.add_argument("--limit", type=int, default=0)
    g.add_argument("--force", action="store_true")
    g.add_argument("--seed", type=int, default=7)
    g.add_argument("--speed", type=float, default=1.0)
    g.add_argument("--workers", type=int, default=2, help="requests in flight (the GPU may be shared)")
    b = sp.add_parser("build")
    b.add_argument("--loose", action="store_true")
    b.add_argument("--esp", default=str(ROOT / "build" / "plugin" / PLUGIN), help="build_plugin.py's output")
    a = ap.parse_args()
    DATA, TOOLS, FFMPEG = Path(a.data), Path(a.tools), Path(a.ffmpeg)
    {"lines": cmd_lines, "refs": cmd_refs, "gen": cmd_gen, "build": cmd_build}[a.cmd](a)


if __name__ == "__main__":
    main()
