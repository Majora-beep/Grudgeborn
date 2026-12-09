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
## Integration: Phantasm (Nexus 197470, branch mod-197470-compat, 2026-12-08)

**What it is.** Phantasm 1.3.0 by Severause (MIT, github.com/Severause/Phantasm) is an SKSE framework for SE 1.5.97,
AE 1.6.x and VR. It draws live 3D pictures of actors and items on the game's own D3D11 device: the real character in
their outfit, overlays, hair and SMP/CBPC physics, posed or following their live pose and idles, with expressions,
lighting presets and a floor. Another mod opens *views* in named slots and shows them as a Magelight UI image or draws
the texture itself (ImGui, a PrismaUI underlay, an overlay), or asks for *stills* (Figure, Cutout, Portrait, item
shots) as RGBA pixels. It does nothing on its own: no ESP, nothing in the save, one DLL, one ini. API: one C header,
`RequestPluginAPI(kInterface1)` exported from `Phantasm.dll`, append-only with sized structs. Clients so far:
SeverActions (which ships its own copy) and its Showcase.

**In LoreRim.** Phantasm 1.3.0 is installed (`mods/Phantasm 1.3.0`; off in the OOT BRIDGE ULTRA profile). Tailor
4.0.9 ships only Phantasm's licence, not the DLL. MagelightUI 1.10.0, Prisma UI 1.5.1 and SKSE Menu Framework are there.

**What it gives Grudgeborn.** Faces. Grudgeborn has no menu yet (Next, 4), and that menu is where this pays off:
- *A person's page*: the nemesis live, face on (`aim=face`), in what he wears now, scars and all once scars change his
  look. Phantasm keeps his last look for the session while he is far away (`lastSeen`); past that he is "not-loaded".
- *The roster*: up to four cards drawn at once (Phantasm's shared budget; views past four wait their turn), reusing a
  fixed set of slots (`card0`..`card3`), never one slot per person (every slot ever opened stays registered).
- *Portraits* (Portrait stills, head and shoulders on a transparent ground): the picture for a far-away nemesis, a
  wanted poster in the broadsheet, a sketch in a courier's letter, the face at a funeral. A still needs the actor
  loaded, so portraits would be taken while he is near (first meeting, promotion, a new scar) and kept.
- Item views and stills could show a trophy (the weapon he took from the player) on his page. Later, if wanted.

**What Grudgeborn gives it.** Nothing it needs: Phantasm keeps no data and takes no events. Grudgeborn is only a
client named `grudgeborn`.

**Where they overlap or could fight.**
- Actors: Phantasm reads actors and draws them; it never moves them, changes AI or equips anything, and Grudgeborn
  never changes worn gear today, so nothing fights. If Grudgeborn ever dresses its men, it calls Phantasm's
  `RebuildActor3D` instead of `Update3DModel` when Phantasm is there (from a UI task, never in the AddTask drain) and
  `Refresh`es its own views (`phantasm::RefreshActor`).
- Frame time: views draw every frame, during play too, until closed. Grudgeborn opens none on its own; the menu closes
  its views when it closes (`phantasm::CloseAll`), and a load ends them all (Phantasm says "game-load").
- Saving: while an *item* view draws, or for about half a second per item still, the game refuses to save. Item
  pictures stay inside the menu, never during play.
- Other clients share the four drawing views (SeverActions, its Showcase): a Grudgeborn card can wait "busy" and comes
  back by itself.
- Versions: SeverActions bundles a Phantasm; the newest copy must win in MO2 (Phantasm below SeverActions).
- UI: no overlap; Phantasm has no UI of its own. Same events: none.

**Built.** `plugin/src/phantasm.cpp` with the ABI subset in `phantasm_abi.h` (layout from Phantasm's MIT header, no code
of theirs): at kDataLoaded it looks for `Phantasm.dll`, asks for interface 1, checks the table's size and registers
`grudgeborn`; absent, too old or `[Phantasm] bEnabled=0` and every call is a no-op returning false. For the menu:
`OpenActorView` (slot, actor, size, face-on/figure, live/classic pose, Magelight image or hostless SRV, lighting,
floor) with a callback carrying Shown / Waiting / Ended, `CloseView`, `CloseAll`, `Orbit`, `Zoom`, `RefreshActor`, and
`RequestPortrait` (RGBA, needs Phantasm 1.1.0+ for face-on aim). Views are matched by id, never by slot, and forgotten
on a load. The live-view calls have no caller yet; `RequestPortrait` is used by the portraits below.

**The user decided (2026-12-09).** The menu is PrismaUI (as the menu branch already built it). Portraits are taken
during play and kept per save. People the player has only heard of show black, like locked characters in a game.

**Portraits** (`plugin/src/portraits.cpp`, `[Phantasm] bPortraits`, `fPortraitRange`, `fSeenRange`):
- *Taken*: twice a second the ticker looks at loaded actors. One the sim knows (`Simulation::portraitKey(gameRef)`:
  person id, tier, outfit, scars, met), alive and within 40 m, gets a Portrait still from Phantasm (256x320, face on,
  Phantasm's hearth light). One shot at a time, nearest first. A refused or failed shot waits 60 s for that person.
  A new portrait replaces his old one when his tier, outfit or scars change, or after 30 game days.
- *Kept*: two PNGs per shot under `My Games/Skyrim Special Edition/SKSE/Grudgeborn/Portraits/<world seed>/`: the
  picture (`<person>-<hour>.png`, premultiplied alpha divided out in linear light) and his silhouette
  (`-s.png`, black, same alpha). Encoded with Windows' WIC off the game thread. The co-save record `PORT` holds, per
  person, the file, what he looked like (tier, outfit, scars), when it was taken and whether the player has seen him,
  so each save shows the portraits taken by the time it was made. Files are never deleted (an older save still
  points at them). A file deleted by hand falls back to the generic silhouette.
- *Seen*: the player has seen someone once the sim says they met (`metPlayer` or an encounter) or he was in the
  player's line of sight within 25 m. A loaded person near but out of sight is still photographed, so the menu shows
  his own shape in black until the player sees him.
- *For the menu*: `portraits::ImageUrl(person, known)` gives a `data:` URL for an `<img>` in the PrismaUI page: his
  Phantasm portrait if seen (or `known`), that portrait blacked out if not, or nothing when Phantasm never pictured
  him. Grudgeborn draws no stand-in images of its own (the user, 2026-12-09). `portraits::Seen`, `portraits::HasPicture`.

**Live views in the PrismaUI menu** (`plugin/src/liveview.cpp`). PrismaUI renders its pages on the CPU and cannot show
another mod's texture, so the page leaves a stage see-through and reports where it is, and Grudgeborn draws
Phantasm's offscreen there: an engine menu (`GrudgebornLiveView`, depth 5, Phantasm's blank `phantasm.swf` as its
movie) draws from its `PostDisplay` during the UI render, and PrismaUI's page lands on top from its Present hook. This
is the approach Phantasm Showcase documents for PrismaUI; the code is Grudgeborn's own. Views are opened `hostless`.
- *The locked-character look, live*: someone the player hasn't seen is drawn as his own figure in black, still
  moving through his idles. Phantasm's live views come on one flat clear colour per lighting preset (no floor), so the
  shader reads the backdrop from the offscreen's top corners and paints every other pixel black (tolerance 0.008 on
  square roots, a 1.5-texel dilation to close pinholes), over the stage's colour. Silhouette views use the studio
  light, which follows the camera, so the figure stands clear of the dark backdrop. Checked offline on Windows' WARP
  device with a synthetic figure (a cloak nearly as dark as the backdrop stays solid); not seen in game.
