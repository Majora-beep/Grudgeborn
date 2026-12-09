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
  (Battle-Born, Gray-Mane, Black-Briar, Shatter-Shield, Cruel-Sea); the necromancers; the warlocks under the Caller
  (Fellglow Keep is theirs; conjurers and elemental mages in `WarlockFaction`, while anyone also in `NecromancerFaction`
  stays a necromancer); the cannibals
  of Namira, the Hunters of Hircine, Peryite's Afflicted; the Khajiit caravans; the Alik'r (see below); the Rieklings and the Thirsk tribe; the
  Frostmoon pack (Majni's werewolves at Frostmoon Crag, Hircine's own: they keep to themselves unless provoked).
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

## Wiped out by the player (`core/src/world_wipeout.cpp`, 2026-12-08)

Some outfits can be destroyed outright, but **only by the player** (and his followers: the death sink counts teammates
and commanded actors as the player's side). Every other outfit is endless: hit as hard as you like, it regroups.

### Which ones, and why (`"wipeable": true` in outfits.json)

| Wipeable | Why |
|---|---|
| the Forsworn | A movement with a finite number of redoubts and one king; the Reach can be pacified. MS02 250 (Thonar's pardon for killing Madanach) counts as killing him. |
| the Silver Hand | A band of hunters with a few forts; the Companions questline already guts them. |
| the vampire covens, the necromancers, the warlocks | Scattered covens and cells, not a people: hunt every one down and they're gone. |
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

## Mercy: a beaten man at the player's feet (`core/src/world_mercy.cpp`, `plugin/src/mercy.cpp`)

Who goes down instead of dying is rare, so Skyrim's own combat stays as it is (`World::goesDown`, `DownGate`, numbers
in `rules.h`, switches in `Data/SKSE/Plugins/Grudgeborn/Grudgeborn.ini` [Downed]):

- **Who can**: nemeses; men whose grudge was already strong (60% of the breaking point) *when the fight began* (the
  plugin snapshots the grudge, and whether the world knew him, at the first blow, so blows in this fight never count);
  men mending or honour-bound; and, only in DownedMode 3, a few men the player met before this fight, by temper (1-6%,
  cowards highest, x YieldChanceScale). A first meeting never goes down.
- **Never**: creatures, undead, dragons, Falmer, Rieklings; the game's uniques, essentials and protected actors;
  followers; anyone in a fight with more than 4 enemies (MaxHostiles), unless a nemesis; anyone downed in the last 30
  minutes.
- **Global limits**: one downed man at a time (a nemesis too); 10 real minutes between downings (CooldownMinutes; a
  nemesis ignores it). When one goes down, everyone else loses the flag at once.
- **DownedMode**: 0 off, 1 nemeses only, 2 nemeses and strong grudges (default), 3 plus the rare yields.
- Measured (sim_test): men met before with no grudge, mode 3: 62 of 1000 cowards and 13 of 1000 proud men yield; a
  brawl of 50 strangers met before, all hating the player by its end: 2 go down; first meetings: 0 of 200.

The plugin sets the engine's per-actor essential flag on those who qualify right now, and pins their health at 1: a blow that takes one to 1 or below sets him to exactly 1 and puts him in bleedout
(`Actor::SetLifeState`), and while he lies there he is held at 1 every tick, so a burning or poison tick or a follower's
blow can't kill him and he can't regenerate. The essential flag stays as the backstop for a blow that lands before the
hit sink runs. `kNoBleedoutRecovery` holds him down while the player decides:

- **Strike** with a weapon or spell: he dies. A punch or shield bash only kicks him while he's down (`strikes`).
- **Walk away** (25 m) or leave him two minutes: spared; he gets up with some health and runs.
- **Heal** him: a restoring spell cast on him, or a potion given from the choice box (counts for more).
- **Rob** him: anything taken from his inventory, by pickpocket or "Search" in the choice box.
- Activate near him opens the choice box (Finish it / Search / Give a potion / Let live).
- **He talks** (`World::downedLine`, tables in `rules.h`): by temper, and by whether he hates you. A coward begs ("Spare
  me, please!", "I won't ever come after you again, I swear it!"), a proud man won't ("Go ahead, do it."), a hothead
  curses you. Beaten before, he says so ("You again..."); kicked, he answers that too. HUD lines for now, no voice.

How it lands (`rules::mercyDelta`, tables `[temper][hate]` in `rules.h`):

- Sparing softens cowards, the loyal and drifters; it humiliates the proud, and hotheads who already hate you. The
  deeper the hate, the less a kindness moves him. At Murderous, spare and heal lowers it only slightly, but any spared
  man needs days to mend (`restUntil`) before he comes again: wounds, plus thinking over a kindness that moved him.
- Healing on top of sparing softens further, except the proud: patched up by the one who beat him.
- Spared and robbed is worse than either (not even worth killing, only robbing): it always makes a man who hates you
  angrier. Healed and robbed: the Cold and Greedy call it a fair trade; others take it as an insult. Taking his weapon
  and the value taken add more; kicking a beaten man too.
- Repeated mercy pushes further the same way: a growing debt for those who soften, growing humiliation for the proud.
- Seen by his own people: softening counts less, shame counts more.
- Outcomes: Softened, Rested, Humiliated, Enraged, LifeDebt (sworn off the hunt; void if you wrong him), ResentedDebt
  (the proud: honour holds his blade for 30+ days), Broken (cowards leave the life), Forgiven. Strangers spared can owe
  you their lives too.
- **Marks for life**: a spared man may carry an injury chosen by what beat him (blade: scarred face, maimed hand; mace:
  limp, crooked jaw; fire: burns; frost: frostbitten fingers). Healing lowers the odds, kicking raises them, every
  beating risks more. He gets a name for it ("One-Eye", "the Lame") if he has none, and a limp, a maimed hand or one eye
  weakens him (`might`).
- **Stronger or weaker**: a close fight (player low on health, a long fight) teaches him: hotheads, the proud and the
  cold come back stronger. A one-sided beating breaks the nerve of cowards and drifters. `might` (-3..+5) scales his
  health and skills when he is spawned again.
- **Abandoning hope** (a low chance, only after a one-sided beating): he gives up the hunt, comes to worship you, or
  turns schemer: never comes in person again but pays gangs and assassins every week or two (their heat for the player
  rises, so their crews come instead).
- **Cowards rarely come themselves**: a coward whose grudge would make him a nemesis turns schemer instead, 85% of the
  time (`kCowardSchemes`): he pays others, as above. And if he sees the player in his town, he may (12% a day, then not
  for 10 days) pay a guard to accuse the player of theft, pickpocketing or trespass: a bounty in that hold by his hate
  (40 / 100 / 250), added to a nearby guard's crime faction (`TESFaction::ModCrimeGold`, non-violent). The player
  catches sight of him slipping away, or, if he has the nerve (`rules::gloatChance`: hate and strength embolden him,
  every beating the player gave him takes some away), he's standing beside the guard when the guard comes for the
  player, clapping, cheering or laughing (vanilla IdleApplaud2-4, IdleApplaudSarcastic, IdleCivilWarCheer, IdleLaugh).
- **Cheating death** (about 1 in 100 kills of someone who'd have gone down): logged like any death; 20-45 days later
  "X, whom you left for dead, is alive", angrier, usually scarred.
- Off-screen, the world's own fights use the same marks: a duel loser may live with an injury (the winner may grow
  stronger, and `might` tips duels), and a named man in a battle may be carried off wounded instead of killed.

Not verified in game yet: the bleedout hold and release (essential flag, health pinned at 1, SetLifeState,
kNoBleedoutRecovery), whether the crosshair
picks a downed hostile (the choice box falls back to the nearest one within 4 m), KillImmediate crediting, the potion
removal, and the flee after release.

## Favours and debts (`core/src/world_favors.cpp`, `plugin/src/favors.cpp`)

A ledger of who owes whom (`World::ledger`). A party is the player, a person or an outfit (`PartyKind::Follower` is
reserved for the followers work). Each entry: debtor, creditor, favour (0-200), kind (Life, Rescue, Bail, Gift,
Healing, Service, Loan), where it came from, when it was made and last paid on; loans also carry septims owed, a daily
rate, a due date. An outfit's standing with someone (`World::standing`) is its own debt plus its members'. Every number
is in `rules.h` (the favours section).

**Earning it.**
- A rescue: A kills C while C is fighting B (C's combat target at the moment of death), and B and A aren't hostile to
  each other. B owes A (x gratitude by temper); a life debt if B was in bleedout or under a quarter health. B's outfit
  owes A a quarter of that, and C's side holds it against A. Player to NPC, NPC to player, NPC to NPC (near the player
  only); followers' rescues are left for their own records.
- **Word spreads**: a rescue by the player that someone else saw raises his renown in that hold (+10, +20 for a life;
  fades 0.2 a day) and cools the rescued's outfit (heat -10, and it owes a little more). The next day the taverns tell
  it ("In the taverns of Whiterun they tell how you saved ...").
- Saved by the one he hates: most soften; the proud and hotheads owe it resentfully (see below).
- A gift or help to someone the player doesn't owe: he owes a little.
- The mercy debts are ledger entries (sworn 100, resented 60); old saves get theirs converted on load.
- An honourable enemy who spares the beaten player (`recordSparedPlayer`) is owed a life.
- Off-screen: comrades in a war save each other; a third outfit holding the contested hold and friendly to the defender
  relieves it, and the defender owes it.

**In person only.** A debt is repaid when the debtor is near the one he owes:
- To the player: a loaded debtor within 30 m (`kRepayRange`) or in the same interior cell; or a sim person last seen
  in the player's hold, whom the game brings into the scene (`RepayAction::bringIn`: an actor in the world is moved in
  behind the player, otherwise one is placed). Hospitality: the same inn. Muscle: in the hold of the ambush. Influence:
  there, or in the hold, when the guard comes. Information: told in person, on crossing paths or catching up on the
  road. Coin: handed over in person. Life: right there.
- NPC to NPC (off-screen): last seen in the same hold (5% a day x haste, 15 favour).
- Outfit to outfit: sharing ground (`sharesGround`: 3% a day, 100 septims sent over); in a war, an indebted outfit sends
  men only if it holds the contested hold.
- No repaying from afar: a debt whose parties never meet only fades. (The courier idea was dropped.)

**Fading.** Daily, by the debtor's temper: the loyal keep it (0.1), the greedy (1.5) and cold (1.2) forget fast; life
debts fade at half speed, outfits slowly. The player's own debts don't fade: the creditor's patience runs out instead.

**Timing by temper** (`kRepayWeight`, `kRepayHaste`): the proud repay first chance they get (x3 in passing); the cold
never in passing, only at a fitting moment (an inn, an arrest, a lost fight, an ambush); cowards only in safe ways
(coin, warnings, a room, a word with the guards), never muscle or a fight; hotheads repay with violence (muscle and
fights, x1.5), never coin or tips; the greedy are slow with coin.

**Paying back**, picked by the debtor's means:
- **Hospitality** (5 favour): in the same inn, he pays room and drink (15 gold).
- **Information** (15): crossing paths, word of where a nemesis was seen; or, one of the outfit sending an ambush or a
  well-connected man (covert outfit, gang, guild, greedy, drifter) in the hold, he catches up with the player and warns
  him (the ambush is called off, or he names who sent it).
- **Muscle** (25): ambushed in his hold, he comes to the player's aid (a teammate for the fight).
- **Influence** (1 per 25 gold of bounty, 10-80): a guard comes for the player in a hold where the debtor's outfit has
  ground and pull (a hold's own, a family, a guild, or he's a captain or better): the bounty is paid
  (`TESFaction::SetCrimeGold`) and the guards stand down.
- **Coin** (gold / 8): crossing paths, a lieutenant or better, or one of a rich outfit, presses a purse on him.
- **Life** (50, only with 40+ owed): the player under a fifth of his health with the debtor right there: he pulls him
  out (half health back) and joins the fight.
- Repaying uses up favour; a big debt pays several times. At zero: "We're even."

**Debts outlive people.** A dead creditor's claim passes to his nearest kin, scaled by 0.75, and the patience starts
anew ("Grimvar saved your life"). A dead debtor's kin honour it by temper (loyal 85%, greedy never). Heirs repay only
in person too.

**Loans** (`World::borrow`, `payDebt`, `pollCollectors`). The Black-Briars, the Thieves Guild and the Khajiit caravans
lend (up to half their money, at most 2000, 1% a day), and so do greedy men of rank (500, 2% a day). Interest compounds
daily; 14 days to pay. Overdue: the lender's outfit (or a gang a lone lender hires) sends collectors every 3 days, as
an encounter (`EncounterKind::BountyHunters`) that comes before any other. Paid in full: standing with the lender rises
(less if late). Paying from afar is fine.

**Selling a debt.** A creditor short of coin (greedy, or his outfit poor) may sell what the player owes him to a gang in
his hold (2% a day): it becomes a loan at 3% a day, due in a week, and the gang collects its own way (its heat rises
each time).

**Debts the player owes.** A kindness pays them back; saving one of the creditor's crew pays a share. Ignored past his
patience (greedy 8 days ... loyal 45) a debt becomes a grudge: "ingrate". Wronging him turns what's owed into grudge.
Killing one who spared the player's life earns "Oathbreaker".

**Standing unlocks** (`World::perks`, `holdPerks`): standing = what the outfit owes the player, less half its heat (plus
renown, for a hold's own outfits). 60+: a safe haven (its men stand down unless the player struck them in the last
minute). 30+: a discount at its merchants (0.2% per point, up to 25%, given as a temporary Speech bonus while
bartering). 50+ for a hold's own outfit or a family with ground there: its guards look the other way on minor crimes
(a non-violent bounty of up to 100 is put back).

**Patrol aid** (`World::aid`, `patrolHelped`, `patrolArrives`; plugin `favors.cpp` AidTick; INI [Aid]). Armed men of an
outfit (not Families, not the College), loaded, not civilians, not fighting someone else and not hostile to the player,
join his fight against his attacker: `StartCombat` on the attacker, never a teammate; the game runs the fight. Aid
standing = ledger - heat/2 + renown in the outfit's own holds:
- under 15: they ignore it. 15+ friendly: only against their enemies (relation -30 or below, or a running war),
  creatures and undead, and outlaws (gangs, cults, hordes) if they are lawful. 40+ allied: against anyone who attacks
  him, from 60 m. 75+ sworn: from 100 m, and an officer among them calls the rest of his outfit from 150 m.
- Never against their own, their allies (relation 40+), or the law of their own hold when he's wanted. Lawful men (hold
  guards, armies, orders) never help when he struck first; others only if sworn.
