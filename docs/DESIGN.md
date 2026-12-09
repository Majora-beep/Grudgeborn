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
  `TESEnterBleedoutEvent` starts it; the killer is whoever hit him in the last 6 s. With no one: swimming = drowning
  (`hazard`), a drop of 1500+ units in the last 4 s (heights sampled each tick, cleared on a cell change) = a long
  `fall`, else `unknown` (a trap, the cold; lava is not told apart yet). `ActorTypeDaedra` is checked before
  `ActorTypeNPC`, so dremora count as daedra.
  Then: controls off, `Game.FadeOutGame` to black, health back to the plan's share (which ends the bleedout), the
  outcome staged, time passed (Calendar GameHour and GameDaysPassed), fade in, the note in a message box. No hooks, no
  offsets: Papyrus functions through the VM (`KillEssential`, `FadeOutGame`, `Faction.ModCrimeGold` /
  `SendPlayerToJail`, `RemoveFromFaction`).
- **The real death** still happens when: DefeatMode is 0; a scripted scene runs on the player (`GetCurrentScene`);
  he falls in Sovngarde (`noDefeatLocations`); he was already beaten `maxDefeats` times inside `windowHours` (3 in
  72 h); `RealDeathChance` rolls; or the table's death chance rolls (below). A brawl (DGIntimidateQuest) is left alone.
- **Death as an outcome of the table** (`"death"` on each rule, killer and stranger; `death` block for the rest).
  Dragons and daedra 0.95, drowning or lava 1, a long fall 0.8 (whoever lives always wakes injured), the Dark
  Brotherhood and the Morag Tong on a contract 0.95, a Murderous nemesis who doesn't gloat 0.85; vampires 0.6
  (otherwise cattle), necromancers 0.5, undead 0.35, creatures 0.3, beasts 0.25; Falmer 0.15 (otherwise a hive),
  strangers 0.1, bandits 0.05 (robbing is the norm), guards 0.02 (jail is), a gloating nemesis 0.05. The situation
  moves it in log-odds (so 1 stays 1): the victor Murderous +1.2, Vengeful +0.5, Greedy -0.8; followers or a debtor
  near -1.2; in town -1.5, near a town -0.8; in a dungeon +0.5; in the wilds with nobody near +0.6; +0.4 per defeat
  inside the repeat window. When death is chosen the victor's promotion, title and chronicle line are recorded first,
  then the game's own death. `situational: false` turns it off (DefeatMode and the compatibility handling unchanged).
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
    rob, guards jail, others leave you. Beasts, the undead, dragons, daedra and falls who don't kill: wake.
  - **Falmer hives.** Captured by the Falmer, he wakes stripped in the nearest hive of his hold (12 Locations:
    `LocTypeFalmerHive` in Skyrim.esm plus Alftand; `campHolds` from each Location's parent), gear in the hive's
    chest, chaurus and Falmer about. The sim's Falmer raids drag people below (`hives`, a person of that hold or a new
    face, 4 per hive at most); they are out of the world's affairs (`Person::captive`) and die after `captiveDays` (20).
    Captured into the same hive, he finds them there (`DefeatPlan::fellows`; those met in the game are placed beside
    him); breaking out or being rescued frees them with him, and clearing a hive (`BGSLocation::IsCleared`) frees them
    too. Each freed captive fires the `rescued` hook (favours ledger) and forgets his grudges.
  - **Quest-sealed places** (`campGates`): no captor takes him where a quest must open the way first, or he could wake
    with no way out: Blackreach before Elder Knowledge (MQ205:100), Irkngthand before Blindsighted (TG08B:200), the
    Thalmor Embassy before Diplomatic Immunity (MQ201:250), Castle Volkihar before Bloodline (DLC1VQ02:180), the
    Temple of Miraak before its quest (DLC2MQ02:200). The renown poll reports which are open (a missing master keeps
    one closed; none reported = all closed). A closed place is skipped for the next open camp; with none, robbed or
    waking where he fell. camps-hideouts carries the same gates on its camps (`camps::QuestDone`); after the merge one
    table can feed both.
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
  never leader, lore leaders untouched), a life-story line and a memory (before the Greybeards: only "Bested a
  wandering sellsword"); his outfit gains renown (`beatPlayer`), a recruit and the gold. A nemesis gloats: sated (grudge down,
  may forgive) or, Proud / Hothead / sadist, hating more. The defeat goes in the chronicle as `PlayerDefeated` with
  the hold, for the broadsheet and rumours.
- **Hooks** (`World::defeatHooks()`, unset = nothing): `campLocation` (camps-hideouts), `debtorAmong` and `debtRepaid`
  (favours ledger: a debtor who carries him counts as repaid), `followerBond` (followers), `townStanding` (town
  reputation and fear when he is carried into town or jailed).
- **Saves.** One `"defeat"` block (records, a captive in progress, robbers' loot, renown, the title, fame,
  alliances, hive captives); old saves load without it, or without any part of it.
  A save made mid-captivity picks the watch up again on load.
