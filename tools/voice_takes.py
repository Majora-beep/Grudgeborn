"""Several takes of every voiced line from emotional references, and the strongest one kept.

    python tools/voice_takes.py gen  --refs <folder of tools/emotion_refs.py> --takes <folder> --backend <VoiceStudio folder> --storage <its data folder>
    python tools/voice_takes.py pick --refs ... --takes ... --out <wav folder> [--rally <wav folder>]

gen makes one take of every clip, then a second, then a third, so a stopped run still covers everyone; run it again to go
on. It runs VoiceStudio's engine in batches (tools/voice_batch.py) and stops it while Skyrim runs (the game needs the graphics card). pick measures each take
(voiced pitch, how much of the voice lies above 1 kHz, how clean the voiced sound is) against the vanilla recording it was
cloned from: raised is good, harsher or rougher than the actor himself is the machine, not anger (user, 2026-12-24: "very
modulated/robot like"). It drops takes far off the line's usual length (stumbles, repeats) and writes the best at vanilla
loudness, with the .txt that voice_lines.py build expects. The rally
lines were made from angry references already: --rally copies them.
"""
import argparse
import json
import os
import shutil
import statistics
import subprocess
import sys
import time
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import voice_lines as V  # noqa: E402

SEEDS = (7, 21, 42, 63)
EMOTIONS = V.ROOT / "data" / "voice_emotions.json"


def clips() -> list[tuple[str, int, str, str]]:
    """(voice type, line id, words, emotion) of every line but the rally ones, most common voice types first."""
    fear = set(json.loads(EMOTIONS.read_text(encoding="utf-8"))["fear"])
    # Last words are never spoken in game (the dead can't Say): no takes of them. Remarks in passing are calm.
    lines = [l for l in V.load_catalogue()["lines"] if l["cat"] not in ("taunt.rally", "taunt.lastWords")]
    return [(vt, l["id"], l["say"], "fear" if l["id"] in fear else "calm" if l["cat"] in ("greet.title", "hear.title") else "anger")
            for vt in V.VOICE_TYPES for l in lines if vt in {t.lower() for t in l["types"]}]


def skyrim_runs() -> bool:
    res = subprocess.run(["tasklist", "/FI", "IMAGENAME eq SkyrimSE.exe", "/NH"], capture_output=True, text=True)
    return "skyrimse.exe" in res.stdout.lower()


def others() -> str:
    """Another program that works the graphics card: never two at once (the 2026-12-23 crash came with two)."""
    res = subprocess.run(["tasklist", "/NH", "/FO", "CSV"], capture_output=True, text=True, errors="replace").stdout.lower()
    if not res.strip():
        sys.exit("cannot tell what is running: stopped")
    return next((n for n in ("blender.exe", "longshot.exe") if f'"{n}"' in res), "")


class Worker:
    """tools/voice_batch.py in VoiceStudio's Python."""
    def __init__(self, src: Path, storage: Path, log: Path):
        self.src, self.log, self.proc = src, log, None
        self.env = {**os.environ, "OMNIVOICE_DATA_DIR": str(storage / "data"), "OMNIVOICE_CACHE_DIR": str(storage / "models"),
                    "TEMP": str(storage / "tmp"), "TMP": str(storage / "tmp"), "PYTHONIOENCODING": "utf-8",
                    # what VoiceStudio's main.py sets from its cache folder; offline: the models are there, never download
                    "HF_HOME": str(storage / "models"), "HF_HUB_CACHE": str(storage / "models"), "TORCH_HOME": str(storage / "models"),
                    "HF_HUB_OFFLINE": "1"}

    def ask(self, job: dict) -> str:
        if not self.proc or self.proc.poll() is not None:
            self.proc = subprocess.Popen([str(self.src / ".venv/Scripts/python.exe"), str(Path(__file__).with_name("voice_batch.py"))],
                                         cwd=self.src / "backend", env=self.env, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                         stderr=self.log.open("ab"), text=True, encoding="utf-8")
            said = self.proc.stdout.readline().strip()
            if said != "ready":
                self.stop()
                raise RuntimeError(f"the voice engine did not start ({said}): see {self.log}")
        self.proc.stdin.write(json.dumps(job) + "\n")
        self.proc.stdin.flush()
        return self.proc.stdout.readline().strip() or "bad the engine stopped"

    def stop(self) -> None:
        if self.proc and self.proc.poll() is None:
            self.proc.stdin.close()  # it ends by itself after the batch in hand
            try:
                self.proc.wait(30)
            except subprocess.TimeoutExpired:
                self.proc.kill()
        self.proc = None


