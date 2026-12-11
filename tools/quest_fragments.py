"""Which script fragment each quest stage runs, and what that fragment calls. Read-only.

    python -I tools/quest_fragments.py <Master.esm> <Scripts.bsa> <QuestEditorID> [...]

For stages with no journal text (the thanes, the wedding), the fragment says what the stage does: Favor253's stage 25
runs Fragment_12, which calls GetOutofJailCard and gives the housecarl and reward, so stage 25 is "named Thane". The
stage -> fragment map comes from the quest's VMAD; the calls are a rough scan of the compiled .pex (identifiers that
appear inside each fragment function), enough to tell fragments apart, not a decompiler. Skyrim.esm's scripts are in
"Skyrim - Misc.bsa" (uncompressed); a DLC's are in its own BSA.
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from list_quest_stages import quests  # noqa: E402
from resolve_forms import bsa_strings  # noqa: E402


def stage_fragments(vmad):
    """[(stage, script, fragment)] from a QUST VMAD's fragment section (found by the fragment names)."""
    out, p = [], 0
    while True:
        p = vmad.find(b"Fragment_", p)
        if p < 0:
            return out
        ln = struct.unpack_from("<H", vmad, p - 2)[0]
        frag = vmad[p:p + ln].decode("cp1252", "replace")
        q = p - 2
        for n in range(1, 160):  # the script name: a length-prefixed string ending right before
            s0 = q - n - 2
            if s0 >= 9 and struct.unpack_from("<H", vmad, s0)[0] == n:
                script = vmad[q - n:q].decode("cp1252", "replace")
                if script.replace("_", "").isalnum():
                    stage = struct.unpack_from("<H", vmad, s0 - 9)[0]
                    out.append((stage, script, frag))
                    break
        p += ln


def pex_calls(blob):
    """{fragment function: sorted identifiers it uses} from a compiled script."""
    pos = 4 + 1 + 1 + 2 + 8
    for _ in range(3):  # source, user, machine
        pos += 2 + struct.unpack_from(">H", blob, pos)[0]
    count = struct.unpack_from(">H", blob, pos)[0]
    pos += 2
    strs = []
    for _ in range(count):
        n = struct.unpack_from(">H", blob, pos)[0]
        strs.append(blob[pos + 2:pos + 2 + n].decode("cp1252", "replace"))
        pos += 2 + n
    none = strs.index("None") if "None" in strs else -1
    starts = []
    for i, s in enumerate(strs):
        if s.startswith("Fragment_"):
            at = blob.find(struct.pack(">HH", i, none), pos)
            if at >= 0:
                starts.append((at, s))
    starts.sort()
    out = {}
    for k, (at, s) in enumerate(starts):
        seg = blob[at:starts[k + 1][0] if k + 1 < len(starts) else len(blob)]
        out[s] = sorted({strs[j] for j in range(len(strs)) if strs[j][:1].isalpha() and not strs[j].startswith(("Fragment_", "::"))
                         and (b"\x01" + struct.pack(">H", j)) in seg})
    return out


def main():
    esm, bsa, wanted = sys.argv[1], sys.argv[2], set(sys.argv[3:])
    for formid, edid, subs in quests(esm, wanted):
        vmad = next((d for t, d in subs if t == b"VMAD"), b"")
        frags = stage_fragments(vmad)
        print(f"== {edid} {formid:08X}")
        if not frags:
            print("  no stage fragments")
            continue
        script = frags[0][1]
        blobs = bsa_strings(bsa, {script.lower() + ".pex"})
        calls = pex_calls(blobs[script.lower() + ".pex"]) if blobs else {}
        for stage, _, frag in sorted(frags):
            print(f"  stage {stage:>5}: {frag}: {', '.join(c for c in calls.get(frag, []) if c != script) or '(script not found)'}")


if __name__ == "__main__":
    main()
