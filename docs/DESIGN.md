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

## Followers (world_followers.cpp, follower.h)

Followers live in the world as much as the player does.

- **Blame.** The plugin credits a hit or a kill to a follower when the attacker is a player teammate or in
  CurrentFollowerFaction (summons excluded). If the player struck the same victim in the last 15 s, the blame is shared:
  player and follower each take 60% (`rules::kSharedBlame`). Otherwise the follower alone carries it: the victim, his
  witnesses and his grieving kin hate the follower (`Person::followerGrudges`), not the player. The victim's outfit
  heats up toward the follower (`Follower::outfitHeat`) and only a little toward the player ("a man's follower is his").
- **Grudges against a follower** use the same breaking points and hate levels as grudges against the player, fade the
  same way, and can make a nemesis who swears to make the follower pay.
- **A follower's own grudges.** Whoever hurts a follower is remembered (`Follower::hatred`); beat him down twice and you
  are his nemesis. When he sees his nemesis he says so (a notification, at most once a day), and when that man is
  spawned near the player, the follower attacks him (`SpawnRequest::avengerRef`).
- **Encounters.** A follower's nemesis comes for him while he travels with the player (own tension, about a third as
  often as the player's; the spawn is aimed at the follower via `SpawnRequest::targetRef`). A dismissed follower can be
  ambushed where he was left (4% a day per nemesis); that only reaches the chronicle: the follower wounds or kills his
  attacker, or is laid up for a few days with a scar. Follower deaths stay with the game.
- **Reputation.** Renown for outlaws, monsters and dragons; infamy for lawful men (armies, orders, guilds, families);
  per town or hold too (`places`, the same `Standing` model as the player's). Fame steps (50/120/250) get a chronicle line. Deeds earn a title shown only in Grudgeborn's
  own text, never on the actor: Dragonbane, Grudge-Ender, Kinslayer, Bandit-Bane, the Unbroken, the Merciful,
  Light-Fingers, the Red, the Bold (`rules::followerTitle`, first match wins).
- **Saves.** Followers and follower grudges are new keys; saves from before simply lack them and load as player-only.

Unverified in game: the teammate scan (Serana, Hearthfire housecarls, mod followers in CurrentFollowerFaction), the
20%-health "downed" guess for a follower beaten into bleedout, and StartCombat on a freshly placed actor.
Not yet fed by the plugin: robbery and mercy by followers (the core counts them when told).

## The player's reputation, witnesses and kindness (world_reputation.cpp, reputation.h)

- **One model.** `Standing` = renown, infamy, fear, per place (the town the deed happened in, or the hold outside towns).
  The player's live in `PlayerRecord::places`, a follower's in `Follower::places`. `describe()` turns one into a word
  ("liked", "a hero", "distrusted", "feared"...). The plugin logs the best-known places in the world summary on every
  load; `Simulation::standings()` is the hook for the later map/UI.
- **Crime witnesses.** When Skyrim counts a crime (tracked stats: Murders, Assaults, Items Stolen, Pockets Picked,
  Trespasses, Horses Stolen), the plugin finds bystanders within ~35 m who detect the player: not guards (they are the
  law already), not followers, not anyone fighting him. Each witness reacts by temper, crime and how he feels about the
  player (`rules::witnessOdds`; a nemesis always talks, a friend looks away): **report** (a few hours later the guards
  hear of it: extra bounty on top of the game's own, `rules::reportBounty`, more infamy, and his kin and friends hear it
  too), **fear** (the town's fear rises) or **quiet**. Every witnessed crime costs infamy in that town either way.
  A successful Speech intimidation or a bribe before the report stops it; intimidated proud or hot-headed men keep a
  grudge for it. Named game NPCs can witness too: they never become Persons; their temper comes from their reference.
- **Good deeds** raise renown where they happen: rescues (the player's side kills someone who was fighting a bystander),
  charity (gold handed over in dialogue with a beggar), healing a hurt NPC with a restoration effect, clearing a
  location (Skyrim's cleared-location event; if it is an outfit's camp, the camp is emptied for 30 days and the outfit
  is angry), mercy (from the downed-nemesis work after the merge). The one helped remembers it.
- **Small kindnesses** (`World::kindness`: Drink, Coin, Gift) soften a grudge, warm a stranger (`Person::regard`) and
  feed the town's renown a little. A small payment to an innkeeper or server counts as a round for up to four people
  close by. They are plain events, ready to feed the favour ledger from the downed-nemesis branch after the merge.
- **The player's page** (`PlayerRecord`): standing per place, the furthest main quest step (world.json `mainQuest`, quest
  IDs and titles read from Skyrim.esm), counts of crimes seen/reported/silenced, rescues, charity, heals, cleared camps,
  kindnesses. Followers carry `daysWithPlayer` for the companions list.
- **Saves.** `player`, `reports` and a person's `regard` are new keys; older saves load without them.

Unverified in game: the tracked-stat names firing when the crime happens (and only then), `RequestDetectionLevel` as
"saw it", the innkeeper round heuristic (renting a room costs about the same), gold handed over in dialogue showing up
as a container change with no destination, the healing filter, cleared-location timing, and `ModCrimeGold` adding to
the right hold.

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
