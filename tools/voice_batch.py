"""Makes takes of voiced lines with VoiceStudio's own engine in batches; started by tools/voice_takes.py gen, inside
VoiceStudio's Python (its backend folder is the working directory). Reads jobs from stdin, one JSON line per batch:
{"ref": wav, "ref_text": words, "seed": 7, "steps": 32, "items": [[words, out wav], ...]}, and answers each with "ok <n>" or "bad <why>".
Every take gets VoiceStudio's AI watermark, as its API does.
"""
import json
import os
import sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.getcwd())
answers = os.fdopen(os.dup(1), "w", encoding="utf-8", buffering=1)
os.dup2(2, 1)  # the engine prints to stdout: that goes to the log

import soundfile as sf  # noqa: E402
import torch  # noqa: E402
from services.tts_backend import OmniVoiceBackend  # noqa: E402
from services.watermark import _check_available, embed_watermark  # noqa: E402

if not _check_available():
    answers.write("bad no watermark\n")
    sys.exit(1)
torch.cuda.set_per_process_memory_fraction(0.65)  # the desktop and other programs need the rest of the card
engine = OmniVoiceBackend()
pool, saving = ThreadPoolExecutor(2), []  # the watermark is processor work: done while the next batch is on the card


def save(wave, out: str) -> None:
    marked = embed_watermark(wave, 24000, force=True)
    with open(out + ".part", "wb") as f:
        sf.write(f, marked.reshape(-1).clamp(-1, 1).numpy(), 24000, subtype="PCM_16", format="WAV")
        f.flush()
        os.fsync(f.fileno())  # whole on the disk before it gets its name, should the computer go down
    os.replace(out + ".part", out)


answers.write("ready\n")
for line in sys.stdin:
    try:
        job = json.loads(line)
        torch.manual_seed(job["seed"])
        n = len(job["items"])
        with torch.inference_mode():
            takes = engine.generate_batch([t for t, _ in job["items"]], ref_audio=[job["ref"]] * n, ref_text=[job["ref_text"]] * n,
                                          language=["English"] * n, duration=None, speed=1.0, num_step=job.get("steps", 32))
        for f in saving:  # the batch before: written (or its error raised) before this one counts
            f.result()
        saving = [pool.submit(save, torch.as_tensor(w).detach().float().cpu().reshape(1, -1), out)
                  for (_, out), w in zip(job["items"], takes, strict=True)]
        del takes
        torch.cuda.empty_cache()  # every length of line leaves its own blocks behind: the card filled up over a run
        answers.write(f"ok {n}\n")
    except Exception as ex:  # noqa: BLE001
        saving = []
        answers.write(f"bad {type(ex).__name__}: {str(ex)[:200]}\n".replace("\n", " ") + "\n")
pool.shutdown()
