"""Report the death-alternative mods in each MO2 profile, so DefeatMode can be chosen knowingly. Read-only.

    python tools/death_mods.py "X:/Modlists/LoreRim"

Reads every profile's modlist.txt (enabled = "+") and plugins.txt (enabled = "*"). Changes nothing: Grudgeborn
never edits LoreRim's load order.
"""
import os
import sys

# mod folder or plugin -> what it is and how Grudgeborn treats it
KNOWN = {
    "Respawn - Soulslike Edition": "player essential + OnEnterBleedout respawn (waits fRespawndelays, LoreRim 10 s). "
                                   "DefeatMode 1 mutes it, 2 shares deaths with it",
    "Save our Souls - Death Alternative": "LoreRim's patch of Respawn (Defeated not Dead); goes with Respawn",
    "Trick Death": "player Game Over (TrickDeath.dll); Grudgeborn stays out when it is loaded",
    "OoTBridge Trick Death": "the OoT bridge's Trick Death compat; Grudgeborn stays out",
    "Requiem - ST - Essential Stay Down": "GMSTs: essential actors stay down longer; harmless, helps",
    "Requiem - ST - Knockdown": "knockdown effects; not a death alternative",
}
PLUGINS = ["Respawn - Death Overhaul.esp", "Respawn - Death Overhaul (Defeated not Dead) - Lorerim.esp", "EssentialStayDown.esp",
           "Requiem_knockdown_patch.esp"]
HINTS = ("death", "respawn", "defeat", "bleedout", "surrender", "captiv")


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else "X:/Modlists/LoreRim"
    profiles = os.path.join(root, "profiles")
    for name in sorted(os.listdir(profiles)):
        folder = os.path.join(profiles, name)
        mods = os.path.join(folder, "modlist.txt")
        if not os.path.isfile(mods):
            continue
        print(f"== {name}")
        with open(mods, encoding="utf-8", errors="replace") as f:
            for line in f:
                line = line.strip()
                if not line or line[0] not in "+-":
                    continue
                mod = line[1:]
                if mod in KNOWN:
                    print(f"  {'ON ' if line[0] == '+' else 'off'}  {mod}: {KNOWN[mod]}")
                elif line[0] == "+" and any(h in mod.lower() for h in HINTS) and "_separator" not in mod:
                    print(f"  ON   {mod}  (name only - check by hand)")
        plugins = os.path.join(folder, "plugins.txt")
        if os.path.isfile(plugins):
            with open(plugins, encoding="utf-8", errors="replace") as f:
                active = {l.strip()[1:] for l in f if l.startswith("*")}
            for p in PLUGINS:
                print(f"  plugin {p}: {'active' if p in active else 'not active'}")


if __name__ == "__main__":
    main()
