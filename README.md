# Grudgeborn

A-Life, nemesis system and death overhaul for Skyrim Anniversary Edition (1.6.1170).

Strangers you wrong remember you. Factions (the Legion, the Stormcloaks, the Thalmor, the Forsworn,
the Silver Hand, the Vigilants, the vampire covens, bandit gangs) have leaders, officers, coin,
supplies and ground. They feud, go to war, make truces and pick new leaders whether you watch or not,
and everything goes into a chronicle.

**Status: alpha (0.2.3.1-alpha).** Playable and in daily use, but young: expect rough edges, and keep a save from
before you install it. Bug reports are welcome; the log is `Documents\My Games\Skyrim Special Edition\SKSE\Grudgeborn.log`.

## Requirements

- Skyrim Anniversary Edition 1.6.1170, SKSE and Address Library. The installer also has a version for Skyrim SE
  1.5.97 (a second build, `-DGB_SKYRIM_SE=ON`); see `docs/README-1.5.97.txt`. For Skyrim 1.7 it
  installs the 1.6 build, which players have confirmed works.
- **Magelight UI 1.6.0 or later** (1.10.0+ tested) for Grudgeborn's HUD and menu pages. Optional: without it (or with
  `[UI] bUseMagelightUI=0` in `Grudgeborn.ini`) notices and title cards go to the game's notifications and the menu
  opens in the game's Book Menu.
- Optional, used when installed: Phantasm (faces and live 3D figures in the menu; needs Magelight's GPU renderer),
  Crowd Engine, Procedural Combat Scars, Next-Gen Decapitations and Dismembering Framework (a beheaded nemesis stays
  dead; one who lives without an arm or a leg comes back maimed).

## Install

Install with Mod Organizer 2 or Vortex: the installer asks which Skyrim you play. By hand: copy the contents of `Common`,
then those of the folder for your version, into `Skyrim Special Edition\Data`.

- **Main file**: `Grudgeborn.esp` (ESL-flagged, needs only Skyrim.esm, Dawnguard.esm and Dragonborn.esm), the SKSE
  plugin, its data and the Magelight UI pages.
- **Voice pack** (optional, separate download): spoken versions of Grudgeborn's lines. Install it after the main
  file. Without it every line still shows as text.

The menu opens with **U** (change it in the menu's Settings tab or `iMenuKey` in
`SKSE\Plugins\Grudgeborn\Grudgeborn.ini`, which holds every option).

**Existing saves:** loading a save made before Grudgeborn asks whether to adapt it (a world is built around your
character) or go back to the main menu. A new game works too.

**Uninstall:** remove the mod and load a save. Grudgeborn keeps its world in the SKSE co-save, so nothing is baked in,
but its people and quests leave the world with it. Keep a save from before you installed it if you want a clean return.

## Inspiration

The idea comes from **enRAGE – Living World and Nemesis System** for Red Dead Redemption 2 by
**nicklovin99** (Nexus Mods, RDR2 mod 10967). Grudgeborn contains **none of enRAGE's code or
files**: it is written from scratch from that mod's public feature description.

## Layout

| Path | What |
|---|---|
| `core/` | The simulation: people, grudges, outfits, wars, chronicle, save format. Knows nothing about Skyrim. |
| `core/include/gb/backend.h` | The seam: `Simulation` (game → sim) and `GameApi` (sim → game). |
| `core/src/rules.h` | Every tuning number in one place. |
| `plugin/` | The SKSE plugin: events, co-save, ticker, spawning. Talks only to `Simulation`. |
| `data/` | Outfits, camps, names, holds (JSON, comments allowed). Deployed to `Data/SKSE/Plugins/Grudgeborn/`. |
| `ui/Magelight/Grudgeborn/` | The HUD and menu pages (HTML/CSS). Deployed to `Data/Magelight/Grudgeborn/`. |
| `ui/Magelight/Grudgeborn/themes/` | The pages' looks, one folder each (`norden`, the default, after Norden UI; `edge`, `nordic`, `oathvein` and `veldun`, after Edge UI, Nordic UI Remade, Oathvein UI and Vel'dun UI, drawn anew with none of their files; `paper`, a leather-bound journal after Dear Diary, likewise; `dark`; `classic`); `themes.js` lists them. Picked in the menu's Settings tab or `[UI] sTheme`. |
| `ui/Magelight/Grudgeborn/fonts/` | The pages' fonts, bundled (the game's UI can't load web fonts): Pirata One, IM Fell English SC, EB Garamond, Fondamento, Jost, Federo, Lato, Noto Sans Runic, all SIL OFL 1.1, each licence beside it. |
| `tests/sim_test.cpp` | A headless run: genesis, a scripted player, the save round trip, invariants. |
| `docs/DESIGN.md` | The design, and what is done and still to do. |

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

