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

## Camps, hideouts, treasuries, supplies (2026-12-08)

Our own design for Skyrim (no enRAGE code or text). Core: `core/src/world_camps.cpp`, tuning in `rules.h`; plugin:
`plugin/src/camps.cpp`; settings in `Grudgeborn.ini` `[Camps]` (every part can be switched off).

- **Real places.** `tools/resolve_forms.py` reads the masters (and, with `--plugins/--mods`, reports what the load
  order's own plugins add or change) and writes `data/camps.json`: every camp's Location editor ID, its form
  (`Skyrim.esm:01916F`, for when editor IDs aren't loaded), its hold from the parent chain, its map marker and its boss
  container (the BossContainer location ref, the "strongbox"). It also proposes camps from the location's own LocType
  keyword on the outfit's ground: Forsworn camps, vampire lairs (vampires, Volkihar), warlock lairs (necromancers),
  Falmer hives, Solstheim's bandit camps (Reavers). Never draugr crypts, dragon or dragon-priest lairs, or places a
  main, guild or Daedric quest runs through. Mainland bandit camps go to `data/camp_proposals.json` (plain bandits are
  no outfit). `data/forms.json` holds verified leveled actor lists per outfit (spawning men the player never met) and
  the props (cart, food barrel, sack, horses, gold). 48 hand-made camps + 39 proposed = 87.
- **The Falmer keep to the dark** (`camps.json "dwellers"`). Every camp under the earth is tagged from its
  Location's keyword: `"dark": "hive"` (LocTypeFalmerHive) or `"ruin"` (LocTypeDwarvenAutomatons). The Falmer hold
  only those: Blackreach, Alftand and eight hives on their ground (Darkwater Pass, Duskglow Crevice, Gloomreach,
  Kagrenzel, Liar's Retreat, Sightless Pit, Stillborn Cave, Tolvald's Cave). Frostflow Lighthouse carries the hive
  keyword but is a lighthouse with a tunnel dug under it, so it is no Falmer camp. No one from above settles in a hive
  (a Dwemer ruin may hold bandits or the Afflicted). A war the Falmer win takes no camp in the open, a cleared hive is
  resettled only by the Falmer, lawful outfits never storm a hive, and a save where the Falmer held a camp in the open
  gives it up on load. In game the Falmer are never wary (they fall on anyone who comes down) and get no barrel and
  sack put by their strongbox.
- **Places a questline seals** (`"gate"` on the camp). Closed until the quest that runs through them is done; the stage is
  the quest's own "Complete Quest" stage, read from the masters by the resolver (quest name checked too):
  Blackreach (MQ205 Elder Knowledge, 100: the Elder Scroll in the Tower of Mzark, the sphere-sealed way in), Sky Haven
  Temple (MQ203 Alduin's Wall, 280), Thalmor Embassy (MQ201 Diplomatic Immunity, 250), Dawnstar Sanctuary (DB10 Death
  Incarnate, 200), Castle Volkihar (Dawnguard DLC1VQ02 Bloodline, 180), Temple of Miraak (Dragonborn DLC2MQ02, 200).
  The plugin asks the game (`TESQuest::IsCompleted` or the stage reached; a missing master keeps it closed) and leaves a
  closed camp as the game made it: no coin, guards, barrels or wariness. `camps::CampOpen(view)` and
  `camps::QuestDone(form, stage)` are for anything that takes the player to a camp: a defeat or capture must never
  carry him into a closed one (he could be shut in, or break the quest). Irkngthand (TG08B Blindsighted, 200) is no
  camp, but player-defeat's hive list has it and must gate it the same way.
- **Outlaws** (`camps.json "outlaws"`): the Forsworn, the Silver Hand, the vampire covens, the necromancers, the
  Daedric cults, the Falmer, the Rieklings, the Reavers... Their men may be killed without a bounty; every spawn the
  plugin makes for them joins their factions and drops any crime faction. Lawful outfits (armies, orders) raid outlaw
  camps on their own ground, about once in three weeks across Skyrim.
- **Clearing.** The plugin watches each camp Location's cleared flag. Cleared with the player there: the outfit loses
  the camp, the men who fell there, its supply cache, its ground in that hold (unless another camp of theirs stands
  there) and moves its treasury; notoriety rises. The camp stands empty 3-7 days, then each day the old owner or a
  rival from that ground (relation below 0; outlaws take outlaw places, the lawful take forts; never a story-war rival)
  may move in. **The game's respawn wins**: when its reset turns the cleared flag off, someone moves in at once; the
  game's own respawned occupants are who live there. The world never spawns men into a cleared cell. Raids in the sim
  empty a camp only in the world: the game's occupants stay until its respawn.
- **Treasury.** Each outfit keeps its coin at one camp, known to the leader, the captains and one or two lieutenants.
  When the player is at that camp the plugin puts 40% of the outfit's money (up to 3000 septims) in the strongbox and
  stands two extra men by it (a knowing officer, then soldiers). Coin taken from it drains the outfit's money (taking
  all of it drains all of it). Once a real share is gone the outfit moves its treasury to another camp, its notoriety
  jumps (+25, more under a greedy or proud leader) and the officers who knew fall under suspicion (traitors, braggarts
  and drunks most). A hard leader may put a suspect to death. Suspicion is the hook for interrogation later.
- **Supplies.** Each outfit keeps supplies at one camp: its barrels, sacks and crates, and its horses (a barrel and a
  sack are put by the strongbox if the camp has none). Setting them alight (a fire spell hitting them), emptying them or
  killing the horses destroys a share. Half or more gone: the supplies drop, the outfit can't stock past 20 (below 25
  it can't start a war) for 6-10 days and keeps its next cache elsewhere.
- **Supply caravans.** Outfits short of supplies send a cart from another of their camps (or a market town on their
  ground) to the supply camp: a lieutenant and soldiers ride with it, 8-40 hours on the road. Arrival fills supplies.
  A rival on that road may fall on it (a robbery in the chronicle, bad blood). When the player rides through a hold
  the caravan crosses, the plugin pulls a laden cart over on the road behind him (the cart, a sack with the coin, a
  pack horse, the riders). Killing half the riders or taking the cargo raids it: the supplies never arrive, notoriety
  rises.
- **Wary camps** (light touch, `bWaryCamps`): an outlaw camp's men start wary, not hostile, unless their outfit is
  Wanted or worse or a nemesis of theirs is on that ground. The plugin sets their Aggression to Unaggressive (they
  still fight back) and restores it when the player leaves, when they turn, and from the co-save after a load.
  Suspicion builds while they detect the player (faster up close; sneaking, night, rain and snow slow it) and fades out
  of sight. A blow they survive, a spell, or a body they see turns the camp; the game's own combat and detection do
  the rest. Unique NPCs and quest scenes are never touched.
- Saves: camp state, caravans, suspects and burned supplies ride in the world JSON (`camps`, `hideouts`); old saves
  load (camps added since get their holders from the data; every outfit with camps gets a treasury and a cache).

Unverified in game (built, `sim_test` passes): the cleared-flag polling and reset timing, strongbox lookup by ref,
fire hits on containers (TESHitEvent for non-actors), caravan placement on the player's trail (ground height comes
from where the player rode), Aggression 0 keeping LoreRim's bandits and Forsworn calm, crime-faction removal on
leveled spawns.

