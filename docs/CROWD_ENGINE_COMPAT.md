# Crowd Engine compatibility: live faction-war battles

Plan, 2026-12-19. Step 1 A is built (branch crowd-engine-compat); the rest is not.

[Crowd Engine – Mass Battles and Crowds](https://www.nexusmods.com/skyrimspecialedition/mods/202730) (uniwars, v2.3.6,
GPL-3.0-or-later, SKSE DLL with no ESP, supports 1.6.1170) fixes the engine's limits on crowds: 128 moving actors per
frame, starved detection, pathing and line-of-sight queues, and races in the package code. It also changes how mass
battles play out: nearest-enemy targeting, at most 5 fighters on one enemy, at most 8 on the player, reinforcements,
off-screen fighting, merged corpses and culled drawing.

Grudgeborn runs its wars in the sim (DESIGN.md "wars"), but every war battle happens off-screen today. Only raids,
politics scenes, hunts and checkpoints play out in front of the player, and those are small. Crowd Engine is the engine
layer that would let a war battle play out live with hundreds per side. Grudgeborn keeps the say over who fights,
where and why; Crowd Engine keeps the game running and the fight sensible.

**Licence.** Grudgeborn is MIT and Crowd Engine is GPL-3, so we read its source to stay compatible and never copy
any of it. Everything below describes its behaviour, with file:line pointers into the 2.3.6 source zip for checking.

## What Crowd Engine does to Grudgeborn's actors (read from source 2.3.6)

Its battle rules start above 25 fighting or 100 active NPCs (Balanced preset). Grudgeborn's bigger raids already pass
that, so this applies now, not only to future wars.

| Area | What it does | Effect on Grudgeborn |
|---|---|---|
| **Corpse merge** (`Remains.cpp` `Mergeable`, ~1168) | In a mass battle, a dead NPC within ~10 m of another body fades out, its inventory goes into that body, and it is then **Disabled and SetDeleted**. It skips: unique bases, non-dynamic refs, player teammates, refs holding an `ExtraAliasInstanceArray` (any quest alias), and anyone carrying a quest item. | **Breaks named people.** Grudgeborn's named people are dynamic `PlaceObjectAtMe` refs of generic bases with no alias, so a named rival killed in a war could be deleted. That breaks "one body for life" (`bodies.cpp`, which only hides bodies, never deletes them), the corpse scenes in `witness.cpp`, and named dead laid out for scenes. **Has to be fixed.** |
| **Spawn stagger/scatter** (`SpawnStagger.cpp` `FromPlaceAtMe`, ~80) | It delays and scatters only NPCs whose call stack passes through the **Papyrus** `PlaceAtMe` native or the **console** command. | **No effect.** CommonLib's `PlaceObjectAtMe` calls `CreateReferenceAtLocation` directly, so Grudgeborn's spawns are created at once and stay where `SetPosition` puts them. One exception: when the reference table is ~90% full it **refuses** new NPCs, and `PlaceObjectAtMe` returns null. `people.cpp` already logs that; war spawns have to handle it. |
| **Reinforcements / chaining** (`CombatKick.cpp` ~115-175) | Only with 64+ actors loaded. Actors out of combat with aggression ≥ 1 get `StartCombat` against the **nearest NPC enemy, never the player**. It skips teammates, actors in a scene and `IgnoresCombat` actors. | **Mercy is safe:** `mercy.cpp` sets aggression 0 and the actor is in bleedout. **Defeat:** after `defeat.cpp` stops combat on everyone attacking the player, aggressive ones can be kicked onto *other NPCs* nearby, never back onto the player. In a war that is what we want. |
| **Forced attacks** (`AttackFallback.cpp`) | A fighter standing still with its target in reach is made to attack. It skips attackers or targets that are in bleedout, unconscious, staggered, knocked down or in a killmove. | **Safe** for downed mercy victims and for the player in bleedout. |
| **Player focus cap** (`NearestTarget.cpp` ~825, used at ~1024) | At most 8 fighters on the player (3 ranged), fewer as the player's health drops. Those over the cap and farthest away are turned to a nearer enemy. Kept regardless: anyone within melee range, or hit by the player in the last 6 s. The quest-alias exemption does **not** apply here. Switch: `[AI] bPlayerFocusSpread`. | **Minor.** A hunter or nemesis coming for the player in a big war can be turned aside until he is close or the player hits him. Fine for wars; for a nemesis duel inside a battle see option C below. |
| **Wide/far retarget, stuck rescue** (`NearestTarget.cpp` 1017/1023/1287/1430, `Rescue.cpp` 338/368) | These skip actors "on quest orders": in a scene, or in an alias that gives packages. Rescue only moves actors that are out of sight and stuck. | Grudgeborn's `actions.cpp` actors sit in ActionsQuest aliases. If those aliases give packages, CE leaves them alone, which is correct. |
| **Drawing caps** (`CrowdShadows.cpp`, `AIBudget.cpp` IsMassVisual) | Draws at most 300 NPCs and 100 bodies, nearest first. Those fighting the player are always drawn. | Purely visual, no effect on gameplay. The sim's results are unaffected. |