- Afterwards they stop and go back to their packages. The outfit's heat drops 3 and the named men there hold 5 less
  grudge. Men lost in a reckless fight (he started it, or half of them fell) cost 6 heat each, and unnamed losses come
  off the outfit's men.
- Sim patrols: fighting on a road (outdoors, no town, dungeon or house: Skyrim has no road flag), every 20 s there is a
  4% chance (PatrolChance) that an outfit holding that hold, which would join, sends 2-4 men (sworn +1), at most once
  per 12 game hours. Named lieutenants and soldiers whose actor is known come themselves; the rest are placed from the
  same actor base and removed once 80 m from the player.
- Measured (sim_test): standing 50, a good fight 51.5, then a reckless fight with 2 lost 47.

**Turncoats** (`World::turnChance`, `turncoat`, `turncoatSurvived`). Each known man of a helping patrol is judged on his
own, once per fight: one who hates the player may attack him while his comrades help. The chance grows with his grudge
(none below 35% of his breaking point unless he hates) up to a temper cap: hothead 20%, proud 12%, greedy 8%, cold and
drifter 10%, coward 4%, loyal 3%. It goes up with few comrades (x1.6), comrades busy (x1.15), the player alone (x1.2),
hurt (x1.3) or losing (x1.6); it is capped at 90%.
- A cold man turns only when it's safe; a coward only when the player is under 30% health.
- A nemesis in the patrol turns on his own grudge (60% base). If the outfit is sworn to the player, his comrades hold
  any man back (x0.3).
- A man who owes the player, an unknown man, or one with no grudge never turns.
- His comrades then turn on him (by aid level: friendly 25%, allied 50%, sworn 80%) or look away.
- The breach is in the chronicle and the taverns.
- Killed by the player within 6 hours of turning: the outfit gains a tenth of the usual heat (his kin react as kin do).
- If he lives, he becomes a nemesis by temper (hothead 70% ... coward 15%), or at least holds 15 more grudge.
- Measured (sim_test): a hateful hothead in an allied patrol, alone with the player at 60% health, turns in 95 of 400
  fights. Killing a guard costs +5 heat; killing a turncoat costs +0.5. Of 20 hotheads at 35% grudge who turned and
  lived, 13 became nemeses.

**The mercy ideas, folded in.**
- A sworn debtor repays: aid, a warning, a gift (above).
- A resented debtor won't buy you a drink, but he clears his debt by saving the player once: "Now we're even. Next time
  we meet, it's with swords." Then he hunts with honour.
- Under pressure: a sworn debtor whose outfit's heat for the player is 40+ may break his oath (he becomes "Oathbreaker",
  a nemesis again, in shame) or, if loyal, leave his outfit rather than break it.
- Indebted officers soften their outfit's heat (1.5 a day each); an outfit whose leader owes the player his life keeps
  its heat at 25 or below unless provoked.