- *API for the menu*: `liveview::OpenPerson(slot, person, w, h, {faceOn, floor, lighting, known})`,
  `SetStage(slot, pageW, pageH, x, y, w, h, radius, "#rrggbb")`, `Close`, `Show(on)` when the menu opens or closes,
  `SetStatusSink` for "shown", "shown:silhouette", "waiting:busy", "ended:not-loaded"...; `phantasm::Orbit/Zoom` by
  slot for drags. A load ends every view (`Reset`).
- *Limits*: Phantasm draws only actors whose 3D is loaded (near the player), or their last look this session; anyone
  else ends "not-loaded". At most four views draw at once (shared with other mods); more wait "busy".

**The character view, after Assassin's Creed Odyssey's mercenary screen (the user's reference, 2026-12-09).** For the
character part of the menu only:
- *The lineup*: an outfit's people standing side by side on a dark stage, each with a rank badge and name above, a
  tier track along the bottom to step through the hierarchy (soldiers -> lieutenants -> captains -> leader),
  previous/next to move. Four stand live at once (Phantasm's limit).
- *Undiscovered*: someone the player has only heard of stands as a black figure, his name replaced by "Undiscovered".
- *Defeated*: dead or beaten people are shown slumped, "Defeated" in red under the name. Phantasm cannot draw the
  dead, so the slump would be an `idle` hint (an injured/defeated idle from the game's own animations, its file to be
  verified against the data) on someone alive, and the dead need another answer (see below).
- *A person's page*: one figure large on the right (face on, orbit and zoom by dragging), the name and badge top
  left, his story (temper, grudge, scars, what he did to the player) beside it, and what he carries.
- *Four at a time* (the user, 2026-12-09): the lineup shows four people per page, Phantasm's live limit.
- *Too far to draw live* (the user chose Phantasm's stored stills, 2026-12-09): each capture now takes two stills
  together, the portrait and a full standing figure (Cutout, 320x640, weapons drawn, `-figure.png` and its
  blacked-out `-figure-s.png`). `portraits::FigureFor(person, known)` gives the figure's data URL, its size, whether
  it is the silhouette, and `standingPx` (how tall he stands in the picture), so the page stands everyone on one floor
  at true relative heights. The page shows the live view when `OpenPerson` reports "shown", and his stored figure
  when it ends "not-loaded" or was never opened. Never pictured by Phantasm: no figure (the slot stays empty or shows
  only his name). Saves from before keep their portraits and get a figure at the next capture (co-save `PORT` v2,
  v1 still read).

Unverified in game: the shot itself and the live view (Phantasm 1.3.0 on LoreRim), PNG writing under MO2's VFS (the folder is in My
Games, outside the VFS), the line-of-sight call. The PNG encoder was checked outside the game on a synthetic image.

## Light and dark: what the player is known for (branch player-reputation, 2026-12-09)

Fame (renown, titles) says how many people know of the player; this says what they think of him. Inspired by RDR2
enRAGE's honour and KOTOR's light and dark, built from scratch (no enRAGE code or files). Data `data/alignment.json`
(our own design; every Skyrim name in it checked against the masters), types `core/include/gb/alignment.h`, rules
`core/src/world_alignment.cpp`, the game side `plugin/src/alignment.cpp`, the page in `ui/views/Grudgeborn/menu.html`.

- **True, overall and area.** `AlignmentState::truth` (-1000 dark .. 1000 light) is what he really did. His
  **overall reputation** (`World::alignmentOverall`, the slider) is the truth less what no one knows: deeds still hidden
  and those buried for good (`buried`). A deed nobody saw moves the truth only, until it comes out: a discovery roll
  each day (murder 8% over 20 days, a body found), a crime reported within 48 hours (`reportsHourly`), or
  `alignmentFoundOut` (an interrogation can call it). A deed seen with his face covered stays off his name (logged
  "masked"); the page says "Only you know you are <rank>" when the truth's rank differs.
- **Area reputation** (a hold's, `World::believedIn`): the overall one moved by what he did *there*
  (`World::areaShift`): `areaDeedWeight` × the known deeds done in that hold (as firmly as it believes them, plus the
  folded ones it remembers, `local`), `areaStandingWeight` × its standing (renown less infamy), and `areaLikedWeight`
  for each of its people who think well of him (regard ≥ `areaLikedRegard`); at most `areaMaxShift` (300, about a
  rank) either way. **It never leaves the overall reputation's tier** (`World::alignLimit`): with a dark name (below
  Neutral) a hold thinks him at best Ruthless, never Neutral or good; with a good name at worst Decent, never Neutral or
  bad. Only a Neutral name lets one hold think him good (Decent) and another bad (Ruthless), within `areaMaxShift`. So a
  Wicked man loved in Whiterun is Ruthless there and Dreaded where he did the killing.
  Word of deeds still travels (rumour reach `rumourReach × fame`, road hops at `hopFalloff`, `spreadPerDay × fame` a
  day) and says whether a hold has heard of the deeds themselves (`heardOfIn`); after `foldDays` a deed folds into
  `settled` and `local` (the log keeps the last `keepRecent`).
- **Faction reputation** (`World::outfitBelief`): the overall one moved by the faction's own regard for him
  (`factionRegardWeight` per point, -100..100) and half what he did in its holds, at most `areaMaxShift`, kept in the
  same tier. A faction that likes him sees him as it would have him: the decent lighter, those that favour the wicked
  (leaning < 0: vampire covens, Volkihar, the Reavers, the Blackblood Marauders, the Brotherhood, cults) darker, one of
  their own; those already give a dark name more work and better pay (`alignJobWeight`). The page tags them "favour the
  wicked". Mainland bandits are Skyrim's own BanditFaction, not an outfit here: each bandit answers by his own AI
  morality (`natureOfRef`), and the wicked admire a dark name. The Brotherhood and the Thalmor (`seesHidden`) also
  count his hidden dark deeds.
- **Entering a hold** (`World::visit`): a notice of that hold's reputation of him, "Whiterun Hold: here you are
  Ruthless (across Skyrim, Wicked).", sent as a Major notice so the player's filter does not drop it; not again for the
  same hold within `areaNoticeHours` (6), never on the first poll of a session. INI `bAreaNotice`.
- **Ranks** (light to dark): Paragon 700, Honourable 400, Decent 150, Neutral -150, Ruthless -400, Wicked -700, Dreaded.
  `bandOf` maps them to 3 .. -3.
- **What moves it** (`deeds`, weights before the scales): murder -60, feeding seen -30, killing the beaten -15, broken
  word -8, assault -8, horse theft -6, cruelty to the spared -6, bribe -5, pickpocket -4, theft -3, intimidation -3,
  trespass -1; contracts, cannibalism and other secret dark deeds carry their own weight and stay secret (only the
  outfits in `seesHidden`, the Brotherhood and the Thalmor, learn them). Light: rescue 25, freed captives 15, sparing
  12, a camp cleared 10, healed 8, charity 6, kept word 3, kindness 2; atonement: a temple gift 10, a cure 30. Dark
  weighs `darkScale` 1, light `lightScale` .8; atonement `atoneScale` .35 and at most `atoneCapPerDay` 45 points a day:
  dark deeds stick, coming back is slow.
- **Where deeds come from.**
  - Crimes: the witness scan (`reputation_events.cpp`) sends `alignCrimeKey(crime)` with the witness count; "Necks
    Bitten" counts the bystanders who saw; Intimidations and Bribes increments; gold given to a `JobPriestFaction`
    speaker (25 or more) is a temple gift.
  - Grudgeborn's own events: sparing or killing the beaten (`world_mercy.cpp`), freeing captives, rescues, charity,
    healing, cleared camps, kindness, and jobs: a job for a dark or light purpose (`jobs` weights per job key), kept
    or broken word.
  - Quests: 56 verified outcomes (`quests`), checked once each in `defeat.cpp`'s renown poll. Choice outcomes are
    **exact**: the stage was done (`GetStageDone` through a condition item), because the old `current stage >= n`
    matches both branches (DA05 kill 100 / spare 105). DA16 also reads `DA16ErandurDead` (001052EC). Stage 0 means
    completed and not failed.
  - Stats catch-up for old saves (`stats`): Murders, Assaults, Items Stolen, Pockets Picked, Horses Stolen, Necks
    Bitten, Bribes, Intimidations, Vampirism Cures (exact SkyrimSE.exe names). The first sight is a capped rumour
    catch-up; later increments of the `live` ones become deeds; the crime stats are not live because the witness scan
    counts those already.
- **Factions.** Each outfit leans light or dark (`leaning`, by key or kind; `kindLeaning`, `faithLeaning`). A
  good-leaning outfit whose hold believes him -400 or worse offers him no work and no aid (`alignJobWeight` 0,
  `alignAidRefused`); the wicked weigh a dark name up to 3× and pay more (`alignRewardScale`), and give a saint 0.35
  of the work. Good outfits that hear of a monster take an interest (heat 2.5 a day, a hunt at 30: the Vigilants,
  the Dawnguard); the wicked target a saint. Repeat offenders pay more bounty (`alignBountyScale`).
- **People** react by nature (`natureOf`: outfit leaning, faith, traits, temper; the plugin falls back on AI Morality
  and Confidence): the decent `Trust` a good name and `Dislike` or `Fear` a dark one (cowards fear, the proud scorn);
  the wicked `Admire` a dark name and `Scorn` a saint; a stranger who never heard of him is `Neutral`. `reaction()`
  gives the attitude, a price factor, persuade and intimidate shifts and a remark.
- **Prices** (verified mechanism): barter prices come from the GMSTs fBarterMin, fBarterMax, fBarterBuyMin and
  fBarterSellMax (LoreRim's Economy Overhaul sets 3.0 / 4.0 / 2.0 / 0.5, so they are read at runtime, never assumed).
  When dialogue opens with a merchant or fence the plugin scales them by the reaction's factor (fear: cheaper,
  contempt: dearer, ±`priceSwing` 30%), and restores them when dialogue and barter close.
- **Speech** (verified mechanism): persuasion checks are `Speech >= SpeechEasy/Average/Hard/VeryHard...` (globals
  10/25/50/75/100); intimidation is `GetIntimidateSuccess` (655), which reads Speech and the kModPlayerIntimidation
  entry point. For the conversation the plugin shifts the speech globals by the reaction's persuade bonus and gives a
  temporary Speech modifier for intimidation (±`speechSwing`), undone on close.
- **Remarks**: a speech balloon on the HUD (`gbRemark`, kept up over dialogue) on greeting (if the reaction is strong
  enough, once per person per 5 minutes), on threats and at the barter screen. Lines are keyed
  `attitude.kind.dark|light` then `attitude.kind`, with `{rank}` and `{title}`: "I know who you are. I'd never cross
  you.", "I'd never listen to scum like you." Skyrim's voiced lines that would fit (guard greetings 0002BDDD, the
  relationship topic 00020B97, the fear topic 0003916B gated by WIAssaultedFaction) are **not** used: `Say()` on those
  is untested and Guard Dialogue Overhaul rewrites their conditions. They are candidates.
- **Masks**: `FaceHidden` reads LoreRim's OCF keywords (OCF_HeadTypeMask, OCF_HeadTypeMask_Full,
  OCF_HeadTypeHoodMasked) or head armour covering slot 30 or the mouth slot (closed helms 30/31/42/43, dragon priest
  masks 30/42; open hoods are 31/42 and do not hide him).
- **Titles**: "the Butcher of <place>" at 3 known murders in one place, "the Saint of <hold>" at 600 believed, "the
  Terror of <hold>" at -700, each only where his own deeds there moved the area at least half `areaMaxShift` (not in
  every hold his name reached), added to his titles and the chronicle. The page's header shows the latest three.
