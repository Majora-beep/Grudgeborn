# Crowd Engine compatibility: live faction-war battles

Plan, 2026-12-19. Steps 1 A and 2 are built on branch crowd-engine-compat; none of it is tested in game yet.

[Crowd Engine – Mass Battles and Crowds](https://www.nexusmods.com/skyrimspecialedition/mods/202730) (uniwars, v2.3.6,
GPL-3.0-or-later, SKSE DLL with no ESP, supports 1.6.1170) fixes the engine's limits on crowds: 128 moving actors per
frame, starved detection, pathing and line-of-sight queues, and races in the package code. It also changes how mass
battles play out: nearest-enemy targeting, at most 5 fighters on one enemy, at most 8 on the player, reinforcements,
off-screen fighting, merged corpses and culled drawing.

Grudgeborn runs its wars in the sim (DESIGN.md "wars"), but every war battle happens off-screen today. Only raids,
politics scenes, hunts and checkpoints play out in front of the player, and those are small. Crowd Engine is the engine
layer that would let a war battle play out live with hundreds per side. Grudgeborn keeps the say over who fights,
where and why; Crowd Engine keeps the game running and the fight sensible.

**Licence.** Crowd Engine is its author's own work, so we read its source to stay compatible and never copy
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

## Looked at again for 2.3.23 (2026-12-28)

From its README, INI and log only (2.3.23 came without source; the 2.3.14 VR beta zip has none either).

- Nothing in it stops A-Life's 12 squads / 60 actors. Its battle rules (Balanced) start at 25 fighters or 100 active NPCs.
- Bodies still merge only in a mass battle, within about 10 m, never one held by a quest alias. A-Life's men get the
  `Body` slots the named people leave free (`bodies::Protect`), the nearest first. They last a lifetime now, so a merged
  body would lose the loot he carries.
- New NPCs are let in 6 a frame, so a squad may take a moment to stand complete.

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
2. **Live war battles (done, branch crowd-engine-compat).** The user's choices (2026-12-19): battles both planned and
   by chance; turnout as a share by war heat; join a side or watch.
   - **Planned.** When `warStep` rolls a battle, `planFieldBattle` (core/src/world_battles.cpp) plans it as a raid of
     the new kind `RaidTarget::Field` on the contested hold's open ground, 18–60 hours out, at the attackers' hour.
     Everything raids already do comes with it: rumours, overheard plans, couriers, a side asking for help, joining the
     attackers from the menu. Be outdoors in that hold in the window and both warbands take the field. Missed, it is
     settled by the same `battle()` as before. A live one feeds the game's count of who fell into the same aftermath
     (`battleAftermath`: heat, supplies, gear spoils, levels, checkpoints, camps taken).
   - **By chance.** Once per game hour outdoors in a contested hold, a running war may send two patrols at each
     other now (`fieldSkirmish`: 3% × (0.5 + heat), up to 4 unnamed men and maybe one named man a side, no warning).
     None in the 12 hours before a battle of the same war. A skirmish nobody saw is dropped, not chronicled.
   - **Turnout** (rules_raids.h): 18% of each side's men and named men, +17% at full heat, +8% when the war is to take
     a camp or wipe them out, at most 40%. Defenders on their own ground bring 10% more, and allies may send a band to
     either side. At most 5 named men a side; a big outfit's chief comes 30% of the time; lore leaders never.
     `iBattleMenMax` (12) caps the unnamed men a side brings, and `iBattleMenMaxCrowd` (30) replaces it when
     `CrowdEngine.dll` is loaded. Broods, hordes, Powers and raids.json `never` outfits don't take a field: their
     battles stay off-screen.
   - **Your part.** Strike only the defenders and you fought with the attackers, or the other way round; favour,
     standing loss and grudges move as for raids (halved for a skirmish). Strike no one and you watched. Joining from
     the menu or accepting a call for help makes that side your teammates for the fight.
   - **Staging** (plugin/src/raids.cpp): named men through `spawnNear`; the unnamed come in waves of 8 a side per
     pass, attackers ~35 m to the player's right, defenders ~35 m to his left, each engaging the nearest foe.
   - INI `[Raids]`: `bBattles`, `bSkirmishes`, `iBattleMenMax`, `iBattleMenMaxCrowd`.
3. **Defeat in a war.** `defeat.cpp` stays as it is. CE sends the attackers on to other enemies, which suits a war
   (the battle goes on without you). If the plan moves the player away, that is fine: off-screen fighters keep their AI.
4. **Test** on the test grounds outdoors with CE's own keys (Right Ctrl+3 / +6) plus a Grudgeborn raid, with CE
   diagnostics on (Right Ctrl+Numpad 2). Check: no named body is merged (`CrowdEngine.log` BODYDISABLE lines), a kept
   body survives a reload, raid results match the sim, frame rate with ~300 fighting.

## Crowd Engine 2.3.7 (checked 2026-12-23)

2.3.7 is installed and loads cleanly beside Grudgeborn on 1.6.1170. Compared with 2.3.6 by its README and INI (its source
was not read): two new Havok crash guards, dragons, riders and kill moves never slowed or hidden, and compatibility with
Fluid Motion NPC, DCMF and Death Drop Overhaul. What its README says about merging bodies, targets and quest orders is
unchanged, so nothing here needs changing. Still no API. `[Actors] sNeverSlowed` lists NPCs to leave at full rate by
form id from its INI; our people are made in game (0xFF ids that differ per save), so it is no use for a nemesis.

## Install note

Crowd Engine 2.3.6 is installed in LoreRim (OOT BRIDGE ULTRA, 2026-12-19). Load-order position
doesn't matter (DLL only). The LoreRim modlist has Precision: in a mass battle CE keeps Precision on the 60 nearest
actors.

Test keys: Crowd Engine ships with `[TestKit] bEnabled=1` (Right Ctrl + 1..7 spawn up to 1100 NPCs, 0 deletes them).
Grudgeborn writes `bEnabled=0` into CrowdEngine.ini at start (`raids.cpp` TurnOffCrowdTestKeys) when it is on; CE
reads its INI once in its own load, before ours, so it counts from the next launch. `[Raids] bCrowdEngineTestKeysOff=0`
leaves CE's INI alone.
