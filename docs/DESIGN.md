# Grudgeborn design

## Done (framework, 2026-12-08)

- **Core simulation** (`core/`), headless and deterministic per seed:
  - People: race-aware names (Nord patronymics, Orsimer gro-/gra-, Argonian deed-names), temper
    (Hothead, Proud, Cold, Coward, Greedy, Loyal, Drifter), traits, quirks, needs, stress, goals,
    memories, kin and friends, and a life story dated in 4E years: the Great War, the Markarth
    Incident, Thalmor justiciars, Cidhna Mine, the Windhelm docks...
  - Grudges: offense weights scaled by temper, a breaking point per temper, nemesis status,
    Resentful / Vengeful / Murderous, fading and forgiveness, no grudge without a seen face, kin
    and friends taking up a dead man's grudge, scars and crippling.
  - Outfits: leader, captains, lieutenants, named soldiers, men, coin, supplies, ground, agenda.
    Shake-ups every 3 days fill empty seats by ambition. Lore leaders (Tullius, Ulfric, Elenwen,
    Madanach, Krev, Carcette, Movarth) are kept by name and never killed off-screen while locked.
  - Notoriety per outfit (Unknown → Blood Feud). Provoked-only outfits never hunt unprovoked.
  - Relations, grievances, flashpoints, wars (goals, heat, battles, named dead, camps taken,
    truces, burn-out). The Legion and the Stormcloaks are story-locked: the civil war is left to
    the game's own quests.
  - Everyday life: drinking, card feuds and duels, carriage robberies, jail, marriage, sickness,
    snapping under stress, quitting the life.
  - Encounters: tension builds faster at night, when riding and when notorious, then a nemesis or
    a crew comes (road ambush, tailing, camp by the road, sniper, bounty hunters, town grudge, warband).
  - Chronicle; save as JSON with a stable format version; 6 years of history at world start.
- **Seam** (`backend.h`): `Simulation` / `GameApi`, so another backend (e.g. enRAGE's own C#
  code, if permitted) can replace the native one.
- **SKSE plugin** (`plugin/`): data from `Data/SKSE/Plugins/Grudgeborn/`, faction resolution by
  editor ID, hit and death sinks (queued), a main-thread ticker (game time, hold, town, night,
  speed), co-save persistence with a readable copy, names over strangers' heads, spawning near the
  player for people with a known actor base.

## Factions (52, every editor ID checked against the masters with tools/list_factions.py)

- Base game: the Legion, the Stormcloaks, the Thalmor, the Forsworn, the Silver Hand, the Vigilants, the vampire covens,
  Alduin's dragons (raid towns, no wars), the Falmer (night raids out of the Dwemer ruins, no wars).
- The nine holds: the Jarl leads, the hold guard are its men (crime faction + IsGuardFaction). Ulfric leads both the
  Stormcloaks and Eastmarch as one person.
- Guilds: the Companions, the College of Winterhold, the Thieves Guild, the Dark Brotherhood, the Penitus Oculatus,
  the Blades, the Bards College.
- Dawnguard: the Dawnguard, the Volkihar Clan. Dragonborn: House Redoran, the Skaal, Miraak's cult, the Reavers, the
  Blackblood Marauders (both by name hint), the Morag Tong. Creation Club: the Mythic Dawn, the cult of Boethiah.