def card() -> tuple[int, int]:
    """The graphics card's temperature, and how many errors its driver has logged in the last day."""
    hot = subprocess.run(["nvidia-smi", "--query-gpu=temperature.gpu", "--format=csv,noheader,nounits"], capture_output=True, text=True)
    query = "*[System[Provider[@Name='nvlddmkm'] and TimeCreated[timediff(@SystemTime) <= 86400000]]]"
    log = subprocess.run(["wevtutil", "qe", "System", f"/q:{query}", "/f:text", "/rd:true"], capture_output=True, text=True, errors="replace")
    if hot.returncode or log.returncode:
        sys.exit("the graphics card does not answer: stopped")
    return round(float(hot.stdout.split()[0])), log.stdout.count("Event[")


def cmd_gen(a) -> None:
    refs, takes = Path(a.refs), Path(a.takes)
    batches, total = [], 0
    only = {(v, int(i)) for v, _, ids in (x.partition(":") for x in a.only.split()) for i in ids.split(",")}
    for seed in SEEDS[:a.seeds]:
        groups = {}
        for vt, i, say, emotion in clips():
            if only and not {(vt, i), ("all", i)} & only:
                continue
            out = takes / vt / f"{i:04d}_{seed}.wav"
            if not out.exists():
                groups.setdefault((vt, emotion), []).append((say, str(out)))
        for (vt, emotion), items in groups.items():
            (takes / vt).mkdir(parents=True, exist_ok=True)
            items.sort(key=lambda x: len(x[0]))  # like lengths together: a batch runs at its longest line's length
            ref = refs / emotion / f"{vt}.wav"
            total += len(items)
            batches += [{"ref": str(ref), "ref_text": ref.with_suffix(".txt").read_text(encoding="utf-8"), "seed": seed, "steps": a.steps,
                         "items": items[k:k + a.batch]} for k in range(0, len(items), a.batch)]
    if a.limit:
        batches = batches[:a.limit]
    print(f"{total} takes to make, {len(batches)} batches", flush=True)
    vs = Worker(Path(a.backend), Path(a.storage), takes.parent / "voice_batch.log")
    done, failed, t0 = 0, 0, time.time()
    halt = takes.parent / "stop"  # make this file to end the run after the batch in hand
    halt.unlink(missing_ok=True)
    errors = card()[1]  # 2026-12-23: a run at full load ended in a driver failure and a blue screen, so: rests, and stop at any error
    try:
        for k, job in enumerate(batches):
            if halt.exists():  # never kill a run: the driver logs an error when its work is cut off (2026-12-24)
                halt.unlink()
                print("stopped: asked to", flush=True)
                break
            if skyrim_runs():
                print("paused: Skyrim is running", flush=True)
                vs.stop()
                while skyrim_runs():
                    time.sleep(15)
                print("going on", flush=True)
            if other := others():  # the model stays loaded but does nothing; 20 s of quiet first, for renders made in a row
                print(f"waiting: {other} is running", flush=True)
                quiet = 0
                while quiet < 20 and not skyrim_runs():
                    time.sleep(4)
                    quiet = 0 if others() else quiet + 4
                print("going on", flush=True)
                if skyrim_runs():
                    vs.stop()
                    while skyrim_runs():
                        time.sleep(15)
            if k % 5 == 0:
                hot, now = card()
                if now > errors:
                    sys.exit("the graphics driver logged an error: stopped")
                errors = now  # old ones leave the day's window
                while hot > a.hottest:
                    time.sleep(10)
                    hot = card()[0]
            began = time.time()
            said = vs.ask(job)
            time.sleep(min(20, (time.time() - began) * a.rest))
            if not said.startswith("ok"):
                if card()[1] > errors:
                    sys.exit(f"the graphics driver logged an error: stopped ({said})")
                print(f"  ! {said}; again", flush=True)
                vs.stop()
                said = vs.ask(job)
            if said.startswith("ok"):
                done += len(job["items"])
            else:
                failed += 1
                print(f"  ! given up: {job['items'][0][1]} and {len(job['items']) - 1} more: {said}", flush=True)
                if failed > 5:
                    sys.exit("too many failures: stopped")
            if k % 20 == 0:
                print(f"{done} of {total} in {(time.time() - t0) / 60:.1f} min", flush=True)
    finally:
        vs.stop()
    print(f"{done} takes made, {failed} batches failed, {(time.time() - t0) / 60:.0f} min")


