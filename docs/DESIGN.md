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

## Rumours and the broadsheet (branch rumours-broadsheet)

Skyrim's stand-in for enRAGE's newspaper, in our own design and words (no enRAGE text or code).
Core: `core/src/news.cpp` (`gb/news.h`), with a shared document builder `gb/book_text.h` (Skyrim book markup
or plain text; meant for the courier letters too). Plugin: `plugin/src/news.cpp`.

- **What gets told.** Every rumour and article retells a chronicle entry (or a living nemesis's whereabouts);
  nothing is invented. An entry's worth = notability of its kind (a war or a killing beats a drunk) x a bonus
  for leaders, captains and nemeses x recency (e^-days/6, nothing past 30 days) x closeness by road
  (same hold 1, neighbour 0.55, two holds 0.22, farther 0.08) x 1.3 if the player was in it.
  Holds by road: a fixed table in news.cpp (Solstheim joins Eastmarch by the Windhelm ship).
- **The player is rarely named**: "a stranger", "some sellsword passing through", "a hooded wanderer"...
  Named 8% of the time in taverns, +3% per killing of the last 30 days, at most 25%; the press half that.
  The plugin passes the player's name; the core never guesses it.
- **Determinism.** News draws from its own Rng seeded from the world seed (now saved as `seed`) and the
  question (hold, issue number, rumours told so far), never from the world's Rng: asking for news never
  changes how the world unfolds (sim_test checks it).
- **Innkeeper rumours.** The innkeeper picks among the 12 best candidates for that hold, weighted by worth,
  skipping the last 16 told, and phrases it as gossip ("A carter in from Rorikstead swears...", "Heard it
  from a Khajiit caravan: ...").
  - **Hook chosen: the vanilla Rumors subtype, no ESP.** The masters' rumour topics are DIAL records of
    subtype Rumors (SNAM `RUMO`), spread over many quests (DialogueRiverwood_Revised, DialogueDawnstar, MS13,
    DA07...); the engine gathers them into the one "Heard any rumors lately?" choice
    (`MenuTopicManager::rumorTopicAdded`). The plugin listens to `TESTopicInfoEvent`; when a line of a
    Rumors-subtype topic ends and the speaker is in JobInnkeeperFaction (0005091B) or JobInnServer (000DEE93),
    the innkeeper adds a Grudgeborn rumour, shown as "Name: ..." notifications (cut at ~90 characters).
    Why: an ESP line would need dynamic dialogue text (no vanilla support; a hook into response loading) and
    would be silent without Fuz Ro D-oh; a separate topic would also have to compete with every quest's rumour
    conditions. This way the vanilla voiced line still plays, quest rumours keep working, and nothing in
    the load order changes.
- **The broadsheets.** Four regional papers, each printed every 3 days since 4E 190 (issue numbers in the
  1400s by 4E 201), five septims: *The Solitude Crier* (Haafingar, Hjaalmarch, the Reach), *The Whiterun
  Dispatch* (Whiterun, Falkreath), *The Windhelm Bellman* (Eastmarch, the Pale, Winterhold, the Rift) and *The
  Raven Rock Ash-Sheet* (Solstheim). An issue is built from the chronicle as it stood at press time, then kept
  in the save (last two per paper), so it reads the same later:
  - dated masthead and edition line (Tamrielic calendar);
  - front page: up to three headlines of the region's last four days, topped up from across Skyrim, with
    datelines ("RORIKSTEAD, 25th of Last Seed"), a lead, a coda and a witness quote from a generated local
    ("a fletcher of Riverwood"); "All quiet on the roads" when nothing happened;
  - "The Stranger on the Roads": the player's deeds of the week;
  - "From the Fronts": running wars (days, battles, dead per side), truces and peace;
  - "Overheard in the Taverns": marriages, brawls, jailings, sickness, grief;
  - "Wanted": the player's nemeses (posted by the Jarl of the hold they were last seen in, for "threats
    against travellers", never naming the player), then outlaw chiefs of the region (not locked lore leaders);
  - "Notices of the Dead": deaths of the last five days in the region, rites two days after the death at
    the hold's Hall of the Dead from midday until dusk, mourners named by kinship. The player's own dead first.
- **Funerals you can act on.** When the player stands in that Hall of the Dead during the rites
  (`PlayerState::hall`, from the player's Location: Whiterun 0001F876, Solitude 000200A1/0002008C, Markarth
  00024016, Riften 00022644, Windhelm 000209EF, Falkreath 000200C7), the funeral plays out once: the living
  mourners are spawned in the hall, paying respects eases each mourner's grudge (Offense::Defused), and a
  Vengeful nemesis among them is there glaring; a Murderous one comes hostile. Hjaalmarch, the Pale and
  Winterhold bury in Solitude or Windhelm; Solstheim's dead go to the ancestral tombs (printed, not actionable).
- **Buying and reading.** After an innkeeper told a rumour, or after talking to a courier (WICourierNPC 00039F83,
  WERoadCourier* 001065EE-F0), a message box offers the hold's issue (Buy and read it / Not now); the gold goes
  to the seller; an owned issue offers "Read it" for free. The reader is the game's own Book Menu, opened through
  the engine function every book open goes through (`BookMenu::OpenMenu_Impl`, Address Library 50122/51053,
  present in the 1.6.1170 database), given the issue's text; a vanilla book that teaches nothing
  (Book1CheapOlafAndTheDragon, 000EB090) lends it its look. No TESDescription hook and no Dynamic Book
  Framework needed. Not an inventory item yet: that hook is a small ESP with a "Broadsheet" BOOK whose text
  comes from `Simulation::broadsheet()` when the menu opens.
- **Seam.** `Simulation` gained `setPlayerName`, `rumour(hold)`, `broadsheet(hold)` (`BroadsheetInfo`: paper,
  number, price, owned, book and plain text) and `broadsheetBought`, as non-pure virtuals (a backend without
  news says nothing). `PlayerState` gained `hall`. World saves `seed` and `news` (issues, bought, funerals held,
  rumours told).

Unverified in game: the topic event firing at the end of a Rumors line; notifications showing during dialogue;
the message box's warning type and depth (10, 4); the Book Menu taking the text and paginating long issues;
spawning mourners inside a hall (only people with a known actor base spawn, as for encounters).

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
6. **Interrogation, routines, couriers in place of telegrams, town reputation.** (Rumours, the broadsheet
   and funerals: see above.)
7. **LoreRim compatibility**: Requiem damage and deaths (bleedout), OBIS / bandit overhauls (more
   factions to map), and follow-compatibility with the OoT bridge later.

## Rules of the road

- Story first: never touch quest NPCs (`ActorInfo::unique`), stay out of dialogue and scenes.
- Everything that touches the sim runs on the main thread. Sinks only queue.
- Tuning goes in `rules.h`. New systems get their own file and a `sim_test` check.
