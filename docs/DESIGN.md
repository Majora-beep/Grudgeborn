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

To do: follow the game's own Jarl changes and the player's guild memberships (a Companion shouldn't be hunted by the
Companions); use the guilds' real named members as their roster instead of invented ones.

## Defeat: when the player would die (branch player-defeat, 2026-12-08)

Our own design. When the player goes down, who did it, where, and who stands near decide one of: **robbed and left**,
**taken prisoner** to the captors' camp, **jailed** by the hold, **carried to safety**, **waking where he fell** hours
later and hurt, or the **real death**.

- **Catching the death** (`plugin/src/defeat.cpp`). The player is made essential (the actor base flag Papyrus'
  `SetEssential` sets, as Respawn - Soulslike Edition does), so at 0 health he bleeds out instead of dying.
  `TESEnterBleedoutEvent` starts it; the killer is whoever hit him in the last 6 s (none = a fall, trap or the cold).
  Then: controls off, `Game.FadeOutGame` to black, health back to the plan's share (which ends the bleedout), the
  outcome staged, time passed (Calendar GameHour and GameDaysPassed), fade in, the note in a message box. No hooks, no
  offsets: Papyrus functions through the VM (`KillEssential`, `FadeOutGame`, `Faction.ModCrimeGold` /
  `SendPlayerToJail`, `RemoveFromFaction`).
- **The real death** still happens when: DefeatMode is 0; a scripted scene runs on the player (`GetCurrentScene`);
  he falls in Sovngarde (`noDefeatLocations`); he was already beaten `maxDefeats` times inside `windowHours` (3 in
  72 h); `RealDeathChance` rolls; or the table itself says `death`. A brawl (DGIntimidateQuest) is left alone.
- **Other death mods.** In every LoreRim profile: Respawn - Soulslike Edition (+ its LoreRim patch "Save our Souls -
  Death Alternative", + Essential Stay Down and Requiem Knockdown, which are not death alternatives). In the OoT bridge
  profiles also Trick Death. `tools/death_mods.py` lists them per profile; the plugin logs what is loaded.
  `Grudgeborn.ini [Defeat] DefeatMode`: -1 auto (2 with another death mod, else 1); 0 off; 1 every death (Respawn's
  PlayerRef alias is emptied while it lasts, filled again on 0 / 2); 2 only deaths to Grudgeborn's outfits and nemeses.
  In mode 2 both mods see the bleedout: Respawn waits `fRespawndelays` (LoreRim: 10 s) and acts only if the player is
  still down; Grudgeborn has him up within 2 s for its own deaths, and does nothing for the rest. With Trick Death
  loaded Grudgeborn stays out (DefeatMode forced to 0). LoreRim's load order is never touched.
- **Choosing the outcome** (`core/src/world_defeat.cpp`, table in `data/defeat.json`, numbers in
  `core/src/rules_defeat.h`):
  - By the victor's outfit: its own rule (Forsworn captive, Thalmor interrogation at Northwatch Keep or the Embassy,
    necromancers / Namira / Boethiah / Miraak / the Afflicted sacrifice, vampires and Volkihar cattle, Falmer slaves,
    Orc strongholds throw you out, the Dark Brotherhood leave a warning...) else its kind (army jail, gang / clan /
    covert robbed, order / guild / family safety, brood wake, cult and horde captured). People in no outfit: bandits
    rob, guards jail, others leave you. Beasts, the undead, dragons and falls: wake.
  - A nemesis whose outfit holds a camp takes him alive to gloat (`nemesisCapture`).
  - Place and relations: waking near a town, with a follower near (`followerChance`) or a debtor near (hook) becomes
    being carried to the hold's temple, else an inn (`safePlaces`, real Locations). In a dungeon he may wake at its
    entrance. No camp with a Location: robbed instead. No hold jail: safety instead.
  - Robbed: part of the gold, the best valuables, maybe one weapon or armour piece, never quest items. They go to the
    robber's actor and his Person record (`Person::held`); if he is placed again they go onto the new actor; when the
    player kills him they are on his corpse (`reclaimHeld`, `GameApi::giveItems`).
  - Captured: the camp comes from the camps hook (camps-hideouts), then the camp's own `location`, then the fallback
    table `campLocations`. He wakes at the Location's CaptiveMarker (or LocationCenterMarker), stripped; the gear is in
    its BossContainer. Meanwhile he is in the captors' factions (as a disguise does), so they don't cut him down. Taking
    the gear back with the ransom in hand pays it (`Ransomed`); without it, striking anyone, or walking out is an
    escape (heat and grudge for the captors). A follower or debtor who saw it comes for him in 10-30 h (`Rescued`);
    after 5 days he is thrown out (`Released`).
  - Jailed: the hold's crime faction (the hold guard outfit's `CrimeFaction*`), a small bounty, the game's own jail.
  - Wake: 4-10 hours, 15% health, maybe an injury, a beast's disease (`diseases`), a scavenger's small theft.
- **The world remembers.** The victor climbs a seat (soldier to lieutenant, lieutenant to captain on a second win,
  never leader, lore leaders untouched), takes an epithet ("Dragonborn-Breaker" once MQ104 is done), a life-story line
  and a memory; his outfit gains renown (`beatPlayer`), a recruit and the gold. A nemesis gloats: sated (grudge down,
  may forgive) or, Proud / Hothead / sadist, hating more. The defeat goes in the chronicle as `PlayerDefeated` with
  the hold, for the broadsheet and rumours.
- **Hooks** (`World::defeatHooks()`, unset = nothing): `campLocation` (camps-hideouts), `debtorAmong` and `debtRepaid`
  (favours ledger: a debtor who carries him counts as repaid), `followerBond` (followers), `townStanding` (town
  reputation and fear when he is carried into town or jailed).
- **Saves.** One `"defeat"` block (records, a captive in progress, robbers' loot, renown); old saves load without it.
  A save made mid-captivity picks the watch up again on load.
- Not verified in game yet: the fade and its timing, GameHour roll-over past midnight, `SendPlayerToJail` after our
  fade, joining the captors' factions keeping a hostile camp calm, Respawn stepping aside in mode 2. Injuries are
  only told, not applied (downed-nemesis owns injuries).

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
