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
- **The Powers** (kind `power`, world_powers.cpp): the Psijic Order, sixteen Daedric Princes, and Akatosh, Arkay,
  Dibella, Kynareth, Mara, Stendarr and Talos. Each sleeps until a deed wakes it, then keeps a favour score toward
  the player (-100 wrath .. +100 favour) instead of grudges. They have no economy, never go to war or send road
  ambushes, and can't die out. Princes and Divines have no roster. The Psijics are Quaranir and three monks on
  Artaeum, who keep out of Skyrim's life events. What a Power feels shows only sideways:
  - its followers' notoriety for the player (Molag Bal: the vampire covens and the Volkihar);
  - its worshippers' grudges (people whose faith is that deity);
  - an omen in the chronicle about once in eight months while its mood is strong;
  - a one-time mark at deep favour or wrath (the Psijics write your name down);
  - at deep wrath, now and then, it turns a follower outfit on the player.
  Deeds are quest stages the plugin polls (`orLater` also counts a quest already past that stage, for old saves) or
  kill tallies of outfit members, which can need a number of kills before the Power wakes. Every stage number comes
  from the masters (tools/list_quest_stages.py; `--list` prints every quest's name).
  Wired to verified stages: Psijics MG02 50+ (the Saarthal vision) and MG08 200; Azura DA01 100/110 (Star/Black
  Star); Boethiah DA02 40; Clavicus Vile DA03 155/200; Hermaeus Mora DA04 100/105; Hircine DA05 100/105;
  Malacath DA06 200; Mehrunes Dagon DA07 100/150/200; Mephala DA08 80; Meridia DA09 500; Molag Bal DA10
  200/500/550; Namira DA11 100/250/500; Peryite DA13 75; Sanguine DA14 200; Sheogorath DA15 200; Vaermina DA16
  200 (wakes only: its three endings share stage 200); Nocturnal TG09 200; Akatosh MQ104 90+ (first dragon soul);
  Dibella T01 200/205 (Sybil / stolen statue); Kynareth T03 100/105; Mara t02 10+.
  By kills: Arkay (10 necromancers), Stendarr (15 Daedra-servants and undead; killing Vigilants angers him),
  Talos (10 Thalmor), plus favour or wrath for killing a Power's own followers or enemies.
  **Interventions** (`interventions` per Power): with strong enough favour or wrath, an awake Power steps in when the
  player's health drops low in a fight, when a fight starts, or on the open road by day or night. One Power acts at
  most once a week and all of them together at most once a day, never during a conversation. The plugin carries out
  the action, looking every form up by editor ID (all checked in the masters with tools/list_records.py):
  - Psijics: freeze your enemies (Paralyze) when you're about to fall; restore or drain your magicka.
  - Princes: Hircine's spectral wolf, Dagon's Dremora Lord, Boethiah's Ebonyflesh, Mephala's and Nocturnal's
    invisibility, Malacath's and Molag Bal's second wind, Meridia turning the undead, Azura's twilight magicka,
    Clavicus Vile's purse (found or taken), Sanguine's wine, Sheogorath's cheese and rain. In wrath: Dagon's and Molag
    Bal's Dremora, Hircine's werewolf, Peryite's Ataxia, Namira's Rockjoint, stolen gold, drained magicka, fog.
  - Divines: Akatosh slows time, Arkay, Mara and Stendarr close your wounds, Talos Shouts through you, and their
    altar blessings now and then; Kynareth clears the sky, or storms when angry.
  **Mortals and their patrons**: a person may have one patron Power and a favour score with it (saved per person;
  old saves get patrons assigned on load). Most people don't: a faith is mostly habit. A Power keeps count of someone
  only when several things stack (`mortals` per Power): real devotion to its faith, serving one of its follower
  outfits, a fitting people (Orcs and Malacath, Dunmer and Azura, Nords and Talos), temper, vice (Sanguine's drunks,
  Clavicus Vile's gamblers, Molag Bal's sadists), trade (hunters for Hircine and Kynareth), the devout or the sharp.
  About one person in six. Their own chronicle deeds move their favour (duels for Boethiah, robberies for Nocturnal
  and against Stendarr, marriages for Mara, drink for Sanguine, sickness for Peryite, funerals for Arkay). A deed
  another Power loves can win over a lukewarm believer who already suits it. Once the patron is awake, a favoured
  mortal (`mortalInterventions`) may be:
  - spared an off-screen death in a duel, a battle or a sickness (costs favour; goes in his life story);
  - blessed as he comes at the player (Boethiah's Ebonyflesh, Hircine's spectral wolf, Dagon's Flame Atronach);
  - rescued when the player has him nearly beaten (healed, made invisible, or the patron strikes the player:
    Hermaeus Mora's Paralyze, a Talos Shout).
  Killing a Power's favourite costs the player a little of that Power's favour. The plugin carries blessings out at
  spawn and watches rescued NPCs' health (people.cpp TickRescues).
  **Invocations** (`curses` per Power), extremely rare: a nemesis (Vengeful or worse) with at least 70 favour with
  an awake patron may call on it against the player, as one might hire an assassin, but it arrives as an effect:
  "Marcella used their favour with Hircine to send a werewolf after you." It works only if the nemesis stands higher
  with that Power than the player does; it spends 25 of their favour. If the player stands higher, it backfires:
  the Power turns on the asker (30% dead, 40% crippled, else humiliated), they lose 50 favour, and the Power
  likes the player a little more. At most once every 10 days for anyone, and every 45 days per nemesis (about once in
  two months of play while one is eligible). Curses: Hircine's werewolf, Dagon's, Boethiah's and Molag Bal's Dremora,
  Clavicus Vile's and Nocturnal's stolen gold, Sheogorath's butterflies, Peryite's Ataxia, Namira's Rockjoint,
  Mephala's poison, drained magicka or stamina (Hermaeus Mora, Malacath, Sanguine, Vaermina), Azura's fog,
  Kynareth's storm, Talos's blizzard. Arkay, Mara, Dibella, Stendarr, Akatosh and Meridia grant no vengeance.
  **Effect pools** (`pools` per Power): an intervention, curse or mortal intervention may name a pool instead of a
  fixed action, and one effect is drawn at random each time; an action may also be several joined with ";". Sheogorath
  works this way, and is meant to be absurd: it rains cheese wheels, fish, sweetrolls or gold coins on you, you
  shrink to half your size, your legs go very fast or turn to treacle, your gold turns into cheese or butterflies, your magicka
  leaks out as cabbages, chickens or giant mudcrabs fight for you (or giant mudcrabs come for you), thirty cheese
  wheels weigh down your pack, or Brain Rot. In fights he may frenzy, scare off or calm your enemies, or slow time.
  Hircine's "hunt" pool: a werewolf from the leveled list (scales with the player),
  a werebear (Dragonborn, level 25), a pack of five leveled wolves, or two Snow Bears.
  **Other effects**: Hermaeus Mora, pleased, gives half a level's progress in five skills (`learn:5`, never a whole
  level), the inverse of his forgetting. Hircine sends a pack of four spectral wolves to fight beside you for a minute
  (`allies:<NPC>:<n>:<seconds>`: placed creatures in the player's faction, removed afterwards). Malacath gives you,
  and his favoured mortals, the Orc Berserker power. Meridia burns every undead within 25 m to ash (`ash`) when undead
  join a fight you're in (trigger `undead`; essential and protected undead are spared). Mara, when you start talking
  to someone you could marry (trigger `courting`: PotentialMarriageFaction, not already married), may raise that
  person's relationship with you to Confidant (`romance`, via Papyrus SetRelationshipRank), which should open the
  marriage talk without the usual favour first.
  **Forgetting** (`forget:N`, Hermaeus Mora's deep wrath and one of his curses): progress toward the next level in N
  random skills is wiped; the levels themselves stay. The plugin names the skills.
  **Locks and loot** (event triggers `lockpick`, `unlocked`, `open`, `looted`; one roll per event, the usual
  cooldowns). Nocturnal, pleased: opens the lock you start picking (`unlock`, closes the lockpicking screen), or
  you find more in a container (her "luck" pool: 150 gold, five lockpicks or a flawless diamond; it goes straight to
  your pack because the open container screen doesn't refresh). Angry: relocks what you just picked (`relock`) or
  takes back the most valuable thing you took from that container in the last two minutes (`unloot`; quest items
  are never touched).
  Unverified in game: casting shout and disease spells through CastSpellImmediate, and spawned Dremora/werewolves'
  placement. Form lookups by editor ID need powerofthree's Tweaks (as faction lookups already do).
  Ideas, not wired: Vaermina's favour by Erandur's fate (needs an actor check, not a stage); Julianos and Zenithar
  (no quest of their own); Talos through Diplomatic Immunity (MQ201) or the civil war; shrines and blessings as deeds; Dawnguard and Dragonborn Powers (Auri-El, Miraak's Hermaeus Mora).
- Named seats scale with each outfit (officers / soldiers in outfits.json), so the Blades stay a handful.
- Outfits whose master isn't loaded are dropped at load; saves remap outfits by key, so adding or removing one is safe.
- Plain bandits have no outfit: they still get names and grudges.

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
