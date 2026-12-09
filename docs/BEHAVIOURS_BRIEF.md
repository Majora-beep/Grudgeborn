# Brief: Night crimes: warlocks, necromancers, Falmer, cannibals, thieves, assassins, Justiciars (branch faction-night-crimes)

Written by the coordinating session for the session that builds this. Delete this file when the work is done (its
content belongs in DESIGN.md then).

The user asked for unique behaviours for each faction, "like i did the vampires" (vampire feeding, night patrols,
sneaking into homes with invisibility: built on the `vampire-hunger` branch). The coordinating session proposed a list
split into three sessions; the user said to start them. Worktree `Z:\Grudgeborn-nightcrimes`, branch `faction-night-crimes` (cut from main
dabd250); `lib` is a junction to `Z:\Grudgeborn\lib`. Read `docs/DESIGN.md` first.

## Your behaviours

- **Necromancers:** bodies go missing from the Halls of the Dead and fresh battlefields; graves robbed at night. A
  nemesis the player killed can come back as someone's raised thrall (keeps his name and grudge).
- **The Caller's warlocks** (Fellglow Keep, outfit `warlocks`): kidnap vampires and travellers for experiments; the
  taken can be found at their keep alive, changed or dead; conjurers set atronach ambushes on roads.
- **Falmer:** night raids on outlying farms near their hives (the Pale, Winterhold, the Reach); people dragged below
  into the hives (the player-defeat code already knows the hives); tunnels/evidence near the farm.
- **Namira's cannibals** (Markarth): beggars and drunks vanish; the cult lures the poor with a meal; an investigation
  trail the player can follow.
- **Thieves Guild:** night burglaries of rich homes; protection money from shopkeepers; goods fenced through Riften;
  scouted houses get the guild's marks.
- **Dark Brotherhood:** someone performs the Black Sacrament on a person the sim knows (from his grudges); an assassin
  comes at night; poisonings at feasts. (Respect the game's own Brotherhood quest NPCs.)
- **Thalmor Justiciars:** night arrests of suspected Talos worshippers (the sim's faith), people taken to Northwatch for
  questioning, paid informants in towns, false accusations that still take someone.

## How every behaviour works (the user's design)

- "ok but you realize you will need them to actually carry out these actions in game right?"
- "some of it can be simulated if the player passes time by quitting the game, waiting or sleeping"
- "the player should have opportunities to stumble on to these actions by accident or by knowledge of what the faction
  does and where"

So each behaviour is a **planned event**: a place (a road stretch, an inn door, a named house, a grave, a mine), a time
window and the people taking part, planned ahead by the sim from the outfit's nature, agenda, means and the people in
reach.

- **Live:** if the player is there in the window, or arrives part-way, it plays out with real actors in game, through
  the shared action layer (`action-layer` branch, `Z:\Grudgeborn-actions`: the generated Grudgeborn plugin file with
  template packages, and the DLL's action toolkit: send to a place/person, wait for night, enter homes, cast spells,
  idles/kill moves, knock out, carry captives, take/plant items, set fires, leave evidence). Guards, witnesses and the
  player can step in at any point.
- **Missed or skipped:** when the window passes with the player elsewhere, or during a wait, sleep or fast travel, the
  sim resolves it and leaves evidence the player can find: bodies, missing people, a burgled shop, a robbed grave, a
  marked house, frightened townsfolk, guards on the doors.
- **Knowable:** patterns the player can learn (who does what, where, on which nights), rumours, news, the menu's facts
  (`grudgeborn-menu`, `Z:\Grudgeborn-ui`), so a player can go looking and catch them at it. The `interrogation-leads`
  branch (`Z:\Grudgeborn-intel`) turns planned events into journal leads with deadlines: keep your events in the shared
  model so it can offer them.
- Rates gradual and lore-fitting; lore leaders and the game's named quest NPCs are never killed, taken or turned
  off-screen (they belong to the game's stories); children never harmed; INI switches per behaviour.

The planned-event model is being written by the `vampire-hunger` branch (`Z:\Grudgeborn-vampires`, night hunts) and
the in-game side by `action-layer`. Read both (`git -C Z:\Grudgeborn diff main...vampire-hunger`, `...action-layer`)
and build on them, never a second model. You may `git merge` those branches into yours once they have commits worth
using (never into main); until then design and build the core side and note what waits on them. If you need plugin
records (packages, quests, keywords), add your own spec file to the action layer's generator; don't fork it.

Verify every Skyrim form/editor ID (factions, spells, idles, packages, quests, NPCs, locations) against the masters
(`tools/list_records.py`, `tools/list_factions.py` on `X:/Modlists/LoreRim/Stock Game/Data`), never guess.

## Done

DESIGN.md section, data, core + plugin, sim_test checks for each behaviour (planned at sensible rates, resolved with
evidence when missed, consequences, hard limits, save round-trip), full build plus
`.\build\Release\sim_test.exe data 10`, `40`, `80` all printing ALL CHECKS PASSED. Commit on your branch. Never merge
into main, push, or deploy to MO2. Report what only the game can verify, and what waits on the other branches.

## Context

Grudgeborn is the user's private Skyrim SE/AE SKSE nemesis and living-world mod (C++23 headless core gb::World behind a
Simulation/GameApi seam in `core/include/gb/backend.h`, CommonLibSSE-NG plugin in `plugin/`). All Grudgeborn files live
on Z:; never create files under X:\Grudgeborn*. The LoreRim modlist (X:\Modlists\LoreRim, MO2) and its masters stay on
X: as a read-only reference. Build with
`C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe`:
configure a fresh `build` dir (same generator/options as `Z:\Grudgeborn\build\CMakeCache.txt`), then
`--build build --config Release -- /m`. sim_test does not compile the plugin, so always build everything. Inspired by
RDR2 enRAGE but no enRAGE code or files, never decompile it; separate from the user's OoT bridge project; don't share the
build; other sessions work in sibling worktrees, touch only this one. Write C++ string literals with an editor, not shell
heredocs.