- Story wars (fought only in the game's quests): civilwar (Legion, Stormcloaks, the holds), dawnguard, companions
  (Companions and Silver Hand), darkbrotherhood (Brotherhood and Penitus Oculatus), mainquest (Blades and dragons).
- Orc strongholds (Largashbur, Dushnikh Yal, Mor Khazgur, Narzulbur) under their chiefs; the great families
  (Battle-Born, Gray-Mane, Black-Briar, Shatter-Shield, Cruel-Sea); the necromancers (with the warlocks); the cannibals
  of Namira, the Hunters of Hircine, Peryite's Afflicted; the Khajiit caravans; the Alik'r (see below); the Rieklings and the Thirsk tribe.
- Quest outcomes (`questRules` in outfits.json; the plugin watches the quest's current stage every 2 s, and the world
  applies each outcome once). The Alik'r and "In My Time of Need" (MS08): kill Kematu (stage 200) and the band breaks,
  about half fall with him, the rest go home, and 40% of the time the most hot-headed survivor stays as your nemesis.
  Hand Saadia over (stage 201) and they take her to Hammerfell, forgive you everything, and come back 90-150 days later
  (weeks of road to Taneth each way plus the trial) on a new contract in Whiterun, the Reach and Falkreath.
  An outfit away from Skyrim fights no wars, sends no one after you, and its nemeses stay home.
  Stage numbers come from the masters via tools/list_quest_stages.py.
- Named seats scale with each outfit (officers / soldiers in outfits.json), so the Blades stay a handful.
- Outfits whose master isn't loaded are dropped at load; saves remap outfits by key, so adding or removing one is safe.
- Plain bandits have no outfit: they still get names and grudges.

## Wiped out by the player (`core/src/world_wipeout.cpp`, 2026-12-08)

Some outfits can be destroyed outright, but **only by the player** (and his followers: the death sink counts teammates
and commanded actors as the player's side). Every other outfit is endless: hit as hard as you like, it regroups.

### Which ones, and why (`"wipeable": true` in outfits.json)

| Wipeable | Why |
|---|---|
| the Forsworn | A movement with a finite number of redoubts and one king; the Reach can be pacified. MS02 250 (Thonar's pardon for killing Madanach) counts as killing him. |
| the Silver Hand | A band of hunters with a few forts; the Companions questline already guts them. |
| the vampire covens, the necromancers | Scattered covens and cells, not a people: hunt every one down and they're gone. |
| the cannibals of Namira, the Hunters of Hircine, the Afflicted, Miraak's cult, the Mythic Dawn, the cult of Boethiah | Small Daedric cults. Their Prince notices (Namira, Hircine, Peryite, Hermaeus Mora, Mehrunes Dagon, Boethiah). Miraak's death (DLC2MQ06 550, or 1000 if the poll misses it) sends his cult into its last stand. |
| the Reavers, the Blackblood Marauders | Solstheim gangs, picked out of the bandit faction by name; a gang can be ended. |
| the Thalmor | Their *presence in Skyrim*: the embassy, the justiciars, the patrols. The Dominion itself lives on, so it answers with Justiciar hit squads. They may flee to Alinor instead of dying. |
| the Morag Tong | One cell far from home; it may pull back to Morrowind. |
| the Orc strongholds (Largashbur, Dushnikh Yal, Mor Khazgur, Narzulbur) | Each is one fortified clan; Malacath notices. |
| the Black-Briars | One family. Maven's friends (the Thieves Guild, the Brotherhood, Riften's court) don't take it well. |
| the Dark Brotherhood | Through its own quest: "Destroy the Dark Brotherhood" (DBDestroy) stage 40 (every assassin in the Sanctuary dead) or 200 (reported to Maro). |
| the Volkihar Clan | Kindred Judgment (DLC1VQ08) stage 200 on the Dawnguard line (`DLC1PlayingVampireLine` = 0): Harkon is dead and they shut themselves in Castle Volkihar (last stand); finish them there. |
| the Dawnguard | DLC1VQ08 stage 200 on the vampire line (`DLC1PlayingVampireLine` = 1): the Dawnguard fall back to Fort Dawnguard (last stand). Our call: the game has no quest that destroys them. |

Not wipeable: the holds (the game needs Jarls and guards), the Legion and the Stormcloaks (the civil war belongs to its
quests), the guilds the game needs (Companions, College, Thieves Guild, Bards, Blades, Penitus Oculatus, Vigilants,
caravans, Redoran, the Skaal, the great families other than the Black-Briars), Alduin's dragons (the main quest), the
Falmer and the Rieklings (endless in lore: there are always more of them below ground and on the ice). The Alik'r keep
their own quest outcome (break/leave on MS08).

All stages were read from the masters with `tools/list_quest_stages.py`; `DLC1PlayingVampireLine` (GLOB 0x0200587A)
was read from Dawnguard.esm. Dawnguard/Dragonborn journal text needs their `*_english.strings` out of
`Skyrim - Interface.bsa`.

### Never by the sim

- `World::shieldedFromSim`: the sim may not kill (wars, raids, sickness, card-game duels) or retire (snapping under
  stress) a member of a wipeable outfit while it is down to `floorSeats` named members, nor anyone in its last stand.
  Locked lore leaders were already shielded.
- `killMembers` never takes a wipeable outfit's men below `floorMen`; recruiting goes on as before.
- The old "men 0 and nobody left: they're no more" rule is gone: an outfit with nobody left regroups. Only the player
  ends an outfit (or a quest's outcome, as with the Alik'r).

### Player-caused losses

- A named member killed by the player (`recordDeath(byPlayer)`), including a lore leader killed in game: the plugin's
  death sink sends a unique actor's name and the sim matches it to the outfit's lore leader (`loreLeaderNamed`).
- An unnamed member (any actor in the outfit's factions the sim never met): `recordUnnamedKill` takes one man off
  `men`. When `men` is spent, a kill stands for one of the named remnant, lowest rank first, never the lore leader.
- A camp cleared by the player: `World::playerClearedCamp(camp)` is **the hook for camps-hideouts**, which owns
  detecting a cleared camp in game (its `campCleared(camp, true)` should call this first, before it empties the camp).
  It costs the holder `campLoss` of its strength; in a last stand it is the base, and clearing it finishes the outfit.
- A quest stage (`questRules` effects `leaderDies`, `lastStand`, `wipe`). A rule with `"global": [editorID, value]`
  fires only when the plugin has seen that global hold, and the plugin sends it for that one outfit (`outfitKey`).

### The last stand

When the player's losses take a wipeable outfit under `lastStandBelow` (25%) of its starting strength, and the player
has killed at least a fifth of it (so one lucky kill on an outfit the wars already bled doesn't count):

- it ends its wars, drops its agenda, starts no feuds or wars, recruits nobody and creates no new officers;
- it pulls back to one camp (its treasury camp if it still has one) and abandons the rest (they open up at once);
- with `strikeChance` it makes one desperate strike 1-3 days later (`EncounterKind::DesperateStrike`: every named
  member left except a lore leader, who stays where the game put him);
- with `fleeChance` (only outfits with a `flee` block) it tries to leave Skyrim for good after `flee.days`;
- its unnamed men slip away (30% a day).

**Clearing the base is the last objective.** Killing every named member doesn't end an outfit that still has a base:
the chronicle says what is left is holed up there (`fate.cornered`), and only clearing that camp finishes it, whoever
is still inside (the leader and most of the rest fall there; a few get away and may swear vengeance). An outfit with no
camp left when it breaks (on this branch: the Reavers, the Blackblood Marauders, the Morag Tong, the Mythic Dawn, the
cult of Boethiah; camps-hideouts proposes camps for some of them) ends when its last named member dies. The
Dark Brotherhood's quest ending is itself the clearing of the Sanctuary, so DBDestroy wipes them at once.

Then it is wiped: `alive = false`, `fate.byPlayer = true` (`wipedByPlayer()`), `fate.wipedHour`. Survivors quit the
life; kin of the dead (in the outfit or outside it) take it hard, and up to `maxAvengers` of them swear vengeance
(`avengerChance` each, hotheads and the proud first; the same helpers as the Alik'r break). Fleeing is the other
ending: same response, the chronicle says you drove them out, survivors leave.

### The world answers (`worldResponds`)

- **Chronicle**: `EventKind::WipedOut` (and `LastStand`), notified in game. A `Wipeout` record per outfit
  (`World::wipeouts()`, saved) carries a `headline` and `rumours` for the broadsheet and the innkeepers, the `holds` it
  preyed on with `renown` and `fear` for town reputation, the `prince` for the Powers, and the number of `fallen`.
  `World::onWipeout` fires after the response. Plain data, so the other branches read it after the merge.
- **Relations**: each outfit's stance toward the fallen (today's relation, or the old one from the data when that runs
  deeper: six quiet years let relations drift toward neutral) decides how it takes it. Enemies warm by up to 50
  `regard` and lose notoriety; allies and patrons lose `regard` and gain notoriety (the Thieves Guild after the
  Black-Briars). `grateful` / `patrons` lists add to it. `Outfit::regard` (-100..100, saved) is new: a fond outfit takes
  offence more slowly.
- **Reputation**: the guard of each hold it preyed on gains 15 regard; the record's renown/fear is the hook for the
  follower-grudges town reputation.
- **Kin**: grudges and avengers, above.
- **Power vacuum**: its camps and ground become `Vacancy` entries (saved). Each day one may be taken (20%): a camp by
  neighbours on that ground or outfits out to expand, open ground only by newcomers out to expand; a hold's own guard
  can garrison a camp in its hold; guilds and families don't seize camps. Someone else on that ground who hates the
  newcomer may go to war over it. Ground nobody takes within 30 days goes to bandits (a chronicle line; plain bandits
  have no outfit).
- **Per-outfit aftermath** (`wipe.aftermath`): `text`; `strengthen` (the Reach's Nord settlers after the Forsworn);
  `hitSquads` (Thalmor Justiciars from Alinor, `EncounterKind::HitSquad`, 4 squads over a year or so, led by someone
  sent to kill you); `setGlobal` (Volkihar: `DLC1VQMinLevelVampireAttacks` to 1000 to stop the vampire raids on towns,
  put back on a resurgence; `GameApi::setGlobal`, default no-op). The Prince of a cult "takes notice" in the chronicle
  and on the record.

### Titles

Each wipe-out earns the player two titles (`wipe.title` / `wipe.foeTitle`, defaults "Bane of ..." / "Butcher of ..."):
the grateful in the holds it preyed on call him one (Shield of the Reach, Riften's Liberator, Talos's Sword), and the
outfits that took it badly, with the kin of the dead, call him the other (Reachbreaker, Maven's Bane, the Heretic of
Skyrim). Milestones in outfits.json `wipeTitles` are known everywhere: Breaker of Bands (3 wipe-outs), the Scourge of
Skyrim (6), Bane of the Daedra (every Daedric cult), Malacath's Curse (every stronghold), the Last Dawn (both vampire
outfits), Warden of Solstheim (both Solstheim gangs). A set skips outfits this load order lacks and needs at least two.
`World::earnedTitles()` (saved as `wipeTitles`) and `World::titleFor(hold, speakerOutfit)` give what a given speaker
calls the player, for encounter lines, rumours and the broadsheet; the `Wipeout` record carries its two titles too.
Downed-nemesis keeps its own plain list of player titles ("Oathbreaker"); after the merge, earned titles can be pushed
into it as well.

### Remnants and resurgence (game side)

Skyrim keeps spawning faction members from leveled lists and respawning dungeons. After a wipe-out, an actor in that
outfit's factions is a **remnant**: the native backend's `outfitFor` never puts him in the dead outfit (nor in another
outfit that shares the faction, such as the Blackblood Marauders for a "Reaver" bandit). When the player meets one he
gets a name, a story line ("Was one of the Forsworn until the end"), and half of them know whose work it was (a grudge).
Killing remnants changes nothing: a dead outfit is never revived by its leftovers.

Resurgence is **off for every outfit** by default. With `"resurgence": { "enabled": true, "years": [8, 15] }` the
outfit rises again after that many years as a new movement: a new leader (never the old lore leader, never locked),
a quarter of its old men, its old ground, a vacant camp if one is free, notoriety 40, agenda Revenge. The Forsworn's
block is there as the example (a hagraven makes a new Briarheart), switched off.

### Saves

Outfits gain `fate` and `regard`; the world gains `wipeouts`, `vacancies` (camps by name) and `wipeTitles`. Every field is optional
on load, so older saves load with every outfit standing. Format stays 1.

### Unverified in game

- Nothing here has run in Skyrim yet. The game-side pieces: the death sink sending `unique` lore leaders by display
  name (Madanach, Elenwen, Harkon, Astrid, Maven Black-Briar, Krev the Skinner; "Movarth Piquine" may be just "Movarth"
  in game), the quest poll catching DBDestroy 40/200, DLC1VQ08 200 with the global, MS02 250 and DLC2MQ06 550/1000 as
  current stages, and `setGlobal` on `DLC1VQMinLevelVampireAttacks` (its effect on the town attacks is inferred from
  its name, not checked in the scripts).
- Spawning (desperate strikes, hit squads) still needs per-outfit actor bases (Next, 1-2): until then the plugin logs
  and skips people without a known base.
- Clearing a base in game needs camps-hideouts (cleared-flag polling) to call `playerClearedCamp`: until those branches
  are merged, an outfit with a base can be cornered in game but not finished.
- Essential/protected NPCs (Maven, Isran, some lore leaders) may not die where the sim expects; clearing the base
  finishes the outfit anyway.
- Titles are in the chronicle and the save; nothing in game speaks them yet.

To do: follow the game's own Jarl changes and the player's guild memberships (a Companion shouldn't be hunted by the
Companions); use the guilds' real named members as their roster instead of invented ones.

## Next

1. **Resolver tool** (`tools/resolve_forms.py`): read Skyrim.esm and the load order for faction
   FormIDs (so editor-ID lookup isn't needed), Location editor IDs and holds for `camps.json`, and
   leveled actor bases per outfit (bandits, Forsworn, Silver Hand, Thalmor patrols...) for spawning.
2. **Spawning properly**: per-outfit bases, placement on navmesh out of sight, behaviour by temper
   and hate (talk first, back down, draw), name cards.
3. **More player deeds**: dialogue (greet, insult, intimidate, persuade), theft and pickpocketing,
   bleedout (downed and spared), surrender, horses, masks and hoods (face covered), witnesses.
4. **Menu**: roster and hierarchy, a person's page (story, temper, grudge), the world chronicle,
   wars. Probably SKSE Menu Framework or a Scaleform menu in the bridge's style.
5. **Camps, treasuries, supplies** as places: strongboxes, supply crates, clearing a camp.
6. **Interrogation, routines, funerals, couriers in place of telegrams, a broadsheet in place
   of the newspaper, town reputation.**
7. **LoreRim compatibility**: Requiem damage and deaths (bleedout), OBIS / bandit overhauls (more
   factions to map), and follow-compatibility with the OoT bridge later.

## Rules of the road

- Story first: never touch quest NPCs (`ActorInfo::unique`), stay out of dialogue and scenes.
- Everything that touches the sim runs on the main thread. Sinks only queue.
- Tuning goes in `rules.h`. New systems get their own file and a `sim_test` check.