- Not verified in game yet: the fade and its timing, GameHour roll-over past midnight, `SendPlayerToJail` after our
  fade, joining the captors' factions keeping a hostile camp calm, Respawn stepping aside in mode 2. Injuries are
  only told, not applied (downed-nemesis owns injuries).

## The Dragonborn-Breaker: the title, its fame, and the world's answer (branch player-defeat)

Our own design (`core/src/world_title.cpp`, `gb/renown.h`, `data/renown.json`).

- **The gate.** No title until the player is named Dragonborn (Dragon Rising, `MQ104`, completes at stage 160) and
  trained by the Greybeards (The Way of the Voice, `MQ105`, which starts after MQ104 and completes at 160). Checked
  in the masters by the "Complete Quest" flag on the stage's log entry. The plugin's renown poll (every 5 s, and right
  after each load, so a save from before this version gets the gate at once) reports it; the world keeps the flags in
  the save. Before the gate a victor gets a boast and 2 fame, nothing else.
- **The player's renown.** `Game.QueryStat` (the misc stats; names checked in SkyrimSE.exe's own strings: "Quests
  Completed", "Main Quests Completed", "Side Quests Completed", "Daedric Quests Completed", "Questlines Completed",
  "Dawnguard Quests Completed", "Dragonborn Quests Completed", the guild and civil-war counters) and a table of
  specific deeds, each with a weight: the biggest (Alduin MQ305:200, Miraak DLC2MQ06:550, Harkon DLC1VQ08:200 for
  either side, the civil war won = Ulfric's or Tullius's reference dead), large (Harbinger C06, Arch-Mage MG08 =
  the Eye of Magnus, the Listener DB11, the Brotherhood destroyed DBDestroy, Guild Master TGLeadership:200, Nightingale
  TG08A, Paarthurnax killed MQPaarthurnax:50), the Daedric quests by Prince (DA01-DA16), King Olaf's Verse MS05:300,
  Unseen Visions in the Ancestor Glade DLC1VQ06:200, and the story beats (MQ104, MQ105, Alduin's Wall MQ203:280, the
  Throat of the World MQ204:200, the Elder Scroll read at the Time-Wound MQ206:100). Quest completion counts, failure
  doesn't. A win over the player is worth `base x (1 + stat weights x counts (capped) + deed weights)`, capped.
  Left out (could not be verified): the thanes (the Favor25x quests flag no completion stage), the civil-war quests
  themselves (CW, CWFinale, CWSiegeObj: no completion that names the war's end), sparing Paarthurnax (no event).
- **The title.** After the gate whoever beats the player (not a named game NPC) holds it; a new victor takes it from
  the last. Fame grows with each win and each hunter he beats, spreads hold by hold (kin and friends' holds first),
  fades 4% a day once his last deed is a week old; forgotten, the title ends. His name follows his fame: "Dragonborn-
  Breaker", then with Alduin slain "Bane of the Dragonslayer" (150) and "the one who felled the World-Eater's Bane"
  (300). His old epithet comes back when he loses it.
- **The world's answer**, a roll a day each, scaled by his fame (glory hunters and worshippers also by the player's
  renown): **fear** (a coward or rival above him in his outfit steps aside, he rises); **rage** (people loyal to the
  player and those who hated him already hunt him: an off-screen duel, death or a scar); **worship** (the devout and
  drifters follow him: named admirers, men for his outfit, at five a band of his own within it); **glory hunters**
  (the player's own nemeses, hotheads and the proud: a winner takes the title and the fame, so the title can change
  hands again and again, each holder a bigger target); **jealous outfits** send a champion; past 120 fame **his own
  leader sees a rival** (a Rival bond both ways, `powerStruggle` hook). Every one goes in the chronicle (`Title`,
  `Duel`, `Promotion`, `Feud`), so the broadsheet and rumours have it.
- **Alliances that fit his background.** Groups in the data: outlaws (Forsworn, Silver Hand, Reavers, Blackblood)
  court only outlaws and the shady (Thieves Guild, Black-Briars, the Brotherhood, the Morag Tong) and the cult of
  their own faith; soldiers court only their own side (the Imperial or the Stormcloak holds, families and armies) and
  the neutral lawful (Companions, College, Vigilants, Orcs...); the neutral lawful court any lawful side; cults court
  cults of the same or a friendly Prince (the House of Troubles); the Thalmor only Altmer with Thalmor sympathies,
  never a Talos worshipper; dragons, Falmer and rieklings no one. A chance a day with fame and his outfit's strength,
  only with outfits that share ground or whose ground has heard of him (further for a more famous player): +25
  relation, a truce if they were at odds, men; the ally's enemies cool toward his outfit; an army or an outfit twice
  as strong makes his leader see a rival. When he dies or loses the title the alliances he won fade (the relation
  given back), unless he leads the outfit (`outfitTied`).
- **When the player kills him.** Half his fame comes back to the player (`playerRenown` hook for a renown system),
  and his admirers swear revenge (grudge, a Revenge goal, maybe nemeses).
- **Not done:** a band of his own is told, not split off into an outfit of its own (outfits come from the data and
  saves remap them by key; a runtime outfit needs that first), so alliances are always outfit to outfit.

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