- Debts between outfits and between their men raise relations; an outfit 30+ in a warring outfit's debt, holding the
  contested hold, may send it men.

**Great men send others** (`World::shapeEncounter`, after `pollEncounter`). A nemesis who leads an outfit sends his
people instead of coming 70% of the time (a captain 50%, a lieutenant 25%; +15% if his outfit is rich, a family, or a
guild he leads). He sends his best: officers first, then the strongest (`might`). When he does come, he brings an
escort of his best (leader 4, captain 3, lieutenant 2, +1 if rich). A Companions leader sends Companions, or rides with
them.

Plugin triggers (`plugin/src/favors.cpp`): rescues from the death sink (C's combat target; witnessed if another NPC is
within ~28 m), crossing paths every 15 s out of combat, inns by the LocTypeInn location keyword, arrests when a guard
opens dialogue while the player has a bounty with his crime faction, near death from the player's health in combat,
framing in town, safe haven and guards looking away every 3 s, the discount on BarterMenu open/close, allies and
bring-ins through `GameApi::spawnNear` (teammates, released 20 s after the fight). Gold through `GameApi::giveGold`.

Not wired yet: borrowing and paying back in game (the core API and `Simulation::borrow`/`payDebt` exist; no dialogue or
menu calls them yet); a rescue by driving the attacker off (only kills count); an honourable enemy sparing the downed
player (the player never goes down yet); earning favour by paying someone's bounty, curing or healing a stranger (the
core's `owe()` takes them; no game triggers); hospitality by placing a debtor in the inn (only one already there pays).
Spawned collectors and sent men need actor bases the game knows (people met in the world), like every encounter.

Not verified in game: every trigger above. In particular the death sink seeing the dead man's combat target still set,
SetCrimeGold clearing the bounty mid-dialogue and closing the dialogue, the teammate flag making an ally fight and then
let go, MoveTo for a brought-in debtor (and a gang debtor turning hostile once released), StopCombat holding for a safe
haven, the Speech bonus as a discount, SetCrimeGold putting back a minor bounty, and the inn keyword on modded inns.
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
## The X-ray log (2026-12-08)

Grudgeborn's take on an X-ray log: our own design and code, none of enRAGE's. Every hit the player or a follower lands
on a person or an animal is measured, traced through a body model, named, judged and logged with the skeleton's pose.

- **Measuring the hit** (`plugin/src/xray.cpp`). A TESHitEvent sink records handles and the health at the event; the
  rest runs as an SKSE task on the main thread:
  - weapon, arrow/bolt or spell from the event's source (weapon type; WeapTypeWarhammer; a spell's resist actor value for
    fire/frost/shock; creatures' unarmed hits are claws). Enchantment and poison hits are skipped (the weapon's own hit is
    logged). Power, sneak, bash and blocked come from the event, critical from HitData. Spells that hit every frame log
    once per 1.5 s.
  - the hit point, best source first (`Entry::source`): **impact**: the projectile's own `ImpactData` from
    `Projectile::Manager` (shooter = attacker, collidee = target, newest unused arrow): `desiredTargetLoc` is the point,
    `-negativeVelocity` the direction (sign checked against the shooter's side), and `colObj->sceneObject` the bone node
    of the Havok body it struck, which decides the part outright; **hitdata**: the target's
    `MiddleHighProcessData::lastHitData` (`hitPosition`, `hitDirection`) when its aggressor is this attacker and the
    point is within 400 units; **weapon**: the attacker's WEAPON/SHIELD node put on the nearest body capsule; **guess**:
    the torso from the attacker's side.
  - damage from HitData's `totalDamage` when it is this hit's, else the health lost; health before / after / max.
  - the skeleton: every node under the actor's 3D whose name is a body bone (`gb::xray::classifyBone`: NPC, creature
    and horse naming, gear, fingers, twist and physics bones left out), world positions, nearest body parent.
- **The body model** (`core/src/xray.cpp`, headless). Capsules round the bones (radii scaled by the body: height for
  people, neck-to-pelvis length for beasts), organs as spheres placed off the spine chain (brain, throat, heart, lungs,
  liver, stomach, bowels) and the spinal column as capsules behind it. Humanoid or quadruped is read from the bones (a
  horizontal spine). The shot is a ray from the entry point: how deep it goes depends on the weapon, the damage and the
  attack (arrow 12 + dmg/4 units up to 36, bolt deeper, blades 9-14, blunt 4-6, magic only the surface; power,
  critical and melee sneak go deeper, blocked hits much less). Organs on the path are listed in order; an exit wound is
  where the path leaves the body for good. Bones: skull, ribs, spine and long bones pierced by arrows near the axis,
  hacked by axes, or broken by blunt force past a threshold per bone (bigger beasts, bigger thresholds). Knees and
  elbows are told apart from thighs and forearms.
  The proportions are hand-tuned against Skyrim's skeletons and checked only on made-up ones so far.
