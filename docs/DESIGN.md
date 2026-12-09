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

## Letters and couriers (branch courier-letters, 2026-12-08)

Skyrim's answer to enRAGE's telegrams, written from scratch (no enRAGE code). Core in
`core/src/world_letters.cpp`, tuning in `core/src/rules_letters.h`, game side in `plugin/src/letters.cpp`.

- **Sending.** The player writes a **peace offer** (an apology, gold optional), a **threat**, a
  **pay-off** (gold required) or a plain **letter** to anyone met (`metPlayer`), nemeses first in the
  list. Gold leaves the purse when the letter is sent; refused gold comes back with the reply.
- **Travel.** Hours = 8 + 1.1 × map distance between holds (`world.json` `holdMap`), +48 across the
  sea to Solstheim. The answer is written 2 to 30 hours after arrival and travels back the same way.
- **Reactions** come from tables by temper, hate and traits:
  - Peace: chance by temper × hate, raised by gold, warmth and piety, lowered by repeated offers.
    The Greedy and the Cold take gold; the Proud are insulted by money (grudge up, gold back); a
    Murderous nemesis refuses outright. A recipient may ask to meet, honestly or as a trap: the
    meeting becomes an encounter in the named town (`EncounterKind::Meeting`, non-hostile; a trap
    comes as a town grudge with a crew). Standing him up costs grudge.
  - Threat: cowards mostly back off (some quit the life), hotheads and the proud mostly get angrier;
    the outfit's heat with the player makes a threat more frightening. The Loyal bring it to the outfit.
  - Pay-off: septims per grudge point by temper (the Greedy are cheap, the Loyal dear, the Proud
    refuse); a Murderous grudge only buys down a quarter.
  - Letter: warms an acquaintance; enough regard makes a **pen pal**.
  - Effects ride on the reply and apply only when it reaches the player, so nothing changes
    before the courier has been.
- **Unprompted letters.** Pen pals send news from the chronicle about their own lives (marriage,
  promotion, a duel, a robbery...), about every few weeks, and drift apart without letters. Nemeses
  send rare taunts. A faction with high standing sends a summons, and creditors send debt reminders:
  both through `LetterHooks` (`standing(OutfitId)`, `debtsOwed()`), which the favours and debts
  branch (gb-downed) can fill in. Without the hooks they stay silent.
- **Replies** are lore-flavoured letters signed with name, rank, outfit, town and the Tamrielic
  date, quoting the grievance the writer remembers best.
- **Saving.** Letters, meetings and pen pals save under `"letters"` in the world JSON; saves without
  the key load with an empty mailbox. The archive keeps the newest 300.

**Game side, and why these routes.**

- **Delivery to the player:** when letters have arrived and the player is in a town or an inn (not
  in combat or a dialogue), "A courier found you" with the senders' names; at most every 2 game
  hours. Skyrim's own courier (WICourier) can only hand over items, not show our text, so letters are
  handed over in the plugin; returned **gold** does go through the vanilla courier
  (`WICourierScript.addItemToContainer(Gold001, n)` on the WICourier quest), so the real courier walks
  up with it, with a direct add as the fallback.
- **A courier post in every inn** (the user's request: the player must always have a way to send
  and collect without waiting). While the player is inside an inn, a courier (Skyrim.esm
  `WERoadCourierNord`, no quest attached) stands beside where the innkeeper was placed; he is placed on
  entering and removed on leaving, so nothing is added to the world or the save. Talking to him closes
  his greeting and opens the letters menu with "Collect mail"; gold he hands over goes straight to the purse.
- **Reading and writing:** the letters key (default L, `settings.json` `"lettersKey"`) opens game
  message boxes: Read (paged, unread marked, opening one marks it read), Write (kind → recipient →
  gold → the courier's estimate → send; only in an inn or town), and at a post Collect. Thin on
  purpose: a Letters tab in the future Grudgeborn menu can call the same `Simulation` methods.
- **Deferred: letters as inventory notes.** Needs an ESL with BOOK templates and a hook to supply
  each book's text at read time; not done until that can be made solid.
- `settings.json`: `"lettersKey"` (DirectInput code, default 38), `"courierPosts"` (default true),
  `"courierFindsYouEveryHours"` (default 2).

**Not yet seen in game:** the message box menus, the inn courier's placement and behaviour (he may
idle or wander; he has no packages), closing his dialogue, and the WICourier gold call.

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
6. **Interrogation, routines, funerals, a broadsheet in place of the newspaper, town reputation.**
7. **LoreRim compatibility**: Requiem damage and deaths (bleedout), OBIS / bandit overhauls (more
   factions to map), and follow-compatibility with the OoT bridge later.

## Rules of the road

- Story first: never touch quest NPCs (`ActorInfo::unique`), stay out of dialogue and scenes.
- Everything that touches the sim runs on the main thread. Sinks only queue.
- Tuning goes in `rules.h`. New systems get their own file and a `sim_test` check.
