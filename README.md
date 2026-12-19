# Grudgeborn (working name)

A living-world and nemesis system for Skyrim (AE 1.6.1170, built against the LoreRim setup).

Strangers you wrong remember you. Factions (the Legion, the Stormcloaks, the Thalmor, the Forsworn,
the Silver Hand, the Vigilants, the vampire covens, bandit gangs) have leaders, officers, coin,
supplies and ground. They feud, go to war, make truces and pick new leaders whether you watch or not,
and everything goes into a chronicle.

**Status: framework.** Private, personal build. Not for release.

## Inspiration and permission

The idea comes from **enRAGE – Living World and Nemesis System** for Red Dead Redemption 2 by
**nicklovin99** (Nexus Mods, RDR2 mod 10967). This repository contains **none of enRAGE's code or
files**. It is written from scratch from the mod's public feature description. Its author has been
asked for permission to use the source. Until he answers, nothing from enRAGE goes in here, and the
build is not shared. See [docs/ADOPTING_ENRAGE.md](docs/ADOPTING_ENRAGE.md) for how his source can
slot in if he agrees.

## Layout

| Path | What |
|---|---|
| `core/` | The simulation: people, grudges, outfits, wars, chronicle, save format. Knows nothing about Skyrim. |
| `core/include/gb/backend.h` | The seam: `Simulation` (game → sim) and `GameApi` (sim → game). |
| `core/src/rules.h` | Every tuning number in one place. |
| `plugin/` | The SKSE plugin: events, co-save, ticker, spawning. Talks only to `Simulation`. |
| `data/` | Outfits, camps, names, holds (JSON, comments allowed). Deployed to `Data/SKSE/Plugins/Grudgeborn/`. |
| `ui/Magelight/Grudgeborn/` | The HUD and menu pages (HTML/CSS). Deployed to `Data/Magelight/Grudgeborn/`. |
| `ui/Magelight/Grudgeborn/themes/` | The pages' looks, one folder each (`norden`, the default, after Norden UI; `dark`; `classic`); `themes.js` lists them. Picked in the menu's Settings tab or `[UI] sTheme`. |
| `ui/Magelight/Grudgeborn/fonts/` | The pages' fonts, bundled (the game's UI can't load web fonts): Pirata One, IM Fell English SC, EB Garamond, Noto Sans Runic, all SIL OFL 1.1, each licence beside it. |
| `tests/sim_test.cpp` | A headless run: genesis, a scripted player, the save round trip, invariants. |
| `docs/DESIGN.md` | The design, and what is done and still to do. |

## Requirements

- SKSE and Address Library for Skyrim AE 1.6.1170.
- **Magelight UI 1.6.0 or later** (1.10.0+ tested) for Grudgeborn's HUD and menu pages. Optional: without it (or with
  `[UI] bUseMagelightUI=0` in `Grudgeborn.ini`) notices and title cards go to the game's notifications and the menu
  opens in the game's Book Menu.
- Phantasm (optional) for faces and the live 3D figures in the menu; they need Magelight's GPU renderer.

## Build

```powershell
.\build.ps1          # plugin DLL + sim_test (CommonLibSSE-NG, Visual Studio 18)
.\build.ps1 -Core    # only the headless core and sim_test
.\build\Release\sim_test.exe data 40
.\build\Release\sim_test.exe data 40 quick              # only sections 1 to 3f
.\build\Release\sim_test.exe data 40 only wipeout,hunts # of the named sections only these (the rest always run)
```

Section names are the `want("...")` tags in `tests/sim_test.cpp`. Several `only` runs side by side cover the whole test
in a fraction of the time one full run takes.

`lib/commonlibsse-ng` is a local clone of CommonLibSSE-NG (same commit as the OoT bridge uses).

## Credits

- Voices (optional voice pack, `tools/voice_lines.py`): built with [VoiceStudio](https://github.com/debpalash/VoiceStudio)
  (MIT) and its OmniVoice model (CC-BY-NC; Boson Higgs Audio 2 and Meta Llama 3 licence terms). The voices are clones
  of Skyrim's own voice types, as Mantella and CHIM do; Grudgeborn and the voice pack are free.
