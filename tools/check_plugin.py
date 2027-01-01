"""Run xEdit's own "Check for Errors" (SSEDump -check) on the generated Grudgeborn.esp, without touching the modlist.

    python -I tools/check_plugin.py [--esp build/plugin/Grudgeborn.esp] [--dump]
        [--xedit "X:/Modlists/LoreRim/tools/SSE Edit (4.0.4)"] [--data "X:/Modlists/LoreRim/Stock Game/Data"]

SSEDump looks for masters next to the plugin, so the plugin and copies of its masters go into a scratch folder under
%TEMP% (the masters are copied once and reused); SSEDump itself is copied there too, so nothing is written on X:.
--dump prints xEdit's decoded dump of every record instead (to read what xEdit makes of them). Exit code 1 on errors.
"""
import argparse
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def masters_of(esp):
    data = esp.read_bytes()
    size = struct.unpack_from("<I", data, 4)[0]
    pos, end, out = 24, 24 + size, []
    while pos < end:
        tag, n = data[pos:pos + 4], struct.unpack_from("<H", data, pos + 4)[0]
        if tag == b"MAST":
            out.append(data[pos + 6:pos + 6 + n].rstrip(b"\0").decode("cp1252"))
        pos += 6 + n
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--esp", default=str(ROOT / "build" / "plugin" / "Grudgeborn.esp"))
    ap.add_argument("--xedit", default="X:/Modlists/LoreRim/tools/SSE Edit (4.0.4)")
    ap.add_argument("--data", default="X:/Modlists/LoreRim/Stock Game/Data")
    ap.add_argument("--dump", action="store_true")
    args = ap.parse_args()
    esp = Path(args.esp)
    work = Path(tempfile.gettempdir()) / "grudgeborn_xedit_check"
    work.mkdir(exist_ok=True)
    dump_exe = work / "SSEDump64.exe"
    if not dump_exe.exists():
        shutil.copy2(Path(args.xedit) / "SSEDump64.exe", dump_exe)
    want = masters_of(esp)
    for m in want:  # grows: a master's own masters are needed too (Dawnguard.esm asks for Update.esm)
        want += [x for x in masters_of(Path(args.data) / m) if x not in want]
        dst = work / m
        src = Path(args.data) / m
        if not dst.exists() or dst.stat().st_size != src.stat().st_size:
            print(f"copying {m} to {work} (once)")
            shutil.copy2(src, dst)
    target = work / esp.name
    shutil.copy2(esp, target)
    cmd = [str(dump_exe), "-q"] + ([] if args.dump else ["-check"]) + [str(target)]
    res = subprocess.run(cmd, capture_output=True, text=True, errors="replace", cwd=work)
    # Its log goes to stderr. A check that never began must not pass for a clean one.
    log = res.stderr.splitlines()
    if res.returncode or any("Unexpected Error" in l for l in log) or not any("Starting Dump" in l for l in log + res.stdout.splitlines()):
        print("\n".join((log + res.stdout.splitlines())[-15:]))
        print(f"SSEDump stopped before it was through: {esp.name} is NOT checked")
        return 2
    lines = res.stdout.splitlines()
    start = next((i for i, l in enumerate(lines) if "Starting Dump" in l), -1)
    body = [l for l in lines[start + 1:] if not l.startswith("<")] if args.dump else \
           [l for l in lines[start + 1:] if not l.startswith("<") or "Error" in l]
    print("\n".join(body))
    errors = [l for l in body if "Error" in l]
    if args.dump:
        return 0
    print(f"SSEDump -check: {'errors above' if errors else 'no errors'} ({esp.name}, masters {masters_of(esp)})")
    return 1 if errors or res.returncode else 0


if __name__ == "__main__":
    sys.exit(main())