def measure(path: Path) -> tuple[float, float, float, float] | None:
    """(seconds, dB above 1 kHz against below, voiced pitch in semitones, voiced sound over noise in dB); None: silence."""
    import numpy as np
    import soundfile as sf
    x, sr = sf.read(path)
    x = x if x.ndim == 1 else x[:, 0]
    x = x / max(1e-6, abs(x).max())
    n = int(0.04 * sr)
    if len(x) < n:
        return None
    win, freq = np.hanning(n), np.fft.rfftfreq(2 * n, 1 / sr)
    s = np.lib.stride_tricks.sliding_window_view(x, n)[::n // 2]
    s = s[(s * s).mean(1) > 0.0025]
    if not len(s):
        return None
    p = abs(np.fft.rfft((s - s.mean(1, keepdims=True)) * win, 2 * n, axis=1)) ** 2
    bright = 10 * np.log10(p[:, (freq > 1000) & (freq < 5000)].sum() / p[:, (freq > 70) & (freq < 1000)].sum())
    ac, own = np.fft.irfft(p, axis=1)[:, :n], np.fft.irfft(abs(np.fft.rfft(win, 2 * n)) ** 2)[:n]
    ac = ac / ac[:, :1] / (own / own[0] + 1e-9)
    lo, hi = int(sr / 500), int(sr / 75)
    top = ac[:, lo:hi].max(1).clip(1e-4, 0.9999)
    voiced = top > 0.5
    pitch = float(np.median(12 * np.log2(sr / (lo + ac[:, lo:hi].argmax(1)[voiced]) / 100))) if voiced.any() else 0.0
    return len(x) / sr, float(bright), pitch, float(np.median(10 * np.log10(top / (1 - top))))


def score(take, ref) -> float:
    """How well a take carries the feeling, less what its own actor's recording says is not him."""
    over, rough = take[1] - ref[1] - 1, ref[3] - take[3] - 1
    up = take[2] - ref[2]  # semitones; much past his own raised voice it is squeaking
    return min(up, 3) / 3 - max(up - 5, 0) * 0.4 + min(over, 0) * 0.5 - max(over, 0) - max(rough, 0) * 0.7


def cmd_pick(a) -> None:
    refs, takes, out = Path(a.refs), Path(a.takes), Path(a.out)
    fear = {i for _, i, _, e in clips() if e == "fear"}
    todo = clips()
    paths = [p for vt, i, *_ in todo for p in sorted((takes / vt).glob(f"{i:04d}_*.wav"))]
    with ProcessPoolExecutor(6) as ex:
        found = dict(zip(paths, ex.map(measure, paths, chunksize=64)))
    # A voice's pace: seconds per letter over all its takes. A take far off it stumbled, repeated itself or was cut.
    pace = {}
    for vt, i, say, emotion in todo:
        pace.setdefault((vt, emotion), []).extend(found[p][0] / (len(say) + 8) for p in (takes / vt).glob(f"{i:04d}_*.wav") if found[p])
    pace = {k: statistics.median(v) for k, v in pace.items() if v}
    own = {k: measure(refs / k[1] / f"{k[0]}.wav") for k in pace}
    lufs = {k: V.loudness(refs / k[1] / f"{k[0]}.wav") for k in pace}
    odd, missing, jobs = [], [], []
    for vt, i, say, emotion in todo:
        mine = [p for p in sorted((takes / vt).glob(f"{i:04d}_*.wav")) if found[p]]
        if not mine:
            missing.append(f"{vt}/{i:04d}")
            continue
        off = lambda p: found[p][0] / (len(say) + 8) / pace[(vt, emotion)]  # noqa: B023, E731
        good = [p for p in mine if 0.55 < off(p) < 1.7]
        if not good:
            odd.append(f"{vt}/{i:04d} ({', '.join(f'{off(p):.2f}' for p in mine)}) {say}")
        jobs.append((max(good, key=lambda p: score(found[p], own[(vt, emotion)])) if good else min(mine, key=lambda p: abs(off(p) - 1)), vt, i, say, lufs[(vt, emotion)]))

    def write(j) -> None:
        src, vt, i, say, level = j
        base = out / vt / f"{i:04d}"
        base.parent.mkdir(parents=True, exist_ok=True)
        V.finish(src.read_bytes(), base.with_suffix(".wav"), level)
        base.with_suffix(".lip").unlink(missing_ok=True)
        base.with_suffix(".txt").write_text(say, encoding="utf-8")

    with ThreadPoolExecutor(8) as pool:
        list(pool.map(write, jobs))
    rally = 0
    if a.rally:
        for l in V.load_catalogue()["lines"]:
            for vt in {t.lower() for t in l["types"]} if l["cat"] == "taunt.rally" else ():
                for f in (Path(a.rally) / vt).glob(f"{l['id']:04d}.*"):
                    shutil.copy2(f, out / vt / f.name)
                    rally += f.suffix == ".wav"
    emotion_of = {(vt, i): e for vt, i, _, e in clips()}
    far = sum(found[j[0]][1] > own[(j[1], emotion_of[(j[1], j[2])])][1] + 4 for j in jobs)
    print(f"{far} clips more than 4 dB harsher than their actor")
    print(f"{len(jobs)} clips picked, {rally} rally clips copied, {len(missing)} missing, {len(odd)} with only odd takes")
    for o in missing[:20] + odd:
        print("  !", o)


def main() -> None:
    ap = argparse.ArgumentParser()
    sp = ap.add_subparsers(dest="cmd", required=True)
    for name in ("gen", "pick"):
        p = sp.add_parser(name)
        p.add_argument("--refs", required=True)
        p.add_argument("--takes", required=True)
        if name == "gen":
            p.add_argument("--backend", required=True)
            p.add_argument("--storage", required=True)
            p.add_argument("--batch", type=int, default=8)
            p.add_argument("--rest", type=float, default=0.6, help="idle time after a batch, as a share of its time")
            p.add_argument("--hottest", type=int, default=72, help="wait while the card is hotter (C)")
            p.add_argument("--steps", type=int, default=32, help="the engine's full quality; its own default for batches is 16, the fast one (it sounded robotic)")
            p.add_argument("--limit", type=int, default=0, help="batches (a trial)")
            p.add_argument("--seeds", type=int, default=len(SEEDS), help="takes of each line")
            p.add_argument("--only", default="", help="a trial of a few lines: maleorc:157,215 all:133")
        else:
            p.add_argument("--out", required=True)
            p.add_argument("--rally")
    a = ap.parse_args()
    (cmd_gen if a.cmd == "gen" else cmd_pick)(a)


if __name__ == "__main__":
    main()