- **The page** ("Reputation", the second part of the You section, Q/E or LB/RB): his live Phantasm figure in the middle (`liveview::OpenPerson`
  with the player sentinel `kPlayerFigure`, `glow`: the shader keys him over a glow in the stage's fill, blue / grey /
  red by his overall reputation, no floor, studio light; drag to turn, wheel to zoom through `phantasm::Orbit/Zoom`), the vertical
  slider beside him with the rank marks (gold arrow: his overall reputation, "Across Skyrim"; grey: this hold's), "Here in <hold>" with the shift for what he did there, each hold
  (bars from the centre, "never heard"), the last deeds (the same deed the same day folded into one row, the unknown
  ones marked "no one knows"; a kindness the atonement cap left at 0 is not logged) and what each faction makes of him (with its shift). Without PrismaUI the book has the same page.
  The slider's ends read Revered (top) and Reviled (bottom).
- **His stance on the page**: each rank in alignment.json may name a `stance`, an animation file under Data\meshes for a
  man and for a woman, which the figure loops through Phantasm's `idle` hint (`file:<path>`; it needs `pose` captured
  and `motion` on, which live views have, and Phantasm drops it when the view closes, so his idles elsewhere are
  untouched). Paragon: Arm Movement Animations' "priest or noble" (formal); Honourable: its "right hand on top folded
  arms"; Decent and Neutral: his own idles; Ruthless: its hands on hips; Wicked: its arms crossed on the chest; Dreaded:
  [CATA] Leviathan Animations II's heavy-armour standing idle. All are LoreRim's loose files (Phantasm reads loose files;
  it does not promise BSAs), enabled in every LoreRim profile, checked as Skyrim SE 64-bit packfiles. A file missing
  from Data (the mod not installed) falls back to his own idles, logged (`liveview::PlayerStance`).