- **Words** (`describe`): wounds by weapon kind and what was hit ("arrow through the left lung", "skull cracked by a
  warhammer", "spine severed by a battleaxe", "throat cut", "left forearm broken by a mace", "face burned by fire"),
  a severity (graze .. fatal), a verdict for people ("clean kill through the heart", "mortal wound - bleeds out
  without a healer") and a hunter's verdict for animals (clean / good / fair / poor / lucky / wounded: "Gut shot - it ran
  off to die slow somewhere. Aim behind the shoulder.", "Wounded and ran - the left hind leg."), and a survivor's story
  line with `{by}` and `{his}` ("took an arrow in the left knee from {by}").
- **Wounds and scars** (`core/src/world_xray.cpp`). A shot person who is one of ours (or a stranger the player just
  hurt) keeps the wound (`Person::wounds`, up to 16, the slightest forgotten first). Once he has lived 12 hours past it
  (or at once when downed), fresh wounds become scars: the two worst of a fight become lines in his story and memories,
  a serious one adds a scar and a little grudge, a spine wound may cripple him, and a grievous one goes in the chronicle
  ("... took a bolt through the left lung from the Dragonborn - and lived."). The dead keep theirs as the record.
- **The X-ray comes true.** An arrow or bolt through a wild animal's brain, heart or spine (`vitalShot`) drops it where
  it stands through `Actor::DoDamage` credited to the shooter, so the death, loot, crime and skills go the game's own
  way and Requiem's rules still apply to the hit itself. Followers' horses and companions are never game. Beasts with
  more health than `fAnimalMaxHealthForDrop` (mammoths) only take extra damage, and an arrow can't reach a giant's
  heart anyway. The people version (a sneak arrow through the skull, never essential or protected) is off by default.
  All in `Data/SKSE/Plugins/Grudgeborn/Grudgeborn.ini` `[XRay]` (`data/Grudgeborn.ini`).
- **The log.** `World::xrayLog()`, saved in the world JSON under `"xray"` (a bone-name table plus each entry's pose as
  flat integers), kept to `WorldSettings::xrayCap` (iLogCap, 200). Each entry: who (person id, game ref, name,
  race/species), the attacker, weapon, flags, damage, health, killed/dropped, the point's source, region and part,
  organs, broken bones, entry/exit/direction and the **pose**: every body bone in the actor's own frame at the moment of
  the hit (x right, y forward, z up from the feet, whole units) with its parent, enough for a menu to draw a turnable
  skeleton with the shot path. Readable copies: `Grudgeborn_XRay.log` next to the SKSE logs (rewritten from the save
  on load, appended per hit), `Simulation::xrayText()`, and `tools/xray_view.py` (prints a saved world's log; `--html`
  draws front and side views of each pose with the path).
- **Seam**: `GameEvent::Kind::Shot` with an `xray::Entry`; `GameApi::xrayLogged` and `Simulation::xrayText` have
  defaults, so other backends needn't implement them.
- **Unverified in game**: that `ImpactData` is still on the projectile when the hit event's task runs, the sign of
  `negativeVelocity` (guarded), that `colObj->sceneObject` is the bone node for actors' Havok bodies, whether vanilla
  melee fills `lastHitData->hitPosition` usefully (Precision-style mods are expected to), whether the hit event comes
  before or after the damage (both handled), and the organ proportions on real skeletons (wolves, deer, elk, horses,
  bears, sabre cats). The plugin logs every measured hit to Grudgeborn.log (`xray:` lines with the source, point,
  direction, bone and raw health) so this can be checked in one session.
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
  warlocks, the Daedric cults, the Falmer, the Rieklings, the Reavers... Their men may be killed without a bounty; every spawn the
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
  - **Quest-sealed places** (camps: `camps.json "gate"`, the one table camps-hideouts uses too; `defeat.json
    "campGates"` only for his places that are no camp, Irkngthand): no captor takes him where a quest must open the way first, or he could wake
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

## Gear: what they wear, and how it gets better or worse (branch gear-progression, 2026-12-09)

Inspired by the idea of RDR2's enRAGE that enemies are kitted out by what they've been through; no code or files of
it. Core `core/src/world_gear.cpp` (tuning `core/src/rules_gear.h`, types `gb/gear.h`), data `data/gear.json`,
plugin `plugin/src/gear.cpp`, resolver `tools/resolve_gear.py` (writes `data/gear_forms.json`).

### The model
- **Gear lines** (`gear.json "lines"`): an ordered list of tiers per kind of kit, made of vanilla forms only, each
  piece checked against the masters by `tools/resolve_gear.py` (339 forms, 0 missing). Bandit (hide → fur → iron →
  banded/steel → steel plate → dwarven/orcish → ebony), Forsworn (bones and hide, never plate), Legion, Stormcloak,
  Thalmor, Orcish, Nord, Falmer (Dawnguard tiers), vampire, necromancer, warlock, cultist (Dragonborn), Mythic Dawn,
  Dawnguard, Companions (Skyforge steel → wolf armour), mage robes, thief, Brotherhood, Morag Tong, Penitus, Blades,
  Redoran (Dunmer Reavers too), Skaal, Alik'r, caravan guards, hunters, the ragged (Afflicted, Namira's). A tier has
  `items` (`A|B` alternatives, picked per person by a hash of his id, so the same man always draws the same pieces),
  a `rank` on the `materialRanks` scale, `materials` (vanilla material keywords: for modded stand-ins), `requires`
  (a DLC master), and `byRace` overrides (Orcs in orcish, Dunmer in chitin, Nords in Nordic where it fits).
- **Who wears which line** (`"outfits"` → `"holdGuards"` for every `hold_*` → `"kinds"` → `"loner"`): a start
  standard and caps by rank (soldier / officer / leader). A line by race inside an outfit (`"races"`: Dunmer Reavers
  wear Redoran bonemold). Dragons, rieklings, the Powers, broods and hordes wear nothing (`none`).
- **The armoury** (`Outfit::gear`): a fractional standard per outfit. Coin buys it up (a refit every 3 days for 3
  septims per head per tier, from the earmarked contract `fund` first, then the chest above a reserve of 1000 + 15
  per head so jobs and wars keep their purse: real money spent. The years of genesis history neither buy nor wear
  kit, so purses enter play as before; `gearGenesis` arms everyone when the player arrives); it wears down a little each day, faster when the outfit is poor (under 80 septims).
- **The edge** (`Person::gear`, −2..+2, +3 with a Power's blessing): one man above or below his outfit's standard.
  Worn tier = `clamp(floor(armoury) + rank bonus (leader 2, captain/lieutenant 1) + edge, 0, his rank's cap)`.
- **Gains are gradual**: `xp` builds toward a step; at most one step per 12 days (`kGearStepDays`), never past his
  cap, xp capped at 1.5. The daily round catches up on gains made in between. INI `fPace` scales every gain.
- **Uniforms** (`"uniform": true`: Legion, Stormcloak, Thalmor, Penitus, Blades, Dawnguard, Redoran, Morag Tong,
  Mythic Dawn, Miraak's cult): no modded stand-ins, never a dead enemy's armour (the kill's loot turns into xp), and a
  trophy of the player's is worn only when it is one of their own line's forms (`GearData::lineForms`, filled by the
  plugin at load). Weapons are anyone's. `weaponsOnly` lines (hold guards, Vigilants, households) keep the game's
  armour, so a guard's hold livery is never replaced; only their weapons climb.

### What moves it
| Up | Down |
|---|---|
| a contract done (world_jobs.cpp): each man on it spends his cut of the fee, plus loot for theft, tribute, recovery, clearing and kills (`gearJobPaid`) | robbed by the player of his weapon or 120+ septims: −1 edge at once (`world_mercy.cpp`) |
| ...and 25% of the fee is earmarked for the outfit's arms (`gearContractPaid`) | treasury robbed: armoury −0.10 (`world_camps.cpp`) |
| a carriage robbed: purse → xp | supplies burned: armoury −0.35 × the share lost |
| beating the player: xp, gold taken, a worn trophy +0.6 | a caravan raided: armoury −0.06 |
| a kill's loot: a duel or a battle; 25% a **spoil** (the dead man's line's armour piece, at his tier: `"spoils"`), otherwise xp | a battle lost: armoury −0.05, and the winners strip up to two of the losers' dead |
| a caravan arrives: armoury +0.04 | poverty: armoury −0.012 a day under 80 septims |
| treasury spending: refits | a loss pops his newest spoil |
| promotion: the rank bonus and a higher cap | |
| a Power's blessing (1% a day at favour 60+, once): +1 edge, may pass the cap by one, a line in his story | |

Spoils never raise his tier: they're pieces of a foreign kit worn on top ("a Legion helmet taken off a dead man"), at
most two; a uniform or weapons-only line never wears them, nor his own line's.

### Trophies
When a person robs the player (`playerDefeated` → Robbed), the player's weapons and armour go to his `held` with their
kind; each one he may wear is marked `worn` (a weapon always; armour unless his line is weapons-only; for a uniform only
its own line's pieces). The chronicle says so with `player = true` ("Hroki of the Blackblood Marauders wears your
Ebony Helmet now. Anyone who sees him knows whose it was."), his story gains "Took the stranger's own ...", innkeepers
tell it ("walking about in your own ..."), and his `Loadout::trophies` lists the forms. In game `defeat::GiveItems` puts
them in his pack and `gear::EquipTrophies` equips the worn ones; his corpse carries them (they are in his inventory,
nothing is duplicated). Taking them back works as before (`held`).

### In game (`plugin/src/gear.cpp`)
- Every `SpawnRequest` carries a `Loadout` (encounters, patrols, aid, debtors brought in, camp guards, caravan riders,
  funeral mourners); `gear::Apply` dresses the actor right after placing it, and again when his actor loads in later
  (`TESObjectLoadedEvent`, `bOnLoad`: cell resets re-equip the base outfit).
- **No duplicates**: a piece is added only if he hasn't one; the default-outfit piece in the same slot
  (`ExtraOutfitItem`) is removed when replaced, so the corpse holds one cuirass, not two. A better worn piece is kept
  unless the man is worse off than his outfit (`downgrade`, INI `bDowngrade`).
- **Mod compatibility**: forms are `Plugin.esm:local` strings from `gear_forms.json` (no editor-ID lookup needed;
  falls back to po3's editor IDs if present). Tiers whose `requires` master is missing are cut at load
  (`PrepareData`); lines left empty are dropped. Material stand-ins: at kDataLoaded the plugin builds a pool of every
  armour and weapon in the load order that is obtainable (in a leveled list or a recipe), playable, unenchanted and
  not a template, by material keyword; a non-uniform piece may be swapped for a random pool item of the same material
  and slot (INI `iModdedGear` 0 / 1 ≈ half / 2 ≈ most). So LoreRim's, Requiem's and armour mods' items turn up
  where they fit, with their own stats and balance, never something outside the leveled lists.
- **His weapon kind and heirlooms**: a right-hand weapon with its own name (`ExtraTextDisplayData`: an heirloom from
  the menu branch's `kit.cpp`, or another mod's named piece) is never replaced, not even by a trophy. A tier weapon of
  another kind than the one he holds gives way to one of his kind with the tier's materials, or he keeps his own.
- Left alone: the player, followers and teammates, summons, commanded actors, the dead, and unique NPCs (quest
  people keep exactly what the game gives them).
- **The menu**: `Simulation::gearView(person)` → `GearView` (line, tier name, index, max, outfit standard, trophies,
  spoils, a note); `Simulation::loadoutFor(gameRef)` for any actor the world knows.
- **INI** `[Gear]`: `bEnabled`, `fPace`, `iModdedGear`, `bDowngrade`, `bOnLoad`, `bEquipTrophies`.

### Chronicle and news
`EventKind::Gear` (notability 0.3): a notable man's step up or down ("wears steel plate now, paid for out of a job's
wages" / "is down to hides since you took his weapon"), an outfit's standard ("have been buying arms", "are short of
arms: their supplies burned"), spoils, blessings, trophies. Only notable people (met the player, nemeses, officers) and
never during genesis history. Rumour clauses in `news.cpp`.

### Saves
A `"gear"` block: its own rng (gear's dice never shift the world's other draws), each outfit's armoury/refit/fund,
each person's edge/xp/last step/blessing/spoils. Held items gain `kind` and `worn` (optional on load). A save from
before gear seeds it as genesis would.

### Unverified in game
- Equipping right after `PlaceObjectAtMe` and after a cell reset (the actor may re-equip his base outfit on 3D load;
  `bOnLoad` re-applies).
- `ExtraOutfitItem` removal leaving exactly one piece per slot on the corpse.
- The material pool under LoreRim (how many pieces per material; Requiem's reworked items and keywords).
- Trophies equipped on the robber and visible; uniformed robbers keeping their uniform.
- Requiem's armour weight and NPC perks with higher tiers (balance comes from the items' own records).

## Jobs (branch faction-jobs, 2026-12-08)

Factions hire each other, ordinary people commission them, and they offer work to the player: only work that faction
would really do in the lore. The table is `data/jobs.json` (our own design); rules in `core/src/world_jobs.cpp`, tuning
in `core/src/rules_jobs.h`, the game side in `plugin/src/jobs.cpp`.

- **The table.** 37 job types (burglary, the Guild's fishing, sweep and numbers jobs, shakedowns, fencing, contracts,
  writs, beast and giant hunts, clearings, escorts, caravan raids, artifacts, lost songs, research, raids on forts,
  reconnaissance, orders, prisoner escorts, bounties, dragon bounties, purges of Daedra worshippers, necromancer, vampire
  and werewolf hunts, Justiciar warrants, Thalmor "quiet work", Brotherhood hunts, Maven's persuasion and sabotage,
  smuggling, tribute runs, Forsworn raids, sacrifice gathering). Each outfit (or its kind, by default) lists what it
  **offers** (hires others for) and **takes** (carries out), each with its lore reason; **fromPeople** says which
  outfits ordinary folk can reach and how (the Black Sacrament, a writ in Raven Rock, an informant at the Embassy, a
  farmer's coin at Jorrvaskr). An outfit's own entry replaces its kind's defaults.
- **Who never deals with whom.** `isolated` outfits deal with nobody: the dragons, the Falmer, the Rieklings, the
  Thirsk and the Skaal, the Daedric cults, the Blades in hiding, the vampire covens. `neverWith` and `noDeals` hold
  lore enmities whatever the numbers say: the Dawnguard and the vampires, the Vigilants and every cult, the Silver Hand
  and the Companions, the Penitus and the Brotherhood, the Thalmor and the Stormcloaks and Blades, the Forsworn and every
  Nord army and family, the Companions and gangs, the Guild and the Vigilants... A person in an outfit that never deals
  with another can't commission it either (a Vigilant never performs the Black Sacrament). Most outfits take no work
  from ordinary folk at all; the Legion and the holds never do.
- **Lawful outfits** (armies, orders, the Companions, the Colleges, the families) never hire outlaws or crimes openly.
  Two do it quietly, by data: the Thalmor and Maven Black-Briar. Quiet jobs can come out ("It came out that the Thalmor
  had paid..."), and then the target bears the employer a grudge.
- **Lore sides.** Relations drift toward neutral over the years, so the job trade also reads the lore: outfits.json
  relations at -40 or below never deal; an army marches only for outfits its lore relation calls allies (the Legion for
  Haafingar, never for Balgruuf's neutral Whiterun); target filters use today's relation but never warmer than the lore
  (`World::jobFeeling`), plus a short list of trade rivalries (`rivals`: the Black-Briars and the Windhelm shipping clans,
  Battle-Born and Gray-Mane...). Dragons and the Falmer are only ever named targets (a dragon bounty), never a "rival".
  Camp jobs stay on the employer's own ground; burglaries, sabotage and caravan jobs on ground the employer or the
  worker works. A story war's officers fall only in the story, and its forts are only ever raided, never cleared.
- **Between factions (daily).** An outfit with coin hires for what it needs most: its agenda (a purge, riches,
  revenge), its enemies, low supplies. The worker must take that job, reach the employer, not be at war with it or
  across a no-deal line. Half the fee is paid up front. After the job's days it resolves against the real target (a
  person, a camp, an outfit's treasury or caravans, a ruin): odds from the worker's men, named roster and supplies
  (assassins and soldiers get a skill bonus) against the target's strength. Kills go through `recordDeath` (never a
  locked lore leader), arrests jail, thefts and tribute move coin, raids cost men and supplies, clearings empty a camp
  for 7-14 days. The rest of the fee, relations (+6 employer and worker, the target colder toward the employer) and the
  chronicle follow. Botched violent jobs cost the worker men; the target may learn who did it (and, for a quiet job,
  who paid). A greedy or treacherous chief may sell the job to its target: the employer's grievance starts a feud.
- **Ordinary people.** A bitter man (stress past 0.75, more often a coward, a cold or greedy one, or someone slow to
  violence) performs the Black Sacrament on a rival, or buys a Morag Tong writ if he is Dunmer or on Solstheim. An
  elf or a greedy man denounces a rival who keeps Talos to the Thalmor (a Justiciar's warrant: arrested). Now and then
  an ordinary client hires honest work (a beast hunt, an escort, a Vigilant for a shrine). A Reachman with a Nord rival in
  a Reach hold whispers to a hagraven, and the Forsworn raid the settlers.
- **Contracts on the player.** A murderous nemesis, or an outfit at 60+ heat with coin that doesn't send its own men,
  pays the Brotherhood, the Thalmor or a gang (never the outfit the player has joined: the Brotherhood won't take a
  member's name). Hired blades come as encounters (`EncounterKind::HiredBlades`, hostile): a crew every few days,
  three tries before the worker gives up; the client waits 30 days before paying again.
- **For the player.** An outfit offers work when its quest gate is reached and it is friendly by standing (hook:
  `JobHooks::standing`, the favour ledger) or neutral (heat below 10) and paying. About one offer every few days at most,
  one pending and two active at a time, a 4-day cooldown per outfit. Only types in its `playerOffers` (the Companions
  offer clearings and intimidation, never an assassination; the Brotherhood contracts only after DB02 200). Every job
  names a real sim target: a person, a camp's Location, a ruin's Location. Offers come in person on the outfit's ground
  (a message box: Take the job / Turn it down; the officer who brings it walks up when the game can place him, or a runner)
  or by letter through the courier hook (`JobHooks::sendByLetter`). Objectives complete from events the plugin sees:
  **kill** (the mark dies by the player's hand; the mark is put in the player's path on his own ground,
  `EncounterKind::JobMark`, not hostile), **clear** (the Location's cleared flag comes on), **meet** (the player opens
  dialogue with the mark: shakedowns, intimidation, orders). Rewards: gold, sometimes an item, standing (hook) or less
  heat. Working against an outfit earns its hostility if it finds out (hook: `JobHooks::witnessed`, else 35%).
  Refusing costs a little standing; ten days undone is a failure and costs more; a mark killed by someone else ends the
  job without blame. Kill and meet marks must have a known actor base (`World::jobsNeedPlaceable`) until spawning uses
  per-outfit bases (camps-hideouts' SpawnBaseFor), so most early offers are clearings and artifacts.
- **Work beyond a name to kill.** Three more objectives:
  - **Deliver:** the giver hands the player goods (`carry` in jobs.json) and the job is done when he hands them to the
    recipient. The plugin removes them in dialogue, so he needs the goods on him.
  - **Escort:** a man walks with the player (Skyrim.esm's PlayerFollowerPackage, with follower-style catch-up) to the
    destination hold. A prisoner is collected where he is held and marched to the employer's seat (Northwatch Keep,
    Castle Dour, the Palace of the Kings, a Jarl's cells), and his own side comes to free him on the road once or
    twice (`EncounterKind::JobAmbush`). If he dies, the job fails. Delivered, he goes to the cells.
  - **Plant:** the player slips the item into the mark's pockets by reverse pickpocketing (the plugin watches
    TESContainerChangedEvent), and the mark is arrested. The framed man may learn who did it.

  A type can also send something back (`bringBack`): clear the camp, find the necklace, bring it to the one who asked.
  New lore jobs:
  - the Thalmor: march Talos worshippers to Northwatch Keep, and plant an Amulet of Talos where proof is lacking (shut
    to Stormcloaks);
  - the Legion and the Stormcloaks: march each other's prisoners to Castle Dour or Windhelm, waylay the other side's
    couriers, and carry healing draughts to their officers in the field;
  - the Jarls: outlaws taken alive brought to the cells;
  - Black-Briar: mead deliveries, bribes for the Riften guard, and evidence planted on Maven's rivals;
  - the Thieves Guild: Delvin's sweep jobs as plantings, skooma runs and bribes.

  Help (deliveries, supplies) goes only to outfits the employer does not dislike. Evidence is planted only on people
  the guards would arrest.
- **Favours from ordinary people** (`personal` in jobs.json, by need):
  - a ring carried to kin in another hold;
  - safe passage home for a traveller, who is the escorted man himself;
  - a rival put in his place, or framed (greedy and cold tempers only);
  - an heirloom taken back from the bandit camp in his hold.

  Someone the world knows may ask when the player talks to him (the plugin sends a Met for any sim person spoken to),
  or someone in the player's hold comes to him (a daily roll). Only people who are calm toward the player ask, and
  never a lore leader. A done favour eases his grudge, and a failed one adds to it.
- **Bug fixed:** `outfit:<key>` target filters never matched before this change. Jobs that name their target outfit
  (vampire hunts, purges, necromancer hunts) now find targets. Isolated factions are never a generic person target: no
  vampire is taken for keeping Talos.
- **Agents.** Every hired or commissioned job puts some of the worker's men on it (one for quiet work, two or three
  for violent work; never the chief or a lore leader): `Contract::agents`, `World::agentJob`, and `markAgent` for other
  systems. If the player kills one, the job dies with him and an `AgentKill` is rolled once a day for up to 20 days: does
  the employer learn who did it? The first roll (the day after) counts witnesses (`OffenseContext.witnessed`), fellow
  agents who lived to report it, a body found near the job's target, and spies (`"spies": true` in jobs.json: the Thieves
  Guild, the Brotherhood, the Thalmor). Later rolls are rumours, informants and a witness who talks at last, more likely
  as the story spreads. Masked or unseen kills (`OffenseContext.faceSeen`, sent with the death event) cut the odds to a
  quarter, but spies always keep a small chance. Found out: the employer loses standing scaled by the job's fee (hook or
  heat), may hire someone else to finish it, the agent's comrades take a grudge, and the chronicle says "<employer>
  learned who killed their man <name> (a survivor's report)". A commissioning client takes the grudge himself. Never
  found out: the employer may put the death down to a rival it already dislikes (relation and grievance, the road to a
  feud or war), which is how the player frames one outfit for another's loss. His own outfit takes the kill's heat at
  once, as before. In sim_test, unseen kills come out about 15% of the time and witnessed ones about 90%; a third
  of those are found out days later.
- **Lore gates** (verified from the masters with tools/list_quest_stages.py): the Thieves Guild after TG02 stage 20
  (welcomed by Mercer Frey); the Brotherhood on DB02 stage 200 (welcomed by Astrid), shut for good on DB02 220 (killed
  Astrid); the Companions after C00 100; the College after MG01 40; the Bards College after MS05 300; the Legion on CW01A
  200, the Stormcloaks on CW01B 200; the Dawnguard on DLC1VQ02 30 or 190 (refused Harkon). The plugin polls the quest's
  current stage every 2 s ("exact" stages for branching quests) and sends it through the existing QuestStage event;
  the world keeps every stage it has seen in the save.
- **Seam.** `Simulation` gains non-pure virtuals (pollJobOffer, answerJob, jobs, jobWatches, collectJobPayouts,
  jobGates) and GameEvent `LocationCleared`; other backends need no change. Chronicle kinds Hired, JobDone, JobFailed
  and Betrayal are the hook for rumours and the broadsheet. Saves gain a "jobs" object; older saves load with none.
- **Not yet seen in game** (built, tested in sim_test only): the offer message box, quest-stage polling, the
  cleared-Location poll (jobs.json `places` map ruin and camp names to Location forms until camps-hideouts gives camps a
  Location), the giver walking up, the dialogue that completes a meet job, and payouts. Forsworn work for the player
  (MS02's side with Madanach) is left out.

## Recruitment: people joining, leaving and being turned (branch npc-recruitment, 2026-12-09)

What the user asked for: NPCs join other factions within reason, and factors decide it (poverty can make a bandit).
Factions recruit, and how well they do depends on factors. The Stormcloaks recruit, the Imperial Legion just as
actively, and so do the guilds. Admission is strict per faction: the Thalmor take only Altmer. The Frostmoon pack always
turns its recruits into werewolves or werebears. A Companion raised to the inner Circle is given the werewolf blood, in
the sim and in game.

Where the code and data live:

- Core: `core/src/world_recruit.cpp`, the types in `core/include/gb/recruit.h`, the rates in `core/src/rules_recruit.h`,
  and the loader in `core/src/recruit_load.cpp`.
- Data: `data/recruitment.json`.
- Plugin: `plugin/src/recruit.cpp`.
- INI: `[Recruitment]` with `bEnabled`, `fScale` and `iCommonersPerHold`.

### Admission: the hard rule, checked first

`World::admits(person, outfit, &why, approached)` decides who an outfit takes at all. The soft factors below only choose
among the people who pass it. Every rule carries its lore reason ("why") in the data. An outfit's `races` list in
outfits.json is the mix of its roster, not its admission rule, but rosters are filtered through admission too
(`rosterRace`), so every Thalmor born in the sim is an Altmer.

Each outfit's entry is laid over its kind's defaults. An outfit's `admit` replaces its kind's whole; its `ranks` replace
the kind's if it gives its own. Rule kinds:

- **Races.** `races` and `racesNot`, plus `raceHolds` (that race only if born in these holds).
  - `rare`: rare exceptions for the devout of a faith, a fixed per-person roll. The Stormcloaks take an outlander who
    keeps Talos 5% of the time, never a Dunmer, an Argonian or an Altmer.
  - `spouseAnyRace`: an orc stronghold's wives pass the race rule.
- **Closed.** `bloodOnly`: only kin or in-laws of a living member (the families, the clans, the Skaal). Their spouses come
  in through marriages (`marriagesDaily`), and a family's spouse takes the family name.
- **By transformation.**
  - `turnedOnly`: the covens and the Volkihar take only those they turned themselves. The vampire branch calls
    `World::turnedBy(person, outfit, blood)`.
  - `turns`: joining is taking the blood. The Frostmoon pack makes every recruit a werewolf, or a werebear for
    `werebearShare` (30%) of them.
  - `bloodNot`: orders, the Silver Hand and the Dawnguard refuse beasts.
- **Ranks.** `ranks: [{tier, needs, grants, grantText}]` sets a rank's own rule and its power. The Companions take any
  worthy fighter of any race after a trial of honour. Only promotion to the Circle (captain) grants the werewolf blood,
  with a story line. The rule is general: any outfit or rank can grant a blood.
- **Faith.** `faiths` with `minPiety`. `converts` lets the lost in: stress above 0.55 or want above 0.6, and not devout
  elsewhere; they are converted on the way in. `faithsNot`, optionally only for the devout (`faithNotDevout`), keeps out
  Talos worshippers from the Thalmor and Daedra worshippers from the Vigilants.
- **Deed or sponsor.**
  - `deeds`: killed, sacrament, sought, theft or outlaw. The Dark Brotherhood needs one of the first three. A duel death,
    a Black Sacrament job or the Brotherhood's own seeking sets them.
  - `sponsor`: kin or a friend inside, or the recruiter's own approach. The Thieves Guild, the Penitus Oculatus, the
    Blades and the Morag Tong use it.
  - `test`: magic, voice or honour against a bar, worked out from traits, race, temper, quirks and an innate roll. The
    College (magic 0.45), the Companions (honour 0.3), the Bards (voice) and the orc strongholds use it.
- **Gates.** `gate` is a quest stage: the Blades are closed until MQ203 280 (Alduin's Wall found). `lawful` turns away
  outlaws, deserters and the jailed, and `pardons` lets the Legion take a jailed man who serves instead of the block.
- **Never.** Dragons, the Falmer, the Rieklings, the Thirsk, the Psijics and the Powers take no one.

Hard limits outside the data: lore leaders, outfit leaders, Power members, untouchables and a wipeable outfit's shielded
last seat never move (`movable`). Rank resets to soldier on joining. An outfit with all the men it can keep
(`men >= menCap`) stops recruiting.

### The soft side: pushes, fit and drives

- **Push** (`pushOn`, 0..2): what drives a man out. Poverty (`Calling.want`), grief, revenge, crime, faith, a lost home
  or outfit, and a grudge against the player, each weighted per outfit. Loyalty damps it for members: rank, temper,
  kin inside. A losing war, an empty treasury or a traitor's quirk loosen it.
- **Fit** (`fitFor`, 0..5): how well he suits the outfit. Race, hold, faith, trade and temper weights, and trait leans.
  Kin inside counts ×1.8 and a friend ×1.3, kin on the enemy side ×0.4. It also weighs his outfit's standing with this
  one, pay against his want, and the player's regard or menace.
- **Drive** (`recruitDrive`): the effort an outfit puts into finding men each day. It is zero when the outfit is at its
  cap, absent, in a last stand or gated.
  - It scales with the INI scale, falls ×0.3 when the outfit can't pay, rises ×1.6 in wartime for `warDrives` outfits,
    and rises ×1.4 within 14 days of a battle.
  - A quest boost applies: the Thieves Guild recruits ×1.6 after TG09.
  - Each day it samples people in the outfit's holds, keeps those it admits, and weights them by fit × push. Acceptance
    falls when the war goes badly (`warFortune`, -1..1).
- **Banditry.** Plain bandits have no outfit, so banditry is `Calling.outlaw` plus a lair from the data ("took up with
  the bandits at Valtheim Towers").
  - Want drifts up in poor trades (farmer, miner, beggar...) and with vices, rises after a raid on the hold (+0.25) or
    when his outfit is wiped out (+0.3), and eases otherwise.
  - Past 0.5 a man may take to a gang that admits him, or to a lair.
- **Ordinary folk.** Genesis seeds 5 unaffiliated commoners per hold, refilled over time, so poverty and the drives have
  people to work on.
- **Leaving.** Restlessness, desertion when a war goes badly, and defection to the enemy (a turncoat).
  - Deserters of an army or a hold guard are hunted: hanged or dragged back.
  - A Loyal or treacherous turncoat may stay a spy for his old outfit, and may be caught.
- **Losses.** Men are lost to attrition and the war's toll each day. A battle the game decides costs the loser 2 to 5 men.
  Both make room for new blood.

### The civil war

Both sides run drives with `warDrives`. `World::warTurn(winner, loser, hold, text)` records a battle the game decided: it
logs it, swings the fortune ±0.25 and costs the loser men. Fortune fades 2% a day.

The plugin polls `warQuests()` for CWFortSiegeFort stage 9000 ("We have succeeded in taking <Fort>"). The side the player
joined (CW01A or CW01B stage 200) wins it. CWResolution has no logged stage text, so peace is not read from it.

Sim wars feed the same fortune through `noteBattle`. The losing side fills its ranks more slowly: the tests show a legion
that lost three battles less manned than one that won them.

### The blood

`Calling` (saved) holds:

- the blood (werewolf, werebear or vampire), who gave it and when, whether it is known, and whether he was cured;
- the deeds and the want;
- the former outfit, when he joined, and the deserter, spy and outlaw flags with the lair;
- `newLook`.

Taking the blood makes Hircine his patron, or raises the favour if Hircine already is.

The secret: in the sim a beast is now and then seen turning (`sawTurn`), and the plugin reports BeastSeen when the player
is near. Either way the chronicle and the rumours pick it up ("folk near Windhelm swear they saw..."). The Silver Hand,
and the Vigilants less often, hunt known beasts. They are not hunted during genesis.

Cures: after C06 stage 200 (Kodlak cleansed) Circle members are slowly cured, three times as fast after CR13 stage 100
(Purity). A cured man leaves an outfit that keeps only beasts.

### Consequences

- The chronicle gets new kinds: `Joined`, `Deserted` and `Turned`. The rumours and the broadsheet talk of joinings,
  desertions and sightings, never of a secret turning.
- A defector is called a turncoat; his old outfit's relation and grievance suffer.
- A nemesis keeps his grudge in his new outfit (+3 heat on it).
- Kin may follow a man into his new outfit. Brothers on opposite sides are logged as a feud.
- `JoinRecord`s (the latest 200) and `RecruitHooks::onJoin` and `onBlood` are there for other systems.
- Everything round-trips in the save under "recruit". Old saves get their ordinary folk and their members' blood once.

### In game (plugin/src/recruit.cpp)

Every spawn goes through `NativeSimulation::dress`. A man whose outfit is not the one his game base was made for
(`newLook`) leaves his old outfit's factions and joins the new one's, and his look is set with `SetDefaultOutfit`. The
looks are verified OTFT editor IDs in `data/recruitment.json` "gear". It runs before gear progression's `gear::Apply`,
which it would otherwise undo. A bandit joins `BanditFaction`.

Beasts:

- A werewolf or werebear in combat at low health (below half), or at night, casts the change effect and switches to the
  beast race, then turns back after 30 s calm. The forms, all verified:
  - werewolves: `WerewolfChangeFX` 0F8208 and `WerewolfBeastRace` 0CDD84 (Skyrim.esm);
  - werebears: `DLC2WerebearChangeFX` 01E178 and `DLC2WerebearBeastRace` 01E17B (Dragonborn.esm).
- A vampire is switched to his race's vampire race (`NordRaceVampire` 088794 and the others in Skyrim.esm).

**Only the game can verify:**

- the transform and the turn back (whether SwitchRace on a spawned NPC keeps his AI and package), and that his gear
  survives it;
- `SetDefaultOutfit` changing a spawned actor's look at once;
- faction swaps sticking on a placed reference;
- editor-ID lookups for outfits and factions, which need po3 Tweaks;
- the CWFortSiegeFort poll catching stage 9000.

### Tests (sim_test "recruitment")

- Every rule kind is probed on a clean copy of an ordinary man: the Thalmor, Ulfric's refusals with the rare exception,
  the Legion, outlaws and deserters, families and clans, covens, the never-outfits, the guild tests, the Brotherhood's
  deed, the Guild's sponsor, the Blades' gate and the hold guards.
- The Legion recruits harder at war, an outfit at its cap stops, and each army favours its own kind.
- Poverty brings banditry gradually, and comfort doesn't.
- Rosters still obey the rules after the drives have run (no non-Altmer or Talos Thalmor, no Dunmer Stormcloak, vampires
  in the covens, beasts in the pack and the Circle). Every join is checked against its outfit's rule.
- Lore leaders stay put, and the losing side struggles.
- turnedBy, the pack turning a man, the turning being seen, and the cure all behave.
- A turncoat is a deserter with a new look, and a nemesis carries his grudge. Joinings reach the chronicle.
- The save round trip passes, and bEnabled=0 stops everything.

## Solstheim keeps to itself (branch npc-recruitment, 2026-12-09)

The user asked that Solstheim's factions operate only on Solstheim, with rare exceptions such as the Morag Tong taking
contracts on targets in Skyrim.

In `data/outfits.json`, `"island": "Solstheim"` marks the nine Solstheim outfits: the Rieklings, the Thirsk, the
Frostmoon pack, House Redoran, the Skaal, Miraak's cult, the Reavers, the Blackblood Marauders and the Morag Tong. Their
`holds` must all be the island, and loading refuses data that breaks this. The Morag Tong lost its Eastmarch ground.
`"abroad"` lists an island outfit's rare exceptions; today only the Tong has one, `"contracts"`.

`World::onGround(outfit, hold)` and `World::abroadAllows(outfit, what)` check the rule wherever an outfit could act off
its ground:

- **Shared ground** (`sharesGround`), and so flashpoints, wars, repaid favours and job reach, counts only holds both
  outfits may act in.
- **Ground left by a wiped outfit**: an island outfit never takes it off the island. Before this, the Blackblood
  Marauders moved into Falkreath after the Forsworn fell. Mainland outfits still never cross the sea for it.
- **Empty camps** are resettled only by outfits allowed on that ground.
- **Jobs.** An island outfit is hired by a mainland employer, or commissioned by someone off the island, only for a
  killing (contract, writ, contract on the player), and only where `abroad` allows it. Such offers carry
  `rules::kAbroadContract` (0.15) of the usual weight. Island outfits offer the player work only on Solstheim.
- **Recruitment**: an island outfit takes only people on the island ("the Reavers keep to Solstheim").
- **Coming for the player.** An island outfit sends no warband off the island. A nemesis of one crosses the sea after
  the player only rarely (`rules::kAbroadNemesis`, 0.15 of his weight) and comes alone.

sim_test checks:

- no island outfit holds ground off Solstheim;
- no camp taken, flashpoint or war of one happens elsewhere;
- every contract an island outfit takes on a mark in Skyrim is a killing it is allowed abroad;
- a Solstheim gang refuses a mainlander and takes an islander.

## The player joins outfits the game never let him join (branch player-membership, 2026-12-09)

The Thalmor, the Alik'r, plain bandits, the Forsworn, the Silver Hand, the Vigilants, the Penitus Oculatus, the four
orc strongholds, the Volkihar court (outside Harkon's own questline), the Hunters of Hircine, the necromancers and
warlocks, the Black-Briars' muscle, and the Solstheim Reavers and Blackblood Marauders. The game's own guilds and the war
(Companions, College, Thieves Guild, Dark Brotherhood, Dawnguard, Legion, Stormcloaks) keep their questlines and are not
in the table. Table: `data/membership.json`. Rules: `core/src/world_membership.cpp`. Tuning:
`core/src/rules_membership.h`. Game side: `plugin/src/membership.cpp`.

### Who is taken (`World::playerAdmissible`)

- **The same hard rule as everyone.** The player is held to the outfit's admission rule in `data/recruitment.json`, the
  rule NPCs face (branch npc-recruitment), read field by field for him. His race and sex come from the game, his blood
  from the Vampire keyword and the beast-form power, and his faith from the Powers' favour (`Outfit::favour` of an
  awake deity stands for worship) plus an Amulet of Talos worn. His deeds come from Skyrim's own Murders / Assaults /
  Items Stolen / Pockets Picked stats and his bounties. A sponsor is a member who thinks well of him (regard 30) or owes
  him (20). The magic, honour and voice tests are read as his best skill in each group.
  - Waivers: `waive` lifts a rule the player can't meet by nature. homeHolds: he was born nowhere in Skyrim. bloodOnly:
    Maven hires muscle.
  - Ways round the race and home rules: `kin` (a quest outcome, a spouse inside, OrcFriendFaction's blood-kin, a
    blood). A Nord who freed Madanach (MS02 100) is taken by the Forsworn. Malacath's champion (DA06 200), a spouse
    or blood-kin by the game's quest is taken by a stronghold. A werewolf is taken by the Hunt.
- **His own factors**, in this order:
  - Reputation band: Paragon / Honourable / Decent / Unremarkable / Ruthless / Wicked / Dreaded. Bandits take only
    Dreaded and the Vigilants only Paragon. The Thalmor want neither a known butcher nor the people's hero. Outfits with
    spies everywhere (`trueScore`: Thalmor, Vigilants, Penitus) judge his true record; the rest judge what is believed
    on their own holds.
  - Standing: the favour ledger less half the heat.
  - Enemies made: their members he killed, against `maxKills`.
  - Rivals: an outfit key he serves here, by the game's own faction (the plugin reports them), or by an outfit's
    playerGate questline.
  - Level and skills.
- **A trial** (`trial` job types) is set when the data names one and no member vouches for him, or when a cult can win
  him over (Hircine's `converts`).
- **Closed doors.** `block` closes the door when the game's questline takes over (Harkon's offer, DLC1VQ02 20; the
  King in Rags dead, MS02 250). Bars: thrown out (60 days), walked out (30), a failed trial (7), betrayal (for good).
  An unknown profile refuses nothing that the profile alone would decide.
- **The refusal is said plainly.** The outfit's `says` line for the reason ("The Dominion has no place for your kind."),
  else "<Outfit> will not have you: <rule's words>."

**Reputation waits on player-reputation.** `MembershipHooks::trueAlignment` and `knownAlignment(holds)` take that
branch's light-to-dark score (-1000..1000) when it lands. Until then the fallback is 1000·tanh(points/scale), from
these:
- what he did: rescues, charity, heals, camps cleared, kindnesses less murders, assaults, thefts, pockets and bounty;
- each place's renown and infamy (true score), or renown less infamy and fear on the outfit's holds (known score).

### Joining

`askToJoin(key, recruiter)` goes one of three ways:
- He joins now.
- A trial is set: one of the trial job types against a real target, active at once and handed over in person. When it
  is done he joins; when it fails he is barred for 7 days.
- He is refused, with the reason.

On joining:
- the outfit's heat on him drops to at most 5;
- outfits at war with it, or hating it (relation -40 or worse), take +12 heat and a chronicle line;
- `memberFactions()` tells the plugin to put him in the game factions (`gameFactions`, else the outfit's first);
- factions he held before joining (`alreadyIn`, e.g. OrcFriendFaction from the game's own quests) are never taken away
  when he leaves.

Plain bandits have no outfit. A lair's chief is one of the world's outlaws in his hold, or a new one with a lair from
recruitment.json's lairs. He asks the work himself (as the job's client) and pays out of the lair's take.

### Ranks, the leader's jobs, pay

- **Rank ladders** are Grudgeborn's titles: none of these factions has ranks in the masters (FACT RNAM read). The game
  rank stays 0.
- **Promotion** is reached by the leader's jobs done, standing and deeds (the outfit's enemies he killed: at war, or
  relation -40 or worse; for bandits, the law's men). Each rank can give a gift (a jobs.json itemForms key: Thalmor
  robes, a Forsworn cuirass, the Amulet of Stendarr, a Penitus cuirass), a weekly stipend and a perk.
- **The leader's jobs** extend world_jobs (`offerMemberJob`). He brings them himself when the game can place him. A
  lore leader, met only in his quests, sends an officer.
  - Limits: types up to his rank (`jobs`: type → least rank), the hardest first half the time, one open at a time,
    a 2-day cooldown, a 50%-a-day chance (× fJobRate).
  - Pay: ×1.2, then ×(1 + 0.35 × rank), out of the outfit's coin. A poor outfit gives no work, but still sets a
    trial, which pays what there is.
  - Never against his own outfit or its leader. The offer says "<leader>'s own orders, for a <title>".
- **Rank adds standing** (30 + 12 per rank, 90 as leader) to perks (safe haven, discounts, guards looking away) and to
  patrol aid. No outfit takes a contract on a member (`canHire`).

### Falling out

- Failing a job: 2 in a row cost a rank; 3 in a row (or 2 at the lowest rank) get him thrown out for 60 days.
- Heat 45 or more with the outfit: thrown out.
- Killing one of his own (the challenge excepted), finishing someone else's harmful job against it, or taking a
  rival's colours: thrown out for good, +30 heat.
- The outfit wiped out: he is nobody's man.

### Succession

- **Duel** (the strongholds, the Hunt): at the top rank the chief's prompt is a challenge. The chief is marked for him
  for 7 days.
- **Force** (bandits, Silver Hand, covens, Reavers): the same, by the knife.
- When the challenged leader dies by the player's hand, the player leads. The game's own chiefs (Yamarz, Burguk...) are
  unique NPCs in their halls: the challenge job never places a mark. Their death reaches the sim by name
  (`loreLeaderNamed`).
- **Appointment** (the rest): when the leader dies and he stands at the top rank with standing 20 or more, he is named.
  A locked lore leader (Elenwen, Kematu...) never dies off-screen, and his death in game reaches the sim only when the
  player or a follower kills him, which is betrayal. So these outfits appoint the player only once a sim leader holds
  the seat.
- A leader gives no more orders. He takes 8% of the outfit's coin a week (at most 600).
- bSuccession=0 turns all of it off.

### In game (`plugin/src/membership.cpp`)

- **What the plugin reports** (`Simulation::playerProfile`), every 5 s:
  - race, sex, level, the 18 skills, blood, the Talos amulet, OrcFriendFaction, spouse, bounties;
  - the game factions he holds of the table's;
  - the outfits whose game factions he is in;
  - the crime stats, every minute.
- **Asking.** After he talks to someone, `membershipPrompt` (by ref, or by name for a unique leader) may offer a message
  box: "Ask to join" / "Challenge" / "Not now". The answer comes back in a message box.
- **Factions.** `memberFactions()` is reconciled with AddToFaction / RemoveFromFaction by editor ID, which needs
  po3's Tweaks.
- **The menu.** `Simulation::memberships()` gives the menu page its views: rank, next rank and what it needs, perks,
  safe houses, the leader, succession. The page itself is for branch grudgeborn-menu.
- **INI** `[Membership]`: bEnabled, bTrials, bSuccession, fJobRate.
- **Saves** gain a "membership" object: memberships, the leader's open jobs, kills by outfit key, the profile and the
  RNG state. Older saves load with none.

### Unverified in game

- the message boxes after dialogue;
- whether AddToFaction alone makes ThalmorFaction / BanditFaction / ForswornFaction members friendly (some may need
  the faction's ally/enemy reactions or a crime-faction change);
- LookupByEditorID for factions without po3 Tweaks;
- QueryStat names;
- the spouse alias (RelationshipMarriageFIN LoveInterest) and werewolf detection by the WerewolfChange power;
- a challenge against a unique chief, and his death reported by name;
- gift and stipend payouts.

## Next

1. **Resolver tool** (`tools/resolve_forms.py`): camps, Locations, holds, strongboxes, leveled actor
   lists and props are done. Still to do: faction FormIDs (so editor-ID lookup isn't needed), and
   reading the load order's overrides into the camps instead of only reporting them.
2. **Spawning properly**: per-outfit bases, placement on navmesh out of sight, behaviour by temper
   and hate (talk first, back down, draw), name cards.
3. **More player deeds**: dialogue (greet, insult, intimidate, persuade), theft and pickpocketing,
   bleedout (downed and spared), surrender, horses, masks and hoods (face covered), witnesses.
4. **Menu**: roster and hierarchy, a person's page (story, temper, grudge, wounds), the world chronicle, the X-ray log
   with a turnable skeleton (pose + shot path from the log),
   wars. Probably SKSE Menu Framework or a Scaleform menu in the bridge's style.
5. **Camps, treasuries, supplies** as places: strongboxes, supply crates, clearing a camp.
6. **Interrogation, routines, funerals, a broadsheet in place of the newspaper, town reputation.**
6. **Interrogation, routines, couriers in place of telegrams, town reputation.** (Rumours, the broadsheet
   and funerals: see above.)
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