Crowd Engine has **no API for other plugins**. Its only cross-mod hooks are the ones it uses itself (Precision, SCAR).
None of its engine patches collide with Grudgeborn's single engine hook (the vfunc in `intro.cpp`).

## Plan

1. **Protect named bodies from merging (needed now, even for raids).** Pick one:
   - **A. Quest alias slots (done, branch crowd-engine-compat).** `GB_PeopleQuest` (data/plugin/people.json, FormID
     pinned at 0xF00) holds 64 `Body` reference aliases with no packages, factions or AI flags. `bodies.cpp` `Guard()`
     gives every kept body that is out in the world (enabled, alive or dead) a slot, right when it is taken and then on
     every bodies tick. If more bodies are out than there are slots, the loaded ones nearest the player get slots first.
     Being in an alias puts an `ExtraAliasInstanceArray` on the ref, which `Mergeable` refuses. With no packages,
     `OnQuestOrders` stays false, so these actors still get all of CE's battle help.
     Skyrim has no collection aliases (`RefCollectionAlias` is Fallout 4's; Skyrim.esm and the DLCs carry no such
     alias data, and the game has no `BGSRefCollectionAlias` class), hence the pool, as `actions.cpp` does it. Native code
     cannot clear an alias, so a slot keeps a hidden or removed body until another one takes it over.
   - B. Tell users to set `[Physics] bMergeBodies=0`. No code, but everyone loses the biggest saving in mass battles.
   - C. Ask uniwars for an exclusion hook: a keyword, a "keep" form list in the ini, or an SKSE message. That would
     also cover the focus cap for a nemesis. Worth asking once A ships.
2. **Live war battles (the feature).** When a war battle the sim schedules (world_politics) falls near the player, stage
   it the way `raids.cpp` does: both sides placed, named people from `bodies.cpp`, the rest unnamed and temporary.
   Deaths report to the sim through the existing `TESDeathEvent` sinks.
   - Size comes from the factions, not from what the engine can take (user, 2026-12-19: "the npc numbers should be
     relative to the faction ... unlikely factions send all their members out on the battlefield"). Each side sends a
     share of its own strength, never all of it. CE (`GetModuleHandleW(L"CrowdEngine.dll")`) only raises the safety
     ceiling for the rare large clash; without it the ceiling stays at today's raid sizes.
   - Spawn in waves of ~20 per frame-group anyway. CE does not stagger native spawns, and handles near the cap get refused.
   - Results come from what the sim recorded (named dead, who fell to whom), not from counting bodies. Merged piles
     make body counts wrong.
3. **Defeat in a war.** `defeat.cpp` stays as it is. CE sends the attackers on to other enemies, which suits a war
   (the battle goes on without you). If the plan moves the player away, that is fine: off-screen fighters keep their AI.
4. **Test** on the test grounds outdoors with CE's own keys (Right Ctrl+3 / +6) plus a Grudgeborn raid, with CE
   diagnostics on (Right Ctrl+Numpad 2). Check: no named body is merged (`CrowdEngine.log` BODYDISABLE lines), a kept
   body survives a reload, raid results match the sim, frame rate with ~300 fighting.

## Install note

Crowd Engine is not installed in LoreRim. Adding it to an MO2 profile needs the user's OK first. Load-order position
doesn't matter (DLL only). The LoreRim modlist has Precision: in a mass battle CE keeps Precision on the 60 nearest
actors.