- **INI** `[Alignment]`: bEnabled, bPrices, bSpeech, bRemarks, bAreaNotice, bStance. Saves: root key `alignment`
  (`buried` and `local` included), round-trips exactly.

Not built (notes): the darkening look at the extremes (paler skin, eyes: needs face tint work tested in game; would be
an INI switch off by default); followers and spouses objecting or leaving; children fleeing a Dreaded player; guards
following the wicked and telling him to move on; a jarl refusing or stripping Thane; the wicked offering an alliance
(the `faction-alliances` branch is not merged here); deeds as story entries (`player-story`) and cruel interrogations
(`interrogation-leads`) once those branches land: both only need to call `alignmentDeed`.

Only the game can verify: the GMST change taking effect before the barter list prices its items; the speech globals
and the temporary Speech modifier reaching persuade/intimidate checks (and Requiem's SilverTongue on top); the
condition-item GetStageDone; FaceHidden on LoreRim's helms and hoods; the HUD balloon showing over dialogue; the Necks
Bitten bystander count; the temple gift detection; the player's live figure keyed over the glow; each rank's stance
(the Arm Movement files were made as OAR's arms-crossed offset: whether Phantasm plays them as a whole standing pose or
only moves the arms, and how each one reads, needs a look in game).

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

## Leads: knowing people the player never met (`core/src/world_leads.cpp`, 2026-12-09)

Names are no secret (the Hierarchy tree shows them); what the player learns of a man are **facts**, one bit each in
`Person::intel` (saved): his **look**, **old wounds**, **his blood** (racial resistances), **temper** and vices,
**faith**, **where he is found**, **secrets** (a strongbox he knows, a life he owes, schemes), **kin**, **how he
fights**, his **heirloom**, his **routine** and **what he fears** (fire, frost, lightning, the dead, daedra, beasts,
dragons, spiders, deep water; and the player himself once he has beaten him three times). `World::knowsFact` adds what meeting him shows (look, style, blood,
temper, wounds). `World::known(p)`: **BySight** once his look is known (met, a famous lore leader, or told): his figure
shows in the lineups; **Named** with any other fact; **No** otherwise. His page lists every fact, "???" until learned,
weaknesses to use in blue (a limp, a coward, a routine), strengths to beware in red (an heirloom, a Power's favour).
The texts are written from the world as it is (`ui_views.cpp factsOf`), so a learned fact is always true; one with
nothing to tell says so ("No kin anyone knows of"). `Person::leads` (how he came to be known, at most 6) shows under
"How you know of him".

- **A spared man may talk about who he answers to** (`World::betrayal`, from every mercy outcome): someone above him,
  never his own kin or friend, preferring one the player still has things to learn about. Whether he talks
  (`talkChance`, at most 90%):
  - temper first: Coward 50%, Drifter 45%, Greedy 35%, Cold 25%, Hothead 15%, Proud 5%, Loyal 3%;
  - how the mercy landed: softened or forgiven x1.3, a life debt x1.6, broken (leaving the life) x1.8, rested x0.8, a
    resented debt x0.3; humiliated, enraged, devoted or scheming: never;
  - fear of his own: a Cold or Hothead leader x0.7, and x0.4 for a coward, who fears retaliation more than he fears
    the player; cults and covert outfits x0.6; an outfit in its last stand x1.5 (no one left to punish him);
  - loyalty: x0.75 for each brother, cousin or friend he has in the outfit; a traitor x2, a braggart x1.3.
  How much: 2 facts (+0..1), +1 for a life debt or a broken man, +2 for a traitor, +1 for a braggart, at most 5; a
  coward under a hard leader only whispers one. What: about the man directly above him anything (look, style, temper,
  haunt, routine, kin, heirloom, wounds, faith); about one further up only what the men say (look, style, heirloom,
  temper, haunt). He may tell nothing of the man's face at all. A coward who keeps quiet under a hard leader says why.
  Measured (sim_test, 300 trials each): cowards talked 210 times (2.5 facts each), under a cold leader 76 (all
  whispers), traitors 276 (4.4 facts).
- **Witnesses** (`World::intimidated` / `bribed` -> `tellAbove`): a witness in an outfit who is frightened into
  silence may talk about the man above him (talkChance as if rested, x2 for a coward; up to 2 facts), and one who is
  paid may sell a little more (as if softened, x1.6 for a greedy man; 1 fact). Proud and hot-headed men never do.
- **Letters** (`World::collectMail`): a letter tells its writer's temper, and where he is if it came from where he
  was last seen; a pen pal lets slip one of his kin, his gods or what he fears. An answer to the player's letter tells
  his temper.
- **The X-ray** (`World::recordShot`): a serious wound the player dealt shows his old wounds; a man hit with the
  element he fears (fire, frost, lightning) flinches, and the player learns what he fears.
- **Papers** (`papersFound`): orders in a cleared camp tell where its officers are found, what they keep, the evenings
  they keep (1 fact each, never a look); a robbed strongbox's ledger tells 2 of the leader's. A chronicle line.
- **Rumours and broadsheets** (`heardOf`, via `news::learnFromRumour` / `learnFromIssue`): an officer or nemesis in a
  rumour gives 1 of temper, look, heirloom, style, faith; in an article 1 of temper, style, heirloom; a Wanted notice
  gives his look and where he was last seen. `tellRumour` and `makeIssue` stay pure (asking for news never changes the
  world): the facts are given by `NativeSimulation::rumour` and `broadsheetBought`, when the player hears or buys it.

## Kits: how a man fights, his heirloom, his evenings (`core/src/world_kit.cpp`, `plugin/src/kit.cpp`)

Every man gets a kit the first day he exists (`World::ensureKits` from `daily()`, `ensureKit` for strangers met),
from a hash of the seed and his id, never the world's dice, so it is the same for the same seed and saved:
- **Style** (`Person::style`, `arm`): shield and one-hander, two-handed, dual wield, archer or mage, weighted by race,
  outfit (cults lean to magic, covert outfits to blades and bows, armies to shields) and trade; then the weapon kind.
- **Heirloom** (`Person::heirloom`): a named enchanted weapon of his kind, for 60% of leaders, 35% of captains, 15% of
  lieutenants, 3% of the rest; never a mage. Taken from him while he's down (mercy robbery of his weapon) it is
  `lost`.
- **Routine** (`Person::routine`): drinkers, gamblers and skooma fiends (70%) and some officers (25%) keep one evening
  a week at an inn (`gb/inns.h kInns`, 20 inns, each Location verified in Skyrim.esm / Dragonborn.esm) on their
  outfit's ground or home hold; outlaws only at remote inns, thieves at the Ragged Flagon.

In the game (`kit::Equip`, from `spawnNear`): a man keeps a weapon of his kind if he carries one; otherwise he gets one
from the vanilla `LItemWeapon<kind>` list at the player's level, so mods that add to those lists show up. His heirloom
is resolved once from `LItemEnchWeapon<kind>`, named with an override name, and its form and effect ("burns",
"freezes") go back to the sim (`Simulation::heirloomResolved`), so he carries the same one every time. Mages get
Firebolt, Ice Spike, Lightning Bolt, or Raise Zombie and Flame Atronach; archers get twenty iron arrows if they have
none. The player walking into an inn (`PlayerState::inn`, `news::InnOf`) during a man's evening brings him there once
a day (`NativeSimulation::evening`); only a Murderous man draws steel. Unverified in game: the leveled-list resolution
from a spawn, the override name on a dropped weapon, the off-hand equip, the inn Location matching.

## The UI

The layout the user agreed to: nothing on the HUD that doesn't need to be there, and everything else in one menu.

**In the world.** No permanent HUD element. When the crosshair rests on someone close who knows the player (SKSE's
CrosshairRefEvent), a small card appears under it: name, outfit, one line ("remembers you robbed him", "owes you his
life", "wants Lydia dead"). Strangers get nothing; the game's own prompt already shows the name Grudgeborn gave them.

**When something happens.** One line top-left, at most one every `fNoticeGapSeconds` (4 s), a queue of five, stale
lines (45 s) dropped. Every line has a loudness (`gb::Notice`): Minor goes only to the log, Normal queues, Major jumps
the queue, Prompt (a beaten man at your feet, a letter just sent) is shown at once through the game's own
notifications. Chronicle entries get theirs from `noticeLevel`: the player's grudges and deeds are heard, a new
nemesis or a Power stirring is Major, the world's daily life (and the player's own kills) are Minor. Every
`ShowHUDMessage` in the plugin and every `GameApi::notify` from the core now go through `ui::Notice`; only the
innkeeper's rumour lines stay direct, since they are speech the player asked for.

**When a nemesis turns up.** A title card like the location-discovered card: subtitle ("Nemesis - Captain of the
Forsworn"), his name, one line of history ("You robbed him. Third meeting."). The core marks the encounter's lead
(`SpawnRequest::titleCard`); the plugin shows the card once, when he is within ~60 m and in the player's line of sight.

**The menu.** One page, opened by its own key (below) or by holding Start on a gamepad. Tabs: Nemeses (who hates you, how much, why, last seen;
select one for his life story; the companions' enemies below), Factions (outfits that know you: standing, leader,
size, wars, camps, favour owed either way, perks; awake Powers last), Chronicle (newest first, from holds the player
has been to, plus anything about him and wars declared), Letters (letters and correspondents; "Write a letter" opens
the courier's menus), You (titles, main quest, standing per place, the debt ledger, companions and their titles and
nemeses, the X-ray log), Settings. Wipe-outs (player-wipeout) are covered: an outfit in its last stand shows "gone to
ground at ..." or "cornered" in Factions, which also lists the outfits the player wiped out and the ground they left
(who took it, or still open); the titles earned that way (`earnedTitles`) join "What they call you" with where each is
used and what the fallen's friends call him instead. A wipe-out is a Major line, a last stand a Normal one. Not yet on
main, so not covered: player-defeat (captivity, the Dragonborn-Breaker title) and faction-jobs; Jobs go under Factions
("Work"), and defeat's titles into the same title list, when those branches land.

**The layout** (the user's choice, after screenshots of another mod's menu: its arrangement, drawn from scratch here
in CSS, with Skyrim's colours; no files, art or code of that mod). A bar of sections at the top (Hierarchy, Nemeses,
World, Jobs, Letters, X-ray Log; You and Settings on the right) with the page's title in the middle; under it a strip to
switch between outfits (or a section's parts); a footer of button hints that follow the device last used.
- **Hierarchy**: one outfit at a time. Notoriety as a bar with a mark at each threshold (10/30/55/80) and its
  number, plus the favour owed, a war or a last stand beside it; strength (men and named against what it started
  with: Strong, Holding, Weakened, Weak, Broken) with bars for ground, men, money and supplies. Then the chain of
  command: rank labels on the left (Leader, Captains, Lieutenants, Sworn), each rank a row of cards joined by elbow
  lines; a card holds the name, the epithet, a status word (his hatred, "Owes you", "Stranger", "Nemesis") and his
  threat as five diamonds (rank sets the floor; his might from fights with the player, scars and being a nemesis
  raise it). Hatred makes the card red, a debt blue; empty seats since the last shake-up are "Vacant". The chosen
  card gets a note beside it ("Leader of the Forsworn. Remembers you robbed him."). Below: the Fallen, newest first,
  "by you" where the player killed them. The sim has ranks but no "serves under" link, so the tree is by rank.
- **A person's page** (A on a card): who he is (role, race, age, temper, trade, faith, home), ties as tagged rows,
  marks, then what he holds against the player (hatred, grudge, threat), what he remembers, meetings / beaten /
  spared / scars as number tiles, and his story by year. B or Back returns to the card it came from.
- **Nemeses**: a list on the left, the chosen one's face, grudge and record on the right. **World**: the chronicle
  and the camps. **You**: titles, standing per place, companions, debts, and the player's record as tiles; who holds
  the title of the one who beat the Dragonborn (his epithet, fame, since when, how often it changed hands, the holds
  that speak of him, his admirers), or why no one can yet (the Greybeards haven't trained the player); a captivity
  under way (captors, camp, ransom, a rescuer on his way); every time the player was beaten, newest first, each
  opening the victor's page.
- **Jobs** (`PlayerPage::jobs`, `JobRow`, from `World::playerJobs` / `viewOf`): jobs under way and offered as cards
  (kind and employer, what to do, why they ask, what he carries or must bring back, reward, giver, hold, deadline),
  each opening the giver's page; the prices on the player's head (contracts against him: who has his name, who paid,
  how many crews so far); the latest six done or failed, with the counts in the title line.
- **A man's page** also shows how many times he beat the player, what he took and still holds ("kill him and it is
  yours again"), and his title and fame if he holds it.
- Data: `FactionRow::chain` (`ChainLink`: state, line, threat), `strength`/`ground`/`menShare`/`money`/
  `supplyShare`/`strengthWord`, `fallen`/`fallenCount`; `PersonPage` gained the counts, threat, grudge and `why`.

**Settings.** Each element switches off on its own (`bNameCard`, `bNotices`, `bTitleCard`), and `bQuiet` keeps only
the nemesis title card (and prompts). The menu's Settings tab writes `GrudgebornUI.json` next to the data.

**Opening it.** Keyboard: `iMenuKey`, a DirectInput scan code, default 0x16 (U). U is bound by no vanilla control,
and a scan of the LoreRim list's mod configs found no mod using it; K, the first choice, is taken by two (Dragonborn's
Bestiary, Know Your Roads). The key can be changed in the INI or in the menu (Settings, "Change", then press a key;
Esc cancels, and Esc and Tab are never accepted because they close the menu). The same key, Tab or Start closes it, and so do Esc and B at the top level (on a page they go back).
Gamepad: holding Start for `fStartHoldSeconds` (0.5 s) opens Grudgeborn's menu, and a tap still opens the
Journal (`bGamepadHold=0` gives Start back to the game untouched). This is a vtable hook on the game's
`MenuOpenHandler` (`CanProcess`, `ProcessButton`): when Start goes down and the game would act on it, the handler
swallows the press and keeps tracking it; at the hold time it opens Grudgeborn's menu (once), and on release before
it opens the Journal itself through `UIMessageQueue` (`JournalMenu`, kShow), which is what the vanilla handler does.
So a hold never opens both, and a tap is never lost. When the game wouldn't act on Start (another menu open, the
world not loaded) the hook stays out of the way.

**The lineups** (the user, 2026-12-09; after Assassin's Creed Odyssey's mercenary screen, arrangement only). People
standing side by side on a dark stage, a diamond badge (his threat) and his name above each. Y on a gamepad or T on the
keyboard switches view; the tree and the Nemeses list stay as they were:
- *Hierarchy*: the outfit's four highest-ranking living members (leader, then captains, lieutenants, sworn men), one
  stage, no paging.
- *Nemeses*: everyone who hates you or your companions, four at a time, the sworn nemeses and the most dangerous
  first, the dead last ("Defeated" in red, the figure darkened); a diamond per page, Previous / Next on LT/RT or Z/C (the
  arrows also turn the page at the edges).
- *Undiscovered, heard of, known*: someone the player knows nothing of stands blacked out under "Undiscovered" (and his
  page doesn't open); a man he knows by name only stands black under his name ("Heard of"); known by sight, he stands
  as himself. The famous are known by sight from the start: outfits.json `loreLeaderFamous` on the civil war's
  leaders, the jarls, Elenwen, Madanach, Maven Black-Briar, Kodlak Whitemane and Alduin. See "Leads" below for the rest.
- A stands on a person's page, which then carries his figure large on the right (drag to turn, wheel to zoom).
Grudgeborn draws no figures of its own (the user):
- *Where figures come from*: `ui::SetFigureSource` (state.h; the wiring for mod-197470-compat is written there, a few
  lines in main.cpp when it is merged) and `liveview::SetStatusSink(ui::FigureStatus)`. Unset, as on this branch, the
  lineup and the page show names only.
- *Per slot* (`card0`..`card3`, `person`; four live at most): the page sends `gbFigure` with the slot's size in device
  pixels (CSS px x devicePixelRatio) and its stage; the plugin calls `SetStage` then `OpenPerson`. "shown" makes the
  slot see-through (the live view is drawn under the page); "ended:..." or a false `OpenPerson` sends his stored
  figure (`FigureFor`), drawn in the slot; none: his name only. The answer comes back as `gbFigureState`.
- *Holes*: while a stage is up the page's backdrop is painted as four pieces around it (`.mask`), so nothing of the
  page lies under a live view; slots showing a still or a name paint their own dark stage.
- *One floor*: stored figures share one scale with the feet at the picture's foot (to be confirmed with
  mod-197470-compat), so one factor per page, from the tallest `standingPx`, keeps true relative heights.
- *Housekeeping*: leaving the lineup or the page closes its slots (`gbFigureClose`), layout changes re-send the
  stages (`gbStage`: resize, scroll), and every way the menu closes (B, Esc, Tab, the menu key, Start, a load) closes
  the slots and calls `Show(false)`; opening calls `Show(true)`.

**The look.** Skyrim's palette, CSS only (no game assets): smoke-blue backdrop with mist at the edges and a
vignette; bone-white text; aged gold for rules, frames, rank labels and the threat diamonds; dragon-blood red for
hatred; frost blue for debts; the title in a spaced serif (Sovngarde or Trajan when installed, else Georgia), the rest
in Futura Condensed when installed (else Bahnschrift Condensed, which every Windows has). Letters are shown on parchment.

**Controls.** Mouse; keyboard: arrows move between cards, Enter opens, Esc goes back or closes, Q/E switch outfit, V
the section, T the lineups, Z/C the lineup's page, the menu key closes; gamepad: the plugin forwards the buttons while the menu is open (`gbPad`, W3C
numbers): d-pad moves, A opens, B goes back or closes, LB/RB switch outfit, LT/RT turn the lineup's page, Y switches to and from the lineups, View the section, Start closes.

**How it is built.** Everything the UI shows is a read-only view on the `Simulation` seam (`gb/ui.h`,
`core/src/ui_views.cpp`): `nameCard`, `titleCard`, `nemesisList`, `personPage`, `factionList`, `chronicleRows`,
`ledgerRows`, `followerRows`, `playerPage`, beside the existing `letters`, `correspondents`, `standings`, `camps` and
`xrayText`. `ui::menuJson` and `ui::menuBook` build the menu from the seam alone, so another backend gets the same
menu. The holds the player has visited are saved (`player.visited`). sim_test section 10 checks the views.

The painter is **PrismaUI** (HTML/CSS views for SKSE, built on CommonLibSSE-NG, SE and AE; already in the LoreRim
list). It was picked over a Scaleform SWF because the views are plain HTML (`ui/views/Grudgeborn/hud.html`,
`menu.html`, deployed to `Data/PrismaUI/views/Grudgeborn/`) that can be written and diffed here, with no Flash tool
chain. Its header is vendored as `plugin/src/PrismaUI_API.h`. It is a soft dependency: without it, lines and the title
card use the game's notifications and the menu opens in the Book Menu (the broadsheet's reader). A tab in the vanilla
Journal would need the Journal SWF edited; not done.

**Faces (Phantasm portraits, mod-197470-compat).** The user decided: portraits are taken during play with Phantasm and
kept per save, and people the player has only heard of show black, like locked characters. The menu shows them on the
Nemeses rows and on the life-story page, 4:5 (the source is 256x320); no live 3D views. The menu doesn't know where
faces come from: `ui::SetPortraitSource(url, seen)` takes two functions, and until something sets them every face is
black. Rows ask for their faces once drawn (`gbPortraits`, one `gbPortrait` answer per face, so a long list never
travels as one multi-megabyte call); the page carries its own (`portrait`, `seen`; "Unknown face" when he was
photographed but never seen). Rows pass `known` = the player met him (`NemesisRow::met`; a companion's enemy may be
only a name). When mod-197470-compat is merged, one line wires it: `ui::SetPortraitSource(portraits::ImageUrl,
portraits::Seen)` in main.cpp's kDataLoaded, after `ui::Install()`. This replaces the earlier "portrait-free" list.

**Unverified in game** (built, `sim_test` passes, the menu page checked in a browser with mock data): that a Start
tap still opens the Journal (the hook relies on `MenuOpenHandler` receiving Start's held and up events, and on the
`UIMessageQueue` route behaving like the vanilla one: same sound, same page), that holding opens only Grudgeborn's
menu, that `CanProcess` is false for Start while another menu is open (so the hook stays out), Start/B/the menu key
closing the menu and the forwarded gamepad buttons (`gbPad`) while PrismaUI has focus, the lineup's holes lining up with the live views (and LT/RT arriving as button events), any figure at all until mod-197470-compat is wired, PrismaUI loading and focusing the views at all, the name card on hostile
actors, the title card's line-of-sight test, and whether the game's fonts reach Ultralight (otherwise the fallbacks).