## Next

1. **Resolver tool** (`tools/resolve_forms.py`): camps, Locations, holds, strongboxes, leveled actor
   lists and props are done. Still to do: faction FormIDs (so editor-ID lookup isn't needed), and
   reading the load order's overrides into the camps instead of only reporting them.
2. **Spawning properly**: per-outfit bases, placement on navmesh out of sight, behaviour by temper
   and hate (talk first, back down, draw), name cards.
3. **More player deeds**: dialogue (greet, insult, intimidate, persuade), theft and pickpocketing,
   bleedout (downed and spared), surrender, horses, masks and hoods (face covered), witnesses.
4. **Menu**: roster and hierarchy, a person's page (story, temper, grudge), the world chronicle,
   wars. Probably SKSE Menu Framework or a Scaleform menu in the bridge's style.
5. **Camps**: interrogating suspects about the treasury; respawned occupants recognised by camp, not
   only by faction (a cave the Forsworn took from the necromancers still respawns necromancers).
6. **Interrogation, routines, funerals, couriers in place of telegrams, a broadsheet in place
   of the newspaper, town reputation.**
7. **LoreRim compatibility**: Requiem damage and deaths (bleedout), OBIS / bandit overhauls (more
   factions to map), and follow-compatibility with the OoT bridge later.

## Rules of the road

- Story first: never touch quest NPCs (`ActorInfo::unique`), stay out of dialogue and scenes.
- Everything that touches the sim runs on the main thread. Sinks only queue.
- Tuning goes in `rules.h`. New systems get their own file and a `sim_test` check.