`lib/commonlibsse-ng` is a clone of [CommonLibSSE-NG](https://github.com/alandtse/CommonLibSSE-NG) at commit
`f0ed2fb03274e3a0f0b9d63160820b53ae4b56a4` (branch `ng`), unmodified:

```powershell
git clone https://github.com/alandtse/CommonLibSSE-NG lib/commonlibsse-ng
git -C lib/commonlibsse-ng checkout f0ed2fb03274e3a0f0b9d63160820b53ae4b56a4
```

## Credits

- By **_Majora**. Licence: see below.
- **AI disclosure:** Grudgeborn's code, data and UI were written with Claude Code (Anthropic's Claude) under _Majora's
  direction and testing. The optional voice pack is AI voice cloning (below).
- Built on [SKSE](https://skse.silverlock.org/), Address Library for SKSE Plugins and
  [CommonLibSSE-NG](https://github.com/alandtse/CommonLibSSE-NG) (GPL-3.0-or-later); HUD and menu on Magelight UI by Severause.
- Fonts: Pirata One, IM Fell English SC, EB Garamond, Fondamento, Jost, Federo, Lato and Noto Sans Runic, all SIL Open
  Font License 1.1 (licences in `Magelight/Grudgeborn/fonts`).
- Six themes follow the look of well-known UI mods, drawn anew with none of their files: Norden UI, Edge UI (EugeneUI),
  NORDIC UI Remade (ChildofDragons), Oathvein UI, Vel'dun UI (Nithog) and Dear Diary (uranreactor). They are not made or endorsed by those authors.
- The deep note of a nemesis's entrance (`Sound/FX/Grudgeborn/GB_NemesisIntro.wav`) is the entrance sound of Boss Cinematic
  Intro by haggy1152, released under CC0 1.0; nothing else of that mod is used.
- Inspired by enRAGE by nicklovin99 (see Inspiration).

- Voices (optional voice pack, `tools/voice_lines.py`): built with [VoiceStudio](https://github.com/debpalash/VoiceStudio)
  (MIT) and its OmniVoice model (CC-BY-NC; Boson Higgs Audio 2 and Meta Llama 3 licence terms). The voices are clones
  of Skyrim's own voice types, as Mantella and CHIM do; Grudgeborn and the voice pack are free.

## Licence

Copyright (C) 2026 _Majora (Majora-beep).

Grudgeborn is free software: you can redistribute it and/or modify it under the terms of the GNU General Public License
as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version.
It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See [LICENSE.txt](LICENSE.txt) for the full text.

- The plugin links [CommonLibSSE-NG](https://github.com/alandtse/CommonLibSSE-NG), which is GPL-3.0-or-later, so
  Grudgeborn as distributed (DLL, plugin, data, pages) is GPL-3.0-or-later.
- Fork it, patch it, port it: keep the licence and offer your source.
- Two pictures are not covered: `ui/Magelight/Grudgeborn/db_hand.png`, the Dark Brotherhood's black handprint, and
  `ui/Magelight/Grudgeborn/scenes/wall.jpg`, a picture rendered from Alduin's Wall, are Bethesda Softworks' artwork from
  The Elder Scrolls V: Skyrim, used as Skyrim mods use the game's own art. The Wall's texture is from Cleaned Skyrim SE
  Textures (Nexus Mods 38775).
- Fonts: SIL Open Font License 1.1. Magelight UI and Phantasm API declarations: MIT (Severause). Combat Scars API
  header: MIT (nozarashi001).
