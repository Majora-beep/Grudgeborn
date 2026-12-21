# Grudgeborn 0.1.0-alpha on Nexus Mods: upload sheet

Game: **Skyrim Special Edition** (nexusmods.com/skyrimspecialedition). Upload a mod, then fill in the form with the
values below.

## Mod details

| Field | Value |
|---|---|
| Mod name | Grudgeborn - A-Life and Nemesis System |
| Version | 0.1.0-alpha |
| Author | _Majora |
| Category | Gameplay (alternatives: Overhauls, Immersion) |
| Language | English |
| Adult content | No |
| Brief overview (summary) | See below |
| Description | Paste `description.bbcode` (same folder) into the BBCode / source view of the editor |

Brief overview (289 characters):

> ALPHA. A-Life, nemesis system and death overhaul. Skyrim's factions become living organisations with named leaders,
> coin and ground that feud, wage war and roam the real roads whether you watch or not. Wrong a stranger and he
> remembers, scars and all, and may come for you as your nemesis.

## AI disclosure (mandatory since 3 Nov 2026)

- Pick: **AI-generated** (the code and the voice pack are both made with AI), not "AI-assisted".
- Public explanation (paste):

> Grudgeborn's code, data and UI were written with Claude Code (Anthropic's Claude) under the author's direction and
> testing. The optional voice pack is AI voice cloning: every line is recorded with VoiceStudio's OmniVoice model in
> the voice of one of Skyrim's own voice types, from short references of that voice type's vanilla lines. The
> screenshots are the mod's own menu pages, not generated images.

Nexus may remove AI voice content on a credible complaint from a voice actor. That's why the voices are a separate
file: a complaint would hit that file, not the main mod.

## Requirements (the form's requirements section)

| Mod | Where | Note |
|---|---|---|
| SKSE | off-site: https://skse.silverlock.org/ | "AE build" |
| Address Library for SKSE Plugins | Nexus SSE mod 32444 | required |
| Magelight UI | Nexus SSE mod 193303 | "Recommended: HUD, title cards and menu" |
| Phantasm | search by name | "Optional: portraits and 3D figures in the menu" |
| Crowd Engine | search by name | "Optional: bigger war battles" |
| Procedural Combat Scars | search by name | "Optional: injuries as real wounds" |

Credit nicklovin99's enRAGE (RDR2) as inspiration in the description only, not as a requirement.

## Permissions

- Credits: the Credits section of the description.
- Upload, modification, conversion, asset use: **yes** (MIT, keep the licence).
- Asset use in mods/files that are being sold: **no** (the voice pack's model is CC-BY-NC).
- Donation Points: **opt out** for now. The voice model's licence is non-commercial, and Nexus Donation Points
  pay out money.
- AI training / AI use permissions, if the form offers them: your call (the defaults are "Ask me").

## Files

| File | Category | Name | Version | Description |
|---|---|---|---|---|
| `Z:\Grudgeborn\dist\Grudgeborn-0.1.0-alpha.zip` (4.2 MB) | Main files | Grudgeborn | 0.1.0-alpha | The mod: Grudgeborn.esp (ESL), the SKSE plugin for Skyrim AE 1.6.1170, its data and the Magelight UI pages. |
| `Z:\Grudgeborn\dist\Grudgeborn-Voices-0.1.0-alpha.zip` (258 MB) | Optional files | Grudgeborn Voices | 0.1.0-alpha | Optional voice pack: 261 lines in 38 voice types (9,562 lip-synced clips). Install after the main file. AI voice clones. |

Changelog entry for 0.1.0-alpha: "First public alpha."

## Images

All in `Z:\Grudgeborn\dist\nexus\images`:

- **Main image:** `box_leather_blood_wide.png` (1920×1080), the black leather cover with the blood splatter.
- `box_leather_blood.png` (1200×1600), the same cover upright, as the first gallery image.
- `01_hierarchy.png` to `10_settings.png`, the mod's own menu pages rendered outside the game (1920×1080).

Covers are made by `tools/box_art.py` (`--looks leather_blood`, `--size 1920x1080` for the wide one). In-game
screenshots (a nemesis's title card, a dragon on the road, a downed man begging) would help once you have some.

## Before pressing Publish

- Nexus pages can be saved unpublished (hidden) first: check the page and the downloads, then publish.
- Install both zips in a clean MO2 profile once (Address Library, SKSE, Magelight UI only) and load a save.
