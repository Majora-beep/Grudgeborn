# Grudgeborn design

## Done (framework, 2026-12-08)

- **Core simulation** (`core/`), headless and deterministic per seed:
  - People: race-aware names (see "Names" below), temper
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
  - War pacing (`rules.h`, `World::warWeariness`, 2026-12-09). Wars come at a steady 4-6 a year across Skyrim, in the
    history and in play alike.
    - **Before.** The history burned through 45-60 wars in its first years, with the same two outfits back at war
      within days of every peace. Then relations faded to neutral and play had 0-1 wars a year.
    - **Peace.** Every war ends in a peace of 60-120 days (half as long again when they agreed a truce) and bleeds off
      30% of the grievance.
    - **Weariness.** A chief is far less eager for war while he is fighting one (x0.15), and for 240 days after each
      war he fought (x0.35 per war). This counts for every way a war starts: flashpoints, allies turning on each other,
      sworn allies joining, rivals for a fallen outfit's ground.
    - **Old hatreds.** The deep enmities in outfits.json (-50 or worse: the Dawnguard and the Volkihar, the Forsworn and
      the holds) don't fade to nothing. They settle toward half of that, so old enemies keep simmering. Milder starts
      fade to neutral as before.
    - **Broken treaties.** A broken lore treaty (the Concordat) can sour the pair but never starts a war.
    - **Wars end (2026-12-26, the user's paper told of wars nobody saw).** A side whose named men the sim may not kill never
      "broke" and fought on with no men: three wars ran for up to six years, a battle a day, counting thousands of dead that
      never lived, and held the Legion and the Stormcloaks at 0 men. Now a side with no men left gives up, a war cools faster
      the longer it lasts (`kWarTiring`), only real dead are counted, and `World::mendWars` ends such wars (over `kWarRunaway`
      battles) as a save is loaded and gives both sides half their starting men.
    - **Neutral.** `"neutral": true` in outfits.json (the Companions) keeps an outfit out of armies' wars: no war, raid,
      flashpoint or pact with an outfit of kind army, and no relation below `kNeutralFloor` with one.
    - **Checks.** `sim_test data N wars` prints wars per year and the number of bitter neighbours. sim_test checks:
      at most 6 wars in 120 days of play, no history year over 18, at least 2 in the history's last two years, and at
      most one pair back at war within 60 days of a peace.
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

## Old saves: adapt or start over (`plugin/src/main.cpp`, 2026-12-13)

A save made before Grudgeborn was installed (its co-save has no Grudgeborn record at all) is not built into silently:
after the load a message box asks **Adapt this save** (a new world now, as such a load always did, and the catch-ups
that read the save run as on any old save) or **Main menu** (the Journal's quit to main menu; no world is built, nothing
is written to that save). Until it is answered no world exists, so nothing ticks. A save made with Grudgeborn whose
world was missing (the data failed then) is not asked about. `[Saves] bAskOnOldSave=0` never asks.
Unverified in game: the box after the loading screen, and Main menu through `Main::resetGame`.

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

## The game's own officers (`core/src/world_lore.cpp`, outfits.json "loreRanks", 2026-12-17)

User, 2026-12-17: the trees must show each faction's real hierarchy, the game's named NPCs first; invented men only
after. Every outfit whose game faction has named NPCs lists them in "loreRanks" (37 outfits, 195 people): name, rank
(captain = second in command, lieutenant, soldier), role, race, sex and placed reference(s). Names, races and refs
come from the masters (a unique NPC_ and its ACHR), ranks and roles from UESP. Children are left out.

- A rank the game fills is the game's alone: its seats are exactly the game's officers, so no invented man sits beside
  Rikke or Galmar. Invented officers fill only ranks the game leaves empty, below the real ones.
- A lore officer keeps his real name, has no invented past, and is locked like the lore leader (`World::untouchable`
  while lockLoreLeaders): never killed, promoted, recruited away, turned or given jobs by the sim. Only the leader's
  seat can pass to one (strongly preferred: Galmar after Ulfric).
- He dies by the game: the plugin checks his reference(s) every 2 s (`story::Poll`, `Simulation::loreRefs`) and any
  one dead is his death (`World::loreDied`, no blame); the player's own kill finds him by name
  (`World::loreLeaderNamed`, which also takes the game's added titles: "Chief Yamarz", or drops ours: "Skald").
  Limit: a death the game shows by swapping in a corpse actor (Tova's "TovaDead") isn't seen.
- Meeting him in the game marks him met; his body stays the game's (no gameRef: the sim never sends him).
- A name alone is not enough (0.1.6): a mod's own NPC called Astrid is not the Dark Brotherhood's. The plugin says so
  (`ActorInfo::modAdded`: neither his reference nor his base record comes from the game's five masters; a mod that only
  edits or re-places one of the game's people leaves him the game's), and no lookup by name takes him. A save where an
  earlier version tied him to the leader is mended when he is next met or spoken to (`World::disownLore`): untied, and
  the real one unmet again. Limits: the outfit stays known, and a leader an earlier version counted dead by such an
  NPC's death stays dead.
- Older saves adopt them on load (`World::adoptLoreRanks`): a missing officer is made, an unmarked one of the same
  name is marked and seated (Fralia, now under Vignar), invented officers over the seats step down a rank (never one
  the player knows or hates first). New lore leaders (Vignar for the Gray-Manes, Fanari for the Skaal, Torsten for the
  Cruel-Seas) take the seat and the invented leader steps down; "Idgrod Ravencrest" is renamed to the game's Ravencrone.
- `sim_test data 0 lore [trees.json]` checks a new world and an adopted old save.
- What follows from the lock (2026-12-18, the full sim_test after the merge):
  - An outfit whose named men left are all the game's own (Maven and her children) is in its **last stand** once its
    unnamed men are gone: the sim can take no more from them (`World::playerLoss`). The player finishes it by killing
    them himself.
  - The **Circle's full-moon hunts and the Silver Hand's hunts** never use the game's Circle (Skjor, Aela, Farkas,
    Vilkas): their bodies are never sent, and they never die off-screen. Both wait for Companions the sim raised to the
    Circle itself (a captain's seat filled after the game's questline kills one gives the blood). Athis, Njada, Ria
    and Torvar carry no beast blood (`seedBeastBlood`).
  - The **Companions** keep one invented soldier beside their four lore members (outfits.json): with five, the wages of
    fourteen named men left the guild too poor to offer the player work.
  - The **Thalmor** are almost only their lore members, with few men, so they refuse every call for help, and each
    refusal costs relation. In history a canon pact (alliances.json `pacts`) ends only by a war or a fall, never by
    relation alone (`World::allianceUpkeep`), so the Legion still has its pact with them when the player arrives.
  - A **Forsworn raid** that is driven off leaves the doubled watch as its evidence when none of the raiders was one of
    the sim's own (a body is only left for those).
  - Fewer invented officers means fewer agents for jobs and fewer officers to interrogate; the tests expect that.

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

### Wearing a title (0.1.6)

The player wears one title at a time, picked on the You page ("Your titles"); it stands under his figure on the Reputation
page. `core/src/world_titles.cpp`, `gb/titles.h`, `data/titles.json`.

- **Which ones** (`World::ownTitles`): worked out from what the world already knows, never saved: the game's own quests
  (thane of each hold, Dragonborn, Harbinger, Arch-Mage, Guild Master, Nightingale, Listener, Emperor's End, Fatebreaker,
  by the keys of `player_story.json`), wipe-outs and milestones (above; every outfit now has a name of its own, no more
  "Bane of ..."; older saves get the new names), and what his deeds earned (Butcher, Saint and Terror of a place,
  Oathbreaker). Shown without a leading "the" (`bareTitle`). Only the worn one is saved (`wornTitle`).
- **Kinds.** `titles.json` puts every title in a kind (`thane`, `butcher`, `vampires`...). A kind has the lines people say
  of it and a mood: `honoured` (salute, wave, friends come over), `wonder`, `saluted`, `sacred`, `feared` (they back off or
  hurry away; guards point), `scorned`, `secret` (his own people greet him, others are uneasy). No mood: words only.
- **People he passes** (`mindsTick`, `minds.json` `greet.title.<lines>`): where the title is known (its own hold or town,
  everywhere for the rest; `away` in the kind = also elsewhere), while his face shows, about every 45 seconds at most.
  Variants: `.home`, a temper, `.guard`, `.merchant`, `.priest`, `.child`, or an outfit's key (only they say it, and
  nothing else). Named people of the game only speak as members of their outfit. Someone who likes him doesn't cower, and
  someone who hates him doesn't wave. `[Minds] bTitles=0` turns it off.
- **Titles he has but does not wear** (`World::hearsay`, `minds.json` `hear.title.*`): in a town, about every five minutes
  at most and each title in turn (those of this place first), someone talks of one of them as of a stranger: children to
  each other ("If you stay out too late, the Butcher of Riverwood will come and get you!"), a grown-up to a child, guards
  and townsfolk to whoever stands within four metres (who answers), or to himself. Never one who knows the player
  (`knowsPlayer`: three talks, a strong opinion, or a memory of a deed of his), a named grown-up, or a member of an
  outfit. A hidden face changes nothing: they don't know it anyway. Keys go by the title's kind, else by the kind's
  `lines`; `{title}` as a sentence says it. Off with `bTitles=0`.
- **Hermaeus Mora's blessing** (`tendrils.cpp`, `World::moraReady`): a title that does something. While "Champion of
  Hermaeus" is worn, once a day (midnight to midnight; the day is saved, `moraDay`), in a fight against four or more
  enemies within 25 metres (friends and bystanders don't count), tentacles break out of the ground beside up to three of
  them and come down on them. Only enemies within 14 metres and in line of sight, those before the camera first: it waits
  up to eight seconds for three in view, then takes who is there, but never without one the player is looking at. Never a
  follower, a child, someone who gave up or is on his knees, or a dragon in the air. Each takes 60% of his full health (at
  least 150) as the player's own damage, and is knocked down; a nemesis takes 35%, and he and those who can't simply die
  keep a little health. The tentacle is the game's own trap from Apocrypha, its script never started and its collision
  off, so nobody else is touched. What stands is listed in the co-save (`TEND`) and removed after a load. Without
  Dragonborn.esm nothing happens. `[Minds] bMoraBlessing=0` turns it off (so does `bTitles=0`).
- **Nemeses** (`taunts.json`): tags `worn`, `worn:<kind>`, `worn:<outfit key>`; `fallen:<key>` for one who outlived an
  outfit the player wiped out (his own name for the player), `vampire`, `servesPrince`. At about half their meetings they
  speak of the title and of nothing else (hashed by person and meeting, so it stays the same when asked twice). Moment
  `won`: said over the player as he goes down, only about a title.
- **Voices**: these lines are in the catalogue (`tools/voice_lines.py`); passing remarks use calm references, children
  none. Where a line of talk names the title, the voice says it without (`data/voice_rewrites.json`).

Not verified in game: the reactions, and how the picker feels on a pad.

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
- **Global limits**: one downed man at a time (a nemesis too); 10 real minutes between downings (CooldownMinutes;
  nemeses count too). When one goes down, everyone else loses the flag at once.
- **The dice** (2026-12-23; the user: far too many went down, and nemeses piled up). A nemesis goes down half the time
  (NemesisChance), an old grudge a quarter (GrudgeChance), else he dies like anyone. One roll per fight.
- **One fight, one wrong** (`OffenseContext::blow`). Every hit used to be an assault of its own (25 a blow every 4 s,
  against a breaking point of 40-90), so a stranger was a nemesis after two to four exchanges, and nemeses always went
  down, past the cooldown. Now a fight's first blow counts in full, the rest 15%, at most 1.5 assaults in all, and he
  becomes a nemesis only once the fight has been over for an hour or two and he is alive (`World::fightsOver`) or he was
  spared. The blow that kills adds nothing (`lethal`), and what the fight gave him can't help him cheat death.
- **Demand surrender** (`World::demandYield`, `kAskedYield`; INI `DemandSurrender`, `SurrenderHealth` 25, `SurrenderScale`):
  Activate by an enemy fighting the player with a quarter of his health or less, and he may give up: cowards about 95% at
  the edge of death, the proud 20%, half that at a quarter; less with hate, as a nemesis, with others beside him, or with
  the player badly hurt too. One roll a day, so asking again changes nothing but hurting him more may. First meetings
  count, DownedMode doesn't matter, and it neither waits for the cooldown nor starts it. Then he is down like any other.
  One already on his knees gives up for certain (user, 2026-12-26: a bandit at 3% knelt, was told to yield three times, and got up to hit him
  after each): Skyrim has badly hurt people drop, rise for a blow and drop again. `Watch` (mercy.cpp) sees it twice a second by the
  life state or the bleedout flags; it holds for 20 s, so the blows between don't count as standing. A prompt says so. (A low head
  counted too until 2026-12-30: someone crouching for cover was announced as on her knees and fought on.)
  If the player hit him, he stays down (`g_held`) until the player decides, kills him, leaves or 2 minutes pass: the game's own bleedout
  lasts seconds, and he was back in the fight with the prompt still up (user, 2026-12-30). A blow still kills him as before, and that is
  no verdict on a beaten man. Left alone, he gets up and runs.
  One who knelt by himself keeps his health when he gives up (never taken down to 1), and for 3 s after anyone goes down his essential
  mark and his health are looked at every frame (`TickSteady`): one died 42 ms after giving up, his mark gone (user, 2026-12-30).
- **DownedMode**: 0 off, 1 nemeses only, 2 nemeses and strong grudges (default), 3 plus the rare yields.
- Measured (sim_test): men met before with no grudge, mode 3: 62 of 1000 cowards and 13 of 1000 proud men yield; a
  brawl of 50 strangers met before, all hating the player by its end: 2 go down; first meetings: 0 of 200.

The plugin sets the engine's per-actor essential flag on those who qualify right now, and pins their health at 1: a blow that takes one to 1 or below sets him to exactly 1 and puts him in bleedout
(`Actor::SetLifeState`), and while he lies there he is held at 1 every tick, so a burning or poison tick or a follower's
blow can't kill him and he can't regenerate. The essential flag stays as the backstop for a blow that lands before the
hit sink runs. One already in the game's own bleedout (life state 8) keeps the health and the state he has: pinned from 6% to
1 and switched to the essential kind he was dead a frame later (2026-12-27; the exact cause inside the engine is not proven).
The world hears of the defeat (`Tell`) only 0.25 s later, so one who dies of going down makes no nemesis. `kNoBleedoutRecovery` holds him down while the player decides:

- **Strike** him, fists and shield too: he dies.
- **Leave him**: through a door to another cell, 25 m away outdoors, or two minutes: spared (user, 2026-12-28).
- **Spared, he stays down** (`TickSpared`; user, 2026-12-28: in a fight with a group the spared were back at him at once, a new nemesis
  among them): held at 1 health and out of combat until the player has left (another cell indoors, some 115 m outdoors, or he is no longer
  loaded; 70 m when nobody fights the player). Then he makes his escape (`TickEscaping`; user, same day): up with some health, running for
  the nearest map marker away from the player, and gone (disabled, never deleted; a kept body is hidden) once out of sight. Those the place
  needs only get up: guards and anyone with a crime faction, a running quest's man, one with a location ref type (a camp's boss). While others fight on, their blows
  do nothing to him; the player's own finishes him (`killed_beaten`). A save made meanwhile: his two marks (essential,
  no bleedout recovery) find him again. He no longer blocks the next one from going down or yielding.
- **Heal** him: any healing spell for others cast at him, or a potion given from the choice box (counts for more). He gets up at
  once with full health, fight or not, and runs (`TickRising`, `Flee`; user, 2026-12-28): outdoors to a map marker, indoors or in a
  walled town to the nearest door. Works on one already spared too (then only a good deed: his verdict is in). The spell need not
  land: the cast itself counts for the one under the crosshair or right in front, within 10 m (`MendAimed`). A spell that heals only
  the caster doesn't count, nor a perk's aura (`Casting`, `g_mendCast`). The game reports healing as a hit as well, so magic that takes no
  health is never a blow on one who is down (`Harms`; "NPCs Take Cover" also marks whoever is aimed at with a fake damage spell).
- **Rob** him: anything taken from his inventory, by pickpocket or "Search" in the choice box.
- The choice box (Finish it / Search / Give a potion / Let live) opens by itself 1.2 s after he goes down (0.1.8; a player
  on Nexus took the missing box for a bug), or once the screen is free. Left unanswered, Activate near him opens it again.
- **He talks** (`World::downedLine`, tables in `rules.h`): by temper, and by whether he hates you. A coward begs ("Spare
  me, please!", "I won't ever come after you again, I swear it!"), a proud man won't ("Go ahead, do it."), a hothead
  curses you. Beaten before, he says so ("You again..."); kicked, he answers that too. Spoken in his own voice type
  when it is recorded (see "Voices"), a HUD line otherwise.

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
- **No enemy for nothing** (`World::takesGrudge`, `grudgeTaken`, the `kTakes*` tables; user, 2026-12-28): the blows of one fight are
  enough anger to pass anyone's breaking point, so everyone let live became a nemesis once he had mended. Now, for one who was
  no enemy before the fight, that anger waits (`Person::beatenFrom`) until the player is done with him, and is weighed once: his
  nature and what he bore before; how he was beaten (one-sided shames the proud and cows the rest; what with, seen by his own,
  maimed, beaten before); what was done to him on the ground (robbed, kicked, threatened); healed (x0.25 a coward or a loyal man,
  x0.9 a proud one, a potion further); what he believes of the player's name (cowards would rather not cross one reviled); and the
  player's ties (`factionTies`): how his faction feels about him, and whether he stands with its friends or its enemies. An even
  fight, spared, a player nobody knows: from about 1 in 3 of the proud to 1 in 20 cowards. If he takes it badly he mends first and
  then comes (most cowards pay others). Otherwise a quarter of the anger is left. Healed after he was let live, he may think better
  of it (`healedAfter`). One who hated the player already follows the outcomes above. The log gives the reasons ("holds it against you").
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
- **Cheating death** (very rare since 2026-12-23: about 1 in 500 of those who could have gone down, 1 in 60 nemeses cut
  down in the fight): no nemesis notice at the kill, ever; logged like any death; 20-45 days later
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

Nobody on the player's side of a fight enters the ledger or bears him a grudge for a stray blow (`people::OnPlayerSide`:
teammates, CurrentFollowerFaction, summons, and whoever the game itself lists as following him).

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
- Someone fighting the player owes him nothing for being healed or "saved" in that fight (a healing aura reaches enemies
  too): `people::Foe` in the game, `helpsFoe` in native_sim.cpp. Without it every such enemy ended as "You wronged X, who
  owed you" (a Nexus report, 2026-12-28). Healed while he lies beaten still counts.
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
- **The broadsheets.** One paper for each hold, named for it (0.1.7; before, four regional ones, and Riften's "Windhelm Bellman"
  read like a mistake), each printed every 3 days since 4E 190 (issue numbers in the
  1400s by 4E 201), five septims: the *Haafingar*, *Hjaalmarch* and *Reach Crier*, the *Whiterun* and *Falkreath Dispatch*, the
  *Eastmarch*, *Pale*, *Winterhold* and *Rift Bellman* and the *Solstheim Ash-Sheet*. Its own hold's news comes first, then the
  neighbours', then the rest of Skyrim's. In an older save the four papers go on as Haafingar's, Whiterun's, Eastmarch's and
  Solstheim's under the new names (same keys), and the other six start with the issue of the day. An issue is built from the chronicle as it stood at press time, then kept
  in the save (the last six of each, eighteen days, about 190 KB in all; two before 0.1.6), so it reads the same later. All ten
  are printed on their day whether or not anyone buys them (`printDuePaper`, one per tick, under a millisecond), and a long
  wait prints what was missed:
  - dated masthead and edition line (Tamrielic calendar);
  - front page: up to three headlines of the region's last four days, topped up from across Skyrim, with
    datelines ("RORIKSTEAD, 25th of Last Seed"), a lead, a coda and a witness quote from a generated local
    ("a fletcher of Riverwood"); "All quiet on the roads" when nothing happened;
  - quest news (0.1.6): what ordinary people would hear of the game's own quests heads the front page ("Dragonborn Slays
    Dragon at Kynesgrove", the `news` of 45 rules in player_story.json: title, text, hold, `everywhere`). The big ones are in all
    four papers, a hold's own matter in that hold's. Only the first paper after it happened prints it, three at most; what
    a save had already done when the mod came is never news (`World::questNews`, saved, forgotten after three weeks);
  - "The Stranger on the Roads": the player's deeds of the week;
  - "From the Fronts": running wars (days, battles, dead per side), truces and peace;
  - "Overheard in the Taverns": marriages, brawls, jailings, sickness, grief;
  - "Wanted": the player's nemeses (posted by the Jarl of the hold they were last seen in, for "threats
    against travellers", never naming the player), then outlaw chiefs of the region (not locked lore leaders);
  - "Seen and Reported" (0.1.6): up to three living people of the region by name, and what they were seen doing in the last
    six days (robberies, duels, brawls, ambushes, sabotage, arrests), each with his drawn face; those the player has met
    first, since only they have a portrait to draw from; one of each kind at most. When bandits rob a cart and nobody knows
    which, the driver swears to a known outlaw of that hold. Between Helgen and Alduin's death about one paper in three also
    has somebody who saw a black dragon pass over. Reading it teaches what a Wanted notice does;
  - "Notices of the Dead": deaths of the last five days in the region whose body was found, how and when they died, mourners
    named by kinship, and the funeral on a line of its own: at the hold's Hall of the Dead from midday until dusk, two
    days after the death but never before the day after the next paper, so the paper always announces it in time (0.1.6).
    Up to five: the player's own dead first, then funerals still to come, people he had met, the killed. Later papers
    say where someone was laid to rest.
  - A story that names someone carries his face too, unless he has a notice of his own on the same sheet.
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
- **Older papers (0.1.6).** So that nobody misses an issue for good: talking to a courier always offers "Older papers" (also
  after the new one was bought or turned down), and so does the courier's post in every inn. Only a talk with him, or an
  innkeeper's rumour, brings an offer up: his muttering used to set it off when the player talked to someone else (Nexus,
  2026-12-26), and a paper owned or turned down is not offered again at the post. `ui::Prompt::rows` lists the last six of every paper, this
  hold's first, with number, date and lead story, for the usual five septims; those he owns say "Read it". Buying keeps the
  list open. It is a list of the mod's own (menu.html `askScreen`, `.askl`) and wears the chosen theme; the game's box, without
  Magelight UI, shows the first eight. Core: `Simulation::backIssues`, `issue`.
- **The printed sheet (branch broadsheet-letter, 2026-12-21).** With Magelight UI a bought or owned issue is handed
  over as one printed sheet instead of a book: `ui::ShowBroadsheet` opens Grudgeborn's menu on it alone (menu.html
  `gbPaper`, `paperScreen`), and Back closes the menu with it. Masthead with its ears, the dateline bar between double
  rules, the lead story across the top (its text in two columns, its quote or the first wanted poster beside it),
  then three columns balanced by measured height in reading order: the other headlines, the Stranger on the Roads,
  From the Fronts, Overheard in the Taverns, wanted posters (a nemesis's in red) and black-ruled notices of the dead.
  `paper.css` lays it out; each theme dresses it through `--np-*` variables (Norden plain paper and Jost capitals,
  dark fantasy stained vellum and blackletter, classic parchment and the Sovngarde capitals;
  the Edge, Nordic, Oathvein and Vel'dun themes, 2026-12-22, build on Norden's sheets by `@import` and give their own
  paper, ink and capitals; so does Paper, 2026-12-29, after Dear Diary: the one light theme, a journal bound in leather, its
  textures made by `tools/backdrops/paper_theme.py`; the pages with a picture behind them are plates pasted into the book,
  written on in light). The content is the
  book's: `news.h issueJson` builds the page's JSON from the same issue, and the wanted and funeral lines are worded
  by the same functions. A courier hawks it ("fresh off the press"); once bought, a notice says who handed it over
  and that it is kept with the letters: the menu's Letters section lists the bought issues the desk still keeps
  (`Simulation::broadsheetsOwned`, menuJson `papers`), and the L key's letters menu has a "Broadsheets" button.
  Without Magelight UI the Book Menu above is still the reader.
- **Faces in the papers (2026-12-25).** A wanted notice and a notice of the dead carry the person's face drawn in charcoal
  (the user's pick: charcoal shading over a loose hand's lines, "mix 3"). `core/src/sketch.cpp` (`gb/sketch.h`, pure, no
  licence but ours) draws it from the head-and-shoulders portrait Phantasm already took (portraits.cpp): the crop round
  the head, blood left out, the light evened so that a face in shadow is still a face, lines from a difference of blurs
  gone over four times by a hand that strays, the dark side shaded in one direction with a grain, all running out toward
  the chest. The same portrait and person always give the same drawing. Argonians (`scaly` in issueJson) are drawn by
  their masses: their scales' bright edges would drown the face. Nothing is drawn (and the notice is words alone, as
  before) for someone never pictured, an empty shot, or an arm or shield held before the face (`sketchable`). Helmets are drawn,
  and so is a man whose pauldron, hand or haft only touches the edge.
  - The page asks when a sheet is opened (`gbSketches`: the sheet's ink and its people); `portraits::Sketches` answers one
    face at a time (`gbSketch`) from a background thread: about 0.7 s the first time, then from "<portrait>-sketch.png"
    beside the portrait. A new portrait has a new name, so it gets a new drawing. No picture is
    taken of someone in mid-step or busy while he has one already, and one taken so is taken again once he stands. The file is black with the charcoal in
    its alpha; it is tinted with `--np-ink` on its way to the page, so every theme prints it in its own ink. Faces are on
    the papers only; the menu's portraits and silhouettes are as they were, and seeing a drawing is not seeing the man.
- **Seam.** `Simulation` gained `setPlayerName`, `rumour(hold)`, `broadsheet(hold)` (`BroadsheetInfo`: paper,
  number, price, owned, edition, page JSON, book and plain text), `broadsheetBought` and `broadsheetsOwned`, as non-pure virtuals (a backend without
  news says nothing). `PlayerState` gained `hall`. World saves `seed` and `news` (issues, bought, funerals held,
  rumours told).

Unverified in game: the topic event firing at the end of a Rumors line; notifications showing during dialogue;
the message box's warning type and depth (10, 4); the Book Menu taking the text and paginating long issues;
spawning mourners inside a hall (only people with a known actor base spawn, as for encounters).
## The X-ray log (2026-12-08)

Grudgeborn's take on an X-ray log: our own design and code, none of enRAGE's. Every hit the player or a follower lands
on a person or an animal is measured, traced through a body model, named, judged and logged with the skeleton's pose.
The player's hits are logged under his name until he drinks his first dragon soul (MQ104 stage 160, the renown gate),
then as "the Dragonborn"; "the stranger" while the world doesn't know his name (`World::xrayPlayerName`, the user,
2026-12-19). Older hits logged as "the Dragonborn" take his name while he isn't one, and so do his victims' fresh wounds.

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
  it can't start a war, not even over a raid it beat off) for 6-10 days and keeps its next cache elsewhere.
- **Supply caravans.** One kind of cart on the roads: see "Carts on the roads". Arrival fills supplies; robbed, they
  never come.
- **Wary camps** (light touch, `bWaryCamps`): an outlaw camp's men start wary, not hostile, unless their outfit is
  Wanted or worse or a nemesis of theirs is on that ground. The plugin sets their Aggression to Unaggressive (they
  still fight back) and restores it when the player leaves, when they turn, and from the co-save after a load.
  Suspicion builds while they detect the player (faster up close; sneaking, night, rain and snow slow it) and fades out
  of sight. A blow they survive, a spell, or a body they see turns the camp; the game's own combat and detection do
  the rest. Unique NPCs and quest scenes are never touched.
- Saves: camp state, caravans, suspects and burned supplies ride in the world JSON (`camps`, `hideouts`); old saves
  load (camps added since get their holders from the data; every outfit with camps gets a treasury and a cache).

Unverified in game (built, `sim_test` passes): the cleared-flag polling and reset timing, strongbox lookup by ref,
fire hits on containers (TESHitEvent for non-actors), Aggression 0 keeping LoreRim's bandits and Forsworn calm, crime-faction removal on
leveled spawns.

## Alliances between outfits (`core/src/world_alliances.cpp`, `data/alliances.json`, branch faction-alliances, 2026-12-09)

Outfits make common cause, within reason: the closer their interests, the likelier the pact and the firmer it gets. The
Dawnguard and the Vigilants of Stendarr find each other quickly. The Silver Hand join them only against the vampires
and the werebeasts, and the pact is uneasy. The Forsworn never treat with Nords. Inspired by the faction diplomacy in
RDR2's enRAGE, but written from scratch: no enRAGE code, files or data.

### Affinity: what two outfits have in common (`World::affinity`)

`alliances.json` lists **causes** (vampires, necromancy, werebeasts, daedra, empire, talos, dominion, nords, reach,
law, coin, dragons, magic, orcs, solstheim, miraak), each with a weight. Each outfit takes a **stance** on each
cause, from -3 (sworn against) to +3 (its whole reason to exist). For each cause, the two stances are multiplied and
scaled by the cause's weight:

- **Both for, or both against, the same thing.** This is the common interest. The Dawnguard and the Vigilants both
  stand at -3 on vampires.
- **On opposite sides, even mildly.** The pact is marked **uneasy**: it stays a pact and never grows firmer.
- **A product of -6 or worse.** This is a **veto**: no pact, ever.

Static parts (cached per pair):

- **Bonds.** Hand-written lore links in the data, positive or negative: the Concordat, Maven's coin, Harkon buying a
  conjurer's services, the Battle-Born/Gray-Mane feud.
- **Powers.** Shared Powers (Stendarr for the Vigilants and the Dawnguard) add `samePowerBonus`. Rival Powers
  (Stendarr, Akatosh or Talos against Molag Bal) subtract `powerClash`.
- **Race.** A shared main race adds a little. A race on an outfit's `hatesRaces` list makes up a third or more of the
  other outfit and vetoes the pair. This is how the Forsworn never ally with the Nords, the Legion or the holds.
- **Never pairs.** These are vetoes: Brotherhood–Morag Tong, Brotherhood–Penitus Oculatus, Thalmor–Blades,
  Thalmor–Stormcloaks, Legion–Stormcloaks, Dawnguard–Volkihar, Companions–Silver Hand, Skaal–Miraak's cult.

Live parts (each day):

- **Enemies.** Each shared enemy, whether in a running war or at a relation of -50 or below, adds `sharedEnemyBonus`
  (capped). Being friends with the other's enemy subtracts.
- **Relation and grievance.** The pair's relation counts at 30%, minus whatever the alliance itself added, so a pact
  doesn't feed itself. Half the grievance between them is subtracted.

### Within reason

`allianceBlock` refuses a pair when any of these holds:

- Either outfit is absent, away or in a last stand.
- The two are at war, or already allied.
- A recent break is still cooling down.
- Either outfit is out of ally slots. An outfit takes at most `maxAllies` allies. The default comes from its kind
  (Army/Order 3, others 2, Brood/Horde/Power none) and can be set per outfit. The holds and the Forsworn take 1. The
  INI `MaxAllies` caps all of them.
- Their relation is below -15, or their grievance is above 45.
- Their affinity is under the threshold (28), or the pair is vetoed.

A common enemy or the player's threat relaxes the relation, grievance and threshold limits by 20. Hard vetoes always
hold.

### How they form

- **Envoys.** Each day an outfit with free slots may send envoys (`envoyChance` × the outfit's `diplomacy` × its
  leader's temper × `ChanceScale`). It picks a partner weighted by affinity. The partner accepts more readily the
  higher the affinity. A refusal starts a 60-day cooldown and sometimes a chronicle line ("…were turned away").
- **A common enemy.** The defender in a war, or an outfit sharing ground with a rising power (expanding, on three or
  more holds, 35+ men) that it hates, looks for a partner that also hates the threat.
- **A shared defeat.** Two outfits beaten by the same victor within 120 days, by losing a camp or breaking in a war.
  A hold's guard that loses men to a dragon raid counts as beaten by Alduin's dragons.
- **Necessity.** A dire threat makes strange bedfellows: a foe half again as strong as the defender (`direRatio`), or
  dragons burning two holds. It relaxes the relation, grievance and affinity limits by 40 (`necessityRelief`), so two
  outfits that would never court each other make an uneasy pact against it (`AllianceOrigin::Necessity`). Hard vetoes
  still hold.
- **The player.** Two outfits the player has hit at least three times each in the last 30 days, both with heat 35 or
  more, may join against him (`againstPlayer`). This never happens during the six years of history.
- **Lore pacts.** These are standing at genesis:
  - the Thalmor and the Legion (the White-Gold Concordat, an uneasy pact);
  - the Penitus Oculatus and the Legion (an alliance);
  - the Black-Briars with the Thieves Guild (a secret alliance);
  - the Black-Briars with the Dark Brotherhood (a secret pact).

  These are canon at 4E 201. During the six years of history only a war or a fall ends them. From the player's
  arrival every rule applies.
- **Quests** (`questEvents` in alliances.json; the plugin polls each stage, "or later"). See "The Season Unending
  armistice" below.

**Tiers.**

- **Pact.** One enemy or one cause. Uneasy pairs never get past this.
- **Alliance.** A pact becomes an alliance after 120 days with trust 75+ and affinity 45+.
- **Sworn.** An alliance becomes sworn after 90 more days with trust 85+ and affinity 65+.

Forming an alliance raises the pair's relation by 8, 18 or 28 depending on the tier. The rise is recorded as the
alliance's `delta` and taken back when the alliance ends. A pair that starts from a negative relation also gets a
truce.

**Secret alliances.** These never reach the chronicle or the menu until one of them acts for the other (`revealed`).

### Strength: how firmly it holds (`Alliance::strength`, 0..100)

Strength is separate from trust. Trust is the record of deeds between the two: aid given raises it, refusals cost it.
Strength is how firmly the alliance holds right now. Each day it moves 10% of the way toward a target:

- **Trust.** Trust × 0.5.
- **Affinity.** Affinity × 0.5.
- **Tier.** +10 for a pact, +25 for an alliance, +40 for sworn.
- **The threat.** +25 while the threat it was made against is still there (`allianceBound`): at war with one of them,
  hated by both, or the player still hunted.
- **A lore treaty.** +20.
- **Age.** Up to +10 for years held.
- **Uneasy.** -15.

The strain of recent incidents comes off the result and fades 3% a day. In sim_test's six-year worlds, natural alliances
sit at 85-100 and ordinary pacts at 40-50. Pacts of necessity are much lower once their threat is gone.

**Uneasy** (`Alliance::uneasy`) is set when some cause divides them, when necessity or a quest made the pact, or
when their affinity is under the courting threshold. An uneasy pact never grows past a pact.

**Incidents** (`allianceStrains`, daily).
- **How often.** `incidentChance` × (1 - strength/100)² × (1 + what divides them). What divides them: uneasy, old
  grievance, the same ground.
- **What one does.** A brawl, a knifing over dice, a sentry shot in the dark. It adds 10-25 strain and costs a
  little relation.
- **When one ends it.** Under strength 25 (`fragileBelow`), an incident may end the pact (FallingOut). A firm alliance
  hardly ever has one, and shrugs it off when it does.
- **The chronicle.** About half of the incidents get a Feud line: "…Their pact holds, for now."

**Spent.** When the threat a pact was made against is gone (beaten, at peace with both, or the player no longer
hunted), it dissolves within days. Weak pacts go fastest.

**Turning on each other** (`turnOnEachOther`).
- **The chance.** A break can leave the two worse than before they met: `turnOn[end]` × (1 - strength/100) ×
  (1.5 if uneasy, else 0.5). By end: falling out .7, betrayal .8, spent .45, turned .35, refused .25, new leader .2,
  drift .05.
- **Turned.** Their relation drops to -55 or worse, they gain 25 grievance, and the cooldown becomes 730 days. The
  line: "…are enemies now".
- **War.** 20% of turned pairs go to war, attacked by the side that was wronged, if they share ground. Never in a war
  the game's quests own.
- **How often.** In the six-year sim_test worlds, about three alliances a year turn this way.

### The Season Unending armistice, and the civil war resuming

Stages verified in Skyrim.esm with `tools/list_quest_stages.py`:

| Quest | Stage | Journal | Effect |
|---|---|---|---|
| MQ302 (Season Unending) | 300 | "persuaded General Tullius and Ulfric Stormcloak to agree to a truce in order to defeat Alduin" | The Legion and the Stormcloaks make an armistice. It is a quest pact against Alduin's dragons: forced past the "never" veto, uneasy, strength 40, and `held`. |
| MQ305 (Dragonslayer) | 200 | "We fought and defeated him" | The armistice ends (Spent). |

**While it lasts.** A held pact takes incidents and strain, but nothing in the sim ends it: no drift, falling out,
spending or renouncing. Only the next quest event ends it, or the player's gold (`turnAlly`).

**When Alduin falls**, the armistice ends. What follows depends on the civil war:
- **Undecided** (`whileLoreLeaders`: General Tullius and Ulfric both alive and leading their sides). The two turn on
  each other for certain. The chronicle line "The civil war resumes", with the headline "THE TRUCE IS OVER: WAR
  RETURNS TO SKYRIM".
- **Already decided.** The chronicle says the armistice lapsed and the war it paused was decided long ago. Nothing
  turns.

Why the lore leaders: no global in Skyrim.esm marks the civil war as finished (every `CW*` global was checked). The
`CWFinale` stages carry no journal text. `CWSiegeObj` 9000 is shared with the Battle for Whiterun. The finale kills
Tullius or Ulfric, and the death sink already matches lore leaders by name.

**Game side: nothing to re-enable.** Vanilla Skyrim already does this. UESP's Season Unending and Civil War pages:
the civil war questline is put on hold by the ceasefire, and its quests are unavailable until the Main Questline is
complete; then it can be resumed. So the sim's "civil war resumes" at Dragonslayer matches what the game itself does,
and the plugin leaves the game's civil war quests alone. (The masters agree: none of the 398 conditions on MQ302 in
Skyrim.esm and Update.esm sits on a `CW*` quest, so the hold is in the quests' scripts and lifts with the main quest.)
Season Unending also trades holds between the two sides. The sim doesn't model that yet.

**Other quest events.** `questEvents` also takes `end` (by pair, by outfit, or every pact against an outfit), `strain`
and `firm`. Each quest event applies once (`allianceQuestsDone_`, saved).

### What allies do

- **Intel.** A wrong done to one outfit (an offence, a killing, an unnamed kill) passes 12%, 30% or 45% of its heat to
  each ally, by tier, and 1.5× if they are allied against the player. The `HeatShare` setting scales this. The
  chronicle says "…passed word of you" at most every 5 days per alliance.
- **War aid.** Allies in a war are asked once per war per alliance. A pact helps only against its own enemy or cause.
  - Willingness depends on tier and temper. It drops when the asked outfit likes the enemy, is low on supplies or men,
    or is in a last stand.
  - Help means men moving across. A sworn ally that hates the enemy may join the war outright, unless that war belongs
    to a quest.
  - A refusal costs trust. Enough refusals end the alliance (Refused).
- **Last stands.** A cornered ally gets men and coin, with the line "whoever means to finish them will have to go
  through them too". A pact doesn't stretch that far: refusing costs a little trust.
- **Strongboxes and camps.** A rich ally (not a pact) opens its strongbox to a broke one. A sworn ally gives a camp
  to one that has none. Never its treasury or its stores.
- **Joint hit squads** (`JointCrews`):
  - When a nemesis rides out, an allied nemesis who hates the player as much may ride with him.
  - A warband may bring one or two soldiers from an ally that also wants the player.
  - The plugin puts every actor in such a mixed crew into the other outfits' factions, so they don't fight each
    other.
- **Avengers.** When the player kills an outfit's leader, each ally (not a pact) gains 15 heat and may swear an
  avenger. A wiped-out outfit's allies mourn it: heat, lost regard, maybe an avenger, and up to two of its survivors
  taken in. Then the alliance ends (Fell).

### How they end (`AllianceEnd`, chronicle `AllianceBroken`)

| End | When |
|---|---|
| Drift | Trust wears down while affinity sits below 15 (`breakBelow`) |
| Refused | One would not come when needed |
| Betrayal | A greedy chief sells a weak ally to a rich enemy: the victim loses 2-5 men in a trap and the chronicle names the dead. 730-day cooldown, a deep grievance |
| NewLeader | A new chief renounces his predecessor's pact (likelier if proud, a hothead, or affinity is weak; less likely if loyal or sworn) |
| Turned | The player bribed one side (`turnAlly`), or an outfit that thinks well of him (regard 40+) won't ride with one that hunts him (heat 60+) |
| Feud | The two went to war, or their relation fell 15 below where it stood when they allied (or to -45, whichever is lower) |
| Fell / Faded | One side was wiped out or left Skyrim for good (Fell isn't logged on its own: the mourning line is) |
| Spent | The threat it was made against is gone, or a quest ended it (the armistice when Alduin falls) |
| FallingOut | An incident between their men broke a weak pact |

Breaks set a cooldown (180 days, 60 for a refusal, 730 for a betrayal) and take back the relation the alliance added.
A betrayal or refusal also costs relation and grievance. The rumours and broadsheet pick both kinds up (`news.cpp`):
Alliance is notability 0.55, AllianceBroken 0.65. A betrayal, a turn to enmity, the truce at High Hrothgar and the
civil war resuming have their own wording.

**Bribing one side** (`Simulation::turnAlly(target, ally, gold)`):

- **The price.** 600 × (tier + 1) × (0.5 + strength/100). A weak, uneasy pact comes cheap. Greedy and drifter chiefs
  sell cheap; loyal and proud ones are dear. The outfit's regard for the player takes some off.
- **Enough gold** breaks the alliance (Turned).
- **Half the price or more** is kept and weakens trust.
- **Less than half** comes back to the player.
- **A sworn alliance under a proud or loyal chief** sends the gold back with a curse (and a little heat).

### The seam, the menu and the INI

- **Views.** `Simulation::alliances()` returns `AllianceView` rows with tier, origin, bound, since, days, trust,
  `strength` (strain already taken off), `uneasy` and `againstPlayer`. Unrevealed secrets are skipped. `factionTies(key)` returns allies, up to 6 rivals (at war or at
  relation -50 or below) and recent breaks. These are for the menu's factions tab.
- **Spawns.** `SpawnRequest::bandFactions` lists the factions a spawned actor joins.
- **Ini `[Alliances]`.**
  - `Enabled`
  - `ChanceScale` (formation)
  - `MaxAllies` (cap)
  - `HeatShare`
  - `JointCrews`
  - `WarAid`

### Saves

- **Format.** A root block `alliances {list, breaks, defeats, hits, rng, questsDone}`, keyed by outfit key. Each
  alliance also carries `strength`, `strain`, `uneasy`, `feudBelow`, `quest` and `held`.
- **Own RNG.** Alliances roll their own dice (`allyRng_`, saved in `rng`), so alliance rolls don't reshuffle the rest
  of the sim.
- **Missing outfits.** An alliance whose outfit isn't in this load order is dropped.
- **Older saves.** A save without the block gets the lore pacts seeded. Format stays 1.

### Merged with player-defeat, faction-jobs and gear (2026-12-09)

- **One struct.** player-defeat's titled-victor alliance is now an `Alliance` (gb/alliance.h) with origin Champion.
  - `courtAlliance` (world_title.cpp) still does its own courting, but the alliance it makes is one of `alliances_`:
    it gets strength, intel, aid and breaks like any other. A champion's alliance not tied to his outfit still fades
    with him (`fadeAlliances`).
  - renown.h's own rules are renamed `ChampionAllianceRules`.
  - The title save block no longer writes alliances. It still reads them from older saves, skipping pairs already
    allied.
- **Events.** The EventKind order is main-first (PlayerDefeated, Title, Alliance, Hired... Gear), with `AllianceBroken`
  appended after Gear.
- **Names.** My lost-wars record is `outfitDefeats_`; `defeats_` is the player's defeats.
- **Faction-jobs.** Faction-jobs' contracts can call `formAlliance` / `breakAlliance` (Betrayal) instead of keeping
  their own list. Not done yet.

### Unverified in game

Built, and `sim_test` passes, but none of this has run in Skyrim:

- **Mixed crews.** `AddToFaction` on spawned actors in a mixed crew. It is unverified whether LoreRim's faction
  relations then keep a Forsworn and a Silver Hand man from fighting.
- **Notifications.** How often Alliance and AllianceBroken lines reach the player as notifications.
- **Joint spawns.** Joint nemesis and warband spawns depend on per-outfit actor bases, as with the hit squads.
- **Quest polling.** The plugin's poll of MQ302 300 and MQ305 200 ("or later").
- **The menu.** Nothing in game calls `turnAlly` yet. The menu (another branch) needs a "bribe them to break with…"
  action, and the factions tab needs to read `factionTies`.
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
- **No fall goes unanswered** (2026-12-23; a user's report: on one knee for good, a horde and five followers, on an adapted
  save; found by reading the code, not reproduced). The bleedout event comes once, and it was dropped when a defeat was
  still being told, during a brawl, or before there was a world. Now: he is essential only while there is a world to take
  the fall (`CanCatch`), so on a save not adapted yet a death is a death; nothing hurts him from the fall until 4 s after he
  wakes (`Shield`), and his foes let go again as he wakes; and `gb/fall_watch.h`, asked twice a second while he is down,
  takes a missed fall after 2 s (12 s in a brawl), and stands him up or gives him the real death when what was done didn't
  end it (half a minute for another death mod). Not with Trick Death, which has the bleedout to itself. Places are found by
  form ID too (`FindPlace`), so he is carried to safety without powerofthree's Tweaks. *Unverified in game.*
- **A real death takes** (2026-12-24; a user's report: the first defeat plays, after that he goes down and gets straight up,
  immortal, with only the required mods; found by reading the code, not reproduced). `KillEssential` is a script call and
  the player has no script of his own, so with few mods it was probably never sent; then the watch made him essential
  again. Now `CallMethod` binds the plain object first (the jail, the captors' factions and the gear chest's lock went the
  same way), a call that still fails kills him outright, and `FallWatch` remembers a death still owed after he gets up:
  once more, then `LeaveMortal` until a load, another mod's revival or the next defeat. *Unbuilt, unverified in game.*
- **The real death** still happens when: DefeatMode is 0; a scripted scene runs on the player (`GetCurrentScene`);
  he falls in Sovngarde (`noDefeatLocations`); he was already beaten `maxDefeats` times inside `windowHours` (3 in
  72 h); `RealDeathChance` rolls; or the table's death chance rolls (below). A brawl (DGIntimidateQuest) is left alone.
  Until 0.1.7.1 every fight counted as one: CommonLib's `TESQuest::IsRunning()` is true of a quest that never started, so without
  Trick Death a defeat was only ever taken by the 12 s watch above (Nexus, 2026-12-26). `quests::Running` asks the flag instead.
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
  loaded (2026-12-21) its Game Over menu is "Load Last Save" or "Continue": its other respawns are blocked
  (`TrickDeathNative.SetRespawnPolicy`, `TrickDeathBlock`), the context is read where he fell (its `TrickDeathStarted`
  animation event), and a picked respawn (`TrickDeath_RespawnSelected`, `TrickDeathOptions`) stages Grudgeborn's defeat
  once Trick Death has him up; the real death turns Trick Death off for that death (policy bit 16). A mod that revives
  him itself sends the mod event `Grudgeborn_SpareDefeat` while he is down (the OoT bridge's bottled fairy). DefeatMode
  auto is 1 with Trick Death. LoreRim's load order is never touched.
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
    being carried to the hold's temple, else an inn (`safePlaces`, real Locations). No camp with a Location: robbed instead. No hold jail: safety instead.
  - Robbed (INI [Defeat] RobTakes, also on the Gameplay page: 3 anything, 2 not what he wears or holds, 1 nor what he uses often: worn in the last three days (`UsedLately`, co-save record USED) or a favourite, 0 only gold; RobGoldMin and RobGoldMax: the share of his gold): part of the gold, the best valuables, maybe one weapon or armour piece, never quest items. They go to the
    robber's actor and his Person record (`Person::held`); if he is placed again they go onto the new actor; when the
    player kills him they are on his corpse (`reclaimHeld`, `GameApi::giveItems`).
  - Captured: the camp comes from the camps hook (camps-hideouts), then the camp's own `location`, then the fallback
    table `campLocations`. He wakes at the Location's CaptiveMarker (or LocationCenterMarker), stripped; the gear is in
    its BossContainer. Meanwhile he is in the captors' factions (as a disguise does), so they don't cut him down. Taking
    the gear back with the ransom in hand pays it (`Ransomed`); without it, striking anyone, or walking out is an
    escape (heat and grudge for the captors). A follower or debtor who saw it comes for him in 10-30 h (`Rescued`);
    after 5 days he is thrown out (`Released`). Since 2026-12-21 he is held bound, the rescue is a chance, and the
    ways out are their own section below ("Captivity: rescue and escape").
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

## The menu's selection for the pad (branch defeat-aftermath, 2026-12-23)

The user: the pad's selection was hard to see (Norden's was a one-pixel outline). With the pad or the arrow keys one frame
(`#cursor` in menu.html) lies over whatever is picked: thick, dark-edged on both sides, a wash of its colour inside. Its
colour is the theme's accent, `--pick` in each theme's menu.css: a new theme sets its own. No arrow beside it (the user
turned it down) and no glide (it lagged behind the pick when the page drew slowly). A moved mouse hides it.
Bars (the same day): notoriety, favour and grudge run from pale to red in every theme, as Classic's always did; the small
Strength bars take the theme's accent (`--pick`), red only where that is red.

## Where he wakes: never among them (branch defeat-aftermath, 2026-12-23)

The user, with Trick Death's Continue: beaten on a road in Falkreath he stood up on the spot with the same bandits round
him, three times in two minutes. Robbed only moved his things and Wake moved him to a dungeon's way in half the time;
nothing ever moved the ones who beat him. Trick Death's own part worked. Now, for Robbed and Wake alike, the core says
which (`DefeatPlan`, no dice) and `plugin/src/defeat.cpp` ("where he comes to") does it while the screen is black:

- **`thrownOut`** (in a dungeon, or out of doors in a camp, fort or lair: `DefeatContext::theirGround`, the Location's
  LocType keywords). He is put at the Location's OutsideEntranceMarker (0130FB; 91 of Skyrim.esm's 202 dungeons have one),
  else outside the first load door that leads out (fewest doors), else where fast travel sets one down at the place's map
  marker.
- **`foesLeave`** (anywhere else). Everyone against him within 6000 units is moved to a camp of the victor's outfit if one
  is 15000-120000 units off, else to the nearest wild map marker 15000-60000 units off, never in the loaded area. Up to 8
  of them are kept there by `actions::Patrol` (or their own AI walks them straight back) until `foesAwayHours` (12) after
  he wakes: `World::foesSent`, saved in the "defeat" block. The robber takes the loot along; the note says which way
  their tracks lead. Guards and people a running story quest needs (`kidnap::Needed`) are never moved.
- **`dragsClear`** (a dragon in the open): he is the one moved, to the nearest marker with folk or a road 6000+ units off.
- Before the fade-in, once the place he was put in has loaded: his followers are brought along, and if anyone who would go
  for him stands within 4000 units he is moved on the same way, up to three times.
- **The hours seen** (`plugin/src/skyshot.cpp`; the user, after the OoT bridge's Sun's Song). When he comes to out of
  doors the camera rises from him to the sky (free camera, 8 m, 70 degrees up, toward the sun), the game's timescale is
  raised so the hours run by in 3-6.5 s, and it comes back down to him; then the note. Saving and menus are off
  meanwhile (a save would keep the raced timescale). A fight cuts it short and the rest passes at once. Indoors the hours
  pass under the black as before. INI [Defeat] SkyTimelapse=0 turns it off.
- **Other mods' boxes** (Nexus, 2026-12-26). The scene locks the Menu control group, and the pad's A and B in a message box
  belong to it. `BoxKeys` in `ui.cpp` gives the group back while a box is up, and `Finish()` always does.

Not verified in game yet: the cell load under the fade, the robbers staying where they were sent, the sky shot.

## Captivity: rescue and escape (branch captivity-escapes, 2026-12-21)

The user: a follower rescue should only be a chance, and there should be several ways out of captivity, a roaming guard
whose pocket you pick for one. Before this, a captive could simply walk out, and a follower who saw it always came.
Rules in `core/src/world_defeat.cpp` (`captiveAct`, `captivityHourly`), numbers in `data/defeat.json` "captivity", the
game side in `plugin/src/defeat.cpp` ("a captive in progress"). Every roll comes from `captiveRng_` (saved), so a world
where nobody is ever taken draws exactly as before.

- **Held.** He wakes bound: the fighting controls are off (re-applied every 2 s if another mod turns them on) and the
  bound-hands offset plays (`OffsetBoundStandingStart`, the Helgen cart's). The gear chest (the camp's BossContainer)
  is locked at `chestLock` (50) to `GB_CaptorKey`, a new KEYM in Grudgeborn.esp (`data/plugin/captivity.json`, the jail
  key's model and sounds). The jailer, the captor the sim names or else the one nearest the CaptiveMarker, carries the
  key and walks about the marker (`actions::Patrol`: GB_ActSandbox, radius 1024). A lockpick is left in one container
  of the camp's cell (300-3000 units from him), with a notice. Followers near him when he fell are told to wait there
  (`WaitingForPlayer` 1) and let go when it ends.
- **The rescue is a chance.** Rolled at the capture for the followers who saw it: `base` 0.45, + `perBond` 0.01 per
  point of the closest one's bond (up to 30), + 0.15 for each more who saw it, - 0.2 if one is still rattled from being
  held, at most 0.9; times `byReason` (slave 0.5, interrogation 0.7, sacrifice 0.85). A debtor who saw it: 0.6. The
  waking text says who saw it, never whether they come. Coming: 10-30 h later they reach the camp (a notice); the game
  puts them at its way in (InsideEntrance, else its map marker), they walk to him, and within 400 units they cut him
  loose (`Rescued`). Not with him after 60 s: put beside him. By `waitHours` (6) he is out whatever the game managed.
  Each rescuer's bond +10 (the dragging-to-safety +5 now lands on the follower too: the hook was never wired).
- **The ways out.**
  - *The jailer's key*: picked from his pocket (or his body): the bonds and the chest (`KeyTaken`).
  - *The ropes* (Activate on nothing while bound): working at them takes hours (wait or sleep): 0.04 + 0.0005 x
    (Lockpicking + Pickpocket / 2) of the way per hour, half under a closer watch. Each hour a guard may catch him at
    it, 4 % less up to 60 % with Sneak, double under watch: 15 % of his health, a closer watch for 12 h, only 30 % of
    the work left.
  - *A lockpick on the shackles* (the same box): 0.3 + 0.006 x Lockpicking (-0.2 under watch); a failure snaps the pick
    and is heard 15 % of the time. The chest's lock is picked the game's own way.
  - *The jailer* (Activate on any captor, not sneaking; after his own dialogue, if any): pay the ransom (gold in his
    pack and in the chest both count; `Ransomed`); a bribe of 40 % of the ransom, at least 40 (0.45 + 0.004 x Speech,
    +0.3 Greedy, -0.3 Loyal; refused, not again for 24 h, and half the time he keeps the coin; `Bribed`); talk his way
    out once (-0.15 + 0.007 x Speech; failed, a closer watch; `TalkedOut`); a threat once (0.05 + 0.005 x his best
    renown + fear anywhere, +0.25 Dragonborn, +0.3 against a Coward, -0.2 against the Proud; failed, a beating; won,
    the jailer bears a grudge). `byReason` scales all three: zealots keeping him for the altar don't sell (0.4).
  - *Slipping out*: out of the camp's Location for 10 s and nobody saw him go (`Slipped`: heat 5, grudge 10). Past
    1500 units from his spot while a captor detects him (two checks in a row), or a captor turning on him (a pocket
    picked badly): still bound, he is dragged back to his spot and beaten (`Caught`); hands free, the break-out
    (`Escaped`: they turn on him, heat 10, grudge 15). Striking one of them with his hands free is the break-out too.
  - After 5 days they throw him out (`Released`), as before.
- **After** (`CaptivityAftermath`, saved): the bonds come off, the chest unlocks, the jailer's package goes, the waiting
  followers are let go. Let go (ransom, bribe, talk, rescue, release) he stays in the captors' factions until he is out
  of their camp for 5 s or strikes one of them; broken out, they turn on him at once. A save made in that time keeps it.
- **Saves.** The captivity block gains the rescue, the bonds, the ropes, the jailer, the waiting followers; the
  aftermath and `captiveRng_` beside it. A captive from an older save loads unbound (as he was).
- Not verified in game yet: the bound offset on the player outside the Helgen scene, `Lock()` making a lock on a chest
  that had none, the jailer's sandbox package in every camp, detection from a sandboxing jailer, follower frameworks
  that ignore `WaitingForPlayer` (NFF, EFF).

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
  Entries with `hold` and `standing` also raise his standing with that hold's people ("*" = every hold), once each, on old
  saves too (`World::standingFor_`); a nameless dragon killed gives `kDragonRenown` where it fell. Main quests also count in
  `alignment.json`, with the hold they were done for.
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

## Levels: skills that grow with use (branch npc-levels, 2026-12-17)

Everyone the world knows carries the player's eighteen skills and a level (`gb::PersonSkills`, `core/src/world_levels.cpp`,
tuning in `core/src/rules_levels.h`). They level the way the player does, from what they use.

### The model

- **Seeded** at the player's arrival (and for anyone who comes into the world later, on his first day or first
  practice): a level by rank (soldier 3-11, lieutenant 10-18, captain 14-24, leader 22-34, outfitless 1-9) plus a quarter
  level a year past 22 (at most 8), and skills from it: every skill at 15 + a little, the weapon he carries at
  15 + 2.2 x level, his shield, armour and second skills at 15 + 1.4 x level, one skill a few points his own. A hash of
  the world seed and his id: no rolls, so the rest of the world's draws stay as they were. The years before the player
  play out without skills (`fightingSkill` is 0 until he is seeded): the level he starts with is what they made of him.
- **Rebased on his actor** (`World::actorStatsSeen`, user, 2026-12-17: "use the actors real level as their starting
  level"): whenever the game makes him (a fresh actor, before might, injuries, traits or growth are added) or one of the
  game's own NPCs he is loads in, the actor's real level and 18 skills become his start, and what he gained in the
  world stays on top: his card says the console's level plus the levels the world gave him. A leveled actor made again
  after the player levelled moves his start with it; the gains never change. The rank-and-years seed only stands in
  for people the game has never made.
- **Practice** goes to the skills of what he carries (`World::kitSkills`): his weapon (what the game saw in his hand,
  else his kit's `Arm`, else his style), Block with a shield, Heavy or Light Armor by what he wears (what the game saw,
  else his gear tier: the tier's `"armor"`, its material keywords, the line's `"armor"`), Alteration for a mage in
  robes, the schools of the spells he knows, a sidearm and Sneak for archers, Restoration and a second school for mages.
- **A skill rises** when its practice reaches 1 + (skill / 20)^1.95 (the player's curve: a high skill climbs slowly).
  One gain is at most three ranks' worth. Every rise adds its new value to his level experience; a level needs
  75 + 25 x (level - 1), as the player's. A level-up adds 10 health, magicka or stamina by how he fights (warriors
  mostly health, mages magicka, archers stamina). Level 81 at most.

### Where practice comes from (uses before `[Levels] fPace`)

| What | Practice |
|---|---|
| killing a named man (a duel, the mark of a job, a challenge, a planned event's target) | 5 + 0.12 x his level |
| a duel lost and lived (and the winner of it) | 3 |
| a battle: those of the outfits in that hold (else their officers) | won 2.5, lost and lived 1.5 |
| **a job carried out for another outfit or a person** (`levelsJob`): each agent on it | bloody: 2 + 5 x difficulty; quiet: 3 + 1 per 250 septims of his cut into the job's skills (theft: Sneak, Lockpicking, Pickpocket; tribute and profit: Speech; intel: Sneak, Speech; recovery: Sneak, Lockpicking); a botched job 40% for those who came back |
| a planned event (hunts, raids, night crimes, politics) where blood was shed / goods were taken | 2.5 / 1.5 Sneak and Lockpicking |
| a carriage robbed | 1.5, Sneak 0.5 |
| the player: survived going down 6, beaten to his knees 4, beat the player 10, took the player's threat 1 | |
| drill, each day: armies and orders 0.35, other outfits 0.2, households, guilds and the outfitless 0.08; x1.3 officers, x1.5 at war; none past 62 | |

Jobs NPCs give each other (`peopleCommissions`, outfit contracts) are the main way a man levels quickly: the men on a
job practise when it resolves (off-screen or live), the one who kills the mark gets the kill.

### What it does

- **In the world**: a duel weighs the two men's fighting skill (0.4% per point: best weapon or school + half the level),
  a chief's challenge too (0.8% per point, against the roll); a level of 30 or more is one more star of threat.
- **In game** (`plugin/src/people.cpp`): every spawn carries `SpawnRequest::growth`: per skill, skill - start (the
  game's own skill + that, at most 100, never lower), and the health, magicka and stamina of his level-ups. The game
  reports what it dressed him in (`Simulation::equipmentSeen`: body armour type, a shield in the left hand, the weapon or
  spell in the right, the schools of his spells) when he reaches the player and a frame after his body loads in.
- **The menu**: "Level" on his page ("+N since you came"), his four best skills and what his kit trains; the name card
  says "Level N". The chronicle (`EventKind::Level`) tells of a notable man (met, a nemesis, an officer) at every
  fifth level, every level for a nemesis or someone the player met; notice `level.up` when the player knows him. His
  story gets a line at levels 10, 20, 30...
- **INI** `[Levels]`: `bEnabled`, `fPace`.

### Saved

A `"levels"` block: per seeded person level, start level, experience, the 18 skills and their start, practice, the
health/magicka/stamina added, last level-up, the level last shown, and what the game saw (armour, shield, weapon,
schools). An older save has none: everyone is seeded as at the player's arrival.

### Unverified in game

- `GetWornArmor(kBody)` and the equipped hands right after `gear::Apply` (reported a frame later from the load path).
- An autocalc NPC's skills straight after `PlaceObjectAtMe` (if they read 0, only the level is rebased).
- Skill values above what Requiem's own NPC skills are (Requiem's perks read the same actor values).
- One body for life (`bodies.cpp`, merged 2026-12-18): its `kStats` hold all 18 skills, magicka and stamina (co-save
  record 'BODY' version 2; version 1 still loads, the new stats read from the actor), so a kept body is put back as made
  before growth goes on again, and `people::ReportStats` reads a kept body's skills as made (`bodies::Made`), not with
  our growth on them. The game's own NPCs taken as bodies get growth too.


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
  `EncounterKind::JobMark`, not hostile), **clear** (the Location's cleared flag comes on; see *Forts* below), **meet** (the player opens
  dialogue with the mark: shakedowns, intimidation, orders). Rewards: gold, sometimes an item, standing (hook) or less
  heat. **Finding the mark** (2026-12-28, a player on Nexus asked): he has no spot of his own. In the job's hold, out of doors, he
  turns up near the player: a 50% chance an hour, and for sure once two hours have passed there, waited out or not; missed,
  again after 12 hours. He is in that hold already (`EncounterRequest::here`), so he doesn't set off after the player on old
  word, nobody comes in his place and no debtor calls him off. The journal's objective names the hold and the Jobs tab says
  how to find him and what to do then (`World::markComes`, `jobNotes`). Working against an outfit earns its hostility if it finds out (hook: `JobHooks::witnessed`, else 35%).
  Refusing costs a little standing; ten days undone is a failure and costs more; a mark killed by someone else ends the
  job without blame. Kill and meet marks must have a known actor base (`World::jobsNeedPlaceable`) until spawning uses
  per-outfit bases (camps-hideouts' SpawnBaseFor), so most early offers are clearings and artifacts.
- **Forts** (0.1.6): the eight civil war forts (Neugrad, Amol, Dunstad, Greenwall, Hraggstad, Kastav, Snowhawk, Sungard)
  have no boss reference and no LocTypeClearable in Skyrim.esm, so the game never marks them cleared and a clearing job
  there never ended (a player's report: a Forsworn trial at Fort Neugrad). While such a job is open and the player stands
  in the fort out of doors, the plugin counts its men every 2 s (hostile to him, or in the holder's factions): none left
  and three or more dead, or nobody there at all for half a minute, or one man left who can't be found for a minute, and
  the job is done (`gb/fort_watch.h`). Only jobs use it: the camp's own holder and treasury still follow the game's flag.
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

### Work in the papers (branch paper-jobs, 2026-12-28)

Asked for by the user: jobs printed in the newspaper, picked there, and ten kinds of work the mod did not have. Core:
`core/src/world_notices.cpp`; the game side: `plugin/src/jobfield.cpp` and `plugin/src/beasts.cpp`; the page: `menu.html`
`paperScreen()` and `jobs()`.

- **The notices.** Every issue prints two or three under "Work Offered" (`kNoticesMin/Max`), each a real job of the world's
  with someone behind it, standing six days. They are drawn with the news' own dice: printing one changes nothing else in
  the world. An unanswered notice is not among the player's jobs; four from the papers at a time.
- **Taking one.** Notices are picked like anything else on the page. The one picked lies larger over the sheet with its pay
  and danger, "Take the job" or "Leave it" (`gbTakeJob` -> `Simulation::takeNotice` -> `gbTaken`). Taken, it is stamped on
  the sheet and stands in the Jobs tab. One somebody else saw to is stamped "Filled".
- **The quest log is the player's choice** (the user's rule). No job goes into it by itself: "Add to the quest log" on its card
  (`gbTrackJob`, `PlayerJob::tracked`), and out again the same way. Eight at most, one for each GB_Job quest.
- **Danger and pay.** Every job has a difficulty (easy, fair, hard, deadly) from what stands against the player: the level and
  number of the beasts, the camp's strength, the target's rank and guards, the distance. The pay is the type's own from
  jobs.json, through the same payout rules as every other job, and grows with the difficulty.
- **The kinds.** Each is a `JobPlan`, played in stages:
  - *Assassination*: the notice says only that a quiet errand is to be had, never whose or what. The one behind it is met in
    town and hands over a sealed letter (Letters tab) with the name; only then do the job and the quest log say it. It is a
    crime: it costs reputation, and a declined letter is no crime.
  - *Creature hunt*: a lair of the game's own (done when the game calls the place cleared) or a pack in the wilds near a town
    (`jobfield` places it out of sight and counts the dead).
  - *Defend / assault*: a camp of an outfit's, held against an attack on its way or taken with its people.
  - *Hostage rescue*: a prisoner bound among his captors. The guards first, then "Cut the ropes", then home on foot.
  - *Extraction*: someone in disguise who wears the enemy's colours until he is out. Three blows of the player's and he is
    lost to the job (`escortStruck`). Never printed: only a faction's own people offer it.
  - *Bodyguard*, *supplies*, *creature parts*, *parcel*: a walk with somebody of rank, goods counted in the player's pack, and
    a carrier's errand between towns.
- **Beasts of the load order.** `beasts::AddFromLoadOrder` reads the leveled lists for creatures other mods add: hostile, not
  unique, on foot, with a plain name, one for each race, sixty at most. `[Jobs] sSkipCreaturesFrom` leaves plugins out.
- **Their drawings.** While the paper is open (the game stopped, never in play: a copy under the player shows from the
  foot of a hill), the creature itself is stood below the player and pictured from in front by Phantasm in its own
  standing pose, so replacers show as they are in the game, and drawn like the faces. One that stands upright is cut
  below the chest, one on all fours is shown whole. Kept under "beasts/" beside the portraits and made once for each
  creature.

### Jobs in the journal (branch job-quests, 2026-12-21)

A job the player puts into his quest log (Jobs tab, since 2026-12-28; until then every job) gets its own entry there, as
leads and kidnappings do.

- **The pool.** Grudgeborn.esp carries **GB_Job00..07** (`data/plugin/job_quests.json`, Side Quest type, no scripts),
  each with a **Place**, a **Target** and a **Giver** alias, two objectives (**10** the job, aimed at Place and Target;
  **20** bring back what was found, aimed at Giver) and a deadline global **GB_JobNNUntil** (GameDaysPassed, 0 = none).
  Stages: 10 opens it; **20** the item is found (objective 10 done, 20 shown); **100** done (Complete Quest); **200**
  failed: the deadline missed or the man in the player's keeping dead; **210** came to nothing: someone else got there
  first or the one it was for is gone (both Fail Quest).
- **Really in the log** (2026-12-28, the user: jobs never reached his quest log). The three journals asked
  `TESQuest::IsRunning()`, true of a quest that never started, so none was started: stage and objective went to a quest that
  was not on, and it was noted as shown. Now the quest is started, then stage and objective are sent on every pass until the
  quest itself has them (`journalStep`, `gb/quest_state.h`); a job from an older save gets its entry on the first load. The
  log says "in the journal", or "still not in the journal" with the quest's state after ten seconds.
- **Goods in hand** (2026-12-28). `TESDataHandler::LookupForm<TESBoundObject>` never finds anything (it compares the exact
  form type), so goods to deliver or plant and item rewards were never given: jobs.cpp looks the form up and casts it.
- **Slots (core).** `PlayerJob::slot` (saved as `"slot"`) names the job's quest. `World::jobJournal()` (seam:
  `Simulation::jobJournal`) gives every active job without one a quest (the lowest free, else the one held longest by
  an ended job; a running job never loses its own) and returns every job holding a quest, with the journal's words:
  the name ("Shakedown for the Thieves Guild", "A favour for Ysolda", "The price the Silver-Blood family ask"), the
  objective with its deadline ("Kill Nazeem, before dusk on Morndas, the 3rd of Frostfall."), the bring-back line, and
  what to point at: the person (`markRef`: the mark, the recipient, the man to escort), the camp's or place's Location
  (`placeForm`) and the hold's town (`townForm`, from politics.json's gates and squares: an escort's destination, or
  where to look for a mark the game has not placed yet). At most two jobs and a membership trial or a captor's price run
  at once, so eight quests are plenty; an ended job's entry stays in the journal until its quest is reused.
- **Deadlines fail on the hour.** The missed-deadline check moved from the daily round to `World::jobsHourly()`: a job
  fails (and its journal quest with it) within the hour its ten days run out. A captor's price has no deadline of its
  own (the kidnapping's is in GB_Kidnap).
- **The game side** (`plugin/src/job_journal.cpp`, every 2 s): sets the quest's name and objective texts (they revert on
  load), the global and the aliases (Place gets the place's map marker, or the town's when there is no person or place
  to point at, and always for an escort's destination; Target the person once his actor exists; Giver the giver while
  the found item is to be brought back), and drives stages and objectives through the Quest natives as intel.cpp does.
  An alias emptied goes through ReferenceAlias.Clear on the VM. After a load each slot takes its quest as the save has
  it.
- **Checked by sim_test** (jobs): a quest per job, active jobs always shown, a finished job named for its employer and
  kept, a camp's marker, the deadline in the objective, a job failing within the hour of its deadline, twelve jobs taken
  on sharing eight quests with running jobs first, slots surviving a save. **Not yet seen in game:** the quests starting,
  the markers, the texts, the stage-20 hand-over.

**Fixed 2026-12-28 (a player's report on 0.1.8.1: "item JewelryNecklaceGold for job 4 not found").** No job item was ever found: the
lookup asked for the exact form type. What he should hand over was never in his bag either, so a job from such a save is done
without it (`PlayerJob::itemGiven`, `JobWatch::forgive`). Someone waiting for the player to come back is out from 8 to 22
(`World::jobReturnsTo`), and the marker is his own town when he isn't about.

## The Grudgeborn plugin file (branch action-layer, 2026-12-09)

`Grudgeborn.esp`, an **ESPFE** (an .esp with the light flag): its records sit in the light range (local FormIDs
0x800-0xFFF, at most 2048 records), it takes no full load-order slot, and it masters only Skyrim.esm (Update.esm or a DLC
only if a record names one of their forms; the generator works out the masters from the references). Why not an ESM:
nothing needs one yet. No other plugin has to master ours, there are no persistent references (actors are made at
runtime, targets are the game's own references), and ~20 records are far under the light limit. If one of those
changes (a record other plugins must override, persistent refs, more than 2048 records), flip it to a light ESM or a
full ESM in `tools/build_plugin.py` (`light = 0x200` in the TES4 header; ESM is 0x1).

**Never edited by hand.** `tools/build_plugin.py` writes it from the spec files `data/plugin/*.json` into
`build/plugin/Grudgeborn.esp` (CMake target `GrudgebornEsp`, part of every build when Python 3 is found; or run
`python -I tools/build_plugin.py --check` yourself). It also keeps:

- `data/plugin/formids.json`, the ID map: editor ID -> local FormID. A record keeps its ID forever; a new record takes the
  next free one; a removed record's ID is retired (and given back if the record returns), never reused. Commit it with
  the spec. Two branches that both add records will both touch it: on merge, keep both sides' IDs (re-run the generator;
  it never renumbers).
- `plugin/src/plugin_forms.h`, generated: the local IDs as C++ constants (`grudge::forms::GB_LinkTarget`), package modes
  (`kMode_GB_ActTravelWalk`) and quest alias ids (`GB_ActionsQuest_Actor03`). The DLL looks forms up with
  `TESDataHandler::LookupForm<T>(forms::X, forms::kPlugin)`; never by editor ID (most types drop editor IDs at runtime).
- `data/plugin/pack_templates.json`, generated once by `tools/extract_pack_templates.py` from Skyrim.esm: the layout of
  20 vanilla package templates (Travel, Sandbox, Sleep, Follow, Escort, FleeFrom, HoldPosition, StayAtCurrentLocation,
  Activate, UseMagic, UseWeapon, Patrol, ForceGreet...): each public data input's type, default, UNAM index and its name
  in the template's procedure tree. A package built on a template repeats exactly that list (checked against vanilla
  instances such as PlayerHorseWaitInPaddock and VigilantofStendarrSandboxLinkedRef).

**Adding records from another branch:** add `data/plugin/<topic>.json` with `{"records": [...]}`; each record has `type`
and `edid` (prefix `GB_`). Form references are a Grudgeborn editor ID or `"Skyrim.esm:0B91BF"` (master + local ID,
checked against the masters with `tools/list_records.py`), `"Player"`, or empty. Writers:

| type | fields |
|------|--------|
| KYWD | (none) |
| GLOB | `valueType` short/long/float, `value` |
| FLST | `forms` |
| FACT | `name`, `flags` (HiddenFromPC, TrackCrime, CanBeOwner...), `ranks` (titles), `relations` [{faction, reaction}] |
| MESG | `title`, `text`, `box`, `buttons` (text or {text, conditions}) |
| PACK | `template` (a name in pack_templates.json), `inputs` {input name: value}, `flags` (AlwaysSneak, UnlockDoorsAtStart, IgnoreCombat, NoCombatAlert, WeaponDrawn...), `speed` walk/jog/run/fastWalk, `schedule`, `conditions`, `interruptFlags`, `mode` |
| QUST | `name`, `flags` (StartGameEnabled, StartsEnabled, RunOnce, AllowRepeatedStages...), `priority`, `questType`, `filter`, `dialogueConditions`, `stages` [{index, startUp, shutDown, log: [{text, complete, fail, conditions}]}], `objectives` [{index, text, targets: [{alias, conditions}]}], `aliases` [{name, repeat, kind ref/location, flags (Optional, AllowReuse, AllowDead, AllowDisabled, QuestObject, Essential...), fill {type forced/uniqueActor/external, form/alias}, conditions, factions, packages}] |
| anything else | `subrecords`: [[tag, hex], ...] after the EDID (an escape hatch; prefer adding a writer) |

Package inputs by kind: Bool true/false, Float, Int, Location `{type: linkedRef|nearReference|refAlias|nearSelf|...,
keyword|form|alias, radius}`, SingleRef/TargetSelector `{type: linkedRef|reference|refAlias|objectType|self, keyword|form|
alias|objectType}`. Conditions: `{function, param1, param2, op, value (number or a GLOB), runOn, or}`; only functions in
`CTDA_FUNCTIONS` (each index read off Skyrim.esm's own conditions as SSEDump decodes them); add more the same way.
Quest scripts (VMAD) are not written: a quest that needs Papyrus fragments needs compiled scripts, which this repo does
not build; drive quests from the DLL instead (`TESQuest::Start`/`Stop`, aliases via `BGSRefAlias::ForceRefTo`;
CommonLibSSE-NG has no stage setter, so a stage would go through the Papyrus VM's native `Quest.SetCurrentStageID`).

**Checking:** `python -I tools/check_plugin.py` runs xEdit's own Check for Errors (`SSEDump64 -check`, copied with the
masters into %TEMP%, nothing written on X:); `--dump` prints xEdit's decoding of every record. Both pass on every
build of this branch (a deliberately broken FLST was reported, so the check is real). `tools/dump_record.py` dumps raw
subrecords of any record in any plugin, for copying vanilla layouts.

**Installing it** (not done by this branch: no deploy, no LoreRim profile change): copy `build/plugin/Grudgeborn.esp` into
the mod's folder next to the DLL (with `build/plugin/Seq/Grudgeborn.seq` in its `Seq` folder) and enable it; anywhere after Skyrim.esm (it overrides nothing, so its position is
free; put it low so nothing it names is changed under it). As an ESPFE it uses one of the 4096 FE slots, not a full
slot. Adding it to an existing save is fine: GB_ActionsQuest is Start Game Enabled and the DLL also starts it if it is
not running. Removing it from a save leaves actors who were mid-action in their own AI again (the alias is gone).

## The action layer: packages, the toolkit, action plans (branch action-layer, 2026-12-09)

The sim decides what factions do; this layer has real actors do it where the player can stumble on it, and has the sim
finish it (leaving evidence) where he can't. Three parts: template packages in Grudgeborn.esp that the DLL points at
targets at runtime, a toolkit in the DLL (`plugin/src/actions.cpp`) that carries out steps, and **action plans** in the
core (`gb/plan.h`, `world_plans.cpp`): the steps a planned event's actors carry out (gb/planned.h is the event).

### Packages and runtime targeting (data/plugin/actions.json)

How the DLL gives an actor a package, without scripts: **GB_ActionsQuest** (Start Game Enabled, priority 90) has one
alias, `Actor`, repeated 16 times (`GB_ActionsQuest_Actor00..15`; Optional, AllowReuse, AllowDisabled, AllowReserved).
Every slot carries all twelve packages below, each conditioned on `GetFactionRank GB_ActionFaction == mode`. The DLL
forces the actor into a free slot (`BGSRefAlias::ForceRefTo`; it starts the quest if it isn't running), sets his rank in
GB_ActionFaction (hidden) to the mode, sets his linked references, and calls `EvaluatePackage`. Alias packages outrank
his own AI; changing the rank switches package; rank 0 means none of them apply and his own AI takes over again.
CommonLibSSE-NG has no alias Clear, so a released actor keeps his slot at rank 0 until it is given to someone else (a
slot whose actor is gone, dead or at rank 0 is free).

Targets go through linked references with Grudgeborn keywords (`ExtraDataList::SetLinkedRef`):
**GB_LinkTarget** (where: a door, a marker, a bed, a container, a camp's map marker, a person),
**GB_LinkHome** (where he goes back to / flees to), **GB_LinkLeader** (whom he follows).

| mode | package | template | what |
|------|---------|----------|------|
| 1 | GB_ActTravelWalk | Travel | walk to GB_LinkTarget (r128); rides his horse if he has one |
| 2 | GB_ActTravelRun | Travel | the same, running |
| 3 | GB_ActSneakTo | Travel | sneak there (Always Sneak, No Combat Alert, interrupt flags trimmed) |
| 4 | GB_ActWaitAt | HoldPosition | wait at GB_LinkTarget (r256) |
| 5 | GB_ActSandbox | Sandbox | loiter near GB_LinkTarget (r1024, no sleeping) |
| 6 | GB_ActSleep | Sleep | go to a bed near GB_LinkTarget (r512) and sleep, doors left as they are |
| 7 | GB_ActFollow | Follow | follow GB_LinkLeader (96..256); also the captive behind his escort |
| 8 | GB_ActStalk | Follow | follow GB_LinkLeader at a distance, sneaking (512..1024) |
| 9 | GB_ActFlee | Travel | run to GB_LinkHome, ignoring combat |
| 10 | GB_ActReturnHome | Travel | walk to GB_LinkHome |
| 11 | GB_ActHold | StayAtCurrentLocation | stand where he is (while a lock is picked, an idle plays) |
| 12 | GB_ActActivate | Activate | activate GB_LinkTarget (a door, a lever, a container) |

Entering a building is not a package: the toolkit walks him to the outside door (mode 1 or 3), opens the lock, moves
him through the door (`ExtraTeleport` of the door: the linked door's position on the other side), then sandboxes him
around the inside door. Leaving is the reverse.

### The toolkit (plugin/src/actions.cpp)

Building blocks (internal to actions.cpp; move them to a header when a second plugin file needs them):
`Assign(actor, mode, target, home, leader)` / `Release(actor)`; `OpenLock(actor, door, how)` (no lock or unlocked: open;
he carries the key: unlocked; else his Lockpicking + 25 against the lock's level (Novice 0, Apprentice 25, Adept 50,
Expert 75, Master 100); "requires key": fails; a picked lock stays unlocked); `PassDoor`; `CastSpell` (the game's own
spells, `MagicCaster::CastSpellImmediate`); `PlayIdle` (`AIProcess::PlayIdle`, paired idles with a target);
`Knockout` (life state Unconscious); `Kill`; `TakeGoods(from, to, maxValue)` (stolen, so owned goods are marked);
`Plant`; `SetFire` (places a fire hazard). Forms by key from data/actions.json (`spells`: invisibility,
vampireInvisibility, calm, fear; `idles`: lockpick, searchChest, searchBody, bleedout, knockdown; `hazards`: fire;
`items`: lockpick), each checked against Skyrim.esm; a step may also name a form directly as `"Skyrim.esm:XXXXXX"`.

A behaviour doesn't call these itself: it plans **steps** in the core, and the plugin's `Drive` carries out whatever
step a live plan has reached, reporting each one back. Steps (`gb::StepKind`): Travel, Run, Sneak, WaitUntil (an hour
of day), Loiter (hours), EnterHome, LeaveHome, Sleep, Follow, Escort (a captive follows him to the target), Flee,
ReturnHome, Cast, Idle, Knockout, Kill, Take, Plant, SetFire, Fight, StopFight, Evidence (leave an `EvidenceKind` at the target). Step targets:
`place:<key>` (its outside door), `place:<key>.inside|.bed|.container|.marker|.door`, `camp:<camp name>` (the camp
Location's map marker), `person:<id>`, or "" (where he stands); `who`/`other` index the plan's people. A step that fails
ends the plan unless it is `optional`. Places live in **data/actions.json** (per house: hold, town, the outside door,
the inside door, a bed, a container, lock level; `tools/find_doors.py` lists them for any interior cell from the
masters). Two to start, both persistent doors in Riverwood: `riverwood_alvor` (unlocked) and `riverwood_faendal` (lock
level 25).

### Action plans: the steps of planned events (gb/plan.h, world_plans.cpp)

The one planned-event model is `gb/planned.h` + `world_planned.cpp` (branch planned-model, 31a9376, from
faction-night-crimes; merged here). It holds the *what* of an event: `PlannedEvent` with kind, outfit, actors,
target, Spot, window, result bits and `Evidence`, settled by its kind's `PlannedHandler`. An **action plan** is the
*how* of one event: its step list, keyed by the event's `PlannedId`. It has no event fields of its own.

`World::planAction(PlannedEvent e, ActionPlan steps)` checks the steps and plans the event (`planEvent`), then keeps
the steps under its id. The ActionPlan holds:
- the place key (a place in data/actions.json, finer than the event's Spot);
- the home (`camp:<name>`);
- the steps (`who`/`other` index the event's actors), and the step under way;
- its execution state, how it ended (`PlanEnd`), the last live report, and `seen`.

It is refused (0, and no event planned) with no steps or actors, an unknown place, camp or evidence kind, a window
already over, or a dead or missing actor. The states:
- **Planned** (before the window).
- **Underway** (in the window, nobody watching). The sim moves the steps along; each step's length comes from
  `stepHours`:
  - travel between holds by the hold map (`kHoursPerMapUnit`), running 0.6x, sneaking 1.5x;
  - WaitUntil to its hour;
  - Loiter for its hours.
- **Live** (the plugin runs it; the event is Live too).
- **Done / Failed / Cancelled**, with how it ended (`PlanEnd`: OffScreen, Live, HandedBack, Interrupted, Dead).

How a plan runs:
- **Off screen** (`plansHourly`, which runs before `plannedHourly`):
  - Each hour, steps in their window advance as far as the clock allows. When the window is over, everything left
    resolves at once (a wait, a sleep or a fast travel skips straight there).
  - A step's off-screen outcome is `World::resolveStep` unless the kind registers its own (`PlanBehaviour::step`).
    EnterHome succeeds 95% on an open door. On a locked one it is 80% at night, -0.5% per lock level, +10% for a
    covert outfit.
  - An Evidence step leaves that evidence at its place.
  - A dead actor cancels the steps. An event foiled by a lead, called off or settled elsewhere stops its steps too.
- **Settling**: when the steps end, the event is settled by its handler (`settlePlanned`).
  - With no report if none of it played live; that is the "missed" path.
  - With a `PlannedReport` if any of it did:
    - completed = the steps Done;
    - interrupted and byPlayer = Interrupted;
    - actorsKilled = its dead;
    - playerLeft = handed back.
  - An event whose steps were cancelled before any step was done and that never went live becomes Void.
  - The handler reads the steps (`actionPlan(e.id)`: states and notes such as "picked the lock") to decide the
    result, the outcome and the evidence.
- **Live**:
  - The plugin asks `pollActions(ctx)` once a second with where the player is. The `ActionContext` holds the hold,
    the town, houses whose door is loaded or whose inside he stands in, camps whose marker is loaded, and quest scenes.
  - It gets the events with steps in their window near him: their place, the target of the current step, or their
    home camp. Each comes as an `ActionView`: kind, actors with names and game bases, the resolved place, and the
    steps from the one the sim has reached.
  - It claims one (`actionStart`) and brings the people in, out of sight behind the player or at the door / inside
    if that is where the step has them.
  - It reports each step (`actionReport(id, step, state, note, seen)`, where `seen` = the player saw him) and ends it
    (`actionEnd`). If the player arrives part-way, it starts from the step the sim reached.
  - `World::plannedScene`, the generic live path of planned.h, skips events that have steps. The two pipelines never
    stage the same event.
- **Hand-back**:
  - A live plan with no word for two game hours (sleep, wait, fast travel, quitting) goes back to the sim. The event
    returns to Planned, keeps `live`, and keeps the steps already played.
  - The plugin also hands back at once when a tick covers a game hour or more, or when its man walks out of the
    loaded area.
  - Combat with the player ends it as Interrupted; his death as Dead.
- **Evidence** is planned.h's `Evidence`, the one type, with two fields appended for this layer (marked
  `// action-layer`): `place` (a place key) and `placed`.
  - A handler or an Evidence step leaves it with `leaveEvidence`. Step evidence lasts seven days.
  - `evidenceAt` (planned.h) tells of it where the player stands.
  - The plugin asks `evidenceToPlace(ctx)` for evidence at houses near him and puts each in the world once
    (`evidencePlaced`):
    - Burgled: the door left unlocked and the best item gone from the house's container.
    - Body: a body at the house's marker, killed.
    - Other kinds are only logged for now.
- **Behaviours**: a kind registers its `PlannedHandler` (`addPlannedHandler`) and, if it wants its own off-screen step
  outcomes, a `PlanBehaviour{step}` (`registerBehaviour`). Neither is saved: each registers when the World is built.
- **Saves**: the steps under `plans` (by event id), after the `planned` block. Finished step lists are kept 14 days,
  or until their event is pruned.

Names avoid every other branch's: `ActionPlan`, `ActionState`, `planAction`, `stepTravelHours` and `EvidenceView`
here. Other branches have `PlanState` (faction-politics), `travelHours` (nemesis-travel, whose mounted/limping journey
time `stepTravelHours` should call once both are on main) and faction-hunts' `gb/event.h`. Changes to planned-model's
files:
- the two appended Evidence fields;
- one line in `plannedScene` (skip events with steps);
- the two keys `pl`/`pd` in the evidence save.

All three are marked `// action-layer`.

### The test behaviour

`night_visit`: `World::planNightVisit(who, place, day)` plans it. `planTestVisit(place)` picks a non-leader member of
an outfit holding a camp, nearest camp first, tonight or tomorrow if it's too late. The event:
- a Home Spot at the house, with a verb for leads;
- the steps: Travel from his camp to the house → WaitUntil 23:00 → EnterHome → Loiter inside 1 h → LeaveHome →
  ReturnHome;
- the window opens at dusk minus the journey.

Its handler sets the outcome from the steps. It leaves a Burgled evidence when he picked his way in. It is Foiled when
he was interrupted or died on the way. Turn it on with `[Actions] TestVisit=riverwood_alvor` (or `riverwood_faendal`
for a lock) in Grudgeborn.ini; it is planned once per game session after a load. `[Actions] Enabled=0` leaves every
plan to the sim. sim_test checks:
- the event and its steps, and the refusals;
- off-screen progress, a save mid-way, and the same seed resolving the same way;
- a live run start to finish, with reports, evidence, placing, and the plannedScene guard;
- hand-back on silence and on request, with the event settled as part-played;
- a dead actor, and a foiled event stopping its steps;
- an Evidence step off-screen, and the lock odds.

### Only the game can verify (not yet tested in game)

1. Grudgeborn.esp loads with no warnings; `LookupForm(id, "Grudgeborn.esp")` finds its forms as an ESPFE.
2. GB_ActionsQuest is running on a new game and on an existing save (and the DLL's `Start` works if not).
3. `ForceRefTo` on the repeated alias slots works, and the alias packages override his own AI at once after
   `EvaluatePackage`; changing the GB_ActionFaction rank (`ExtraFactionChanges`) switches package; rank 0 gives him back.
4. Linked-ref targeting: each package goes to GB_LinkTarget / GB_LinkHome / GB_LinkLeader, including a camp's map
   marker in another cell (long travel), and rides when he has a horse.
5. Sneak travel actually sneaks; Wait holds; Sandbox stays inside the house; Sleep finds a bed in the house.
6. EnterHome: `OpenLock` odds and the "requires key" case; the lockpick idle plays on the door; `PassDoor` through
   `ExtraTeleport` puts him on the right side, and he isn't stuck in the door frame; LeaveHome brings him back out.
7. The 15 s grace after spawning before an unloaded man counts as gone; the 180 s "caught up off-screen" move.
8. `HasLineOfSight` for `seen`; bringing people out of the player's sight.
9. Knockout (`SetLifeState(kUnconcious)`) puts a man down and he gets up again; Kill, Cast (invisibility on himself,
   calm/fear at someone), idles with a target, TakeGoods marking stolen goods, Plant, SetFire's hazard.
10. Escort: the captive follows his escort (Follow on GB_LinkLeader).
11. Evidence placing: the forced door left unlocked and goods gone from the container (Burgled), a body at the marker.
12. Spawned actors are removed after their run (the removal queue) and nothing piles up in a save.
13. Hand-back on wait/sleep/fast travel: the man is gone and the sim finishes the plan, with no double result.
## Names (`core/src/names.cpp`, `data/names.json`, 2026-12-09)

Every generated person gets a first name, maybe a surname and maybe an epithet, all from `data/names.json`.
Dragons, Falmer and Rieklings are the exception: their names are built from syllables in code.

- **Pools per race**: `male`, `female`, `surnames`, `epithets`. Counts went from about 400 entries in all to about 6,200 (shared epithets included):
  Nord 362 m / 249 f / 196 clan names, Imperial 301 / 231 / 191, Breton 266 / 223 / 186, Redguard 241 / 233 / 77,
  Dunmer 265 / 216 / 155, Altmer 197 / 202 / 64, Bosmer 185 / 157 / 45, Orsimer 190 / 153 / 124, Khajiit 121 / 107 + 110 / 85
  stems, Argonian 153 / 139 Jel names + 3,444 deed-names. The lists are hand-written in the race's naming style:
  Nordic, Colovian Latin and Nibenese Italianate, French and Breton-Celtic, Yokudan, Dunmeri, Altmeri, Bosmeri, Orcish,
  Khajiiti and Argonian.
- **Surnames**: `surnameChance` sets how often there is one. It is high for Nords, Orcs, Imperials, Bretons and Dunmer,
  and low for Redguards, Altmer and Bosmer, who mostly go by one name or "of <place>". Khajiit and Argonians have none.
  - `patronymic` (`{f}` = the father's name) is rolled first, half the time, and always when the father is known:
    Nords become "Hakon-Son" or "Hakon-Dottir", Orcs "gro-Burzog" or "gra-Burzog".
  - Otherwise `surnameFormat` (`{s}` = the surname) frames a clan name: "gro-Bagol" for a son, "gra-Bagol" for a daughter.
- **Khajiit**: half of them take a prefix by rank on a lower-case stem. Soldiers get J', Ja', Ma', M' or S'; captains
  and lieutenants Do', Ra', S' or Ja'; leaders Ri', Ra' or Dro'. One in ten of these also gets a suffix (-dar, -jo,
  -ri): "Ri'zahjar-dar". The rest take a whole name ("Kharim").
- **Argonians**: 55% get a deed-name, from `deeds.go` + `deeds.where` ("Wades-In-Reeds") or `deeds.do` + `deeds.what`
  ("Counts-Every-Debt"). Splitting the verbs this way keeps the grammar right. The rest take a Jel name ("Teeth-Wan",
  "Wuxeeta").
- **Epithets**: rolled at `epithetChance` (12%; 15% for Nords, 25% for Khajiit and Argonians), x2.5 for leaders and
  x1.6 for captains. Each pick is 35% from the person's temper (`Common.temper`: "the Hothead", "Coin-Biter",
  "Oath-Keeper"...), 35% from the race's own list, and 30% from `Common.epithets`, deeds anyone could earn ("Twice-Hanged",
  "the Gravedigger").
  - An epithet starting with "the " follows the full name ("Bergny Storm-Hammer the Bold"). Any other replaces the
    surname ("Lagdakh Fire-Tongue").
- **Injury epithets** (mercy): `injuryEpithet` gives the classic name (`rules::kInjuryEpithet`: "One-Eye", "the Lame"...)
  half the time, and otherwise a variant from `Common.injuries` ("Patch-Eye", "Drag-Foot"). The variants are kept by
  injury key: scar, eye, limp, hand, jaw, burn. Without the data, the classic name is used.
- **No vanilla names**: `tools/list_npc_names.py <Data> <strings> --words` lists every word of every NPC name in the five
  masters into `tests/vanilla_npc_names.txt` (CamelCase placeholders of audio-template and test actors are skipped).
  - sim_test fails if any pool name, surname word, Khajiit prefix+stem(+suffix) or Argonian deed-name is in that list.
  - The pool sources are `tools/name_pools/*.txt`. `python -I tools/name_pools/build_names.py .` rebuilds names.json
    from them, dropping duplicates, vanilla names and famous ones: real people, myth, Tolkien, and Elder Scrolls lore
    figures such as Ulfric, Talos or Uriel.
- **sim_test checks**: no empty or duplicate lists, and no name that is both male and female. It also generates 4,000
  names per race across sex, rank and temper and checks that each is well-formed: ASCII letters, apostrophes, hyphens
  and spaces, capitalised, and at most 60 characters shown. The race rules must hold (-Son only for sons, gro-/gra- for
  Orcs, Khajiit prefixes of the right rank, enough deed-names), the same seed must give the same names, and both
  classic and variant injury epithets must turn up. It prints a sample per race.
- **Generating names changes the world's random stream**: names draw from the world's Rng, so new pools or rules give
  a different (still deterministic) world for the same seed. The rumours check in sim_test was reworded for this. It
  now weighs tellable events by the teller's own freshness before comparing how many are near, so a world whose near
  news happens to be old no longer fails it.
- **Only for people without a name of their own** (branch townsfolk, 2026-12-14): the game's own NPCs keep theirs.
  `people::IsNamed(actor)` (plugin/src/people.cpp) is true for a unique base, and also for a non-unique base whose name
  is a person's name ("Hulda" on a generic copy). `gb::roleName` decides. A role, not a name, is an empty name, a name
  with a role word from `Common.generic.words` in it ("Bandit Marauder", "Whiterun Guard", "Townsperson"), or a name
  that at least `Common.generic.sharedBy` (3) NPC bases share. Gear, mercy, vampire disease, camps and the name pools
  ask `IsNamed` instead of the unique flag alone.

## Townsfolk (branch townsfolk, 2026-12-14)

Skyrim's towns are thin. Townsfolk add people to their streets, each a sim person with a name, a temper, a trade (or
none) and a day of their own. They live, die, are recruited and are remembered like anyone else. Optional:
INI `[Townsfolk] Enabled` and `Density` = light / normal (default) / busy.

### The sim (`core/src/world_townsfolk.cpp`, `gb/townsfolk.h`, `data/townsfolk.json`)

- **Towns** list their spots: exterior load doors of inns, shops, temples, keeps and docks, with tags (market, inn,
  temple, keep, smithy, gate, docks, mine...), read from Skyrim.esm with tools/find_doors.py. Races are weights;
  Khajiit keep out of the walled cities. `menOnly`: Khajiit and Argonians are men only, since the game has no generic
  women of those races to lend a face.
- **How many**: `density` gives how many are out at once (city / town): light 5 / 2, normal 12 / 4, busy 25 / 8. A town
  keeps `residents` (1.6) times that many, since not everyone is out at once.
- **Who**: `townsfolkDaily` fills every town on the first day. After that, a town short of people gets one newcomer on
  about a third of days ("Moved to Whiterun to find work."), replacing the dead, the jailed and those who joined an
  outfit. Trades (`trades`) are weighted and must fit: `needs` a tag the town has (no dockhands in Morthal), `female`,
  `cities` only (scholars, gentry). Some have no home (`home: false`: pilgrims, wanderers) and move on to another town
  every 2-6 days; some are out of work or beg. The trade picks the outfit (`Townlife::look`).
- **The day** (`stopsFor`): two to four stops between 7:00 and 20:00, each an hour to three long. Two in three stops go
  to a spot with one of the trade's tags (its first tag most often), the rest anywhere in town, never the same spot
  twice running. One day in seven, a person with a home and steady work stays in. Night trades (beggars, wanderers)
  sometimes keep one more stop after 21:00. Nobody is out in the small hours.
- **Never long in one place** (2026-12-27; a player's report: five to ten people stuck in front of Belethor's shop. It was
  the only market spot in Whiterun that is no inn, so nearly every market trade worked and idled at that one door: five
  or more there in 60% of the hours of a day). After `stay` (2) hours at a place, on: a third of the time into the inn, else
  to another part of town. A working man is off for one hour after every `stay` at his work (`awayFromWork`, each at his own
  hours; `errandsOn` waits until the giver is back). An errand, a friend, a fight and the evening's drink keep their
  hours; cooks and serving girls stay inside. A market day draws people to any of the market spots, not all to one.
- **More spots**: Whiterun, Markarth, Riften and every village got more, so there is somewhere to go. New ones go at the
  END of a town's list: duels and debts are saved with their spot's number.
- **Who is out** (`townsfolkOut(town)`): everyone whose stop covers this hour, capped at the density, and at one door at
  most a fifth of that (`atOneDoor`: 3 in a city, 5 when busy, 2 in a village; twice that on a market day). The rest are
  indoors; whoever is there to meet another is let through. Those already in the street go first, the rest by a lot drawn
  fresh each hour.
- **No world Rng in the choices**: arrivals, trades, schedules and lots are hashes of the world seed, person and day.
  `createPerson` (name, temper) still draws on the world's Rng, so filling the towns changes later rolls; worlds stay
  deterministic.
- **Saved**: `Person.town` = [town, wanders, movesAt, look], for townsfolk only, and `townsfolk.seeded` at the root. In
  a save from before, the towns fill on the next day.
- **Seam**: `townsfolkOut(town)`, `townsfolkPlaced(person, gameRef)`, `townsfolkGone(person)` (false: he is no longer
  only a townsperson, being dead or an outfit's man, so the actor is left alone), `townsfolkGoneRef(gameRef)` (the same
  for a citizen a save kept; his gameRef is cleared, since the game reuses FF ids) and `townsfolkRadius()`.

### The records (`data/plugin/townsfolk.json`, written by `tools/resolve_townsfolk.py`)

- `GB_TownsfolkFaction` (hidden). Its rank picks the package: 1 is `GB_TownWalk` (walk to the linked ref,
  GB_LinkTarget), 2 is `GB_TownSandbox` (sandbox within 900 units of it, no sleeping), anything else `GB_TownStay`.
  These packages sit on the citizens' own base, so townsfolk take none of GB_ActionsQuest's 16 action slots.
- **Whose face** (user, 2026-12-28: they all looked alike, and should look like the player's own modlist): `SetFace` in
  plugin/src/townsfolk.cpp searches the running load order once per race and sex for nameless people with a face of their
  own, leaves out everyone with a name (unique, or a name fewer than three share) and whoever looks just like one of
  them, war paint, ghosts, presets, the watch's voices and those with no head model, and keeps one of any who pass for
  each other. A mod's own people with the plain game's features come in only if there are fewer than 12 others.
  `World::townsfolkFace` gives each person one for good ("Plugin.esp:00ABCD" in the save), the least worn in his town;
  if that mod is gone he gets another. Before he is placed, every entry of his race's list below is set to that one.
- Per race and sex, `GB_TownFaces<Race><M/F>` (LVLN) lists up to 24 of the game's generic people of that race and sex. Those are used as they stand only when no face was found.
  They come from Skyrim.esm, Dawnguard.esm and Dragonborn.esm: encounter, world-encounter and point-of-interest bases,
  never the painted, robed, undead, named or unique ones. Thalmor soldiers give the High Elves their faces.
- `GB_Townsfolk<Race><M/F>` (NPC_) takes only its traits from that list (UseTraits: face, race, sex, voice, build).
  Everything else is ours: the name "Townsperson", the Citizen class, cowardly and unaggressive AI, the faction, the
  packages and farm clothes.
- build_plugin.py gained NPC_ and LVLN writers, with layouts copied from WEFarmerMale and LCharBanditMeleeOrcM. The
  plugin now masters Dawnguard.esm and Dragonborn.esm.

### In game (`plugin/src/townsfolk.cpp`)

Every 3 s while the player is outdoors in a town of townsfolk.json (`people::PlaceOf`):

- A person newly out comes out of his spot's door, once the door is loaded. He gets the citizen of his race and sex,
  his sim name (`SetDisplayName`) and his trade's outfit (`SetDefaultOutfit`). The hold's crime faction comes from
  checkpoints' `crime` map, so guards answer for him and killing him is murder. He starts at rank 2 at the door.
- When his stop changes, he walks to the next door (rank 1), then mills about there (rank 2, within 400 units).
- When his day ends, he walks back to his door and is taken away there. He is also taken away after 90 s, when far
  from the player, or when unloaded. Nobody in combat is moved.
- Going indoors or leaving town takes them all away. After a load, citizens the save kept are taken up again by
  gameRef; any left over are swept away and their people told (`townsfolkGoneRef`).
- Dead townsfolk stay where they fell; the death sink tells the sim by gameRef. Followers are left alone.

### Only the game can verify

Faces from the leveled templates (UseTraits on an LVLN), voices, the packages and the linked-ref sandbox, placing
actors at exterior load doors, `SetDefaultOutfit` by editor ID, the crime faction set through ExtraFactionChanges,
PlaceOf names matching townsfolk.json, and the performance of a busy city.

**Settings in the menu** (gb/game_settings.h): the Settings tab's Gameplay page offers the lines of Grudgeborn.ini listed in
data/settings_page.json (on/off, or a few values). A pick is kept in GrudgebornGameplay.json with what the INI said at the time, and laid
over the INI's text (plugin/src/config.cpp `config::Open`, which every reader uses). A line changed by hand afterwards wins. `ApplySettings`
(main.cpp) has every part read its settings again and hands them to the running world, so a pick needs no restart; scenes underway (a hunt,
a raid, a feeding, a kidnapping) are seen through. A new setting: a line in settings_page.json with the INI's own default, and its reader in
`ApplySettings`. Test: `only alone,gamesettings`.

**Out of the game in two steps** (`removal::Take`, gb/removal.h): whoever or whatever we placed is hidden at once and deleted three passes
(about 1.5 s) later; the ones still waiting are in A-Life's co-save record and deleted after a load. The game only queues a Disable, and a
reference deleted in the same breath whose cell had just unloaded was gone when the queue got to it: a crash on walking into the Bannered
Mare with townsfolk out in the street (Nexus, 2026-12-26, 1.5.97; from the crash log, not seen here). Nothing calls Disable and SetDelete together.

## Witnesses and investigations (`core/src/world_witness.cpp`, `plugin/src/witness.cpp`, 2026-12-09)

An outfit learns that the player killed one of its people only if someone tells it. If nobody saw the kill, the man
goes missing, his people send a search party, and when they find him they work out who did it from what the body
shows. Tuning is in `core/src/rules_witness.h`, weapon and armour signatures are in `data/witness.json`, and the tests
are section 3e of `tests/sim_test.cpp`.

### Who saw it (the death scan)

When the player's side kills someone, the plugin's death sink looks around before the event is queued
(`GameEvent::sightScanned`, the `seenBy` onlookers, `clues`, `killerWore`):

- **Onlookers.** Loaded people within 3000 units who detect the killer (`RequestDetectionLevel > 0`), not counting
  followers, summons or creatures. An onlooker who also has the killer or the victim in line of sight **saw the
  kill**. One who only detected the killer within 2500 units **saw him near** (a sighting). An onlooker **saw the
  face** if he was within 1500 units (800 outdoors at night) and the killer was not invisible. Sneaking works through
  the game's own detection.
- **The killing blow.** This is the last hit by the killer within the last 30 s (or what he holds, if there was no
  hit). It gives:
  - the weapon or spell form, plus the ammo for bows and crossbows;
  - their keywords as editor IDs;
  - shout (a `kVoicePower` spell), spell, ranged or unarmed;
  - beast form: the killer's race is WerewolfBeastRace `Skyrim.esm:0CDD84` or DLC1VampireBeastRace `Dawnguard.esm:00283A`;
  - in town, or indoors.
- **What the killer wore.** His worn armour forms and their keywords. This only counts when a witness saw a faceless
  figure.

A backend that does not scan (`sightScanned = false`, the older behaviour) makes every kill known at once, so nothing
else changes.

### Knowledge of a kill (`KillCase`)

Every player or follower kill of a known person opens a `KillCase`. The case moves through these states:
**Reported → Missing → Searching → Known / Unsolved / Lost**.

| Who saw it | What happens |
|---|---|
| A comrade of the victim (same outfit), still alive | He tells them within 1 h. If he dies first (`witnessDied`), they never hear it from him. |
| A bystander from another outfit, or a townsman | A `rollWitness(Crime::Murder)` report through `reports_`, due in 2–6 h plus half the courier's hours when the outfit is far off. Intimidating or bribing him works as it does for any other crime. If his outfit hates the victim's (relation ≤ −30), he keeps quiet. If the victim was an outlaw, he tells only the town (heat and bounty there) and never the outlaws. |
| A faceless witness | The case opens, but with no certainty. The figure's clothes become clues (disguise). |
| Nobody | The victim is **missing**. His people miss him after an interval set by his rank: 6–12 h for the lowest rank up to 72–144 h for a leader, plus half the courier's hours if he died away from their ground. |

Until the outfit knows, the kill stays out of rumours, the broadsheet and funerals (`talkedOf` / `bodyFound`).

### The search party

Once he is missed, the outfit sends 2–4 of its own people. Their travel time is 0.6 × the courier's hours from the
outfit's nearest ground, or 1–4 h on its own ground, plus 2–12 h of searching. Other men of the same outfit missing in
that hold within 48 h go with the same party.

Each try finds the body with a set chance:

| Where the body is | Chance per try |
|---|---|
| Left where it fell | 0.8 |
| In a town | 0.98 |
| Indoors | 0.85 |
| Dragged away (moved) | × 0.3 |
| No outfit to search (kin and passers-by look instead) | 0.55 |

They get three tries, 12–36 h apart. Out in the wilds, beasts get to an unfound body at 15 % a day; the wounds are then
harder to read. A body that turned to ash, was disintegrated, or was deleted is **Lost**: it is never found. A lost
case may still put a little blame on a rival (0.25).

**In game**, `Simulation::searchParties(hold)` lists the parties on their way to bodies in the player's hold. Three
hours before the sim has them arrive, if the body is loaded and within 6000 units of the player, the plugin places the
party's real men out of view beyond the body: 3500–4500 units out on the side away from the player, never within
3000 units of him (2000 units indoors). It moves them to the navmesh and has them walk to the body with
`Actor.PathToReference`, pathing again if they stand still. When one of them reaches the body (within 250 units), the
plugin calls `searchArrived(caseId, playerAtBody)`; `playerAtBody` means they found the player there and saw him. A
hostile party (heat ≥ 60) then attacks him. After 20 s the men go back to their packages, and they leave the world
once they are 4000 units from the player. If the player walks off (more than 8000 units away for 30 s), the placed men
are removed and the sim settles the search itself after 12 h (`kInGameGrace`).

### The investigation (`World::investigate`)

The investigators weigh three answers: **the player**, **an outfit**, or **nobody can tell** (a base weight of 3, or
2 if beasts got to the body). Each clue adds weight to one of them.

**Clues that point to the player:**

| Clue | Weight |
|---|---|
| Base | 0.3 |
| A feud: a nemesis the player hunted, or a grudge of 40 or more | 2.5 |
| The outfit's heat with the player: 30 or more / 60 or more | 1 / 2 |
| Each sighting of him near the kill (up to 3) | 1.2 |
| He walked through a town of that hold within 48 h | 0.8 |
| The search party found him at the body | 5 |
| "A hooded stranger" was seen | 1.5 |
| The wounds match how he is known to fight: share of recent X-ray hits by type, if they have heard of him | 1.5 |
| A weapon known to be his: grows 0.5 with each sure kill (confidence ≥ 0.8), up to 8 | 0.5 per step |

**Clues that point to outfits:**

| Clue | Weight |
|---|---|
| At war with the victim's outfit | 3 |
| Hostile relation: below −40 | (−rel − 40) / 30 |
| Grievance | grievance / 50 |
| Holds ground in that hold | 0.6 |
| The body was robbed (points to outlaws) | 1 |

Spell wounds halve the weight on outfits that do not use magic. Outfits weighted below 0.3 are dropped as suspects.

**Signatures (`data/witness.json`).** Each entry matches by forms, by a keyword, or by a clue (shout, spell, werewolf,
vampirelord, unarmed). It looks at one of three things: the weapon that killed him, the armour a faceless killer wore,
or an item planted on or beside the body. It points either at the player (with a weight) or at an outfit. All forms
and keywords were checked against the masters.

- **Points to the player:**
  - Daedric artifacts (`DaedricArtifact`): 10.
  - Any shout: 12. A shout leaves its mark even if beasts got to the body.
  - Auriel's Bow.
- **Points to a faction (a frame, if the player used it):**
  - Forsworn weapons and armour → the Forsworn.
  - Falmer weapons and arrows → the Falmer.
  - Elven weapons and arrows, and Thalmor robes → the Thalmor.
  - Imperial armour → the Legion.
  - Stormcloak armour → the Stormcloaks.
  - Silver → the Silver Hand and the Vigilants.
  - Skyforge steel → the Companions.
  - Nightingale gear → the Thieves Guild.
  - The Blade of Woe → the Brotherhood.
  - Dawnguard gear → the Dawnguard.
  - Vampire armour and vampire lord form → Volkihar and the vampires.
  - Werewolf form → the Companions and the afflicted.
  - Penitus Oculatus armour, Blades armour, Morag Tong armour, riekling spears, Skaal coats.
  - Orcish weapons → the orc strongholds.
- **Points to nobody:** iron, steel, wood, imperial and orcish weapons are in `common`. They add nothing, so a plain
  steel sword usually ends in "nobody can tell".

**How well the investigators read the scene:**

- Pulling the arrows out halves what the weapon tells them. Beasts cut it to 0.4.
- Every clue weight is multiplied by (1 + wits × 0.4) of the sharpest searcher, and by a further 0.3 for spies.
- A frame that points at an outfit with no ground anywhere near is halved.
- A sharp investigator (wits ≥ 0.2, or spies) sees through a frame half the time. When he does, 0.6 of the frame's
  weight turns on the player.

From the sim test, 120 trials each:

| Kill | Result |
|---|---|
| Steel sword | blamed the player 3 times, nobody 42 |
| Mehrunes' Razor | blamed the player 68 times |
| A shout | blamed the player 71 times |
| Forsworn sword | blamed the Forsworn 59 times (10 with steel) |

**Verdict.** One answer is drawn by weight.

- **Blame the player.** Confidence is player weight ÷ (player weight + Σ outfit weights + 0.5 × unknown weight),
  clamped to [0.25, 1]. The case becomes **Known** with that confidence.
- **Blame an outfit.** The two outfits' relation drops by 15 × confidence and the grievance grows by 20 × confidence.
  If the relation is below −50, there is a 25 % chance of war. This is logged as a Feud.
- **Nobody can tell.** The case is **Unsolved**.

Settled cases are forgotten after 60 days.

### When knowledge arrives (`applyKnown`)

Everything that used to happen at the moment of the kill now happens when the outfit learns of it, scaled by how sure
they are:

- the outfit's heat and the `playerKilled` standing;
- kin hearing of the death, with their vengeance × certainty (`kinHearOfDeath` / `kinHearOfKill`, which gives
  nemeses);
- grudges;
- the chronicle (History, Grudge, Funeral).

A follower's kill records the follower's deeds at once (titles, fame). The blame lands on the player when it is known
(`followerKillKnown`). `standings()` reads the same heat and places, so it stays consistent.

**Wipe-outs (player-wipeout)** count a loss only once the outfit knows:

- **Named victims.** `countLoss` → `playerLoss` runs when the case settles, Lost and Unsolved included, so an outfit
  is never left in a last stand with an empty roster. It runs only if the player really did it.
- **Unnamed victims** (no person yet: `recordUnnamedKill(outfit, hold, sight)`). They wait in an `UnnamedLoss` queue.
  - Seen by comrades: counted when the comrades tell, with heat. A comrade who dies before then voids his report.
  - Unseen: counted, without heat, when the outfit misses them.

**Corpse events** (`CorpseLooted` with an ammo flag, `CorpsePlanted` with the item and its keywords, `CorpseMoved`,
`CorpseGone`) mark the open case: looted, arrows taken, frame items planted, dragged off (hidden), gone. A player seen
in a town of the hold (`playerSeenIn`) raises the town-visit clue.

### The hook for faction jobs

`World::addKillHook(std::function<void(const KillCase&)>)` runs whenever a case settles (Known, Unsolved or Lost). The
case says who died, which outfit, who really did it (`truth`), who they blame (`blamedPlayer` / `blamedOutfit`) and how
sure they are. A contract rule such as faction-jobs' "kill X for us" can sit on it without keeping its own kill
context:

- The employer pays when the target is dead. For deniable jobs, it pays only if the kill was not pinned on the
  player.
- The victim's outfit hunts whoever `blamedOutfit` names.
- A framed outfit is a job well done.

Hooks are not saved; whoever listens sets them up again after a load.

### Seam additions (`gb/backend.h`)

- `GameEvent::Kind`: CorpseLooted, CorpsePlanted, CorpseMoved, CorpseGone.
- `GameEvent` fields: `Onlooker {who, metres, sawKill, sawFace}`, `sightScanned`, `seenBy`, `killerWore` and
  `killerWoreKeywords`, `clues`, `ammo`, `item`, `itemKeywords`.
- The `SearchParty` struct.
- `Simulation` methods, with defaults: `searchParties(hold)`, `searchPlaced(caseId)` and
  `searchArrived(caseId, playerAtBody)`.

No new chronicle `EventKind` was added: History, Grudge, Feud and Funeral cover it. The save keeps cases, weapon fame,
town sightings and the unnamed queue under `"witness"`. Pending reports keep `killCase`, `comrade` and `sawFace`.

### Unverified in game

None of this has run in Skyrim yet. These parts can only be checked there:

- Whether `RequestDetectionLevel` and `HasLineOfSight` at the moment of death give sensible witnesses: sneak kills,
  archery from range, crowded towns.
- The face heuristic. Masks and hoods are not read yet; only distance, night and invisibility are.
- Whether the last-hit source for shouts is the voice spell, and for spells and staffs the spell itself.
  Enchantment hits are skipped so the weapon is kept.
- `Actor.PathToReference` called through `DispatchMethodCall` on placed actors: do they walk, do they get stuck at
  doors, do they keep to it in combat? Is placement 3500–4500 units out really out of view? Indoors, where
  `MoveToNearestNavmesh` puts them is untested.
- Corpse tracking: moved and gone detection every 2 s, ash piles (does the actor become disabled?), cell cleanup.
  Also the container events for looting, giving to a body, and dropping beside one.
- Beast-form detection by race.
- Search-party men need actor bases: the met person's base, or the outfit's leveled list in forms.json. Without one,
  the plugin skips the placement and the sim settles the search itself.
- Men placed before a save and a reload are no longer tracked. The sim settles their search after its 12 h grace.

## Travelling to the player (branch nemesis-travel, 2026-12-08)

Our own design (no enRAGE code or text). Core: `core/src/world_travel.cpp`, tuning in `core/src/rules_travel.h`;
plugin: `plugin/src/travel.cpp`. Nobody who comes for the player is put next to him any more. Before this, every
encounter called `GameApi::spawnNear` and the man appeared 50-110 m behind the player the moment the tension fired.
Now he sets out from where he is and has to get there.

- **An encounter is a journey.** When the tension fires (`pollEncounter`, an overdue loan's collectors, a follower's
  enemy, a hit squad, a debtor coming to warn or help), the sim does not place anyone. It calls `World::setOut`: the
  lead and his crew set out together from where the world knows them to be, toward the place they **believe** the
  player is (see "What they know" below). Nobody knows the player's position for free.
  - Where he starts: the lead's `lastSeenHold`. Without one he starts at his outfit's camp nearest the player, then
    his home hold, then his outfit's first hold. A crew with no named lead starts from the nearest camp of its outfit.
  - When he starts from a camp in the player's own hold, the camp's Location goes to the game, which brings him out of
    that place.
- **How long the road is.** It is measured on the couriers' hold map (`data.holdMap`, the 0..100 map of Skyrim). The
  times are hours of game time, not distances walked at Skyrim's real scale:
  - On foot: 2 hours to set out, then 0.9 h per map unit. A limp makes it 25% slower.
  - Mounted: 1 hour to set out, then 0.45 h per map unit (twice as fast).
  - The last stretch inside the player's hold: 3 hours on foot, 1.5 mounted. This is also the whole journey when he
    is already in the player's hold.
  - Solstheim and the mainland are 30 hours apart by boat; riding doesn't shorten that.
  - A hold missing from the map counts as 36 hours (18 mounted).
  - Examples: Whiterun to the Rift is about 44 h on foot and 22 h mounted. Haafingar to the Rift is about 3.4 days on
    foot and 1.7 days mounted.
  - A party moves at its slowest man. It rides only when every one of them has a horse. A rider with men on foot
    still brings his horse into the game.
- **The journey is saved** (world JSON `journeys`, `nextJourney`). It keeps who goes and why, the hold he set out
  from, the leg he is on (map points and hours), when he arrives, when he gives up, whether he rides, and how often he
  changed course. Old saves load with no journeys.
- **What they know: the player's trail and the word that travels.** The sim keeps the player's trail
  (`World::trail()`, saved as `trail`): one stop per hold he passes through, with when he came and left. If the game
  knows where he is bound (the hold of his tracked quest's target), that goes on the stop too. A hunter knows a stop
  only once word of it has reached him. Word travels at courier speed (`courierHours`) from the stop's hold to where
  he is, faster or slower by who saw the player:
  - His own outfit holds ground or a camp there (their men saw him): half the courier time.
  - The player is notorious there (renown, infamy and fear add up to 30 or more): 0.7.
  - A covert outfit's spy network (the Thalmor, the Thieves Guild, the Brotherhood...): 0.6.
  - Otherwise it is gossip on the road: 1.5.
  - In his own hold, 2 hours.
  - At set-out he heads for the latest stop he has heard of. With no word of the player at all, he waits where he is
    until some reaches him (his patience runs meanwhile). The encounter is not lost.
  - A hit squad from abroad (`EncounterKind::HitSquad`) comes ashore at a port first: Solitude (Haafingar),
    Windhelm (Eastmarch) or Dawnstar (the Pale), whichever is nearest the latest word of the player there, else
    Solitude. It takes the road from there.
  - On the road, word that reaches him of a newer stop turns him toward it, from wherever he has got to. Turning does
    not renew his patience.
- **Investigating.** A hunter who reaches the place he heard of and does not find the player there asks around: the
  innkeeper, the guards, the stable hand.
  - A round takes 6 hours (4 for the sharp-witted or a covert outfit). Each round succeeds by chance: base 0.4, plus
    wits, a covert outfit's network and a greedy man's coin. Where the player is feared or hated (infamy and fear),
    folk give him up more readily; where he is liked (renown), they cover for him. The older the trail is, the less
    it holds.
  - When nobody talks and his outfit has the coin (400 gold or more), he may hire a tracker for 150: from then on the
    party reads the trail from this place (see Tracking).
  - Success tells him the stop after the player's last visit there, and he heads for it.
  - An informant may also have heard where the player was bound (the stop's destination). Then the hunter goes to lie
    in wait: at that hold, or at a hold on the way there (a seat near the line from where the player was to his
    destination, the nearest to the hunter).
  - Three failed rounds: he falls back on any newer word, else he goes home and stays away for a day.
  - While he investigates, his `lastSeenHold` is that hold, so the innkeepers there tell the player that a
    hard-faced man has been asking questions about him.
- **Haunts.** A hold the player has entered three or more times in the last 30 days is one of his haunts
  (`World::haunts()`, most visited first). Folk there know he keeps coming back:
  - A failed round in one of his haunts: half the time the hunter stays and lies in wait there for him to come back.
  - A successful round may also tell him of a haunt elsewhere (chance 0.35, 0.5 for a covert outfit). Instead of
    chasing the player, he goes there and waits.
  - He waits 5 days for a man who keeps coming back (3 for an informant's tip).
- **Tracking.** Some men can read a trail: anyone whose trade is hunter, men of the Forsworn, the Silver Hand, the
  Companions, the Skaal, the Dawnguard, the Alik'r and Hircine's cult, and every bounty hunter, collector and hit
  squad.
  - A tracker still starts from the latest word he has. From there he follows the trail stop by stop, at his travel
    speed, without asking anyone. He catches up when the player lingers.
  - The sea breaks a trail (Solstheim): there he investigates like anyone else.
- **Lying in wait.** An ambusher waits in the hold he picked, 3 days on an informant's tip and 5 at a haunt. If the player comes there (outdoors),
  the ambush springs (`Arrival::ambush`): the game puts him ahead of the player on his road, not behind. If the player
  doesn't come, he starts asking around there.
- **Patience.** He gives up when his patience runs out. Patience is 3 days, plus 2 days per step of hate, scaled by
  temper (cowards 0.6, hotheads and the proud 1.3, the loyal 1.2). It never runs out before he could have arrived and
  waited. When he gives up, the journey ends and he stays away for a day.
- **Arriving.** When he reaches the player's hold:
  - If the player is outdoors there and no scene is running, the sim hands him to the game (`GameApi::approach`), one
    arrival per poll.
  - If the player is indoors (an inn, a dungeon) or in a scene, he waits in that hold for up to 36 hours, as if
    taking a room at the inn. He comes as soon as the player steps out.
  - If the player leaves while he waits, he does not know where the player went: he investigates or tracks again.
  - When he arrives, his `lastSeenHold` becomes the player's hold.
- **No piling up.** At most three journeys are on the road at once. No one is on two journeys. While three are
  underway, the tension stays at its peak until one ends.
  - A meeting agreed by letter is kept where the player is (`EncounterRequest::here`), so there is no road to travel.
    The man is still brought in by the game from out of sight, never placed beside the player.
  - Allies and debtors use the same machinery: an ally journey (`Journey::ally`) ends with `SpawnRequest::ally`.
  - A debtor who is already present (inn, arrest, near death) and a patrol joining a fight are handed to the game at
    once with `Approach::urgent`. They still come from out of sight, by road or through a door.
- **Mounts.** Some people own a horse (`Person::horse`, the editor ID of a vanilla saddled horse; `horseTier`
  records the rank it was decided at).
  - It is decided once, deterministically, when he first sets out, and again only if he rises in rank (a horse is
    never taken away).
  - Never: the Falmer, dragons, Rieklings (Thirsk too), the Forsworn, the Skaal, broods, hordes and Powers.
  - The rest by rank and kind:
    - Armies (Legion, Stormcloaks, the holds' guards, Penitus Oculatus, Redoran): officers almost always ride,
      soldiers seldom.
    - The Thalmor: every officer and half their soldiers.
    - The rich families (Battle-Born, Gray-Mane, Black-Briar...): most of them.
    - The Khajiit caravans' guards: often.
    - Orders and guilds: officers sometimes.
    - Gangs and cults: their leaders sometimes, their men rarely.
    - Orc strongholds: seldom.
    - A rich outfit (money) adds a little.
  - Bounty hunters and collectors ride more often.
  - The horse is one of five verified bases: `EncHorseSaddledBlack` 068CFA, `...BlackAndWhite` 068D02, `...Grey`
    068D03, `...Palomino` 068D04, `...Brown` 023AB2 (Skyrim.esm, checked with `tools/list_records.py NPC_`). The
    Thalmor ride black, the Legion and Penitus Oculatus palomino, the Stormcloaks brown, everyone else by person.
- **In game (`plugin/src/travel.cpp`)**: `SkyrimGame::approach` never puts anyone in the loaded area.
  1. **Where he starts.** In the player's worldspace the plugin looks for a point outside every attached grid cell:
     - It prefers his camp's Location marker (if he set out from a camp in this hold), then a map marker 15-60k units
       away.
     - It picks the marker whose direction from the player matches the side he comes from (the bearing of his origin
       on the hold map), and likes markers behind the camera.
     - Failing those, it uses a point on the road the player rode some minutes ago, also outside the loaded cells.
     - In a small worldspace (a walled city) nothing is unloaded. There he comes through a load door: the city gate or
       a door at least 20 m away and behind the camera, the way any NPC comes into town. Horses stay outside the
       walls.
  2. **The road in.** He is given a vanilla travel package aimed at the player, `WEDL06LouisLetrushTravelPlayer`
     (Skyrim.esm 0B91BF: Travel, near PlayerRef, radius 64, no owner quest, no conditions). It is re-applied whenever
     his own AI swaps it out.
  3. **Riders.** A rider's horse is placed with him. Ownership goes to him, the horse becomes his last ridden mount,
     and he is put in the saddle (`PutActorOnMountQuick`). Once loaded, if he is out of the saddle and not fighting,
     he mounts again by activating the horse (three tries). Whether he dismounts to fight or fights from the saddle
     is left to Skyrim's own combat AI.
  4. **An ambush** (`Approach::ambush`) starts ahead of the player instead. His heading is toward his tracked quest's
     target when it is in this worldspace, else the way he has been moving (his recent trail), else the way he faces.
     The anchor is a map marker along that heading, still unloaded (never a trail point: those are behind him). The
     man comes down the road toward him.
  - Where the player is bound (`PlayerState::bound`) is read every 10 s from the compass targets of his tracked
    quests (`PlayerCharacter::questTargets`, alias -> reference -> hold): the first target in another hold.
  5. **Keeping him moving.** Skyrim moves unloaded actors on their packages only roughly. If an unloaded man gains
     less than 1000 units in 30 s, the plugin hops him forward to another anchor: closer, still unloaded, never
     loaded, never in view. Once he is loaded he is only ever walking.
  6. **Arrival** is within 50 m of the player while loaded, or in combat:
     - The package is dropped and his own AI resumes.
     - A hostile man starts combat with the player (or with the follower he came for). A follower who wants him dead
       goes for him.
     - His patron's blessing is cast and his patron's rescue is armed.
     - An ally joins the player's side.
  7. **Giving up in game.** If he has not arrived after 8 minutes of real time with the player outdoors (6 for
     riders) and he is unloaded, he and his horse are removed: he lost the trail. While the player is indoors the
     clock stops. Trackers live only for the session. After a reload, a man still on his way is an ordinary NPC
     wherever he got to.

Funeral mourners are still placed in the Hall of the Dead as the player walks in (they were "already gathered").
Camp guards and caravans keep the camps branch's placement. Neither of those comes for the player.

**Unverified in game** (built, `sim_test` passes):
- `PlaceObjectAtMe` + `MoveTo` onto a map marker or a Location marker in an unloaded cell.
- `SetPosition` onto a trail point in an unloaded cell, and the ground height there.
- Whether Skyrim moves an unloaded actor along a travel package at all (the hop fallback assumes it may not).
- `PutCreatedPackage` with a vanilla package, and how often his AI swaps it out.
- `PutActorOnMountQuick` with an ownership-only link to the horse, and re-mounting by activation.
- Whether a rider dismounts because the vanilla package has "Ride horse if possible" off. If he does, a tiny package
  with that flag on is the fix.
- Mounted combat.
- Coming through a city gate door.
- Editor IDs aren't needed: forms are looked up by verified form ID.
- Where the player is bound: the plugin reads the targets of the player's displayed quest objectives (quest aliases to
  references to holds). How reliably those resolve, unloaded aliases and radiant quests included, is untested.

## Integration: Phantasm (Nexus 197470, branch mod-197470-compat, 2026-12-08)

**What it is.** Phantasm 1.3.0 by Severause (MIT, github.com/Severause/Phantasm) is an SKSE framework for SE 1.5.97,
AE 1.6.x and VR. It draws live 3D pictures of actors and items on the game's own D3D11 device: the real character in
their outfit, overlays, hair and SMP/CBPC physics, posed or following their live pose and idles, with expressions,
lighting presets and a floor. Another mod opens *views* in named slots and shows them as a Magelight UI image or draws
the texture itself (ImGui, an overlay, its own texture image), or asks for *stills* (Figure, Cutout, Portrait, item
shots) as RGBA pixels. It does nothing on its own: no ESP, nothing in the save, one DLL, one ini. API: one C header,
`RequestPluginAPI(kInterface1)` exported from `Phantasm.dll`, append-only with sized structs. Clients so far:
SeverActions (which ships its own copy) and its Showcase.

**In LoreRim.** Phantasm 1.3.0 is installed (`mods/Phantasm 1.3.0`; off in the OOT BRIDGE ULTRA profile). Tailor
4.0.9 ships only Phantasm's licence, not the DLL. Magelight UI and SKSE Menu Framework are there.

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

**The user decided (2026-12-09).** The menu is an HTML page (Magelight UI, see "The UI"). Portraits are taken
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
- *From every side* (2026-12-26): someone the player has seen is shot from 16 sides in one go (`-figure.png`, then
  `-t01.png` .. `-t15.png`, 22.5 degrees apart; Phantasm draws a row of one actor's stills from one loaded look), because
  Phantasm keeps no look of people it only took stills of, so nobody away from the player could be turned in the menu. The
  page asks for the other sides 250 ms after it shows him (`gbFigureRound` -> `gbFigureSides`) and turns and zooms the
  picture itself; the right stick reaches it as `gbTurnStill`. A world keeps the other sides of the 80 people pictured
  last. Not in combat. People pictured before this are taken again when the player is next near them.
- *Fitted by what is drawn*: the page scales a figure by the box he fills in the picture. Phantasm's `standingPx` is a
  nominal height, a fifth short for a tall man: heads were cut off. An empty picture (he was not drawn yet) is not kept,
  and dragons and other extra-large creatures get none, live or stored: the framing is for people.
- *No blood at all* (user, 2026-12-26): a hit leaves its blood as shapes of their own in his 3D (geometry decals under decal nodes).
  Phantasm leaves out what is hidden, so those are hidden while a view of him is open or a still is being taken, and shown again
  after (`Wiped`, phantasm.cpp). Someone hit again while his still is being taken gets it retaken. Pictures from before 0.1.8 that show
  blood, by their red, are not shown and are taken anew when he is near (`Spoiled`, portraits.cpp; save record version 4 `clean`).
- *No blood that is not there*: Phantasm paints the first lasting ability shader it finds on anyone the records flag as a
  ghost, which also protects ordinary people (Haming), without asking whether the ability is at work; Just Blood gives
  everyone one. While we have someone drawn, such abilities are no lasting effects (`phantasm.cpp`, `Quiet`).
- *Seen*: the player has seen someone once the sim says they met (`metPlayer` or an encounter) or he was in the
  player's line of sight within 25 m. A loaded person near but out of sight is still photographed, so the menu shows
  his own shape in black until the player sees him.
- *For the menu*: `portraits::ImageUrl(person, known)` gives a `data:` URL for an `<img>` in the menu page: his
  Phantasm portrait if seen (or `known`), that portrait blacked out if not, or nothing when Phantasm never pictured
  him. Grudgeborn draws no stand-in images of its own (the user, 2026-12-09). `portraits::Seen`, `portraits::HasPicture`.

**Live views in the menu** (`plugin/src/liveview.cpp`). Each figure slot on the page is a Magelight texture image of
Grudgeborn's own (`RegisterTextureImageEx`, named `grudgeborn.figure.<slot>`, kept for the session): a D3D11 texture on
the game's device at the slot's size in device pixels, shown by the page in an `<img>` that fills the slot (its URL
comes with `gbFigureState` "shown"). Views are opened `hostless`, so Phantasm hands over its offscreen's SRV, and an
engine menu (`GrudgebornLiveView`, Phantasm's blank `phantasm.swf` as its movie) draws it into the slot's texture from
its `PostDisplay` (the game thread, during the UI render), then `InvalidateImage`; Magelight composites the page in its
Present afterwards. Needs Magelight's GPU renderer (`IsGpuAccelerated`); without it the slots show stored stills.
- *The locked-character look, live*: someone the player hasn't seen is drawn as his own figure in black, still
  moving through his idles. Phantasm's live views come on one flat clear colour per lighting preset (no floor), so the
  shader reads the backdrop from the offscreen's top corners and paints every other pixel black (tolerance 0.008 on
  square roots, a 1.5-texel dilation to close pinholes), over the stage's colour. Silhouette views use the studio
  light, which follows the camera, so the figure stands clear of the dark backdrop. Checked offline on Windows' WARP
  device with a synthetic figure (a cloak nearly as dark as the backdrop stays solid); not seen in game.
- *API for the menu*: `liveview::OpenPerson(slot, person, w, h, {faceOn, floor, lighting, known})`,
  `SetStage(slot, w, h (device px), radius, "#rrggbb")`, `Close`, `Show(on)` when the menu opens or closes,
  `SetStatusSink` for "shown", "shown:silhouette", "waiting:busy", "ended:not-loaded"...; `phantasm::Orbit/Zoom` by
  slot for drags. Our zoom counts wheel notches, up = closer; Phantasm's `Zoom` wants a wheel's raw deltaY (100 to the
  notch, up = negative), so `phantasm::Zoom` converts. Until 0.1.6 it did not, and zooming moved 0.15 % a notch. A load ends every view (`Reset`).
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
  only his name).
- *People far away are live too* (2026-12-26, the user: "they should be proper renders", "when you meet an npc you can save
  their 3d render so you can just use that one when the npc is far away"; `plugin/src/standins.cpp`). Phantasm needs a body
  near the player and can't keep one between sessions, so what makes up someone's look is kept when he is met: the actor base
  of his face and body, and what he wore (`Learn`, at most once a minute per person, co-save `LOOK`). While the menu shows
  someone who has no 3D, a body made from that stands 1500 units under the player, AI off, and the view draws it. The page
  hears "coming" and asks again at once; his picture stands until then. At most 8 at a time.
  - *Gone again:* when the menu closes, on `kSaveGame` (never written into a save), and with a load. The rest of the mod
    doesn't know them (`standins::Is`), and the game is paused while they exist.
  - Someone the player has never stood before is shown too, as a shadow (user, 2026-12-28; before that most of a hierarchy was
    empty). `Simulation::figureBody` says what is known of him: a leader's actor base (`loreLeaderBase` in outfits.json,
    from `tools/resolve_leaders.py`), an officer's references (`loreRanks`), and for the invented his race, sex, outfit and
    kit. One of the game's own stands there in his own shape; for anyone else it is a citizen of his race and sex in that kit
    (hold guards: one of their own list), and then he is always a silhouette, however well he is known. Dragons are not drawn.
    An outfit whose people come from a leveled list (LVLN) has one picked out of it first (`camps::SpawnBaseFor`): the game
    cannot place the list itself, it makes an empty reference.
  - *The dead* (user, 2026-12-28) stand whole with their backs to the page, heads bowed, dimmed, "Defeated" in dark red
    (`kBowed`, `kBowedTurn` in liveview.cpp; the stance is ours, `tools/make_defeated_pose.py`). One whose look was never
    kept has someone like him there, who cannot be turned round. Looks are kept from the first fight on.
  - *Marks for life* show on faces: `facepaint.cpp` paints a cut, a lost eye or burns into a copy of the face's colour map
    while the view is open (Procedural Combat Scars draws in the game's own shader, which Phantasm does not use). In the
    world a new mark goes on the body he has within seconds (`scars::Tick`).
  - Both lineups (Hierarchy, Nemeses) go through everyone, four at a time (`stagePages`): a diamond for each person along the
    bottom, those on the stage between two posts, seven pages shown at once. "People you've met" uses the page of a person
    (`personPage`) with everyone's names beside it.
  - On his own page (and there) he is seen from the hips up (user, 2026-12-28, after Odyssey's mercenary page): Phantasm
    frames him head to knee, and `liveview` shows two thirds of that, from a little over his head as the probe measured it
    ("near:" in `SetStage`). `liveview::Zoom` widens to the whole picture before it moves Phantasm's camera. The stored
    picture does the same on the page (`scaleStills`, `kCloseUp`). The shader compiles in the game: `D3DCompile` it first.
- *Beaten people* (2026-12-28, user): what one says when pressed comes in a box of its own (`mercy.cpp` `ShowAnswer`), then the
  choices again. Any blow of the player's kills one who is down, spared or not, fists too, the same as "Finish it"; others'
  blows still do nothing. The kill waits until the menu is gone and the game runs, and `TickFalling` sees that the body
  falls (she had died at once and knelt on for seconds); the log says when it needed help.
- *The reputation gauge* (2026-12-28; the user had never seen a reputation message): the lines (`NoticeQueue`) wait out a fight and
  throw away what waited 45 s, and reputation moves in fights. A deed now carries a `RepShift` and goes to `gbRep` (hud.html) at
  once, small ones too: the change, the slider moving, his rank, and why. More while it is up is added to it. Half way up the side
  the notices are on. `repGauge` switches it off (Settings, Display; INI [UI] bReputation), whatever the lines are set to.
- *Races are read from their records* (2026-12-28, the user's Bosmer was "a Nord man"): by the race's form ID, then its
  editor ID, and only then its name (`people.cpp` `RaceOfRecord`). LoreRim names the elves and orcs Bosmer, Dunmer, Altmer,
  Orsimer, and translations have names of their own; by name alone they all counted as Nords. People already in a save are
  put right when their body is next seen (`bodyKnown`).
  - *Whose face:* his own actor's base while the game holds it, else the kept look, else `gameBaseOf`. A base whose traits come
    from a leveled list gives a face by chance, so it is never used by itself: a guard met before this (the Helgen guards of
    Alternate Perspective) keeps his picture until he is met again.
  - *Not covered:* what other mods put on an actor and not on his base (OBody's body shapes, scars) can differ.
- *Seen before shown* (0.1.6, user's report 2026-12-24): the page hears of a live view only once the plugin has seen the
  figure in Phantasm's picture; until then, or if it never comes ("not-drawn"), his stored picture stands. Phantasm loops
  whatever clip a body was playing when the game paused, so whoever is not at ease (weapon half away, attacking, walking,
  casting, a body frozen in an unloaded cell) gets the plain standing idle instead. A body that is not where the game says
  he is gets the face aim, since the whole-figure camera goes by his position. Someone with no body loaded is not asked
  for at all: Phantasm would hold an empty view for four seconds first.
- *People you've met* (0.1.6): they get a stored figure too (`Simulation::mindKey`, the figure alone, one every four seconds
  at most, never in a fight), so they can be seen when they are far away.
- *Asking again* (0.1.6): an "ended" view never comes back by itself, and most of Phantasm's reasons pass ("no-image"
  until its first in-game frame, "gpu-unavailable", "not-loaded"). The page used to keep the still until it was left,
  so a figure could stay flat for good. Now `gbFigureState` carries `why`, and while the page shows him it asks again
  after 1, 2 and 4 s, then every 8 s. "faulted", "collect-failed" and "image-register-failed" get three tries;
  "dead", "missing", "unrenderable" and "vr" none. The log names the reason once ("ui: figure ... is not drawn live").
  Saves from before keep their portraits and get a figure at the next capture (co-save `PORT` v2,
  v1 still read).

Unverified in game: the shot itself and the live view (Phantasm 1.3.0 on LoreRim), PNG writing under MO2's VFS (the folder is in My
Games, outside the VFS), the line-of-sight call. The PNG encoder was checked outside the game on a synthetic image.

## Vampire hunger (branch vampire-hunger, 2026-12-09)

The user asked: "vampires should also infect npcs if they feed on them, you should also add a behavior for that faction
where sometimes they patrol at night looking for people to feed on, they may even sneak into an npc's home using
invisibility." Then, for every faction behaviour: "the player should have opportunities to stumble on to these actions
by accident or by knowledge of what the faction does and where." So a hunt is never only a result off-screen and never
only something that happens because the player watches: it is planned ahead at a real place and time.

Files: `core/include/gb/vampire.h` (Blood, Feeding, HoldDread, Turning, VampireRules, VampireData, VampirePattern,
BloodView), `core/src/world_vampires.cpp`, `core/src/vampire_load.cpp`, tuning in `core/src/rules_vampires.h`, data in
`data/vampires.json`; the shared planned-event model `core/include/gb/planned.h` + `core/src/world_planned.cpp` (+
`core/src/rules_night.h`), byte-identical copies from branch faction-night-crimes (WIP 2730ea6), which owns them; the
shared join hook `core/include/gb/join.h`; plugin `plugin/src/planned.cpp` (generic) and `plugin/src/vampires.cpp`.

**Who.** The vampires are the members of the outfits vampires.json lists as `covens` (`vampires`, `volkihar`) plus
anyone turned (Blood::vampire). Prey (`World::preyable`): active, civilized, 16 or older, not a vampire or already
infected, not untouchable or shielded (a wipeable outfit's last seats), never a lore leader's name (locked or not: the
game's named people belong to the game's stories), never the Powers' people, outfits away from Skyrim, or the hunters
(Vigilants, Dawnguard). Followers only with INI `[Vampires] Followers=1`, and then only fed on, never killed or turned
off-screen.

**Thirst.** Each vampire's thirst (0..1) grows daily (vampires.json `thirstPerDay`: the covens 0.10, the Volkihar 0.05
with their blood-cattle; sadists and hotheads faster, the cold slower). Below 0.32 he lies low. Above, the chance to hunt
rises with thirst (x temper, x INI HuntRate, halved in a hold whose doors are barred, cut while his outfit makes a last
stand). Most hungry nights are met at home (vampires.json `lairFeed`: thralls, captives, cattle), except for the
starving (thirst > 0.9), who go out anyway.

**A hunt is a planned event** (gb/planned.h kind `night_hunt`): at midnight the vampire (sometimes a second of his
coven, on the road) plans the coming night: a place (`World::huntSpot`) and a window from dusk (21:00-23:00) to 04:00.
Places: the road outside a town (SpotKind Road: outdoors in that hold, outside towns), the streets outside a town's inn
(Inn: anywhere in that town), a named farmstead (Farm, with its Location: vampires.json `places.farms`), a named house
or a named victim's home (Home: the house's Location, or anywhere in his town), a camp (Field). Starving vampires go into
towns and houses; barred doors keep them out of houses (planning refuses Home there, and a live house scene is not
staged). Prey: now and then (12%) a named person in that hold (sorted pool, weighted: the drunk at the inn, the
unaffiliated), mostly an unnamed traveller, drunk, farmhand or sleeper chosen when the hunt is planned.
- **Live.** When the player is at the place inside the window (`World::plannedScene` -> Simulation::pollPlanned), the
  event goes live: the actors arrive with SpawnRequest role "planned" (dressed as vampires; invisible for a house), the
  scene's steps say what they do (`goto:spot, wait:dark, cast:InvisibilityVampiric, enter:home, find:sleeper,
  feed:sleeper, leave`; on the road `hunt:target, feed:target`, hostile when starving). The plugin watches them and
  reports (`plannedEnded`): interrupted (the player or guards; all actors dead; the player in a fight with them) ->
  Foiled, an Interrupted feeding, "You drove X off his prey at ..." and Deed::Rescue; completed -> the feeding happens
  (the game's own sleepers only wake weak; a sim person may be drained or infected); the player left -> the sim
  finishes it. Arriving part-way through, the scene starts with what is left of its time.
- **Missed.** When the window closes with the player elsewhere, or during a wait, sleep or fast travel (advanceTo over
  more than an hour sets `skipping_`; the event is marked `skipped`), the handler settles it with `World::hunt` and
  leaves evidence at the place: a Body (bled white, laid out by the plugin when the player arrives within two days), a
  Missing (an empty bed: given the blood), Fear (a house in mourning).
- **Knowable.** Upcoming hunts are plain data (`World::upcomingPlanned`, `Simulation::plannedEvents`) for
  interrogation leads and the menu; a frightened hold talks of a hunt under way nearby (the handler's hint: "Folk in X
  bar their doors early tonight; something pale was seen near Y after dark"); habits are learnable
  (`World::vampirePatterns`: "The Vampires hunt the outlying farms of the Rift, most often farmhands"; BloodView facts
  "feeds in the roads of Falkreath"); and every feeding folk notice reaches the chronicle, rumours and broadsheets.

**Outcomes** (`World::hunt`). Interrupted first (guard presence by hold, x place risk, x temper, x starving; caught
vampires are sometimes burned by the guards). Else Drained (6%, + up to 20% more when starving, + sadists, hotheads;
- the cold and loyal), Embraced (rare: only while the coven wants more, x INI TurningRate), Infected (18% x
TurningRate), else Quiet. A named victim keeps it: weak for two days, memories, story; infected he turns 72 hours later
unless cured (daily: temple in his hold, piety, hunters on the ground; the embraced are kept close and rarely cured);
the cure (`cureBlood`) is chronicled. Drained: chronicled, the death recorded (his patron Power may turn it away), his
kin may swear vengeance (Blood::hunting) and pay the hunters (job `hunt_vampire`). Unnamed victims are numbers: an
infected one turns in three days (the coven's `men` +1 under its cap) unless cured.

**Turning** (`World::personTurned`): Blood::vampire, sire, the coven via the shared `World::joinOutfit(p, to,
JoinCause::Turned, sire)` (rank resets to soldier, an old leader's seat empties, lastSeenHold moves to the coven's
ground, `World::onJoined` is told), story and memories kept, bonds and grudges untouched, Molag Bal as patron (favour
30), chronicled, his old outfit's relation with the coven drops, and his kin may swear to put him down. **For
npc-recruitment:** `gb/join.h` (JoinCause) and `World::joinOutfit` / `World::onJoined` are the shared recruitment hook;
that branch should append its causes to JoinCause and route its own joins through joinOutfit.

**The holds answer** (HoldDread, daily). Every feeding adds fear (a body most). Past 0.35: guards doubled, doors barred
for ten days. Past 0.55: the Vigilants or the Dawnguard are called for fifteen days, the Jarl's steward hires them
(`hunt_vampire`) and may offer the player the job. Hunters on the ground track the coven to a lair (killMembers on both
sides, a Battle line), which eases the fear. Fear fades by the day. Molag Bal's favour grows with every feeding.

**History.** In the six years before the player the sim settles hunts at once (nobody to watch) and logs only named
victims, so the chronicle stays mostly the world's other stories.

**Rates** (sim_test, 120 days, data 10): ~175 feedings Skyrim-wide (one in seven of a named person), ~65% quiet, ~13%
infected, ~19% drained, a few interrupted, embracings rare; the covens hold steady (18-26 vampires).

**Saves.** `vampires` block (blood by person id, the last 80 feedings, fear by hold, unnamed turnings; outfits by key),
`planned` block (events and evidence). Old saves load without either.

**INI** `[Vampires]`: Enabled, NightHunts (planned hunts play live; 0 = always settled off-screen), HomeIntrusion,
TurningRate, HuntRate, Followers.

**In game** (plugin). `planned.cpp` builds the PlanContext every 2 s (hold, town, outdoors, night, the player's Location
chain matched by form against vampires.json `places.locationForms`: Locations keep no editor IDs at runtime), lays out
evidence, plays a live event and watches its actors (all dead -> interrupted; a fight with the player -> interrupted by
him; far away -> left; the scene's minutes up -> completed). `vampires.cpp`: a vampire actor switches to the vampire twin
of his race (vampires.json `vampireRaces`, skipped if he already has the Vampire keyword) and joins VampireFaction and
his coven's faction; a house feeder casts InvisibilityVampiric on himself, finds the nearest sleeper in the cell (not the
player, a follower or a child), is set beside the bed, plays IdleVampireBedLeft/Right on him, casts VampireDrain02, and
a non-unique sleeper may catch DiseaseSanguinareVampiris; a body is a TreasCorpseCommoner of the victim's race and sex
(or the victim's own base) killed where it lies; turned men the sim knows are dressed once a session when loaded.
Every form (races, factions, spells, idles, keywords, corpse bases, Locations) was checked against Skyrim.esm and
Dawnguard.esm with tools/list_records.py and tools/list_factions.py.

**Only the game can verify:** SwitchRace on a placed or loaded NPC (face/headparts after the switch); the invisibility
cast on a freshly placed actor; the bed-feeding idle actually pairing with a sleeper set beside the bed by MoveTo (the
action layer should walk him there instead); VampireDrain02 cast instantly on a sleeper; AddSpell of the disease on a
sleeper; KillImmediate on a fresh TreasCorpse placement; the Location chain matching for farms and houses (interior
Locations listed separately in case they don't parent to the farm); interrupt detection (combat target = player) and
"by the player" when guards do it; the 30-minute scene length in game time.

## Night crimes, and planned events (branch faction-night-crimes, 2026-12-09)

Seven outfits do their work after dark: the necromancers, the warlocks, the Falmer, Namira's cannibals, the Thieves
Guild, the Dark Brotherhood and the Thalmor's Justiciars (inspired by RDR2's enRAGE; none of its code or files). Each
behaviour is a **planned event**: a real place, a time window and the people taking part, planned days ahead. If the
player is there inside the window (or arrives part-way), it plays out live with real actors. If he is elsewhere, or
waiting, sleeping or travelling, the sim resolves it when the window passes and leaves evidence he can find. Events are
plain data, so they can be known (patterns in the menu, rumours, informants' leads) before they happen.

- **The shared model** (`core/include/gb/planned.h`, `core/src/world_planned.cpp`, `core/src/rules_planned.h`). The
  one model for every behaviour branch (the coordinator's decision, 2026-12-09). The vampires' night hunts
  (vampire-hunger, merged into this branch) and the night crimes run on it, and interrogation leads are to read it.
  - It stands alone in commit 31a9376 (branch planned-model, off main 5e50c46): the model, World's planned block, the
    "planned" save block, the seam, a sim_test section with a test kind. Other branches merge that commit.
  - faction-night-crimes owns the header. Other branches only append, marked with their branch name: new fields at
    the end of a struct, new enumerators just before Count.
  - Nothing in it is a behaviour's: the shared result bits are Killed, Taken, Stolen, Caught and Hurt, and a
    behaviour's own bits live in its header (the night crimes' in gb/nightcrimes.h, same values as before; new ones
    from bit 16). EvidenceKind and SpotKind are one vocabulary for every kind.
  - A `PlannedEvent` has a `Spot` (road, home, shop, inn, farm, Hall of the Dead, battlefield, town, keep: its Location
    editor ID and form), a window, the outfit, named actors plus unnamed men, a target (named, or described: "a
    pilgrim on the road"), a state (Planned / Live / Done / Foiled / Void), result bits and an outcome line.
  - Each kind registers a `PlannedHandler` with `resolve` (live report or nullptr when missed), `scene`, `still` (the
    target alive and free, the outfit still here), `stageable` and `hint`.
  - `plannedHourly` settles events whose window passed. Live ones get a grace of 3 hours if the game never reports.
    `advanceTo` marks hours run in a wait, sleep or journey as skipped.
  - `plannedScene(PlanContext)` turns an event live when the player is at its place inside its window: Road and Field
    mean outdoors in that hold outside towns; Home without a Location means anywhere in that town. Otherwise it gives a
    word in town that something is afoot nearby, at most one every 6 hours.
    - `plannedEnded(report)` settles a live event.
    - A report of `staged = false` (the game could place no one) puts it back to waiting, and it is resolved off-screen.
    - Nothing starts in dialogue or combat, or at a Location a running quest owns (`busyQuest`: DA11 at the Markarth
      Hall of the Dead and the Silver-Blood Inn, MG03 at Fellglow Keep, MS09 at Northwatch Keep).
  - `leaveEvidence` / `evidenceAt`: what an event leaves (a body, an empty bed, an open grave, a forced lock, a thieves'
    mark, a Falmer tunnel, scorched ground, a trail step, doubled guards, fear). It is kept for days and found once.
  - `upcomingPlanned`, `foilPlanned` and `callOffPlanned` are for the interrogation-leads branch to offer events as
    journal leads, stop them in time, or have their outfit call them off.
  - Saved under "planned". A live event is saved as waiting.
- **The behaviours** (`core/src/world_nightcrimes.cpp`, data `data/nightcrimes.json`, tuning
  `core/src/rules_night.h`).
  - **Rates.** Each behaviour has a chance a day (0.05 to 0.22), a window (grave robbing 23:00 to 4:00, burglary
    1:00 to 4:00...), a lead of days, crew sizes and at most two waiting at once. The odds are weighed by the hold's
    night watch (`guard`), half for roads and farms, and by a town's alarm.
  - **Their own random stream.** The night crimes draw from their own stream (saved), and so does everything they set off
    (a death, its kin's grief, a commission): the world's own draws stay as they were, so a night crime changes what it
    touches and no more.
  - **Grave robbing** (necromancers). They dig at a Hall of the Dead with fresh dead (12 days), preferring a body the
    player killed, or on a battlefield of the last five days. A grave is robbed only once.
    - A dead man the player killed rises as a **thrall** half the time (others 6%): alive again among the
      necromancers, keeping his name, grudge, hate and nemesis status, with "the Risen" as his epithet if he had none
      and a line in his story.
    - The player hears it as a Nemesis entry ("whom you killed, has risen from the grave... remembers you"). An
      outfit's leader is never raised. The game shows thralls with the reanimate shader.
  - **Abduction** (warlocks). A traveller, or one of a vampire coven's lesser blood, is taken off a road in their holds
    to **Fellglow Keep**, at most six held at a time.
    - After 4 to 14 days a captive's fate is settled: changed by the experiments (45%), dead (25%), or still held and
      rolled again later.
    - The player finds them there alive or changed (the changed fight), or as bodies. Clearing the keep frees the held.
  - **Atronachs** (warlocks). A conjurer sets an atronach on travellers: a death or wounds, scorched ground, sometimes
    a named victim from the hold.
  - **Falmer raids.** Night raids (0:00 to 4:00) on 14 outlying farms near their hives:
    - Eastmarch: Kagrenzel, Darkwater Pass.
    - The Rift: Tolvald's Cave.
    - Pale and Winterhold: Gloomreach, Sightless Pit.
    - The Reach: Liar's Retreat, Duskglow Crevice.

    One or two farm folk (never children) are dragged into the hive as the player-defeat code's hive captives, freed
    when the hive is cleared, dead after the usual days. A tunnel, torn livestock and empty beds are left behind; the
    hold's guard may lose a man. The old abstract Falmer raid on towns (world_sim.cpp) stays, so these farm raids are
    rarer (0.08 a day).
  - **Namira's cannibals** (Markarth). A beggar, drunk or skooma fiend is lured from the Silver-Blood Inn with a
    stranger's offer of a meal.
    - They leave a three-step **trail**: the inn, the Hall of the Dead's uneasy priest, and gnawed bones at
      Reachcliff Cave.
    - The lured are alive at Reachcliff for one to three days.
  - **Thieves Guild.**
    - A rich house (16 named homes in Whiterun, Solitude, Windhelm and Markarth; none in Riften, none a player home or
      a quest house) is **marked** days ahead with a shadowmark.
    - It is then broken into: the owner family loses coin (the Battle-Borns, Gray-Manes, Shatter-Shields and
      Cruel-Seas), the Guild keeps 60% after the Riften fence's cut, and a ransacked room is left.
    - A burglar may be caught and jailed.
    - **Protection**: eight shops pay 40 to 160 septims, or are smashed.
  - **Dark Brotherhood.**
    - **The Black Sacrament.** A stressed man with a rival performs it (a commission in `world_jobs.cpp`; its
      "contract" job already comes from ordinary people). Every Brotherhood contract on a person becomes a night's
      work: a knife at his home at night, or poison at a feast for officers and the married. The job waits on the night.
    - Missed, the contract is resolved by its usual odds; played live, the scene decides it (`resolveContract`'s
      forced outcome). A body is left, or a poisoned cup.
    - The game's own Brotherhood quest NPCs are lore people the sim never touches.
  - **Thalmor Justiciars.**
    - They take a Talos worshipper from his bed (1:00 to 4:00) to **Northwatch Keep**. Justiciar warrants
      (`talos_purge`) become such nights too.
    - **Paid informants**: a greedy or cowardly townsman, or an Altmer, is bought now and then (at most four). An
      informant names his neighbours, sometimes falsely (30%, more if greedy).
    - A prisoner dies under questioning (20%), comes back broken (45%; 40% of those give up Talos), or is let go.
    - A falsely accused man coming home may expose his informant: a feud, and a rival for life.
  - **The towns answer.** Killings, abductions, robbed graves and burglaries raise a town's (or a hold's) fear.
    - Past 0.3 the guards stand doubled at the doors for a week (evidence, and worse odds for the next crime).
    - Fear fades by 0.02 a day.
- **Hard limits.**
  - Lore leaders, a wipeable outfit's last seats, the Powers' people, outfit leaders, the player's living nemeses, the
    captive and the jailed are never prey (`World::nightPrey`).
  - Children are never harmed: no one under 16; unnamed victims are adults.
  - Nothing happens in the years before the player. Nothing is staged where a quest is running.
  - INI `[NightCrimes]` switches each behaviour, thralls, informants, live play and the overall rate.
- **Knowable.**
  - `nightPatterns()`: who does what, between which hours, where lately and how often, for the menu and rumours.
  - `nightView(person)`: raised by whom, held where, informant for the Thalmor.
  - Rumours carry Justiciar arrests ("took him from his bed"), Falmer raids ("folk taken in the night") and the deaths.
  - Upcoming events are open to the interrogation-leads branch.
- **The game.** One pipeline for every planned event, `plugin/src/planned.cpp` (from vampire-hunger): every couple of
  seconds it builds the `PlanContext`, lays out what missed events left (`evidenceAt`: bodies with role "body", the
  rest told), polls `pollPlanned`, watches a live scene (all its men down: interrupted; the player walking off: left
  to the sim; its minutes up: completed) and reports. `plugin/src/nightcrimes.cpp` adds the night crimes' part:
  - `Extend`: the player's Location chain mapped to the editor IDs in nightcrimes.json by form, and the busy quests.
  - `SceneStarted`, for a night-crime kind:
    - The named men have already come through `spawnNear` (role "planned", placed by the seam).
    - The unnamed come from nightcrimes.json `spawnBases` (Guild thieves, enforcers, Brotherhood assassins, warlock
      conjurers), else forms.json.
    - A target the game doesn't have gets a commoner stand-in.
    - Conjurers cast a conjure-atronach spell, and assassins and burglars cast vampiric invisibility.
    - The unnamed men join the scene's actors, so planned.cpp watches them with the named.
  - `SceneEnded`, before the sim hears: a completed assassination or ambush kills its target, a dead target is
    reported, and what nightcrimes.cpp placed is taken away.
  - Thralls get the ReanimateFXShader (`OnSpawned`). The taken are placed at their keep on the player's visit, and the
    changed attack.
- **Waiting on other branches.**
  - **action-layer**: the steps of each scene (sneak, pick the lock, knock out and carry the target, dig, mark the
    door) are in nightcrimes.json "steps" for its toolkit. The night crimes need no records of their own yet (every
    form they use is vanilla; the steps will use the action layer's GB_Act* packages), so there is no spec file in
    data/plugin. That branch also has its own planned-event model (`gb/plan.h`, `world_plans.cpp`, events made of
    steps); it and gb/planned.h are to become one when the branches meet.
  - **vampire-hunger**: merged. Its night hunts were already on gb/planned.h; the seam keeps its
    `pollPlanned(ctx)` (the seam places the named actors) and the plugin its planned.cpp.
  - **interrogation-leads**: wraps `upcomingPlanned` / `foilPlanned` / `callOffPlanned`.
- **Checked in the masters** (`tools/check_nightcrimes.py`): 62 places (Locations, their holds, each farm's hive) and
  19 game forms.
  - Factions: NecromancerFaction, WarlockFaction, FalmerFaction, DA11CannibalFaction, ThievesGuildFaction,
    DarkBrotherhoodFaction, ThalmorFaction, FavorJobsBeggarsFaction.
  - Spells: Conjure Flame/Frost/Storm Atronach, InvisibilityVampiric.
  - The ReanimateFXShader, leveled actors and corpse bases.
  - Quests: DA11, MG03, MS09.
- **Only the game can show** that scenes place well (actors, stand-ins, atronachs), that bodies lie where they should,
  the shader on thralls, captives at the keeps, and the busy-quest checks. Shadowmarks are texture decals in the
  masters, not placeable objects: the mark is text until the action layer can paint one.

## Faction politics on planned events (branch faction-politics, 2026-12-09)

Files: `core/include/gb/politics.h`, `core/src/politics_load.cpp`, `core/src/rules_politics.h`,
`core/src/world_politics.cpp`, `data/politics.json`, `plugin/src/politics.cpp` (staging) and `plugin/src/planned.cpp`
(the pipeline), `tests/sim_test_politics.cpp`, INI `[Politics]`. Built on the shared planned-event model
(`gb/planned.h`, `world_planned.cpp`, merged from `planned-model`).

### On the shared model

Every behaviour is a `PlannedEvent` whose `kind` is the behaviour's data key ("speech", "courier_ambush"...); politics
registers one `PlannedHandler` per key: `still` (false: it falls through before its window, Void: the lead died, the
prisoner was freed), `stageable` (INI Live), `scene` (fills the `PlannedScene`) and `resolve` (missed: the sim decides;
with a `PlannedReport`: how it went in front of the player). An event ends Done (it happened) or Foiled (stopped),
with `outcome` (the chronicle sentence) and its evidence lines left with `leaveEvidence` for `evidenceDays`.

- **Fields appended for politics** (`// faction-politics`, at the end of the shared structs; saved in the "politics"
  block by event id, after the "planned" block loads): `PlannedEvent` victims, who, subject, detail, rumour, value,
  won, announced, knownToPlayer, playerJoined; `PlannedScene` direction and lines; `PlannedReport` doers, victims,
  victimsDown, captives, captivesDown, playerJoined (its `actorsKilled` counts the doers down). `SpawnRequest` gained
  baseForm, scene, side and sceneRole. The lead is `actors.front()`.
- **Places**: politics.json's places are `Spot`s. Squares, gates and shrines are `Town` (same town); inns `Inn`,
  businesses `Shop`, strongholds and Castle Dour `Keep`, farms and the caravans' stables `Farm` (all matched by their
  Location editor ID), roads `Road`.
- **The cast**: `World::politicsCast(id)` gives a live event's people (`PoliticsCast`: named sim people and men without
  names, each with a role and a side: 0 doers, 1 those it falls on, 2 the law, 3 captives). The native sim's
  `pollPlanned` spawns that cast instead of the generic named actors when the event is a politics one (`baseForm` from
  politics.json `spawnAs`, by role or "outfit:<key>").
- **Knowable**: `plannedRumour(hold)` (an innkeeper's word of something within 48 hours there; the seam's `rumour()`
  offers it before the news, and a bard's verse after), `politicsPatterns()` (what folk know of each outfit's habits,
  for the menu), `windowText`, announced events (executions, challenges, songs), and the shared model's
  `upcomingPlanned` / `foilPlanned` / `callOffPlanned` / `evidenceAt` for leads and the menu.
- Politics state of its own in the "politics" block: shrines, ballads, prisoners, bought people, spoiled businesses,
  burned farms, releases, alerts, its dice.
- Dice: politics plans with its own `polRng_`, so it never shifts the other systems' draws, and an event missed
  off-screen is decided by its own draw (world seed and event id), whatever else ended that hour.
- Hard limits: `World::canHarm` (alive, never `untouchable` (lore leaders, the game's named quest NPCs), never
  `shieldedFromSim`, never under 16). Nothing is planned during genesis.

### The behaviours (data/politics.json; tuning in rules_politics.h)

Each has outfits, holds, a habit (`everyDays`, scaled by INI `Rate`), hours, days of notice, how many officers,
soldiers and men without names, the staging `direction`, texts with {lead} {place} {town} {who} {n}..., evidence for
done and stopped, lines said live, a rumour and a pattern. At most 3 pending per outfit, one of each kind.

- **Stormcloaks.** *Speech* in a town square (more in wartime): recruits on the spot: men without names join
  (`Outfit::men`), and `PoliticsHooks::recruit` lets `npc-recruitment` add named recruits (its rules, not ours); in an
  Imperial hold the watch may jail the speaker. *Courier ambush* (wartime only) on a road of a Legion hold: the Legion
  loses supplies and puts the hold on alert (closer watch for 5 days); stopped, an ambusher may be taken alive (a
  prisoner for the wagon) or killed. *Talos shrine* rebuilt at night in a town (`shrineTowns`): stands until the
  Thalmor or the Legion find it (3% a day); eases the Talos faithful of the hold; the builder is jailed if caught.
- **The Legion.** *Prisoner wagon* to Castle Dour along an Imperial road, carrying named Stormcloak prisoners first:
  at Castle Dour each may be sent to the block; Stormcloaks may free them on the road. *Tax collection* in a town
  square with legionaries: coin to the Legion, or Stormcloaks rob the chest on the road. *Execution*: announced, at
  Castle Dour (Solitude), after a captured raid; the prisoner dies on the block or walks free after a rescue; a lore
  leader is never executed (kept in the cells). Wartime checkpoints and roadblocks belong to the `war-checkpoints`
  branch, not this one.
- **The Black-Briars.** *Bribe*: a steward or guard of a Rift hold bought (honest or loyal men mostly refuse); bought
  guards look away from Black-Briar work afterwards. *Sabotage*: a rival business spoiled Honningbrew-style
  (`businesses`: Honningbrew Meadery, the Shatter-Shield offices): out of trade for a while and the rival loses coin;
  a caught agent is jailed until Maven buys him out. *Farm burning*: their
  mercenaries burn a rival farm at night (`farms`: Sarethi, Merryfair, Snow-Shod; Goldenglow left to the Thieves Guild
  quest).
- **Battle-Born and Gray-Mane.** *Brawl* at the Bannered Mare (the loser is shaken and remembers it, both may spend a
  night in the cells, the clans' relation worsens), *insults* in the market (the two become rivals), a rival *pushed
  off his stall* (coin from one clan to the other).
- **Orc strongholds** (Largashbur, Dushnikh Yal, Mor Khazgur, Narzulbur). *Chief challenge*: an ambitious officer
  challenges the chief to the death; the winner leads (a NewLeader entry). A lore chief (Yamarz and the others locked
  by `lockLoreLeaders`) never falls off-screen and is never put in a live duel: the challenger dies instead. *Outcast*
  taken in: a clanless or retired orc joins (`PoliticsHooks::joined`) or a nameless one swells the men. *Poachers*
  driven off their hunting grounds.
- **The Bards College.** *Song*: a bard makes a song about the player's great deeds (wiping out an outfit, killing a
  chief or captain), a feared nemesis, or a death on the block, first sung at an inn of that hold; it spreads to more
  holds by the day; `songVerse(hold)` is what the inns sing (rumour fallback). A song about the player adds renown and
  calls `PoliticsHooks::songOfPlayer` for `player-story`.
- **Khajiit caravans.** *Skooma* handed on behind the stables (coin, and now and then a townsman with a skooma habit;
  caught: coin lost, the dealer may be jailed, the hold guard's mood sours), *refused at a city gate* (the guard and the
  caravans fall out a little more), *raided by bandits* on the road (coin lost, half of it to the bandits, a Khajiit
  may die; beaten off, a bandit may die).

Chronicle kinds (appended after the jobs kinds; saved as numbers): Unrest, Ambush, Execution, Sabotage, Brawl,
Challenge, Song. The news tells them as rumours (notability 0.4-0.8), the broadsheet puts executions, ambushes,
sabotage and challenges on the front page and brawls, unrest and songs in its gossip.

### In game (plugin/src/planned.cpp, plugin/src/politics.cpp)

`planned.cpp` is the shared model's pipeline with faction-night-crimes' interface (`Install`, `Reset`,
`Tick(PlayerState)`, `NoteSpawn`, `LiveActor`): every 2 s it builds a `PlanContext` (hold, town, outdoors, night,
dialogue/combat, and `politics::Extend` adds the politics places in the player's Location chain as editor IDs, mapped
from their forms in politics.json), shows evidence found there, and polls `pollPlanned`. A politics scene (its
`direction` set) is handed to `politics.cpp`; others get a generic watch. When faction-night-crimes' planned.cpp
becomes the one pipeline, it calls `politics::Extend`, `NoteSpawn`, `SceneStarted` and `Watch` the way it calls its
own night-crimes hooks.

Staging by direction: ambush, raid, burn, driveoff, duel and brawl set side 0 on side 1 (StartCombat both ways; a
brawler under 25% health is taken out of the fight); an execution kills the condemned (`KillImmediate`) after 25 s
unless the player has stepped in; the rest (speech, collect, escort, meet, sabotage, argue, shove, gate, perform,
handoff, refuse, shrine) play as their lines shown every 8 s. The player striking side 0 is `byPlayer`, striking side 1
or 3 `playerJoined`. A fight ends when a side is down or after 4 minutes, talk after 90 s, and walking 7000 units away
hands it back to the sim (`playerLeft`). Leftover actors are removed once the player is far away. The seam also returns
the civil war's end (`CWFinale` stage 500) as a quest gate so wartime behaviours stop.

INI `[Politics]`: Enabled, Live (0: everything is settled off-screen), Rate, and one `b<Key>` per behaviour (bSpeech,
bCourierAmbush, bShrine, bPrisonerWagon, bTaxCollection, bExecution, bBribe, bSabotage, bFarmBurning, bBrawl, bInsult,
bStall, bChiefChallenge, bOutcast, bPoachers, bSong, bSkooma, bGateRefused, bCaravanRaid).

Every Location editor ID, form and spawn base in politics.json was checked against the masters with
`tools/list_locations.py` / `tools/list_records.py` (2026-12-09).

### Not yet seen in game, and what waits on other branches

- Only the game can tell: whether `CWFinale` 500 is the stage the war's end reaches; how the `spawnAs` bases look
  (WERoadCourierImperial, WEDL11Headsman, CWPrisonerSonsA, WEBountyCollectorMaleNord...) and whether placed actors
  stand where a scene should be (ahead of the player, not in a square's middle); whether StartCombat on freshly placed
  actors sticks; whether brawls stay non-lethal; KillImmediate as an execution (no block, no animation); Location
  matching inside inns and strongholds; the town names `PlaceOf` gives against politics.json's towns; notifications
  as the only voice (no dialogue or idles yet).
- `action-layer`: the scenes use the plugin's own spawning and StartCombat for now. Once the toolkit lands, the
  directions map onto it: walk to the square and speak (speech, perform), escort along the road (wagon), set fires
  (burn), plant/take items (sabotage, skooma, bribe), knock out and carry (ambush captives), idles and kill moves
  (execution), and a GB package per role through a `data/plugin/politics.json` spec.
- The pipeline: `plugin/src/planned.cpp` here and faction-night-crimes' are the same interface; when the branches meet,
  keep one and have it call the `politics::` hooks (state.h).

## Raids between factions (branch faction-raids, 2026-12-09)

The user's request: "certain factions will plan raids on other factions. you can find out about these and intervene to
gain favor with the faction getting raided or lose faction with thats doing the raiding." (Player membership and ranks,
the request's second half, is branch `player-membership`.) The rules are in `core/src/world_raids.cpp`, the tuning in
`core/src/rules_raids.h`, the data in `data/raids.json`, and the game side in `plugin/src/raids.cpp`.

- **A raid is a planned event** of kind `"raid"` on the shared model (`gb/planned.h`, `world_planned.cpp`, merged from
  branch `planned-model`). The event holds the place (a `Spot` with the Location editor ID and form), the window, the
  named raiders, the nameless men, a verb ("burn the Black-Briar Meadery") and the outcome. The raid-only state lives in
  `World::raids_` and is saved under `"raids"`: the target outfit, what is hit, the motive, allies, what the player knows
  and what he did. Its handler says `stageable: false`, so the generic poll never stages a raid: `raidStage` places both
  sides, and `raidEnded` settles it through `plannedEnded`. Raids roll on their own `Rng`, so the rest of the world's
  draws stay as they were. No fields were added to the shared structs.
- **What gets hit:** an outfit's camp; its supply stores (a raids.json store, else the camp where it keeps supplies,
  which then burn as camps-hideouts' supplies do); a caravan on the road; its leader in his hall (a lore leader is wounded
  at worst, never killed off-screen); or a home, mine, farm or temple from raids.json. raids.json has 18 places, each
  checked against the masters with `tools/list_records.py` LCTN: Left Hand, Karthwasten, Kolskeggr, Dushnikh and Mor
  Khazgur mines, Salvius and Battle-Born farms, the Battle-Born, Gray-Mane, Shatter-Shield and Cruel-Sea houses, the
  Black-Briar Meadery and Lodge, the Shatter-Shield offices, the Hall of the Vigilant, Raven Rock Mine, the Skaal Village
  and Thirsk Mead Hall.
- **Why, and how often (daily, gradual):**
  - **War.** Each side of a running war has a 12% chance a day to plan a raid on camps, stores, caravans and leaders.
    Now and then it asks an ally that dislikes the enemy to strike instead (motive Ally).
  - **Revenge.** Outfits sharing ground with a relation of -50 or worse and a grievance of 20 or more: 1.5% a day.
  - **Lore preying.** 19 raids.json pairs at about 2% a day, by weight:
    - the Forsworn on the Reach's mines and farms;
    - the Orc strongholds on each other;
    - Battle-Born and Gray-Mane on each other, and likewise Shatter-Shield and Cruel-Sea;
    - the vampires on the Vigilants, and the Vigilants and Dawnguard on the vampires;
    - the Silver Hand on Hircine's;
    - Reavers and the Blackblood on Raven Rock, the Skaal and Thirsk.
  - **The law's purges** of outlaw camps (camps-hideouts' lawful raids) are now raids. They are planned, can be warned
    of, fought or missed (INI `bLawfulRaids`; switched off, camps-hideouts' own path runs).
  - **Jobs.** A `raid_fort`/`raid_*` job on a camp becomes a raid by the worker: the jobs system still applies the job's
    effect, and a beaten-off or foiled raid fails the job.
  - **Caravans.** A rival waiting on a caravan's road (camps-hideouts' ambusher) becomes a raid when there is time to set it.
  - At most 8 are planned at once. An outfit rests 6 days after a raid, and a place 4 days. The lead time is 30 to 96
    hours, and the window 4 to 7 hours at the hour such men strike (outlaws by night, armies and orders at dawn,
    families of an evening). The crew is a lead (the highest-ranking man), up to 3 named men and a quarter of the men
    (2 to 10). An ally may send 2 to 5 more.
- **Never:**
  - The sides of a story war never raid each other: only the quests do that, and jobs, as before.
  - Broods and hordes keep their own raids (`World::raids()`).
  - Neither the Powers nor `never` outfits raid: the College, the Bards, the caravans, the Blades and the Alik'r.
  - A camp sealed by a quest (`gateQuest`) is never a target, not even for a job.
  - At a quest's place (raids.json `quest: true`) only the nameless fall and nobody is jailed.
  - An untouchable or `shieldedFromSim` man never dies off-screen.
- **Finding out** (`RaidSource`):
  - **The target learns** (18% a day; doubled with spies) and makes ready: 1.6 times the guards, and up to two allies.
    If the player has its favour (standing 10, or a lawful outfit with little heat, or he is a member), it asks him for
    help: `raidOffer`, a message box.
  - **A debtor.** A raider who owes the player 15 favour sends word, which spends the favour.
  - **Signs** (`raidSign`, rolled per game hour):
    - a frightened target barring its doors when the player is there;
    - scouts at the place in the last day;
    - plans overheard in the raiders' towns or camps;
    - rumours in the target's hold;
    - a courier on the raiders' roads, whose orders are found on his body (`raidCourierKilled`).
  - **Interrogation leads** call `learnRaid(id, RaidSource::Lead)` from branch `interrogation-leads`. The menu reads
    `Simulation::raids(knownOnly)`, which gives views with `canWarn` and `canJoin`.
- **Intervening** (`RaidAct`, `raidStage`, `raidEnded`, deaths, sabotage):
  - **Warn the target** (the plugin asks when the player talks to a member of the target): +10 favour. The target makes
    ready, and 35% of the time the raiders call it off.
  - **Fight beside the defenders.** The raid plays live when the player is at the place in the window: named raiders 30
    to 50 m out, the nameless behind them, and the place's own people with any extra defenders in front. Beating them
    off: +22 favour with the target, a loss of 18 with the raiders, and a grudge.
  - **Ambush them on the march.** When the player knows, he can meet them on the road in the target's hold up to 10
    hours before the window. Killing their lead or half of them foils it: +16 favour, a loss of 18.
  - **Kill their lead beforehand** (by the player's hand) and it is foiled: +18 favour if he knew. Killed by anyone
    else, the next man takes it on.
  - **Burn their supplies** (camps-hideouts) after it was planned and it falls through: +10 favour if he knew. A rival's
    raid on their stores doesn't count as his.
  - **Join the raid.** This needs standing 5 with the raiders and their heat below 25, or membership. A success earns
    +18 with the raiders and a loss of 22 with the target.
  - **Turn down a call for help** (a loss of 2), or accept it and never come while they fall (a loss of 6).
- **Standing** is the favour ledger, not a new score:
  - A gain is `owe(outfit, player, Service, x)`.
  - A loss spends what the outfit owed the player first. The rest becomes heat (twice the remainder), and the perks read
    standing less half the heat.
  - Foiled raiders' leads hold a grudge, and a hot-headed or proud chief whose outfit has 30 heat may set `HuntPlayer`
    (30%).
  - The **membership hook** (`RaidHooks::member`, player-membership) doubles a loss on the side the player belongs to.
    The **alliances hook** (`RaidHooks::allies`, faction-alliances) names who stands with an outfit: allies send men
    along and stand with a prepared target. Unset, outfits at relation 50 or more count as allies.
- **Missed, the sim settles it.** The raiders' strength (named men, men, allies' men, supplies, burned supplies) is
  weighed against the defence. On the defence side, a place's guards count as named men, a camp holds a share of its
  outfit's men, and it counts made ready, allies, supplies and their own ground (x1.5). In an 80-day sim_test run about
  half the raids succeed.
  - A success takes loot (or the camp's treasury share, or the caravan's cargo), kills a few, and burns supplies or
    stores. A Purge drives the outlaws out (`campCleared`). In a war over ground, a raid may take the camp (35%). A home
    raid beats someone, and a leader raid may kill him (25%) or wound him.
  - A failure costs the raiders men, and a lawful target may jail the lead.
  - Either way the raid leaves evidence on the shared model (scorch, the dead, broken doors) for 4 days, and a
    chronicle entry for rumours and the broadsheet. Relations worsen, a war heats up (+10), and bad enough blood may
    start one (15%).
- **The game side** (`plugin/src/raids.cpp`):
  - It polls every 4 ticks. It places raiders and defenders through `SpawnRequest` roles `raid:raider`,
    `raid:defender` and `raid:courier`, sets the factions fighting, and makes the raiders teammates if the player
    joined.
  - It watches deaths and reports how it went: a time limit, or the player leaving.
  - It shows signs, news and the call for help, and asks warn or join when the player talks to someone of the target or
    the raiders.
- **INI** `[Raids]`: `bEnabled`, `bLive`, `fRate`, `bSigns`, `bAskHelp`, `bLawfulRaids`.
- **Not yet seen in game** (built and tested in sim_test only):
  - staging at the right Location (matched by the Location form and its parents);
  - spawn placement and the factions fighting;
  - the teammate flag when joining;
  - the message boxes and asking on dialogue;
  - the courier on the road, and cleaning up leftovers.
- **Waiting on other branches:**
  - the planned model's plugin side (`pollPlanned`, `evidenceAt`) to show the evidence raids leave;
  - membership and alliances to set the hooks;
  - interrogation leads to call `learnRaid`;
  - the menu to list raids;
  - the action layer for finer steps (sneak in, set fires).

## Hunts and beasts on planned events (branch faction-hunts, 2026-12-09)

Hircine's hunters and the Frostmoon pack, the Silver Hand, the Companions and the Forsworn's hagravens act on a
schedule the player can learn and catch them at. Rules in `core/src/world_hunts.cpp`, tuning in
`core/src/rules_hunts.h`, the table in `data/hunts.json` (our own design over checked game forms), the game side in
`plugin/src/hunts.cpp`. INI `[Hunts]`: one switch per behaviour plus `Rate`.

### On the shared planned events (`gb/planned.h`, branch planned-model 31a9376)

- **Eight kinds, one handler each.** `World::registerHunts` adds a `PlannedHandler` per kind (`great_hunt`,
  `hunt_omen`, `silver_hand_hunt`, `silver_hand_raid`, `companions_contract`, `circle_hunt`, `briar_rite`,
  `forsworn_raid`) through `huntHandler`. The PlannedReport is read as a `HuntEnd`, the kind's resolver runs, and an
  event left unsettled is Done, or Foiled if it was stopped live. `still` voids an event whose people are all dead or
  gone. `stageable` is the kind's INI switch, so a switched-off kind never plays live. `scene` dresses the live scene.
- **Appended to the shared structs** (marked `// faction-hunts`, the header's append-only rule):
  - PlannedEvent: `targets`, `targetsPlayer`, `pattern`, `signs`, `tag` (the outcome as a key; `outcome` is the
    readable line) and `link` (an omen's hunt, a rite's dead man). They are saved with the event, and a Companions
    outing uses the shared `contract`.
  - SpotKind `Wilds` (a hunting ground, by its Location) and EvidenceKind `Carcass` (torn livestock, a slain beast).
  - `PlannedCast` and `PlannedScene::cast`: each actor's side (0 the doers, 1 their prey, 2 bodies), a base by editor
    ID (a beast form, a hagraven, livestock), a spell, laid out dead.
  - `PlannedReport::playerJoined`, and SpawnRequest `side`, `baseEditorId`, `ability` and `corpse`. The native
    `pollPlanned` dresses the named actors from the cast and places the rest of it.
- **Places.** Grounds are Wilds, camps and lairs Keep, farms and mines Farm, roads Road, Karthwasten Town. A hunt for
  the player is a Field (his hold, outdoors, out of town). The plugin matches the player's Location chain by form,
  from the editor ID / form pairs in hunts.json and camps.json.
- **Live.** Every 2 s, `plugin/src/hunts.cpp` asks `pollPlanned`. The named actors arrive through `spawnNear` (role
  "planned"), are registered by side and set on each other. The end is reported with `plannedEnded`:
  - all the doers dead: interrupted;
  - all the prey dead: completed;
  - nobody standing against them for the scene's minutes (a rite, a pen): completed;
  - the hunted player outrunning them: interrupted by him;
  - the player gone (85 m for 15 s, or an interior) or five minutes passing: `playerLeft`, settled by the sim.

  A werewolf the sim knows is still a man, so `hunts::OnDeath` lets his death through to the Killed event; bodies laid
  out are not killings.
- **Missed.** The shared hourly round settles an event whose window passed (waits, sleep and fast travel included); the
  game reports none of it. Evidence stays 6 days: bodies of named people (their own base, killed where they lie), torn
  livestock (`livestockBases`), tracks, ash, a guard on the doors. `evidenceAt` hands it to the plugin once, when the
  player is at the place.
- **Knowable.** `upcomingPlanned()` with each event's `signs` and `pattern` (interrogation leads, the menu); the
  chronicle kinds `Hunt`, `Raid` and `Raised` (rumours and the broadsheet); `eventRumour` (every third innkeeper
  rumour: what is coming and where, never who exactly); `huntView` (a person's beast blood, whether he is known, his
  kills, a Briarheart's story).
- Saves gain a "hunts" object beside the shared "planned" one; older saves load with none.

### The moons

Skyrim's moons come from the SkyrimClimate's TNAM (phase length 3 days, Masser and Secunda both on): phase =
floor(GameDaysPassed / 3) mod 8, 0 being full (`RE::Moon::Phase`). A 24-day cycle with three full nights. The sim
counts the same from its own clock; the plugin tells it the offset from the game's day count once per loaded save
(`setMoonDayOffset`). Nights run 8 pm to 4 am.

### The behaviours

- **Great Hunts** (`great_hunt`, `hunt_omen`). Hircine's hunters and the Frostmoon pack each decide once a moon (65%,
  times `Rate`), five days before the full moons, to hunt on one of their grounds (Falkreath, Whiterun's plains, the
  Pale; Frostmoon on Solstheim). The prey: a nemesis, a strong warrior or a soldier on that ground, weighted by
  strength; sometimes the player (12%, plus 15% once their heat for him reaches 30). One or two omens before: a farm's
  livestock torn apart on the nights before (the farms are real Locations). Off-screen, the prey's odds weigh his
  strength against theirs: he dies (torn by claws, the hold frightened), kills one of them, or gets away and may carry
  the blood (15%). Live, the doers come in beast form (`LCharWerewolf`) for the Frostmoon pack and the blooded hunters.
- **The Silver Hand** (`silver_hand_hunt`, `silver_hand_raid`). They learn werewolves by name (scouting a beast on
  their ground, a beast's kill seen, the Circle exposed by a careless hunt) and hunt them on the roads; a dead werewolf
  is skinned and his hide becomes a trophy at their camp (`trophyForm`). Once the Circle is known, they ambush the
  Companions' people on the roads (6% a day). Never more than two planned at once.
- **The Companions** (`companions_contract`, `circle_hunt`). A Companions contract taken through `world_jobs.cpp`
  (monster hunts, giants, camps, bounties) becomes an event at a real lair or giant camp before it falls due; its result
  decides the contract (`forceContract_`), so jobs are never duplicated. The Circle hunts in beast form on half the full
  moons: livestock blamed on wolves, sometimes an outlaw on the road, mostly game; each kill can expose them.
- **Briarhearts** (`briar_rite`, `forsworn_raid`). A hagraven at a coven (Lost Valley Redoubt, Karthspire, Hag Rock,
  Deepwood, Red Eagle) can raise a fallen Forsworn chief or champion (15%) or a nemesis the player killed (35%), once
  per fallen man, within 20 days of his death, one rite per 20 days. Raised, he is alive again as "the Briarheart",
  stronger, with the hate he died with, and carries `AbForswornBriarHeart` when met. Killing the hagraven during the
  rite foils it. The Forsworn raid Karthwasten, Sanuarach, Fenn's Gulch, Left Hand and Kolskeggr mines and Salvius Farm
  (5% a day), led by a Briarheart when there is one; a raid leaves dead miners (named people of the hold or unnamed
  text), frightened folk and guards on the doors for 10 days.
- **Never:** lore leaders (Krev, Majni, Kodlak, Madanach...) are never killed or raised off-screen, the game's named NPCs
  never become sim people, children are never harmed, Daedric Powers are never prey.

### Forms (checked against the masters with tools/list_records.py and list_locations.py)

Every Location in hunts.json is checked with its hold. Bases and spells by editor ID (po3's Tweaks): `LCharWerewolf`,
`EncHagravenHoldPosition512`, `EncCow`, `EncGoatDomestic`, `AbForswornBriarHeart`; `Skyrim.esm:0FE6A9` (the trophy
hide) and `Skyrim.esm:03AD61` (a briar heart). No plugin records were needed.

### Only the game can verify

Spawning beast forms and hagravens through `spawnNear`, StartCombat between the two sides of freshly placed actors,
the end detection and its distances, bodies and carcasses laid out with `KillImmediate`, the moon offset matching the
sky, Location-chain matching for grounds, farms and camps, the INI keys, and the HUD lines.

### Waits on other branches

- **faction-night-crimes / vampire-hunger**: their `plugin/src/planned.cpp` is the shared in-game poller. When the two
  meet, it polls; `hunts.cpp` keeps only staging hunts' kinds (Register, OnDeath, the side-by-side judgement and the
  evidence it lays out) and drops its own poll. The two evidence layers must not both lay out the same body.
  EventKind is saved as numbers: `Hunt, Raid, Raised` follow `Gear`, and whoever merges second appends after.
  The vampires' per-race corpse bases would let unnamed raid victims lie in the world (text-only for now).
- **action-layer**: travel and arrival packages; for now live scenes spawn near the player, out of sight, and fight.
- **npc-recruitment**: the Circle's blood through `giveBeastBlood`; until then `circleBlood` seeds the Companions'
  officers.
- **grudgeborn-menu** shows `huntView`; **interrogation-leads** offers `upcomingPlanned()` (with `signs` and
  `pattern`) as journal leads.

## Checkpoints: roadblocks in a war (branch war-checkpoints, 2026-12-09)

Outfits at war put men on the roads around their ground, more as the war worsens and none in peace. Inspired by the
idea of RDR2-style roadblocks, with nothing taken from any other mod.

**Who.** Only outfits `data/checkpoints.json` names, and only while they are in a running war:
- the nine hold guards (`hold_*`, the law: they arrest the wanted);
- the Legion and the Stormcloaks;
- the Thalmor, in Haafingar only;
- the Forsworn, in the Reach only;
- the Dawnguard and the four orc strongholds, only on the approaches to their own camps.

Gangs, cults and everyone else never set up checkpoints. The civil-war sides share `storyWar` and never fight each
other in the sim, so the hold guards and the armies only post against their other enemies (the Forsworn, families,
orcs and so on). Each rule gives:
- strictness;
- a toll;
- what they look for (`wanted`, `skooma`, `stolen`, `enemy`, `talos`);
- the colours their men wear;
- actor bases for their soldiers (a hold guard by whoever holds the hold: the Sons' guard where only the Stormcloaks
  hold it, else the Empire's);
- a tent;
- the guard's first words.

The crime faction per hold (for a law post's bounty) and the contraband forms are in the same file. Every form was
checked against the masters.

**Where.** Real places, from the masters: `tools/resolve_checkpoints.py` → `data/checkpoint_sites.json`, 99 sites.
- **City gates:** the civil war's `CWMainGateExterior` refs, read from the LCSR/ACSR of every plugin's LCTN, because
  Dawnguard.esm overrides the Windhelm location.
- **Towns:** the map markers of the unwalled seats and towns.
- **Junctions:** `RoadSignPost` refs, with the towns their arrows name.
- **Bridges:** road bridges near a post.
- **Approaches:** the markers outside Fort Dawnguard and the strongholds.

Each site carries:
- its hold (from its cell's location chain);
- how near the hold's border it is (a low `border` means a road into the hold);
- the camps within reach;
- the quests that own the place (CWSiege and friends at a gate).

Sites within 4000 units of military camps and Helgen are left out.

**How many (world_checkpoints.cpp, rules_checkpoints.h).** Each day, for each ruled outfit and each hold of its turf,
severity is 0..100 and is the best over its running wars:
- heat × weight: 1 for the war's own hold, 0.7 where the enemy also has ground, 0.35 for the rest of its ground;
- plus recent battles (they decay by a quarter a day);
- plus its own dead;
- plus 10 if the enemy holds a camp in the hold;
- plus 8 if a nemesis of the enemy's is about.

None of it counts in a war's first two days, and it ramps up to full over the next three.

Posts called for, by severity:

| Severity | Posts |
|---|---|
| under 25 | 0 |
| 25 | 1 |
| 45 | 3 |
| 65 | 5 |
| 80 | 7 |

They go up in this order:
1. the gate (or, for the strongholds and the Dawnguard, their approach);
2. the roads into the hold;
3. towns;
4. junctions;
5. bridges.

A post stays until severity falls 8 below the level that raised it. Each outfit puts up at most two posts a day and
lifts at most two a day. Posts take men: 6 at a gate, 4 elsewhere, and 40% of an outfit's men are never tied up at
posts. With too few men, the least important posts are abandoned. Up to two named soldiers or a lieutenant stand
each post.

**What happens to posts:**
- **Lifted** as the war cools or ends.
- **Abandoned** when the outfit is gone, in its last stand, short of men, or off ground it no longer holds.
- **Overrun** in three ways:
  - when the hold falls to the enemy;
  - each of the loser's posts in the contested hold, 30% after a lost battle;
  - by a planned raid (a shared planned event, below), resolved off-screen by strength, or played by the game if
    the player is near when its window opens.

**Off-screen effects:**
- **Caravans:** an enemy caravan (or an outlaw's at a law post) is seized at 0.2 + strictness × 0.6, or else goes the
  long way round (3 to 6 hours late). Anyone else's loses an hour at most in each hold however many posts it passes, and pays one toll there, only on a strict road.
- **Couriers and travellers:** a quarter-hour per post, an hour at most. An enemy traveller loses 6 hours a post and
  counts as stopped.
- **Enemy men caught:** a named man of the enemy's who was last seen in the hold is taken to jail, at 6% × strictness
  per post per day.
- **Smugglers:** covert outfits and gangs with ground in the hold lose 8 septims a day per post.
- **Rumours:** the chronicle's `Checkpoint` entries feed rumours, with lines in `news.cpp`.

**The player at a post.** What a post does with the player depends on who they are to it, as the user asked:
- **Fought:**
  - its enemy: a member of the outfit it is at war with, or anyone wearing that outfit's colours;
  - anyone the outfit hates: notoriety 60 or more, or regard −50 or less.
- **Arrested:** the wanted, by the hold's own guard. They can pay the bounty, go to jail, bribe (at most 500) or resist.
- **Waved through:**
  - friends: members, allies of theirs (relation 40 or more), regard 30 or more, the outfit's "guards look away" perk,
    or a thane at a law post;
  - anyone in the outfit's own colours, while their notoriety is under 40.
- **Everyone else** is mostly waved through ("Move along."). A stop happens at 0.15 × strictness, plus 0.6 × (dislike
  + notoriety) / 100, plus more when carrying something the post looks for. A stopped player is searched or asked for
  the toll.

Answers to a stop:
- pay;
- bribe (refused at strictness 0.85 or more: the Thalmor);
- talk (Speech against the post's strictness);
- open your pack (contraband taken, plus a fine);
- turn back;
- refuse: turned back at an easy-going post, a fight at a strict one.

Breaking a post raises notoriety by 20, and its enemies think better of the player.

**In the game (plugin/src/checkpoints.cpp, data/plugin/checkpoints.json).** When the player comes within
`fPlaceDistance` of a manned post in the same worldspace, outside combat and quest scenes, the plugin puts up:
- an XMarkerHeading anchor at the site;
- the StockadeBarricade01Activator, the barrier and the camp fire;
- an Imperial or Nord tent away from the gates.

It also places the post's named men (`checkpointGuards`) and plain soldiers of the rule's base, up to `iMaxSoldiers`.
They carry Grudgeborn.esp's `GB_CheckpointPost`, a conditionless Sandbox around their linked ref (`GB_LinkTarget` set
to the anchor), applied with `PutCreatedPackage`.

Nothing is placed while one of the site's quests runs (the civil war's own siege soldiers keep the gate). Placed things
are removed when the post ends or the player moves 9000 units or more away.

Within 700 units the guard stops the player: a wave or a fight shows as a line, anything else as a message box. The
outcome is applied in the game:
- gold taken;
- contraband removed (quest items never);
- `PlayerPayCrimeGold` to pay the bounty or go to jail;
- `StartCombat`;
- turned back: pushing on through the barricade is a fight.

The game reports back to the world:
- a garrison killed is the post overrun (by the player unless a raid did it);
- a raid's window opening near the player spawns the raiders (named leaders, then plain men of their kind) against the
  post, and its end is reported (held or not);
- sneaking past unseen is a `Sneaked` event.

**INI [Checkpoints]:** `bEnabled`, `fStrictness` (both feed the world), `bStopPlayer`, `bPlacePosts`, `iMaxSoldiers`,
`fPlaceDistance`. **Saves:** the `checkpoints` block holds:
- the manned posts and the last 40 ended (outfits remapped on load; a post whose site or outfit is gone is dropped);
- the battle watch;
- the caravans already checked;
- the checkpoints' own RNG, kept apart so the other systems' draws are unchanged.

**Raids and the planned-event model.** A raid is a `PlannedEvent` of the shared model (`gb/planned.h`, merged from
planned-model), kind `checkpoint_raid`:
- the raiding outfit, its named leaders as actors and its men as unnamed, `against` the post's outfit;
- a Road spot in the post's hold, a window 10 to 40 hours ahead lasting 6 hours, and a verb for leads and rumours;
- the post keeps only the event's id, so the model's structs are unchanged.

The handler (`World::checkpointsRegister`, from the constructor) does this:
- it voids the raid when the post or the raiders are gone;
- it gives a hint in town while the window is open;
- off-screen (the window passed with the player elsewhere, or a wait, sleep or journey), strength decides it, the
  defenders behind the barricade counting ×1.3;
- an overrun post leaves Scorch evidence: the burned barricade and the dead.

`stageable` is always false, because a Road spot is the whole hold and `pollPlanned` would play the raid far from
the post. The checkpoint plugin plays it at the post instead: `CheckpointView::raidLive` while the window is open,
`RaidLive` makes the event Live, and `RaidEnded` goes through `plannedEnded` (completed = the raiders took it). The
model's live grace still settles a live raid the game never reports.

**What only the game can verify** (sim_test covers the world side):
- whether the barricade, barrier, fire and tent sit square and on the ground at every site (they are placed from the
  site ref's position and angle, with no navmesh or road direction);
- whether the soldiers hold the post with `GB_CheckpointPost` over their own AI, including hold guards with their own
  packages;
- whether `LookupByEditorID<TESQuest>` finds the gate quests;
- whether the message box, removing gold and contraband, `PlayerPayCrimeGold(true, true)` jailing, and `StartCombat`
  on freshly placed actors work;
- whether `IsOwnedBy` counts stolen goods right;
- whether a raid's spawn points (1400 to 1900 units out) are reachable;
- whether the sneak check (no guard detects the sneaking player within 500 units) feels right;
- how often a neutral traveller is stopped in play;
- thane status is not read (the game has no single flag), so a thane is not waved through on that account.

## Interrogation and leads (branch interrogation-leads, 2026-12-09)

What the user asked: "the spare mechanic could also give an opportunity to force the npc to give up what they know about
the factions plan. this would be added to you quest log and can fail if you miss the time deadline." enRAGE (an RDR2
mod) has something like it; none of its code or files were used and its DLL was never decompiled. This is our own
design, built on the downed/mercy choice and the sim's own schedule.

Code: `core/include/gb/intel.h` (types), `core/src/world_intel.cpp` (rules), `core/src/rules_intel.h` (numbers),
`plugin/src/mercy.cpp` (the choice), `plugin/src/intel.cpp` (the journal), `data/plugin/intel_quests.json` (the quests).

### Making him talk

**Anyone beaten can be asked** (2026-12-28, the user: a downed man gave no such choice). The land's ordinary bandits are in
no outfit (`BanditFaction` belongs only to Solstheim's named gangs), and only an outfit's man was offered it. A man of no
outfit tells what he has heard (`World::plansHeardBy`): real plans, caravans and hideouts of the outfits in the hold he was
beaten in, or a lie about one of its outlaws. He talks sooner (+15%), no one waits in ambush for his lie, and no one
punishes him for it.

A downed man at the player's mercy (see "Downed") gets a fifth choice, **Make him talk** (`Simulation::interrogable`:
a living, civilised member of a living outfit that isn't a power, not untouchable, not a captive, not pressed out). It
opens a second box: **Promise him his life**, **Threaten him**, **Hurt him**, **Threaten his family** (`Pressure`), or
Back. Each press is `World::interrogate(person, InterrogationContext)`; the result (`InterrogationResult`) is his line
(HUD) and what came of it (a notification), and the choice box comes back: he stays down, and the player still finishes
him, robs him, heals him or lets him live. A man can be pressed up to 3 times per defeat (`kMaxPresses`).

Whether he talks (`World::talkChance`, clamped 2%..95%, then times INI `fTalkScale`):

- **Temper** first: cowards 72%, the greedy and drifters 48%, hotheads and the cold 28%, the proud and the loyal 10%.
- **How he is pressed**, by temper (`kPressure`): a promise of his life works on cowards and the greedy and insults the
  proud; blows break cowards and the cold; his family moves even the loyal (+28%) - but only if he has living kin (a man
  with none laughs: -5%); a family man (QFamily) +12% more.
- **Rank binds**: a leader -15%, a captain -6%, a lieutenant -3%.
- **Loyalty**: a traitor (QTraitor) +20%; a leader who is his kin -15% or his friend -8%; an outfit going under (last
  stand) +10%; stress +15% times his stress.
- **Fear of the player**: the player's fear in this place (up to +15%), renown (up to +10%), earlier defeats at his hand
  (+4% each, up to +12%), blows taken while down (+4% each, up to +12%; the proud harden instead, -2% each), followers
  standing over him (+4% each, up to +12%).
- **Spite**: hate takes up to -12% (halved for cowards). A man who swore a life debt to the player +25%; spared before
  without one +5%. Pressing again after hurting him +5% a time (not the proud).

If he doesn't talk he refuses (he can be pressed again) or **spits** for good (by temper: proud 50%, hothead 40%, loyal
35%, cold 15%, the rest 5%).

**He may lie** (`World::lieChance`, up to 60%, times INI `fLieRate`): 5% base; by temper (cold +14%, proud +10%, greedy
+5%, cowards -4%); +15% from outfits that **train for it** (the spies in jobs.json - the Thieves Guild, the Dark
Brotherhood, the Thalmor - and covert outfits); a sharp man lies better (wits); honest men -8%, traitors -3%; his
family's lives on it -8%; hurt, the cold tell you what you want to hear (+4%) and the rest less (-2%); hate +4%.
A lie is a **false lead**: a plausible plan at a real place of his outfit's, with a window 8-30 hours off. Often it is a
**trap** (40% base, more for hard outfits, trained ones and men who hate the player; needs an armed outfit with 3 men to
spare): men will be waiting there. Otherwise it leads to nothing.

If he talks and knows nothing worth a lead, he says so (`Nothing`).

**What it costs.** He remembers being made to talk: a grudge by temper (the proud 25, hotheads 18, the loyal 15, cold 10,
cowards 0), stress, and for cowards and drifters a broken nerve (might falls; a coward may quit the life). The proud and
hotheads who refused under blows hold a grudge too, and a liar a small one. His kin hear of it. Hurting him or
threatening his family spreads the player's fear and infamy in the place (cruelty); threats a little fear.
His **outfit may learn he talked** (`informantsDaily`, `Informant`, saved): a daily check for 6 days, 10% base, 50% on
the first if his own people saw him go down (`MercyReport::witnessed`), more for spy outfits and while he sits at home.
When they learn: if the plan still stands, 60% they **move it** (a contract's hour shifts 20-48 hours, a caravan changes
its road, a treasury moves to another of their camps, an external plan its own way) and the lead dies; and he is
**punished** by how hard the leader is (a hothead, proud or cold leader, covert outfits and cults: killed 45%, hunted as
a traitor 35%, demoted 20%; the rest: hunted 20%, demoted 50%, else forgiven). Shielded people and leaders are never
killed or driven out.

### What he gives up: a real plan

A lead is always one of the sim's own scheduled things (`World::plansOf(outfit)`, `Plan`), with a place, a window and
the people in it:

| kind | from | window | intercepted when |
|------|------|--------|------------------|
| Contract | a job the outfit took (hit, raid, theft...) | the 14 hours before it is done | the men on it are beaten or killed there, or the player wins the fight (`leadFightOver`) |
| Caravan | the outfit's own supply caravan | on the road, departure to arrival | the player raids it |
| CaravanAmbush | the outfit's ambush on someone's caravan | the caravan's road | the caravan arrives with the player having met it |
| Treasury | where the strongbox is (and who knows) | `fFactDays` days | the player robs it |
| Supplies | a supply cache | `fFactDays` days | the player destroys half or more |
| Leader | where the leader sleeps, with his guards | `fFactDays` days | the leader goes down there |
| Event | a planned event of `gb/planned.h` (any faction behaviour: the night crimes, the vampires' hunts...) | the event's own | the event is stopped live in front of him (`Foiled` by the player, or while it played) |

He knows a plan he has a part in; otherwise by rank (a leader always, a captain 95%, a lieutenant 60%, a soldier 25%,
stable per man and plan), and only plans 3 hours to 6 days away. He gives the most useful he knows: contracts and
planned events, then ambushes, caravans, the leader, the treasury, the supplies; soonest first.

**The plan model.** Every faction behaviour planned at a place and a window is a planned event (`gb/planned.h`,
`world_planned.cpp`, merged from `planned-model`), and those are leads with no change here: `plansOf` reads
`World::upcomingPlanned(outfit)` into `PlanKind::Event` plans (place from the event's `Spot`, the first of several
Locations for the marker; a road or a field has no single spot). A contract an event carries out (`PlannedEvent::contract`)
is given up as the event, not as the job. The lead never stages anything itself: when the player is at the spot inside
the window the event model goes live (`pollPlanned`, its men and its scene), and the lead reads how the event ended:
`Done` is a miss (the event's outcome goes into the journal), `Foiled` by the player or while it played live is a
success, `Foiled` by someone else or `Void` makes the lead come to nothing. An outfit that learns the plan was given away
calls the event off (`callOffPlanned`). Only an event the game could not stage (`unstageable`) falls back to the lead's
own intercept. `fWindowScale` does not touch an event's window. The other kinds (contracts, caravans, camps, the
leader's bed) are the sim's own schedule, read directly. A lead never changes when a plan happens; foiling only makes it
fail. No field was added to `planned.h`.

**Other knowledge** (where the leader sleeps, the treasury, the supplies) are leads too. The menu's facts system
(`grudgeborn-menu`, `world_leads.cpp`, `gb::Fact`) isn't on main: `IntelHooks::learned(informant, about, fact)` is where
it hooks in.

### Leads and the journal

Each lead (`Lead`, saved) takes a slot (`LeadView::slot`, up to INI `iQuestSlots`, at most 8): a journal quest from
Grudgeborn.esp's pool, **GB_Lead00..07** (`data/plugin/intel_quests.json`, Side Quest type), each with:

- a **Place** alias (the place's map marker: `BGSLocation::worldLocMarker`, from a parent location if it has none) and a
  **Target** alias (the man himself when the lead is a person to find, e.g. a contract's victim with no place);
- one **objective** (10) aimed at both aliases, whose text the DLL sets from the lead: who, what, where and by when (e.g.
  "Stop the Silver-Blood men at Rorikstead in Whiterun Hold before they burn the farm: they strike before dusk on
  Morndas, the 3rd of Frostfall");
- the quest's name set to the lead's title;
- a deadline global **GB_LeadNNUntil** (GameDaysPassed at the end of the window) for conditions and the console;
- stages with journal entries: 10 opens it; **100** foiled (Complete Quest); **200** missed, **210** a lie (nothing
  there), **220** a trap, **230** moved (they learned he talked), **240** the plan fell through on its own (all Fail
  Quest).

`plugin/src/intel.cpp` polls `Simulation::leads()` every 2 s and keeps each slot in step: a new lead stops and resets
the quest, starts it, fills the aliases, sets stage 10 and shows the objective (with a notification); an ended lead
completes or fails the objective, sets its stage and stops the quest (it stays in the journal's completed list until the
slot is reused). The quests have no scripts: stages and objectives go through the game's own Quest natives
(`SetCurrentStageID`, `SetObjectiveDisplayed`, `SetObjectiveCompleted`/`Failed`, `Stop`) sent to the Papyrus VM, with the
plain `Quest` object bound to the quest on first use (as the VM itself does when a form is handed to Papyrus). The name
and objective text revert to the plugin's on every load, so they are set again every pass. After a load the slots take
the quests as the save has them.

**Being there in time.** When the player is inside the lead's location (or within ~40 m of the man it names) during the
window, the DLL calls `Simulation::leadReached`: a real lead sends the men on the plan there (`EncounterKind::Intercept`);
a trap springs (`LeadAmbush`: a lieutenant or captain and 2-3 soldiers, the lead ends Ambushed, the outfit's heat for the
player rises). Road leads (caravans) and camp facts are settled by the camps' own events.

**Outcomes** (`LeadState`):

- **Foiled**: stopped in time. The plan fails (a contract fails and the outfit's job with it; a caravan robbed; a
  treasury robbed...), the player gains standing in the place (+4), a life favour from the man whose killers he stopped
  (40) or a favour with the outfit whose goods or camp he saved (20), a lawful outfit's purse (60-180), and heat with the
  outfit whose plan he broke (+8).
- **Missed**: the window closed with the plan still pending; it happens as the sim resolves it (the objective fails).
- **Empty** / **Ambushed**: a false lead, and the journal says which.
- **Moved**: the outfit learned and changed the plan.
- **Void**: the plan fell through by itself (its men died, the caravan was raided by others...).

Lead ends other than Foiled and Ambushed are not written to the chronicle (no odd news); the journal and the
notification show them.

### INI `[Interrogation]`

`bEnabled` (on/off), `fTalkScale` (chance he talks), `fLieRate` (chance he lies), `fFactDays` (how long a fact lead
holds), `fWindowScale` (widens or narrows every plan's window), `iQuestSlots` (1-8).

### Saves

Leads, the next lead id and the informants are saved under `"intel"` in the world JSON (outfit ids remapped on load).
How often each man was pressed this defeat is not saved (a reload lets the player press him again, as a reload would
anyway). The quests' own state is in the game's save; the DLL's slot bookkeeping is rebuilt from it.

### Checked by sim_test ("interrogation and leads")

Who talks depends on the factors (temper, pressure, kin, rank, traitor, fear, followers, debt; measured: 149/150
cowards against 35/150 proud men); the lead given is a real scheduled contract with its window and journal text;
intercepting it foils the plan and fails the job; a copy that misses the window ends Missed and the job then resolves;
a man on a planned event gives that event up (title, objective, its window), the lead stages nothing itself, the event
stopped live makes it Foiled, missed it ends Missed with the event's outcome, called off it ends Void, and it round-trips;
rank limits what a man knows; lies come mostly from trained outfits (about 37% there against 3% from plain cowards), traps
spring and empty leads end Empty; talking leaves memories, a grudge, fear in the place and informants, who are
punished (51/60) or have their plans moved; the save round-trips.

### Only the game can tell

- The **choice boxes**: "Make him talk" appears for the right men, the second box presses him, the line and the notice
  show, and the first box comes back with him still down (and does not time out under the player).
- The **journal**: the quest appears with the lead's name and objective text (set at runtime), the stage 10 entry,
  the compass and **map marker** on the place (worldLocMarker of the location or a parent) or on the man.
- **Complete and fail** through the Quest natives on a script-less quest (binding the plain Quest object), the
  completed/failed lists, and reuse of a slot (Stop + Reset) clearing the old entry.
- **Reaching** the place in time: the location test, the intercept men and the trap's men spawning there, and the
  foil when they go down.
- The text reverting on load and being set again; a lead whose location form doesn't resolve (logged, no marker).
- A lead on a **planned event**: no plugin yet calls `pollPlanned` (the behaviour branches bring their kinds and their
  staging), so the event going live at its spot with the lead open, and the lead closing from the event's end, are
  checked only in sim_test.

**Follow-ups:** the vampire hunts and the night crimes become leads as soon as they plan `gb/planned.h` events; the
menu's facts can take `IntelHooks::learned`. Known quirk, not from this branch: robbing the treasury of an outfit with a single camp
leaves it "on the road", and on load `ensureCampDuties` reassigns it, so such a save doesn't round-trip byte for byte.
## Reputation: what the player is known for (branch player-reputation, 2026-12-09)

Fame (renown, titles) says how many people know of the player; this says what they think of him. Inspired by RDR2
enRAGE's honour and KOTOR's light and dark side, built from scratch (no enRAGE code or files). Data `data/alignment.json`
(our own design; every Skyrim name in it checked against the masters), types `core/include/gb/alignment.h`, rules
`core/src/world_alignment.cpp`, the game side `plugin/src/alignment.cpp`, the page in `ui/Magelight/Grudgeborn/menu.html`.

- **True, overall and area.** `AlignmentState::truth` (-1000 reviled .. 1000 revered) is what he really did. His
  **overall reputation** (`World::alignmentOverall`, the slider) is the truth less what no one knows: deeds still hidden
  and those buried for good (`buried`). A deed nobody saw moves the truth only, until it comes out: a discovery roll
  each day (murder 8% over 20 days, a body found), a crime reported within 48 hours (`reportsHourly`), or
  `alignmentFoundOut` (an interrogation can call it). A deed seen with his face covered stays off his name (logged
  "masked"); the page says "Only you know you are <rank>" when the truth's rank differs.
- **Area reputation** (a hold's, `World::believedIn`): the overall one moved by what he did *there*
  (`World::areaShift`): `areaDeedWeight` × the known deeds done in that hold (as firmly as it believes them, plus the
  folded ones it remembers, `local`), `areaStandingWeight` × its standing (renown less infamy), and `areaLikedWeight`
  for each of its people who think well of him (regard ≥ `areaLikedRegard`); at most `areaMaxShift` (300, about a
  rank) either way. **It never leaves the overall reputation's tier** (`World::alignLimit`): with a bad name (below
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
  their own; those already give a bad name more work and better pay (`alignJobWeight`). The page tags them "favour the
  wicked". Mainland bandits are Skyrim's own BanditFaction, not an outfit here: each bandit answers by his own AI
  morality (`natureOfRef`), and the wicked admire a bad name. The Brotherhood and the Thalmor (`seesHidden`) also
  count his hidden bad deeds.
- **Entering a hold** (`World::visit`): a notice of that hold's reputation of him, "Whiterun Hold: here you are
  Ruthless (across Skyrim, Wicked).", sent as a Major notice so the player's filter does not drop it; not again for the
  same hold within `areaNoticeHours` (6), never on the first poll of a session. INI `bAreaNotice`.
- **Ranks** (revered to reviled): Paragon 700, Honourable 400, Decent 150, Neutral -150, Ruthless -400, Wicked -700, Dreaded.
  `bandOf` maps them to 3 .. -3.
- **What moves it** (`deeds`, weights before the scales): murder -60, feeding seen -30, killing the beaten -15, broken
  word -8, assault -8, horse theft -6, cruelty to the spared -6, bribe -5, pickpocket -4, theft -3, intimidation -3,
  trespass -1; contracts, cannibalism and other secret bad deeds carry their own weight and stay secret (only the
  outfits in `seesHidden`, the Brotherhood and the Thalmor, learn them). Good: rescue 25, freed captives 15, sparing
  12, a camp cleared 10, healed 8, charity 6, kept word 3, kindness 2; atonement: a temple gift 10, a cure 30. Bad
  weighs `badScale` 1, good `goodScale` .8; atonement `atoneScale` .35 and at most `atoneCapPerDay` 45 points a day:
  bad deeds stick, coming back is slow.
- **Where deeds come from.**
  - Crimes: the witness scan (`reputation_events.cpp`) sends `alignCrimeKey(crime)` with the witness count; "Necks
    Bitten" counts the bystanders who saw; Intimidations and Bribes increments; gold given to a `JobPriestFaction`
    speaker (25 or more) is a temple gift.
  - Grudgeborn's own events: sparing or killing the beaten (`world_mercy.cpp`), freeing captives, rescues, charity,
    healing, cleared camps, kindness, and jobs: a job for a bad or good purpose (`jobs` weights per job key), kept
    or broken word.
  - Added 2026-12-28 (user: "more ways to gain and lose reputation"). Dungeons: `camp_cleared` is worth 5 to 30 by the enemies
    slain there and the zone's level (`reputation_events.cpp` Worth). Dragons +20 (`dragon_slain`; not those a main quest
    counts, nor Paarthurnax, Odahviing, Durnehviir, Alduin). Jail: a day served +2, a fine paid +5, breaking out -20.
    Family: married +15, a child adopted +25 (the adoption quest's Child1/Child2 aliases), a broken engagement -15, a blow at
    spouse or child -10, killing one -40. Followers: one dies -12, killed by the player -30 (not Boethiah's), left behind and
    taken -8. Dark magic only before onlookers: raising a dead person -8, trapping a person's soul -6. Fair fights: sparing
    one who yielded 18 instead of 12, killing one -25 instead of -15, killing one let live -27, striking one on his way out
    -12, killing one who flees -3.
  - Quests: verified outcomes (`quests`; 45 more on 2026-12-28, among them Thane of each hold), checked once each. `story` outcomes come
    from the player's story instead of a quest: Mora's champion (-100) is he who called him lord, once Miraak is dead. An
    outcome a save had finished before an update brought it counts as the past, by rumour and without a notice (`watched`).
    They are looked at in `defeat.cpp`'s renown poll. Choice outcomes are
    **exact**: the stage was done (`GetStageDone` through a condition item), because the old `current stage >= n`
    matches both branches (DA05 kill 100 / spare 105). DA16 also reads `DA16ErandurDead` (001052EC). Stage 0 means
    completed and not failed.
    Bad outcomes are exact too since 0.2.1, because quest mods add endings of their own past the old stage (saving Tyranus
    ends House of Horrors at 210; Paarthurnax spared 75-99; Grelod jailed 201; Boethiah refused 300; the Icerunner saved
    300-350), and so does the game (Tyranus killed at the door: 500). What a save had counted by the old reading
    (`recheck`) is taken back: `alignMisread`, `World::alignmentTakeBack`. The Vigilants' refusal tells apart a man who
    keeps company with Daedra (`faith`) and one no Divine knows (`devotion`); Meridia is not held against him (`faithsFine`).
  - Stats catch-up for old saves (`stats`): Murders, Assaults, Items Stolen, Pockets Picked, Horses Stolen, Necks
    Bitten, Bribes, Intimidations, Vampirism Cures (exact SkyrimSE.exe names). The first sight is a capped rumour
    catch-up; later increments of the `live` ones become deeds; the crime stats are not live because the witness scan
    counts those already.
- **Factions.** Each outfit leans good or bad (`leaning`, by key or kind; `kindLeaning`, `faithLeaning`). A
  good-leaning outfit whose hold believes him -400 or worse offers him no work and no aid (`alignJobWeight` 0,
  `alignAidRefused`); the wicked weigh a bad name up to 3× and pay more (`alignRewardScale`), and give a saint 0.35
  of the work. Good outfits that hear of a monster take an interest (heat 2.5 a day, a hunt at 30: the Vigilants,
  the Dawnguard); the wicked target a saint. Repeat offenders pay more bounty (`alignBountyScale`).
- **People** react by nature (`natureOf`: outfit leaning, faith, traits, temper; the plugin falls back on AI Morality
  and Confidence): the decent `Trust` a good name and `Dislike` or `Fear` a bad one (cowards fear, the proud scorn);
  the wicked `Admire` a bad name and `Scorn` a saint; a stranger who never heard of him is `Neutral`. `reaction()`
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
  `attitude.kind.bad|good` then `attitude.kind`, with `{rank}` and `{title}`: "I know who you are. I'd never cross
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
  with the player sentinel `kPlayerFigure`, `glow`: keyed off his backdrop with a rim in his reputation's colour, before the
  page's own smoke, light and mist ("What stands behind the page"), no floor, studio light; drag to turn, wheel to zoom through `phantasm::Orbit/Zoom`), the vertical
  slider beside him with the rank marks (gold arrow: his overall reputation, "Across Skyrim"; grey: this hold's), "Here in <hold>" with the shift for what he did there, each hold
  (bars from the centre, "never heard"), the last deeds (the same deed the same day folded into one row, the unknown
  ones marked "no one knows"; a kindness the atonement cap left at 0 is not logged) and what each faction makes of him (with its shift). Without Magelight UI the book has the same page.
  The slider's ends read Revered (top) and Reviled (bottom).
- **His stance on the page**: each rank in alignment.json may name a `stance`, an animation file under Data\meshes for a
  man and for a woman, which the figure loops through Phantasm's `idle` hint (`file:<path>`; it needs `pose` captured
  and `motion` on, which live views have, and Phantasm drops it when the view closes, so his idles elsewhere are
  untouched). Paragon: Arm Movement Animations' "priest or noble" (formal); Honourable: its "right hand on top folded
  arms"; Decent: [CATA] Goetia Animations' unarmoured standing idle; Neutral: [CATA] Vanargand Animations II's light-armour
  one (both since 2026-12-28, so that every rank has a stance of its own); Ruthless: its hands on hips; Wicked: its arms crossed on the chest; Dreaded:
  [CATA] Leviathan Animations II's heavy-armour standing idle. All are LoreRim's loose files (Phantasm reads loose files;
  it does not promise BSAs), enabled in every LoreRim profile, checked as Skyrim SE 64-bit packfiles. A file missing
  from Data (the mod not installed) falls back to his own idles, logged (`liveview::PlayerStance`).
- **What people know of you** (`core/src/world_public.cpp`, data `alignment.json` "known"; the user, 2026-12-28): who he
  is, what he fights with, what he is skilled in, who he openly stands with, his known deeds and crimes, where he is
  wanted. Only what somebody could know:
  - *Arms and fighting skills*: the plugin sends a sight (`playerSeenFighting`) when he strikes with a weapon, casts or
    Shouts, at most one each 8 seconds per weapon or spell, with the people near who detect him and are not fighting
    him (`reputation::Onlookers`). No onlookers, or his face covered: it counts for nothing. After `seenNeeded` (3)
    sights people speak of it. The weapon's own name shows when it was most of what they saw of that kind; a second
    arm when seen half as often as the first. Past `memory` (200) sights all counts are halved, so recent habits win.
  - *Crafts and Speech*: from skill `tradeMin` (50), the work gets about. *Thief's skills*: once `thiefMin` (3) thefts,
    picked pockets, trespasses or horse thefts came out. How good he is comes from his own skill (`words`); under 25 is
    not worth a word. The best `maxSkills` (4) are shown.
  - *Company*: the game factions he is in, armies, orders, guilds and clans only: never a covert one (the Brotherhood,
    the Thieves Guild, the Thalmor, the Blades), a cult, or a hold's own guard.
  - *Deeds*: renown.json quests everyone hears of (`deeds`); *crimes*: only deeds that came out (`alignmentDeed` seen,
    `alignmentFoundOut`). A vampire is called one only once a feeding is known.
  - On the page (`knownFacts`): a tile a fact with an icon of our own (`SIGNS`), two to a row; who he is and
    stands with, his arms, his skills and his name apart by a hairline; crimes and bounties in red (the user, 2026-12-28). The
    Voice only beside a single arm; the highest bounty, then the second or the rest summed up.
  - An older save starts from the deeds already known and the fights in its X-ray log, weighed by his fame (`catchUp`,
    once). Saves: root key `publicKnowledge`. The book has the same list.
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
Bitten bystander count; the temple gift detection; the player's live figure keyed over the glow; who counts as watching
a fight, and the spell and Shout events behind "What people know of you"; each rank's stance
(the Arm Movement files were made as OAR's arms-crossed offset: whether Phantasm plays them as a whole standing pose or
only moves the arms, and how each one reads, needs a look in game).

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
`"abroad"` lists an island outfit's rare exceptions; the Tong has `"contracts"`, and Miraak's cult has `"hunt"` once the letter is read (below).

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

### Miraak's cult crosses the sea after the letter

The user asked that Miraak's cult operate in Skyrim too, but only once the player has read the letter at the start of
Dragonborn. In Dragonborn.esm (read with `tools/list_quest_stages.py`), quest `DLC2MQ01` "Dragonborn" goes from stage 7
("I've found a note on one of the cultists") to stage 10 when the player reads it (objective 7 "Read Cultists' Orders";
stage 10's log sends him to the boat in Windhelm).

- `outfits.json` gives the cult `"abroad": [ "hunt" ]` and `"abroadAfter": { "quest": "DLC2MQ01", "stage": 10 }`.
  `abroadAfter` holds back all of an outfit's `abroad` exceptions until the game's quest is at that stage or later. The
  plugin polls it with the job gates (`jobGates()`), and the world keeps the stages it saw in the save.
- `"hunt"` abroad: the outfit's nemeses come for the player in Skyrim at full weight, and its war parties come with crews.
- Before the letter, a nemesis of such an outfit never comes in Skyrim. This is stricter than the other island outfits'
  rare crossing.
- The cult's camps, ground and recruits stay on Solstheim after the letter.
- A player who reaches Solstheim without reading the letter moves DLC2MQ01 to stage 20 or later. That also opens the gate.

sim_test checks:

- before the letter: no cult encounter in Whiterun in 10 days, though the cult does come on Solstheim;
- stage 7 alone opens nothing;
- after stage 10: cult encounters with crews in Whiterun, still no ground there and no mainland recruits;
- the gate survives a save round trip.

## The player's story (branch player-story, 2026-12-09)

Every NPC has a life story. The player now has one too, told in the third person and dated in Skyrim's calendar
("17th of Last Seed, 4E 201: Escaped the headsman's block at Helgen..."). The table is `data/player_story.json` and
the rules are in `core/src/world_story.cpp` (`gb/story.h`). The game side is `plugin/src/story.cpp`. The INI section
is `[Story]`.

- **Two sources, nothing written twice.**
  - **The game's quests:** 121 rules in `data/player_story.json`. They cover the main quest, Dawnguard (both sides),
    Dragonborn, the Companions, the College, the Thieves Guild, the Dark Brotherhood (joined, or destroyed), the civil
    war (side, Whiterun, the end), 15 Daedric quests, the nine thane titles, marriage, the six houses and the
    Hearthfire land, and the bards' and other notable deeds. They also cover vampirism and lycanthropy (caught, cured)
    and dragon souls (10/25/50/100, from Game.QueryStat).
  - **Grudgeborn's own chronicle:** what it already logs about the player is copied into the story as it is logged
    (`World::log`). That means grudges sworn, nemeses, notable kills (a nemesis, a sworn enemy, a captain or better),
    defeats survived, titles, wipe-outs, rescues, outfits' camps cleared and jobs finished. The chronicle's "You
    killed Gorm" reads "Killed Gorm" in the story, and every other "you"/"your" becomes the player's name
    (`storyThirdPerson`). The small change (a turned-down job, a witness, a scar) stays out. At most `DeedsMax` deeds
    are kept (oldest go first); quest lines are always kept.
- **What a rule checks** (the plugin, every 2 s from the ticker's quest poll):
  - a quest stage done: GetStageDone, asked through a `TESConditionItem` on the player, so a stage the quest has
    passed or stopped at still counts;
  - an objective shown (not dormant or failed);
  - a global's value;
  - a unique actor reference dead;
  - an interior cell owned by PlayerFaction (or the player).

  Rules from a master that isn't loaded are skipped. The world decides `requires` / `requiresAny` / `unless` against
  everything it has seen true before. So a cure needs the sickness seen, the werewolf line gives way to the Circle's,
  and the civil war's end needs the side joined.
- **Verified against the masters, never guessed.** `tools/check_player_story.py` checks every quest, stage, objective,
  global, cell (editor ID and FormID) and dead reference in the master that defines it last (Skyrim, Update,
  Dawnguard, HearthFires, Dragonborn): 121 rules, 0 problems. With `--profile Ultra` it scans LoreRim's 3416 active
  plugins for quest overrides: 169 override a quest the table uses, and none drops a stage it uses.
  `tools/list_quest_stages.py` now shows which stages complete or fail a quest. `tools/quest_fragments.py` maps stage
  to script fragment to the calls it makes (VMAD + the compiled .pex), which settled the quests with no telling stage:
  - **Thanes:** Favor250-258 stage 25 runs the fragment that makes the player thane (AddItem, GetOutofJailCard,
    SetRelationshipRank). In the Rift it is FreeformRiftenThane 200.
  - **Marriage:** RelationshipMarriageWedding 100 (AddAchievement, the ring).
  - **Houses:** HousePurchaseScript sets PlayerFaction as the cell's owner, so a house is read from its cell
    (Breezehome, Proudspire, Honeyside, Vlindrel Hall, Hjerim, Severin Manor).
  - **The civil war's end:** no stage. It is read as Tullius or Ulfric dead, with the opposite side joined.
    CWSiegeObj 9000 marks Whiterun.
  - **Dawnguard's ending:** DLC1VQ08 200, split by DLC1PlayingVampireLine.
- **Dates, never invented.** A line is dated with the game's own calendar globals (GameYear, GameMonth, GameDay,
  GameHour), which is what the wait menu shows. The first look after a load (or a new install on an old save) is a
  catch-up. Whatever is already done then gets no date of its own: it shows as "by 3rd of Hearthfire, 4E 201", the
  day it was first seen. A stat line is dated only if the count was seen below its mark first. Chronicle deeds keep
  the chronicle's hour.
- **Who the quests brought him to.** A rule's `met` names the game's own leaders and officers that step puts in front of
  the player (Harkon with DLC1VQ02's blood offer). They count as met when the step is done, and on every catch-up, so
  a leader met before Grudgeborn was installed, or in a save from before 0.1.6, is met too.
- **NPCs' dates.** `LifeEvent` now carries the hour (39 live sites stamp it). Saves write `[year, text, hour]`, while
  genesis history and older saves stay year-only. `lifeDate()` gives "17th of Last Seed, 4E 201", or "4E 180" when
  only the year is known.
- **Saves.** A "story" object holds the lines, the keys seen and the stat counts seen. A save from before the story
  fills it from its chronicle, with the chronicle's real dates and no quest lines invented. The next look adds the
  quests as "by" lines.
- **Menu.** `Simulation::playerStory()` returns the lines oldest first, and `NativeSimulation` logs each new one. The
  menu lives on grudgeborn-menu, so its side is a patch kept in the shared notes folder
  (`player-story-menu.patch`, checked with `git apply --check` against 54ceb53). It adds:
  - "Your story" on the You page (newest first, the questline as a tag, "by" dates in italics) and in menuBook;
  - a story block in the menu JSON;
  - full dates on NPC pages (`lifeDate`, and the page's date regex loosened).
- **INI** `[Story]`: `Enabled`, `Deeds`, `DeedsMax`.
- **Not yet seen in game** (built and tested in sim_test only):
  - GetStageDone through a hand-built condition item;
  - the objective states for the Hearthfire land;
  - Severin Manor's cell owner once it is the player's;
  - whether PlayerIsVampire is set for Harkon's vampire lord (the vampire line is kept out by `unless`, and the cure
    needs the sickness seen either way);
  - the Calendar globals against `fromSkyrimHours` (they differ only if a mod moves the start date);
  - Game.QueryStat's "Dragon Souls Collected" name.

## Voices: written lines in the speaker's own voice (branch vanilla-voices, 2026-12-15)

Grudgeborn's lines (a nemesis's taunts in `data/taunts.json`, a beaten man's words in `core/src/rules.h`) are spoken
in the speaker's own Skyrim voice type, with lip sync and the game's subtitles, through Skyrim's own dialogue. One layer
serves every recording, whatever made it: our own lines recorded per voice type, and (to come) vanilla lines borrowed
for moments with no written line of their own.

**The catalogue** (`data/voices.json`, written by `tools/voice_lines.py lines`, never by hand): every voiced line with
an id, a category (`taunt.intro`, `downed.plea`...), the words it says, the written line it answers (`match`, when it
differs) and the voice types meant to record it. Ids never change or get reused (removed lines are kept under
"retired"), because a line's id names its INFO and so its voice files.
- A written line with no placeholder is voiced as written.
- A finite placeholder becomes one line per value: `{hold}` (the ten holds; "Reach" is said "the Reach"), `{meeting}`
  (fourth...umpteenth: "often" lines), `{defeats}`/`{wins}` (twice...more times than I can count), `{scar}` (the six
  marks and "these scars").
- Free text (`{player}`, `{kin}`, `{leader}`, `{item}`, `{master}`, `{brother}`, `{god}`...) can't be baked into a
  recording: `data/voice_rewrites.json` gives the spoken version ("I know your face, {player}." is said "I know your
  face."; "{leader} wants your head" is said "My chief wants your head"). The written line still matches: its
  placeholders match any text. A line without a rewrite stays text; `lines` lists them, and rewrites whose line is gone.
- Tags limit who records it: `male`/`female`, a race (`khajiit` lines only in the Khajiit voice types; `nord`, `breton`,
  `outfit:forsworn`... only in the human ones; `outfit:thalmor` in the elf ones). Everything else: the 38 generic adult
  voice types, most common first (MaleNord, MaleEvenToned, MaleBrute...).
- Now: 225 lines (taunts 153, downed 72), 8322 recordings planned; nothing written is left text-only.

**The plugin records** (`data/plugin/voices.json`, written by the same tool for `tools/build_plugin.py`, which learned
DIAL and INFO for it): quest `GB_Voices` (start-game enabled, nothing else), global `GB_VoicePick`, branch
`GB_VoiceBranch` (below), and one custom topic
`GB_VoiceLine` (as vanilla custom topics: PNAM QNAM DATA SNAM=CUST TIFC) holding one INFO per line, `GB_VL<id>`, with one
response (emotion by category: taunts Anger, pleas Fear, last words Sad) and the single condition
`GetGlobalValue(GB_VoicePick) == id`. The INFO's FormID names the files:
`Sound\Voice\Grudgeborn.esp\<VoiceType>\GB_Voices_GB_VoiceLine_<INFO, 8 hex>_1.fuz` (quest and topic IDs are short
enough that the engine never truncates them). Quest, global, branch and topic cost 4 records plus one per line (light range: fine).
A borrowed vanilla line is the same INFO with `"shared": "Skyrim.esm:XXXXXX"` (DNAM -> the vanilla INFO, no response of
its own, as Skyrim.esm's own shared-response INFOs): it plays the vanilla recording of whichever voice type says it.
`GetIsVoiceType` (426, read off 5208 Skyrim.esm conditions) is in the generator's table for such INFOs. xEdit's
check (tools/check_plugin.py) passes and decodes the INFOs as written. INFOs carry no TPIC (Creation Kit INFOs don't).
**The Seq file**: a Start Game Enabled quest with dialogue needs `Seq\Grudgeborn.seq`, which the Creation Kit writes and
a generator has to write itself (in the OoT bridge, 2026-12-16, NPCs told to Say a generated topic said nothing without
it). One little-endian u32 per such quest, its file-relative FormID (index = number of masters): ours is `01000A00`
(GB_Voices; GB_ActionsQuest owns no topic). `build_plugin.py` writes it to `build/plugin/Seq/` and `--check` compares
it; `tools/package.ps1` ships it with the .esp and the voice pack carries a copy. The DLL never reads a topic's INFO
count: the game loads a topic's INFOs only when it is used, so `numTopicInfos` reads 0 after load.
Before each Say the DLL
starts GB_Voices if it isn't running (a save from before the plugin), as the action layer does GB_ActionsQuest.
**The dialogue branch**: `ObjectReference.Say` on a Topic-category topic starts nothing (no kTopicBegin, no error) unless
the topic sits in a dialogue branch (found in the OoT bridge, 2026-12-16; LoreRim's working Say mods have one). So
`GB_VoiceBranch` (DLBR, as Skyrim.esm's WIAddItem03SayBranch 0010FE02: QNAM GB_Voices, TNAM 0, DNAM 0 = not top-level,
never a player option, SNAM GB_VoiceLine) and the topic's `BNAM` -> it, between PNAM and QNAM as in vanilla
WIAddItem03SayTopic. `build_plugin.py --check` fails any topic without a branch of its own quest that starts with it.
(A Miscellaneous/Hello topic would also avoid the branch, but the engine picks greetings by itself: not that.)

**Speaking** (`plugin/src/voice.cpp`): `voice::Say(actor, text)` looks the written text up (`VoiceBook::forText`: exact
lines by hash, placeholder lines by a literal-runs match, the most literal first) for his voice type (the actor base's
VTCK, mapped by FormID to the catalogue's names). Recorded for him: set `GB_VoicePick`, send `ObjectReference.Say
(GB_VoiceLine)` to the Papyrus VM (no script of ours; the VM binds ObjectReference as for the other natives). One Say in
flight at a time (the next waits for the VM's answer, 2 s at most), so the global can't change under the engine's pick.
Not recorded, no voice type, dead, or the same man voiced less than `fSpeakerCooldown` ago: the text, as before.
`voice::Line(actor, who, text, cinematic)` = say it and show it as `ui::Say` would (unless `bTextWithVoice=0`);
`voice::ShowText(voiced)` for callers with their own display (mercy's notice). Wired: the meeting's intro and shout,
hurt and yield lines (plugin/src/intro.cpp), the downed man's words (plugin/src/mercy.cpp). Last words stay text: they
come when he is already dead.

**Category picks** for borrowed vanilla lines: `voice::SayCategory(actor, "mercy.thanks", tags)` returns the words when
voiced. `VoiceBook::pick`: lines of the category recorded for his voice type whose `when` tags he has (as taunts.json:
"!tag" = must not; male/female added from the actor), not said within `fLineRepeat` (else the one said longest ago),
none while he is in his cooldown. No line: the caller shows its own text.

**Keys for other branches** (call `voice::SayCategory(actor, key)` where the moment is; the lines come with the vanilla
catalogue): on main `meeting.again`, `taunt.threat`, `mercy.beg`, `mercy.thanks`, `mercy.curse`, `surrender`,
`hunter.arrive` ("You've got a price on your head..."), `guard.deed`, `guard.crime`, `follower.grudge`, `follower.debt`,
`inn.rumour`, `witness.call`; `rep.light`, `rep.dark`, `rep.threat`, `rep.greet` (player-reputation); `checkpoint.stop`,
`checkpoint.search`, `checkpoint.pass` (war-checkpoints); `intel.answer`, `intel.refuse` (interrogation-leads);
`politics.speech.stormcloak`, `politics.speech.legion`, `politics.execution`, `politics.brawl` (faction-politics);
`night.victim`, `night.witness`, `vampire.victim` (faction-night-crimes, vampire-hunger); `raid.attack`,
`raid.defend` (faction-raids); `recruit.offer`, `job.offer` (npc-recruitment, player-membership, faction-jobs). Our own
written lines need no key: any branch's line in a speaker's mouth goes through `voice::Say`/`voice::Line`, and is voiced
as soon as `tools/voice_lines.py` reads its file (add the file to `written_lines()`).

**The recordings** (all in `work/voices/`, ignored; nothing game-derived in the repo):
1. `refs --from <folder>`: a clone reference per voice type (about 12 s of its calm vanilla lines from
   `Skyrim - Voices_en0.bsa`, and their text). The current 38 came from the OoT bridge's set (same recipe).
2. `gen`: VoiceStudio (github.com/debpalash/VoiceStudio, local, backend on 127.0.0.1:3900; model OmniVoice, which
   the user accepted: CC-BY-NC + Boson Higgs Audio 2 + Meta Llama 3 terms) clones each line in each voice type:
   POST `/generate` with the reference and its text, effect preset raw, then 44.1 kHz mono at the reference's loudness
   (ffmpeg loudnorm to vanilla's LUFS). `wav/<voicetype>/<id>.wav` + `.txt` (the words: a changed line is made again).
   Two requests in flight (the GPU may be shared); about 2 s a clip.
3. `build` (after `build_plugin.py`): .lip from the Creation Kit's LipGenerator (kept next to the clip), xWMA from its
   xwmaencode, packed as vanilla .fuz into `stage/Sound/Voice/Grudgeborn.esp/<VoiceType>/`, and
   `stage/SKSE/Plugins/Grudgeborn/voice_clips.json` (which voice types have each line), plus a copy of
   `stage/Seq/Grudgeborn.seq` from build_plugin.py's output (`--esp`). The stage is the voice pack:
   installed next to Grudgeborn (not part of tools/package.ps1: it's large, and cloned voices are a separate
   download). Without voice_clips.json nothing of ours is voiced.
**With feeling** (2026-12-23/24, replaces step 2 for all but the rally lines): `tools/emotion_refs.py` makes each voice type
two references from its own vanilla lines marked Anger and Fear, `data/voice_emotions.json` says which one a line gets, and
`tools/voice_takes.py gen` makes several takes a line, `pick` keeps one. Two things made the first pack sound like a machine
(user, 2026-12-24): the engine's fast 16 steps (32 is its full quality) and a pick that took whatever was brightest above
1 kHz, up to 12 dB past the actor himself. `pick` now measures each take against the vanilla reference: raised pitch counts
for it, being harsher or rougher than the actor against it.

**Other mods' names.** With NPCs Names Distributor installed, plugin/src/othernames.cpp asks it for a man's name before one
is made up: enemies (`meetStranger`) and people the player only talks to (`World::nameGiven`, gb/minds.h) go by it.

**One archive for both games** (0.1.6): `tools/package.ps1 -Se build\se` packs the 1.6 and 1.5.97 DLLs with a FOMOD
(`tools/fomod/`) that has the version found ticked.

If the coordinating merge renumbers the INFOs' FormIDs, rerun `build`: clips are kept by line id, not FormID.
Merged into main 2026-12-19 with the voice records moved to their own block, 0xA00-0xB08 (they had been 0x822..., which
the A-Life and kidnapping branches also took); the pack was staged again with the new FormIDs.

Checks: sim_test's voice block (also alone: `sim_test.exe data 10 voices`, seconds): the catalogue loads, every line
finds its own recording, name lines match their written form, finite values, race/sex limits, no clip list = text,
category picks (voice type, tags, no repeats, cooldown), and that every line the sim gives 300 men (5 taunt moments,
downed plea and kick) is recorded for the speaker's race-and-sex voice type once all clips exist (2100 of 2100).

Credits: "Built with VoiceStudio (MIT) and OmniVoice (CC-BY-NC; Boson Higgs Audio 2 and Meta Llama 3 licence terms)";
the voices are clones of Skyrim's voice types, like Mantella and CHIM; Grudgeborn and its voice pack stay free.

**What only the game can tell:** that Say on the topic plays our file with lip sync for each voice type (the voice
path and the ESPFE's FormID in it), that the global-picked INFO is the one spoken (no other line slips in), that
leveled bandits' actor bases carry their voice type, that a beaten man in bleedout (yield, downed lines) and a nemesis
mid-shot (slowed time) can speak, loudness against vanilla barks, and how the clones sound per voice type.

**Not done:** the vanilla catalogue (Skyrim.esm is localized: line text needs the Strings files, which
tools/resolve_forms.py already reads; then pick lines per category key above, their FormIDs and voice types from the
voices BSA); last words as a 3D sound at the corpse; voice types outside the 38 (unique and DLC ones) fall back to text.

## Kidnappings (branch kidnappings, 2026-12-19)

A follower the player left behind can be taken by his enemies and held against him. The rules are in the core
(`core/src/world_kidnap.cpp`, `gb/kidnap.h`, data `data/kidnap.json`); the game side is `plugin/src/kidnap.cpp` with the
records in `data/plugin/kidnap.json`; settings are `Grudgeborn.ini [Kidnapping]`. Tests: `sim_test data 40 only kidnap`.

**Who.** The sim watches followers that are not with the player (`World::kidnapWatch`). The game vets them every 2 s:
not a teammate (a vanilla follower told to wait stays a teammate, so he is never taken: taking him would mean dismissing
him through whatever follower framework runs him), his cell not loaded, at least `fMinDistance` from the player (or in
another worldspace or interior), in no running story quest's alias (a quest type other than None/Misc, or an alias with
Quest Object: Serana during Dawnguard), in none of `sNeverTakeQuests`' aliases (default `RelationshipMarriageFIN`, the
spouse), not named in `sNeverTake`. Where he waits is his **shelter**: a location with `LocTypePlayerHouse` anywhere up
its chain, or one of `sSafehouses` (the Hearthfire exteriors and Severin Manor have no such keyword), is a safehouse
(`fSafehouseMult` 0.15); a city or town is guarded (`fTownMult` 0.6); anywhere else is the wilds (`fWildsMult` 1.0).

**When.** At most one roll a game day (`World::pollKidnap`, its own `kidnapRng_`: the world's stream is never drawn, so
nothing else shifts), and only after `iMinDaysPlayed`, with nobody held, out of combat and menus, and after the cooldown
(`iCooldownMin..iCooldownMax` days from the last one's end). One candidate is picked weighted by shelter, then taken
with chance `fDailyChance` x his shelter's multiplier.

**By whom, and what they want.** Three kinds, each with its own switch:
- *Ransom* (bandits): a plain outlaw chief (no outfit) and a bandit lair near the follower's hold (`kidnap.json`
  "lairs", from the vanilla bandit camps), signing as one of the gang names. Gold = 150 + 20 % of the player's purse +
  12 per player level, clamped 100..6000, x `fRansomScale` (x1.25 for a greedy chief), rounded to 25. Paying may be
  a double-cross (`fDoubleCross`, more for greedy chiefs): the price goes up by half and two days are given.
- *Bait* (a nemesis): the player's (or a follower's) nemesis, active and whole, whose power (his level, or his tier,
  plus twice his might) is above the follower's level, at a camp of his outfit (a lair for an outlaw). The demand is
  to come; a fierce temper says "come alone" more often (`bComeAlone`). At the place the sim sends him with a man
  (more if the player brought company, and the follower is hurt for it). He dead or beaten there = freed; the player
  walking away = a loss: he gains might, his men train, and a new date comes by letter.
- *Ultimatum* (an outfit): one present, not a Power, the Brood or a Horde, not one the player belongs to, that is
  Wanted+ with the player or loathes him by alignment, and holds an open camp. Its leader (or an officer) writes. It
  wants one of the camps of an outfit the player belongs to (35 %), an item from `kidnap.json` "items" fit for it
  (20 %), a **deed** (25 %, `bDeeds`), else gold (x1.3). A deed is one of the jobs the outfit offers the player
  (`data/jobs.json` "playerOffers": a contract on a rival, a camp to clear, someone to lean on or bring in), aimed by
  the job table's own target rules (its enemies, rivals, the camps it wants gone), created as an Active `PlayerJob`
  with no pay (`PlayerJob::kidnap`); it takes none of the player's job slots and the kidnapping's deadline is its
  deadline. Done, it moves the player's standing as that job does (`data/alignment.json` "jobs", kept word) and its
  target may find out who did it; the follower is let go on the next hour, unless they double-cross
  (`fDeedDoubleCross`) and want gold as well. The target is drawn with `kidnapRng_` swapped in for the world's stream.
  Giving up the camp hands it over (`campTaken`), and the outfit that held it thinks less of the player (regard -25).

**The letter** is a `LetterKind::Ransom` in the captor's voice, signed by him (`Letter::signer`), sealed by his outfit;
the courier finds the player anywhere for it (`Simulation::urgentMail`), not only in town. The deadline
(`iDeadlineDays`) runs from when the letter is read, so a player far from the courier is not punished for it.
The journal quest `GB_Kidnap` shows it from then: its name and objective text are set from the view, the marker on the
captor's place (on the captive once the player is close), the deadline in `GB_KidnapUntil`.

**Held.** The plugin moves the follower to the place (its boss chest, else its map marker), puts him in
`GB_KidnapHold`'s Captive alias (`GB_KidnappedFaction`, a stay-put package that ignores combat), in the captors' game
factions (so they don't kill him), Aggression 0, PotentialFollowerFaction rank -1 (no vanilla "follow me"), and plays
the bound-on-knees idle when his 3D loads. All of it is noted in the co-save (`KDNP`) and undone on release. Follower
frameworks are not hooked: one that recruits by its own dialogue might still offer it (untested with NFF/EFF).

**At the place.** A message box offers the demand (pay / haggle once with Speech / leave the item / give up the camp /
not now); standing by the captive offers to cut him loose (sneaking or fighting, the sim words it). The gold or item
is taken from the player only when the sim accepts.

**Missed deadlines** (`kidnapMiss`), each with `iGraceDays` more and a new letter: first hurt (`bInjure`), then moved
to another of the captor's places or sold to another gang (`bMove`; the plugin moves the actor when `placeSerial`
changes), then killed if `bHardcore` (off by default), else held for good with no more deadlines. The captor's camp
lost to someone else moves him too, or he gets away in the confusion.

**After.** Freed or released: hurt badly if he was injured, rattled (Confidence -1 for `iRattledDays`), a stronger bond
when the player freed him, a personal grudge against the captor (hatred, which can make a follower's nemesis), and the
captor's outfit's heat on him. The chronicle and the news carry the taking ("kidnap" notices for the player's side).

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

**When something happens: notices.** Only what touches the player reaches the screen, as a styled notice that slides
in, has a small icon and an accent colour by category, a title and one line, and fades after `fSeconds` (5 s). Up to
three stack in the corner the player picked; a Major notice is a banner up top instead (half as long again); a Prompt
(a beaten man at your feet, a reward in hand, a letter just sent) shows at once with a pulsing edge and stays until it
is answered (`ui::NoticeDone`, `gbNoticeDone`) or 8 s pass. Without Magelight UI, or with a menu up, the same line goes to
the game's own notifications.

*Categories, in data.* Every notice has a key; `data/notices.json` is the catalogue: label, group, icon, accent, level
(minor = history only, normal, major, prompt), `important` (kept by "important only"), `urgent` (may show in combat),
`more` (how repeats merge: "and 2 more rumours"), `section` (what a history row opens) and `when` (who sends it). A
key not listed falls back to its prefix (`lead.x` -> `lead`), then to `general`. Adding a category is one line there.

*Rules* (`gb::NoticeQueue`, core, pure, tested): at most one line every `fNoticeGapSeconds` (4 s); five waiting at
most, the oldest normal one dropped past that; Major lines jump the queue; lines that waited 45 s (banners 120 s) are
old news; repeats of a category with `more` merge into the line already waiting; the same text twice is dropped.
Nothing during dialogue, menus or loading; in combat only `urgent` categories (the rest wait out the fight). The
player's settings decide the rest: a category switched off is dropped; "important only" and "off" (and `bQuiet`)
send lines to the history only; prompts always show.

*Relevance* (`gb::noticeFor`, for chronicle entries): the player's own grudges, nemeses, jobs, defeats, deeds and the
gear taken from him; the title when someone beats him; deaths of people he has met or knows of; wars, truces,
alliances and new leaders of outfits tied to him (heat 10+, or owing him); wipe-outs, last stands and omens always.
The world's daily life and the player's own kills stay in the Chronicle.

*One entry point.* Core code calls `GameApi::notice(NoticeMsg{ .key, .text, .person })`; plugin code calls
`ui::Notice(key, text, person)` (the old `ui::Notice(text, level)` still works and becomes `general`/`system`).
`person` makes the history row open his page. Keys for the branches not merged here, to use when they are:

| Branch | Keys |
|---|---|
| interrogation-leads | `lead.added`, `lead.deadline`, `lead.foiled`, `lead.failed` |
| faction-raids | `raid.planned` (only raids on outfits the player is tied to) |
| war-checkpoints | `checkpoint.ahead` (urgent: shows on the road in a fight) |
| player-reputation | `rep.shift` (merged), `rep.band` |
| player-membership | `rank.gained`, `rank.lost`, `leader.job` |
| npc-recruitment | `known.recruited`, `known.turned` (someone the player knows) |
| vampire-hunger | `known.turned`, `known.killed` |
| player-story | `story.added` (merged) |
| letters, news, favours | `letter`, `rumour`, `debt.called`, `job.offered` |

Already wired: `nemesis.near`, `nemesis.crushed` (a nemesis beaten in a fight `rules::closeness` calls utterly
one-sided, under 0.25: most of the player's health kept and over quickly; a banner, whether he is finished or spared,
with what became of him), `nemesis.drinking`, `funeral`, the chronicle keys above, `camp.turned`, `camp.alert`,
`caravan`, `favor`, `betrayal`, `mercy`, `blessing`, `learned`, `xray`, `job.done` (the reward), `system`.

*History.* The menu's Notices section lists the last 60 (newest first, with the game date), marks those that never
reached the screen, and opens the man's page or the category's section. It is kept for the session, not in the save.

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
- **A person's page** (A on a card; laid out anew on 2026-12-28, "What stands behind the page"): who he is (role, race, age, temper, trade, faith, home), ties as tagged rows,
  marks, then what he holds against the player (hatred, grudge, threat), what he remembers, meetings / beaten /
  spared / scars as number tiles, and his story by year. B or Back returns to the card it came from.
- **Nemeses**: a list on the left, the chosen one's face, grudge and record on the right. **World**: the chronicle
  and the camps. **Followers** (0.1.6): one at a time on the strip, his live figure beside his level, race, class,
  health and weapon (read from his actor, `MenuJson` in ui.cpp), what he did, what each hold says of him, whom he
  hates and who swore to make him pay; and "While you were away": the chronicle's lines that name him, and his own
  deeds, from the last time he and the player were apart (`Follower::leftAt` / `backAt`, set when he is dismissed and
  taken along again; an older save uses the day he was last seen). Only what the log holds is told, nothing is made up.
  His figure's "person" is `kFollowerFigure | id`; portraits.cpp keeps a still of him too, for when he is far away.
  **You**: titles, standing per place, companions, debts, and the player's record as tiles; who holds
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
the nemesis title card (and prompts). Notices have their own section, `[Notices]`: `sShow` (all | important | off),
`sPosition` (topleft | top | topright | bottomleft | bottomright), `fSeconds`, `sTalkPosition` (those and bottom) and
`fTalkSeconds` for the balloons people speak in, and `<key>=0` for any category. The
menu's Settings tab sets all of it, a switch per category included, and writes `GrudgebornUI.json` next to the data.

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

**Discovering an outfit** (the user, 2026-12-17: not all factions are hostile, so fighting can't be the only way;
world_discovery.cpp). The Hierarchy lists an outfit once the player knows of it (`Outfit::known`, saved), and then its
whole tree: those he hasn't met stand black under "Undiscovered". No outfit is known from the start, not even the
famous ones (the armies, the Thalmor, the holds: the user, 2026-12-19, "talk to a member or encounter them"); their
famous leaders are still known by sight once the tree shows. He learns of an outfit by:
- *talking* with one of its people: any conversation (GameEvent `Talked`, from the dialogue hook in jobs.cpp); a man
  the world knows is met as well;
- *joining it in the game*: the player is in one of its `factions` (and all its `alsoFactions`), sent with his renown
  (`PlayerRenown::factions`);
- *its quest line*: a step of player_story.json's `line` equal to outfits.json `storyLine` (default its `storyWar`;
  the College, the Thieves Guild and the Dark Brotherhood name theirs; the Silver Hand has none);
- *hearing of it*: an innkeeper's rumour or a broadsheet that speaks of its people, a letter from one of them;
- *crossing it*, as before: heat, a debt between them, one of its people met (the hourly sweep).
Each discovery writes "You learned of <outfit>: <how>." in the chronicle and shows the "Faction discovered" notice
(notices.json `faction.found`, group Factions, opens the Hierarchy). An older save knows what it knew, without notices.
A save from when fame was enough (no `discovery` key, 2026-12-17..19) forgets the famous outfits it never learned of
(no "You learned of" line), and quietly finds again those it crossed, met or followed the quest line of
(`World::forgetFameOnly`).

The Hierarchy page has a Tree / Lineup button at the right of its bars (the user, 2026-12-28; also T, or Y on a pad, and a
click on the hint at the foot).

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
- *Per slot* (`card0`..`card3`, `person`, `you`; four live at most): the page sends `gbFigure` with the slot's size in
  device pixels (CSS px x devicePixelRatio), its corner radius and his light; the plugin calls `OpenPerson` then
  `SetStage`. "shown" carries the slot's image URL, which the page puts in an `<img>` filling the slot under its name;
  "ended:..." or a false `OpenPerson` sends his stored figure (`FigureFor`), drawn in the slot; none: his name only.
  The answer comes back as `gbFigureState`.
- *One floor*: stored figures share one scale with the feet at the picture's foot (to be confirmed with
  mod-197470-compat), so one factor per page, from the tallest `standingPx`, keeps true relative heights.
- *Housekeeping*: leaving the lineup or the page closes its slots (`gbFigureClose`), layout changes re-send the
  slots' sizes (`gbStage`, on resize; the image follows), and every way the menu closes (B, Esc, Tab, the menu key, Start, a load, UI mode ending) closes
  the slots and calls `Show(false)`; opening calls `Show(true)`.

**The look.** (The classic theme; the backdrop is now the scenes' below.) Skyrim's palette, CSS only: smoke-blue backdrop with mist at the edges and a
vignette; bone-white text; aged gold for rules, frames, rank labels and the threat diamonds; dragon-blood red for
hatred; frost blue for debts; the title in a spaced serif (Sovngarde or Trajan when installed, else Georgia), the rest
in Futura Condensed when installed (else Bahnschrift Condensed, which every Windows has). Letters are shown on parchment.

**What stands behind the page** (the user, 2026-12-28, after Assassin's Creed Odyssey's mercenary and cultist screens and
KOTOR's character sheet: their mood, none of their art). `scenes/scenes.css`, the same scenes in every theme; `sceneOf()` in
menu.html sets `<html data-scene>`. The scene fills the page between the line under the bar and the one over the foot,
edge to edge (`#scene`, `placeScene`); the bar and the foot keep the chosen theme's own backdrop, like a frame round it
(the user, 2026-12-28):
- *wall*, the lineups only: Alduin's Wall over a stone floor in a very dark blue, shown a third darker than its picture (`--dusk`).
  16:9 shows nearly all of the Wall too, going off into the dark at the sides, as an ultrawide does (both the user). No boxes round the people; the track under
  them has a fixed height, so their feet are at one height on the page, on the picture's floor. Each has a faint light
  coming down on him and a soft shadow at his feet; the chosen one's light is stronger.
- *hall*, a person's page and a follower's: the nave of a Nordic barrow with a word wall at its end; the text's side is darker.
- *A person's page* (`personScreen`) follows Odyssey's cultist page (the user): his name at the head of a narrow column of
  one-line rows with round signs (toward you, what you know of him, about him, on record), and the row picked opens a card
  beside it with all there is to say; the figure, close, fills the right down to the line at the foot. Up / down or the
  mouse picks a row, left / right reads on in a long card, Back is in the footer. The tab he was reached from stays lit.
- *none*, everything else (the tree, letters, settings ...) and Reputation: the theme's own page and colours throughout.
  A plain blue haze over the tree left the theme only at the borders (the user, 2026-12-28). On Reputation only inside the player's frame are there
  smoke, light and mist round his figure (`aura(t)`). Up to 150 either way bare
  grey smoke; below, a fire's glow with soot and embers; above, blue with shafts of light and motes; the further, the
  stronger. Mist lies before his feet in all of them. The slider is a bent bow in the theme's own
  colours (`bendTube`).
- *Light on the figures.* Phantasm offers lighting presets but no light to place, so the light from above is made from the
  keyed picture: what has nothing of the figure right above it (helmet, shoulders, a shield's rim) keeps its colours, the
  rest falls into a cool shadow, darker to the feet; someone undiscovered is a black shape with that rim. Twice, to be
  kept alike: liveview.cpp's shader for live figures, `lightStill` in menu.html (a canvas) for stored ones. The page
  sends the light as the slot's `fill` (`liveview::SetStage`): "top:1" in a lineup, "top:0.3" on his page (seen clearly,
  fading out at the foot, where the close view cuts him off), "back:#rrggbb" for the player. The image is see-through
  round the figure.
- *The pictures* come from `tools/backdrops` (Python and Blender; each file says how to run it). The hall is modelled
  there. The Wall is a render of the game's own mesh and texture (skyhaventempletemplayout01.nif, skyhavenremanswall02),
  the latter from Cleaned Skyrim SE Textures (Nexus 38775, free to use); only the finished picture is shipped, no game file.
- *Unverified in game* (seen in a browser, with stored pictures): the live figures' light and see-through ground, whether
  live figures' feet meet the floor, and what the drifting smoke costs in Ultralight.

**Controls.** Mouse; keyboard: arrows move between cards, Enter opens, Esc goes back or closes, Q/E switch outfit, V
the section, T the lineups, Z/C the lineup's page, the menu key closes; gamepad: d-pad moves, A opens, B goes back or
closes, LB/RB switch outfit, LT/RT turn the lineup's page, Y switches to and from the lineups, View the section, Start
closes. While the menu holds Magelight's UI mode the game's input events don't reach the plugin, so it reads the pad
from XInput itself (PadPoll, 120 Hz, only while the menu is open) and sends buttons as `gbPad` (W3C numbers) and the
d-pad / either stick as one direction (`gbStick`, repeated by the page while held); Magelight's own gamepad layer
stays off for the menu. The page shows pad or keyboard names (`gbInput` says whether the menu was opened from the
pad).

**How it is built.** Everything the UI shows is a read-only view on the `Simulation` seam (`gb/ui.h`,
`core/src/ui_views.cpp`): `nameCard`, `titleCard`, `nemesisList`, `personPage`, `factionList`, `chronicleRows`,
`ledgerRows`, `followerRows`, `playerPage`, beside the existing `letters`, `correspondents`, `standings`, `camps` and
`xrayText`. `ui::menuJson` and `ui::menuBook` build the menu from the seam alone, so another backend gets the same
menu. The holds the player has visited are saved (`player.visited`). sim_test section 10 checks the views.

The painter is **Magelight UI** (HTML/CSS pages for SKSE on Ultralight, MIT, github.com/Severause/MagelightUI; in the
LoreRim list). It was picked over a Scaleform SWF because the pages are plain HTML (`ui/Magelight/Grudgeborn/hud.html`,
`menu.html`, `icons.js`, deployed to `Data/Magelight/Grudgeborn/`) that can be written and diffed here, with no Flash
tool chain. Its API header (v4, from Magelight 1.10.0) is vendored unchanged as `plugin/src/third_party/MagelightUI_API.h`.
The plugin registers the mod `Grudgeborn` (`RegisterMod`) and makes two fullscreen views from the pages' absolute paths
(`CreateViewEx`): `hud` (layer Hud, click-through, always there, shown while the world is on screen) and `menu` (layer
Panel, hidden until opened, prepainted). Opening the menu asks for UI mode with the pause flag (`RequestUIMode`), closing
releases it (`ReleaseUIMode`) and hides the view; UI mode ending any other way (a load, render death, another exit) closes
the menu too (`UIModeExited`). The page captures Escape (`SetEscapeCapture`): Escape and the pad's B go back a page or
close. The pages call the plugin through JS listeners (`RegisterJSListenerEx`), which fire on Magelight's render or page
thread and post their work to the game thread with `PostGameTask`; the plugin calls the pages with `InteropCall`.
Requires Magelight 1.6.0 or later. It is a soft dependency: without it (or `[UI] bUseMagelightUI=0`), lines and the
title card use the game's notifications and the menu opens in the Book Menu (the broadsheet's reader). A tab in the
vanilla Journal would need the Journal SWF edited; not done. (History: the UI moved from PrismaUI to Magelight UI on
2026-12-14.)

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
closing the menu and the pad read from XInput (`gbPad` / `gbStick`) while the menu holds UI mode, the live views' texture images (drawn from an engine menu's PostDisplay while Magelight's pause is up), any figure at all until mod-197470-compat is wired, Magelight making and showing the views at all, the name card on hostile
actors, the title card's line-of-sight test, and whether the game's fonts reach Ultralight (otherwise the fallbacks).

## The meeting: a nemesis comes for the player (branch nemesis-intro, 2026-12-09)

From `docs/NEMESIS_IDEAS.md`, proposal 1. Built on grudgeborn-menu (merged into this branch): its title card is the
moment.

**Found where he lives** (2026-12-26). A nemesis the player walks up to himself, within 20 m and in sight, is introduced the
same way (`LookForNemeses` in `ui.cpp`), the same one at most every 72 game hours. It starts no fight.

**What he says** (`core/src/world_taunts.cpp`, `gb/taunts.h`, `data/taunts.json`). Lines in the data, our own words,
by moment: `intro` (he has come for the player), `join` (the same, while the player is already fighting), `hurt`
(first below a third of his health), `yield` (beaten down), `lastWords`. A line may ask for tags; `World::tauntTags`
reads them off his record: meetings (`first`, `again`, `often`), what passed between them (`beatPlayer`,
`beatPlayerOften`, `beaten`, `beatenOften`, `spared`, `robbed`, `kicked`, `insulted`, `shotAt`, `horse`, `kinKilled`,
`resentedDebt`, `holds` something he took), his marks (`scarredFace`, `oneEye`, `limp`, `maimedHand`, `brokenJaw`,
`burned`, `scarred`), `cameBack` from being left for dead, `title` (he holds the Dragonborn-Breaker's title), and who he
is (temper, race, hate, rank, quirks, `faith:<god>`, `outfit:<key>`, `kind:<kind>`). History tags count double against
who-he-is tags; the most specific lines win (the two top tiers are kept, the top one weighing three times), so a man
the player burned talks about the fire, not about being a Nord. Placeholders fill in the player's name, his scar, the
kin the player killed, the thing he took, the meeting count...; a line whose placeholder has nothing to say is skipped.
The pick is a hash of the world seed, the man and his meeting count: the same meeting gives the same line, the next one
may not. `ui::TitleCard` carries `taunt` and `join`; `Simulation::taunt(gameRef, moment)` gives the fight lines.

**In game** (`plugin/src/intro.cpp`, `[Intro]` in Grudgeborn.ini). When the menu's title watch sees him (leading the
encounter, in sight, within 60 m), `intro::Begin` decides:
- **Out of combat: the camera shot.** Controls locked (movement, looking, fighting, POV, jump...; menus stay), time at
  0.3x, the game's free camera (`PlayerCamera::ToggleFreeCameraMode`) glides 0.9 s from the player's view to its place,
  holds 2.8 s, creeping a little closer, and glides back 0.6 s (real seconds, counted in frames shown: a pause doesn't
  count). A hook on `FreeCameraState::Update` (vtable 3) moves it every frame and only acts while a shot runs. The HUD
  view closes black bars, darkens the edges (`fEdgeDarkness`), shows his card low between the bars and his line as a film
  subtitle in the lower bar; a deep note sounds (`bSound`; the record GB_NemesisIntroSD, `data/plugin/intro.json`).
  `sMove=cut` goes through black instead of gliding (only with the HUD page there to paint it). At most one shot per 30 s;
  none when mounted, in the air, in a killing blow, in dialogue, past 50 m, while time is slowed already, or when a scene
  has the controls.
- **Four shots** (0.1.6, user 2026-12-25): his face (three-quarter), from low down, the whole of him, and from behind him
  with the player in view (third person only, 3-20 m apart). His temper weights them (the proud from below, the cold from
  behind and with a slower, quieter approach, cowards from afar...), chance settles it, and never the same twice
  running; `sShot` holds it to one. The camera stands where a ray from his head finds it clear of walls and ground, on
  either side of him, and not in the player's back; if nowhere fits, another shot, or his face from closer by; if
  nothing at all fits, no shot. Measured from where he stands and how high his eyes were at the start, both smoothed, so
  neither his bobbing head nor the player moves the picture; the ray is cast again every frame and draws the camera in.
- **Already fighting: no interruption.** No camera, no slowed time, no lost control: his card comes in small at the
  top, his `join` line as a shout, and a sting (`UIQuestNew`). **A big rival** (`TitleCard::rival`: murderous hate, a fourth
  meeting, a leader, or the title's holder) also gets a **glimpse** (`bFightShot`): the same shot in one second at half the
  shot's time scale, dark edges but no bars; at most one in five minutes and one in fifteen for the same rival, 2.5-20 m
  off, never with less than 40% health. A blow at the player ends it that instant.
- **Nothing is left behind.** While a shot has the controls the player is invulnerable (`defeat::Guard`, the same flag as
  after a defeat) and can't save. It ends early when the player is hit, downed or in a killing blow, he dies or unloads, a
  conversation, a loading screen or the main menu opens, the camera is taken, or no frame comes for 1.5 s; before a save
  loads it is ended first (`kPreLoadGame`). Given back are only the controls it took, and the time scale only if nobody
  set another meanwhile.
- **In the fight:** his `hurt`, `yield` and `lastWords` lines, fetched when he arrived, as subtitles when the moment
  comes (checked twice a second).
Without Magelight UI the card and lines go to the game's notifications and there are no bars.

**External mods considered.** BossCinematicIntro (in LoreRim) does a similar shot, but only for actors its boss lists
name (TrueHUD/TDM INIs: races, base NPCs, location ref types; LoreRim's curated list removes the Boss ref type), and it
offers no way for another plugin to start one, so Grudgeborn drives its own camera (looked at again 2026-12-25: its
entrance sound is CC0 and used here; none of its code was read or used). TrueHUD boss bars for nemeses need
TrueHUD's plugin API header (not vendored yet): a follow-up.

**Voiced** (see "Voices"): intro, shout, hurt and yield lines in his own voice type; last words stay text (the dead
can't Say). **Not done:** an idle for him
during the hold, Phantasm's live portrait in the corner for the in-combat case (when mod-197470-compat is merged).

**Unverified in game:** the free camera's angle order and pitch sign (`bSwapRotation`, `bInvertPitch` if it looks the
wrong way), the four shots' framing, that no body is in the way of the ray, the sound's level, that toggling the free camera keeps the HUD view drawn, that `SetControlsState` restores exactly, the
time multiplier restore when Slow Time was active, and whether `GetLookingAtLocation` gives his eyes on spawned actors.

## The chain of command: who answers to whom, bodyguards, shield-brothers, rivals (branch nemesis-intro, 2026-12-09)

From `docs/NEMESIS_IDEAS.md`, proposals 2 and 8 (`core/src/world_chain.cpp`).

- **Who answers to whom** (`Person::under`, saved as "under"). Captains answer to the leader, lieutenants to a captain
  (the one with the fewest men, of their own race if one is free), soldiers to a lieutenant, or the next rank up when
  that one is empty. A link that still holds is kept, so the tree changes only when the outfit does. Set after every
  shake-up; a daily pass repairs links broken by deaths and departures (and fills them in for older saves).
- **Bodyguards** (`Person::guardOf`, saved as "guard"). A leader keeps up to two, a captain one about a third of the
  time (decided at a shake-up): soldiers, the loyal and the quick to violence first, never a nemesis or a cripple. A
  bodyguard answers to his master and rides with him: `World::bringSworn` puts him first in the crew of any encounter
  his master leads. Broods, hordes and the Powers keep none.
- **Shield-brothers** (`BondKind::Sworn`, appended to the bond kinds). At a shake-up, two friends, brothers or cousins
  of the same outfit may swear to stand by each other (one each; never cowards or traitors). When one leads an
  encounter, the other comes into the fight 9-21 game minutes later, about two times in three (`EncounterRequest::late`,
  sent by the sim once the fight is on, 40-70 m out, with a Major notice: "X has come to stand by his shield-brother
  Y!"). When one dies at the player's hand, the other takes up the grudge at once and always, past his breaking point,
  and says so ("swore over the body of his shield-brother"). Taunt tags `bodyguard` and `sworn`, placeholders
  `{master}` and `{brother}`.
- **Rivals crash the fight** (proposal 8). When a nemesis comes for the player, about one time in eight another
  nemesis of a different outfit comes too: one with a Rival bond to the lead (four times as likely), or one last seen
  in the same hold. A rival goes for the lead as well as the player (`SpawnRequest::targetRef` = the lead's actor).
- **Dice of its own.** The chain rolls from a hash of the world seed, the people and the hour, not the world's random
  stream, so adding it changed no other system's sequence (the sim tests that hang on particular rolls still pass).
- **In the menu.** `ui::ChainLink` gains `under`, `guardOf`, `sworn` and `role`; each rank's cards sit in the order of
  the men they answer to; bodyguards and shield-brothers carry a small mark ("Guard", "Sworn"); the selected card's
  note says whom he answers to or guards and his shield-brother, and lights his officer (solid), his men (dashed) and
  his shield-brother (blue).
- **Measured** (sim_test, 8 days after genesis): 483 of 485 men answer to someone above them, 51 of 55 leaders keep
  bodyguards, 44 shield-brothers.
- **Unverified in game:** late arrivals placed 40-70 m away while the player fights (nemesis-travel, when merged, may
  want them brought in as journeys instead), a rival's `StartCombat` on the lead.

## Coming back wrong, and making death stick (branch nemesis-intro, 2026-12-09)

From `docs/NEMESIS_IDEAS.md`, proposal 5 (`core/src/world_comeback.cpp`).

- **Unsure deaths.** Anyone the player kills who could have gone down has 0.2% luck (`kCheatDeath`, by temper). A *nemesis* the player
  cut down in the fight and walked away from also has his grit: 1.5% more (8% until 2026-12-23) (`kComebackNemesis`, by temper), halved for
  every time he has already come back (`Person::returns`). It uses its own hashed dice, so other systems' sequences
  don't change. Finishing him where he lay (the mercy choice "kill") is sure against grit: only the plain luck stays.
- **Sure deaths.** The plugin reads the dying actor at the death event's start: a soul trap effect on him, or an
  active hostile fire effect (resist variable ResistFire). Either, when the player's side killed him, makes the death
  sure (`GameEvent::soulTrapped` / `burned` → `World::deathConfirmed`, kept for that one `recordDeath`), and a nemesis
  or a returner gets a closing line in the chronicle ("X's soul is in your gem. He will not be back.").
- **Beheadings and lost limbs** (2026-12-23). A head can come off in the killing blow, moments later, or on the corpse,
  so the world keeps the player's latest kills (`freshBodies_`, 16 at most, not saved) and the plugin
  (`plugin/src/severed.cpp`) looks at them every tick (`bodiesToCheck`): for an hour of game time, or for as long as the
  man is presumed dead. It asks Next-Gen Decapitations and Dismembering Framework through the script functions they
  publish, reads Skyrim's own beheadings from `ExtraDismemberedLimbs`, and takes a bone shrunk to nothing as gone.
  No head (`bodySevered`): dead for good. If he was going to crawl away, that is undone and his death goes the usual way
  (his murder case, contracts, titles), except that his kin aren't told twice (`KillCase::kinTold`). He is
  `Person::headless`: no Briarheart rite, no thrall. A nemesis gets a closing line. An arm or a leg gone: if he crawls
  away, or is spared on his knees (`MercyReport::severed`), he has the maimed hand or the limp for certain. A man on his
  knees without a head (the mod took the blow that beat him for a killing one) dies at once.
  *Unverified in game:* the mods' answers, and what Dismembering Framework does with a blow that only beats a man down.
- **Coming back changed** (when wakeBiding reveals him): a Forsworn comes back a **Briarheart** (60%); a man his
  Power favours (25+) through a **bargain** with it (50%); anyone may be **turned** by vampires who found him (12%);
  else **scarred**. Saved as `returns` and `returnedAs`; a story line; a chronicle line naming it. Taunt tags
  `returned:briarheart` / `bargain` / `turned` / `scarred` and `cameBackOften`, with their own lines.
- **Measured** (sim_test): of 300 nemeses cut down, 29 crawled away and all 29 were back within 60 days; soul-trapped,
  none. 400 executed nemeses: 5 lived (plain luck, as before).
- **Not done:** the change shows in his record and his words only. A Briarheart's look, a vampire's race or powers,
  a Prince's mark in game wait for combat traits (proposal 3) to turn `returnedAs` into effects.

## Death threats (branch nemesis-intro, 2026-12-09)

From `docs/NEMESIS_IDEAS.md`, proposal 7 (`core/src/world_threats.cpp`). It builds on the threat letter courier-letters
already had (`LetterKind::Threat`), so there is no new menu: the stakes come from what the answer means.

- **Taking it as a death threat.** When the reply to a threat reaches the player and it angered him, or a proud man
  or a hothead shrugged it off, he takes it as a death threat (`Person::threatenedAt`, saved as "threatened").
  Frightened men (backed off, quit the life) are untouched, as before.
- **By temper.** Cowards pay others to come (they become schemers at once). The cold lay an ambush: when they lead an
  encounter it brings two more men and is a road ambush or a sniper. Everyone else comes in person: grudge to his
  breaking point plus 10 (a nemesis), no resting, a gear step ("readied"). Each gets a story line and a chronicle line.
- **When he comes.** He sets out by himself (`World::threatDue`, Nexus 2026-12-26; before, only the tension decided, which
  builds out of doors in small steps): the longest-threatened first, one every `kThreatGapHours` (12), wherever the player
  is, never by proxy, again if he gave up on the road. Once he has got there (`Person::threatMet`, saved) he is done until
  a new threat. He also weighs 6 more among the nemeses who might come; his shield-brother always comes (not two in
  three); his bodyguards ride with him as always. Taunt tag `threatened` with its own lines ("I got your letter").
- **Kill him anyway.** "You promised X death in a letter, and kept your word." His outfit's heat rises 10 and every
  man of it gains 0.25 stress (the stressed snap, desert or quit by the rules already there).
- **Not done:** a note pinned to his camp's door (needs an activator and a placed note), a better gear drop on his
  body (the game side of gear).

## Shame and madness (branch nemesis-intro, 2026-12-09)

From `docs/NEMESIS_IDEAS.md`, proposal 9 (`core/src/world_shame.cpp`).

- **Shame** (`Person::shame`, saved). Each time the player beats and spares a man: 1, +1 robbed, +1 kicked, +0.5
  disarmed, all doubled when his own men saw it. It fades by 0.03 a day.
- **Losing the seat.** An officer at 3 or more loses his seat at the next daily round: one rank down (a leader's seat
  is left empty for the next shake-up), 3 shame spent, his grudge up 15, a story and a chronicle line. A man with 1.5
  or more shame is never raised by a shake-up ("no one follows a man they saw shamed").
- **Madness** (`Person::mad`, saved). Past 8 shame, each shaming has a 10% chance (20% for the proud) to break him: a
  new epithet ("the Babbler", "the Laughing", "Moon-Touched"...), might +2, a chronicle line. In the fight he is
  frenzied (combat traits). Taunt tags `mad` and `shamed`, with lines.
- **Measured** (sim_test): 14 of 14 proud captains spared, robbed and kicked before their men lost their seats; after
  five such shamings 10 of 14 went mad.

## Combat traits (branch nemesis-intro, 2026-12-09)

From `docs/NEMESIS_IDEAS.md`, proposal 3, the first part (`core/src/world_traits.cpp`, `plugin/src/traits.cpp`).

- **Read from the record, not stored**, so they grow with his history: `fearFire` (his fear, or burned once),
  `fireScarred` (burned and back from the dead, or scarred twice: resists fire, no longer fears it), `fearFrost`,
  `fearShock`, `unbending` (Proud or Loyal: never afraid), `briarheart` (+30% health), `bargain` (+25 magic
  resistance), `weakFire` (turned), `weakPoison` (drunk or skooma), `rage` (the player killed his kin or friend: +25%
  damage), `mad` (+20% damage, frenzied). At genesis 215 of 300 men have at least one.
- **Shown** with his blood: the person page's Resist fact ("His blood") adds each trait's line, so they are learned the
  way grudgeborn-menu's facts already are, with no new fact bit.
- **In the game.** `SpawnRequest::traits` carries the keys; at spawn the plugin sets resistances and damage as actor
  values (scaled by [Traits] fResistScale for Requiem-style load orders), Confidence 4 for the unbending, Aggression 3
  for a madman (bMadFrenzy). A man with a fear gets a hit sink entry: a fire, frost or shock hit (the spell's, or the
  weapon enchantment's, resist variable) drops his Confidence to Cowardly for fFearSeconds (5), then the ticker
  restores it.
- **Not done** (the second part of proposal 3): horn-caller, a word of power, arrow-proof, never sleeps, rage
  triggers on sight (the player wearing his brother's armour), fear of the Voice, beasts or the dead.
- **Unverified in game:** all of it. In particular whether a Confidence drop makes a man in combat run (it should; the
  game re-evaluates his package), and how Requiem's resistances stack with these.

## Second wind (branch second-wind, 2026-12-19)

A strong foe the player has half beaten may rally once a fight (`World::secondWind` in `core/src/world_traits.cpp`,
`plugin/src/secondwind.cpp`). It follows **the stars on his card** (`threatStars`, moved out of `ui_views.cpp` so the
menu and the fight read the same number), so the strength the player was shown is the strength of the rally:

| Stars | Chance | Heal | Damage | Seconds | Won't run |
|---|---|---|---|---|---|
| 1 | 10% | 15% | +10% | 15 | |
| 2 | 25% | 20% | +15% | 20 | |
| 3 | 40% | 25% | +20% | 25 | |
| 4 | 60% | 35% | +30% | 30 | yes |
| 5 | 80% | 45% | +40% | 40 | yes |

- **Traits move it:** `rage` +15% chance and +10% damage, `mad` +10% chance and +10 s, `unbending` +10% chance and
  never runs, `briarheart` +10% heal, back from the dead once (`returns`) +10% chance; a Coward -15% (and may still
  run), crippled halves the chance. Capped at 90%. Dragons, allies, aid and bodies get none.
- **Where:** his own point between 30% and 50% of his health, from his id, so the same man rallies at the same point
  every fight. Rolled **once** when his health first falls there; no rally, he fights on as he is. Never at 1 health
  (that is mercy's: on his knees).
- **What the player sees:** a heal flash (HealFXS 012FD9), the berserker's red glow for the whole rage (BerserkerFXS
  0FD7D9, the Orc power's), a rally line as a subtitle (`data/taunts.json` "rally", the new `TauntMoment::Rally`:
  appended, so older moment numbers hold) and a `nemesis.rally` notice (urgent: shown in combat).
- **What he does:** health back, `AttackDamageMult` up, Confidence 4 if fearless, and he **draws the best weapon he
  carries** when it beats the one in his hand by 15% (damage, enchanted x1.3): an heirloom, the player's things he
  took. Melee stays melee (one- or two-handed), an archer takes only a better bow; staffs and crossbows are left alone.
  When the rage ends, the damage and Confidence go back (Confidence only if nothing else changed it since).
- **Voice:** the rally is spoken in his own voice type (`voice::Line`, category `taunt.rally`, ids 226-261 in
  `data/voices.json`, 1240 clips, emotion Anger), with the text alongside as for the other taunts. It is *urgent*:
  it skips `fSpeakerCooldown` and goes ahead of the queue, so a hurt line just before never silences it. Spoken
  versions of the name lines (`data/voice_rewrites.json`): "For my blood! ...", "My brother needs me! ...",
  "Nobody touches my lord ..."; the HUD keeps the name. No recording for his voice type: text only, as before.
  The rally is shouted: its clips are cloned from `work/voices/refs_angry` (`tools/angry_refs.py`: about 10 s of each
  voice type's own Skyrim.esm lines marked Anger at intensity 50+, shouted ones first, words from the strings files)
  instead of the calm references (calm clones of these lines sounded flat; user, 2026-12-19). `REF_SETS` in
  `tools/voice_lines.py` maps a category to its reference set; the loudness follows the reference, so rallies are as
  loud as Skyrim's combat barks.
- **Tuning:** `Grudgeborn.ini [SecondWind]` scales chance, heal, damage and duration, and turns off the weapon swap
  and the glow.
- **Unverified in game:** all of it. In particular EquipObject on an NPC mid-fight (draw animation, the AI keeping the
  new weapon), the shader's look on LoreRim's bodies, and a save made during the rage (the raised damage is saved
  with him and not taken back after loading).

## Power struggles: deferred (2026-12-09)

Proposal 4 (power struggles you can see coming and meddle in) builds on the planned-events model and the action layer
(branches `planned-model` and `action-layer`), neither on main yet. Building it here would mean writing a third,
throwaway version of planned events. It waits until those land; the chain of command (`Person::under`, bodyguards)
is the part of it this branch could already give.

## The World tab: Chronicle and History (2026-12-16)

**No invented history.** Genesis still simulates `historyYears` before the player arrives (the world needs its dead,
its grudges and its wars), and those entries stay in the chronicle for the systems that read it (politics, letters,
night crimes, alliances, rumours). But the **Chronicle tab starts at `World::arrived()`**, the hour of genesis' "now"
(saved as `"arrived"`; an older save takes the hour of its old "a stranger crosses into Skyrim" line). Genesis no longer
writes "The chronicle begins" or that arrival line. Simulated news during play is only news: the simulation's misc
`EventKind::History` entries show as plain rows, never as history.

**History is canon only**, from two places:
- `data/history.json`: curated lore up to 4E 201 (the Dragon War's end, the Oblivion Crisis, the Red Year, the Thalmor,
  the Great War, the Concordat, the Markarth Incident, Torygg's death...), checked against UESP's lore pages. Where the
  sources disagree on a year, the event is left out.
- `"history"` on a rule of `data/player_story.json` (Helgen, the dragons' return, the Battle for Whiterun, Solitude or
  Windhelm, Alduin's end, the Emperor's death...): written once, the first time the game says the quest stage is done,
  with the game's date (`"by <date>"` when it was found already done after a load). `World::canonHistory()` is saved as
  `"canonHistory"`. These rules are polled with the player's story switched off too.

**Layout** (`ui::chronicleRows`, menu.html `chronicle()`): a hold filter at the top, the newest canon events as banners,
then per hold small month dividers and one line per piece of news with a small icon and only the day. Rows are coloured
only when they matter (the player's own, a death of someone who mattered, news that changes who holds what). A bare
"X is dead." gives way to the line logged the same hour that tells how; clashes between the same two outfits in one
hold and month collapse into one row (2+), and so does small news of one kind (3+: re-arming, brawls, stronghold
quarrels, hired work...), each opening to its incidents. Flashpoints read "A and B clash", the spark under it. World >
History lists the lore, then "Since you came to Skyrim".

**World log** (user, 2026-12-16: "i still wanted the regular log as well to track the events happening in game"; then:
merge the Chronicle into it). World is now World log / History / Camps. The log has two views. *All events*
(`ui::logRows`, the default): every line the simulation has written since the player came, in every hold, newest first,
as written, with hold, kind, day and hour; the newest 1000 go to the menu. *Only what you've heard*: the Chronicle
described above. Each view keeps its own hold filter.

## A-Life: squads on a road graph (branch alife, 2026-12-18)

The user's old standalone plan (`Z:\SkyrimAlife\docs\DESIGN.md`, design only, never built) is folded in here instead
of becoming a second mod: two sims over the same camps and factions would fight each other. Our own design, in the
spirit of S.T.A.L.K.E.R.'s A-Life: squads of bandits, patrols, war bands and predators live, travel, fight and die on a
graph of Skyrim whether or not the player is there, and turn into real actors when he comes near. Core:
`core/src/world_alife.cpp`, `core/src/alife_load.cpp`, `gb/alife.h`, tuning in `core/src/rules_alife.h`; data:
`data/alife_graph.json` (generated), `data/alife.json` (squad kinds, by hand over verified forms); plugin:
`plugin/src/alife.cpp`; INI `[ALife]`.

**Switched on for real 2026-12-28.** Until then no squad ever stood in anyone's game: the plugin looked XMarker up with
`TESDataHandler::LookupForm<TESBoundObject>`, which wants the exact record type and so never finds anything (`look::Up` in
`state.h` is the way). The same lookup had also kept away: remains, wrecks and dragon bones, attackers and goods of the
road carts, market stalls, roadside camps of debtors, the coffin and the pyre of a funeral, gifts, planted evidence,
arson's fire, and the spot in the street where townsfolk mill about (they stood at the door). Every form they name was
checked against the masters by type. What the review of the code that had never run changed:
- The dead and what is laid out (`Litter` in `alife.cpp`) are no longer marked deleted at once: nobody could mourn, tint
  or pick over them. They lie on, across a load too, until the player is 12000 units off (or a game day out of the world).
- A squad's man who is beaten, talked to by the player, in a scene or on an errand is left alone (`Taken`); one who joins
  the player leaves the squad and is never deleted; one with a body for life keeps it (`bodies::Dismiss`).
- A squad in a fight within 20000 units is not taken away before it is over (dragons circle wider than the 9500 limit).
- The leader's marker is a kept reference: its road runs past the loaded cells. The men are set on the navmesh.
- One fight's remains are laid out per pass (2 s).

### What it reuses, and what it adds

Grudgeborn already had the "who" and "why": outfits with men, coin, wars and camps; raids and hunts as planned events;
journeys at hold resolution; evidence; the chronicle, rumours and the broadsheet; the action layer's packages. What it
lacked was the "where" between places. A-Life adds only that:

| old plan | here |
|---|---|
| smart terrain | a **site**: a node of the graph with a Location (camp, lair, town, fort), from the masters |
| faction relations | outfits' own relations and wars (`World::relationValue`, `wars()`); outlaws vs the lawful |
| squad | `Squad`: a kind, members (health 0..1), a position on the graph, a goal, a home site |
| offline graph | `data/alife_graph.json`, baked from the masters' navmesh by `tools/bake_graph.py` |
| online radius | the loaded grid around the player, with hysteresis; caps on live squads and actors |
| PDA news | the chronicle (a new kind, `Roads`: fights on the roads, camps taken and cleared, dragons seen) and so rumours and the broadsheet |

Nothing of the old plan's ESP, alias pool, Papyrus or own co-save is needed: three unconditioned packages in
Grudgeborn.esp (`data/plugin/alife.json`), its co-save and its world JSON carry it.

### The graph (`tools/bake_graph.py` -> `data/alife_graph.json`)

Recon (2026-12-18): Skyrim has no road records, but the Creation Kit marks road navmesh triangles **Preferred**
(NVNM triangle flag 0x40). In Skyrim.esm's 12,817 Tamriel navmeshes about 52,000 triangles carry it, and drawn on a
map they are exactly Skyrim's road network. Navmesh edges and edge links (10 bytes each in this version, 12) give real
connectivity, across cells too. So the graph is baked from navmesh, not guessed from map markers:

- **Roads:** preferred triangles, joined through their shared edges and edge links, clustered on a fine grid; chains
  of two-way nodes are collapsed into edges that keep their polyline (every point a navmesh centroid, so a point on a
  road edge is on the road). Short breaks (a bridge, a town gate not flagged) are closed when walkable navmesh joins
  the two ends.
- **Wilds:** every walkable (non-water) triangle, clustered per exterior cell and per island in it (a cliff top is not
  the valley under it). Cells join where their triangles do. Wild edges are slower than roads.
- **Sites:** Locations with a map marker or a centre marker in the worldspace: towns and cities, forts and military
  camps, the camps of `camps.json`, the bandit camps of `camp_proposals.json`, animal dens and giant camps. Each is a
  node at its marker, joined to the nearest road and wild nodes. Some Locations are copies in the masters that still
  name the original's marker (Windstad Manor and Heljarchen Hall name Lakeview Manor's, Shroud Hearth Barrow names Dead
  Men's Respite's, 17 in all): `place_of()` stands those at the map marker of their own name (2026-12-29).
- **Holds:** each exterior cell names its Location (XLCN); its parent chain ends at the hold (as `resolve_forms.py`
  does it). Every node gets the hold of the cell it lies in.
- Tamriel (Skyrim.esm 00003C) first, then Solstheim (Dragonborn.esm DLC2SolstheimWorld). Read from the masters only
  (`Official Master Files - Cleaned Plugins` win, as for resolve_forms.py); LoreRim's own plugins are not read. The
  JSON is plain data: node `[x, y, z, hold, kind]`, edge `[a, b, length, kind, polyline]`, site `{node, location,
  form, kind, name}`.

### Squads (`World::alife`, `core/src/world_alife.cpp`)

- **Kinds** (`data/alife.json`): each kind names a role, an outfit (or none), its actor bases (leveled lists, checked
  against the masters with `tools/list_records.py LVLN`), size, power per member, speed, its homes and goals, and a
  daily spawn budget and a cap per hold:
  - **Bandits** (no outfit: plain bandits are no outfit): hold the bandit camps of `camp_proposals.json`, watch the
    road near them, rob travellers, take empty camps, run home when beaten. `LCharBanditMelee1H`, `LCharBanditMissile`,
    `LCharBanditBoss` (Solstheim: `DLC2LCharBanditMelee1H`...).
  - **Hold guards** (`hold_*` outfits): patrol the roads between their hold's towns and forts, clear bandit camps near
    the roads, hunt beasts that took travellers. `LCharGuardImperial` / `LCharGuardSons` by the hold's side.
  - **War bands** of outfits that hold camps (the Forsworn, the Silver Hand, vampires, necromancers, Reavers...): men
    drawn from the outfit's own `men`, from its camps, with its `forms.json` spawn bases. They roam their ground and
    fall on enemies (relation below the hostile line, a war, outlaw against lawful).
  - **Travellers and hunters**: road traffic between towns (prey for bandits and beasts). `LCharHunter`.
  - **Wildlife**: wolf packs (`LCharWolf`), bears (`LCharBearPlainsForestHills`), sabre cats (`LCharSabrecat`). Lairs
    at animal dens (`LocTypeAnimalDen`) and in the wilds of their holds; they roam, hunt (drawn to weak squads nearby)
    and go back to the lair. Predators of different kinds are rivals (a bear and a wolf pack fight when one is the
    stronger); a kind never fights its own. Bears hibernate: from Evening Star to Sun's Dawn they keep to their dens.
    (Ideas from SkyTEST - Realistic Animals and Predators, written here as our own rules; nothing of that mod is used.)
  - **Dragons** (`LCharDragonAny` Skyrim.esm 05EACF; Solstheim `DLC2LCharDragonAny` Dragonborn.esm 036135), of the
    `dragons` outfit: only once Dragon Rising (MQ104) is done (`renown().dragonborn`), at most three in Skyrim and one on
    Solstheim, lairs at the graph's dragon-lair sites (Dragontooth Crater, Autumnwatch Tower, Lost Tongue Overlook,
    Bonestrewn Crest, Shearpoint, Eldersblood Peak, Mount Anthor, Skyborn Altar; Saering's Watch; never the Throat of
    the World). Between long rests at the lair a dragon flies to a road or over a town ("A dragon was seen circling over
    Riverwood") and falls on squads it can beat; patrols and war bands fight back. Its dead come off the outfit's men
    (never below its floor); no remains are laid out for a dragon (no free souls). Online a dragon is left to its own
    flying AI, placed high over its point.
  - **Solstheim** has its own kinds: travellers (`DLC2LCharHunter`) between Raven Rock, Skaal Village, Tel Mithryn and
    Thirsk, staying some hours in each town; wolves, ice wolves, snow bears (hibernating) and bristlebacks with lairs
    out in the wilds (its "dens" are Frostmoon Crag, the werewolves' camp, and two barrows, so they are not used);
    ash spawn (`DLC2LCharAshSpawnAll`) out of Ashfallow Citadel and Fort Frostmoth; one dragon (Saering's Watch). Its
    bandit camps are all the Reavers' (`camps.json`), so its outlaws are Reaver, Riekling and cult war bands; plain
    bandits (`DLC2LCharBandit*`) move in only where the Reavers lose a camp. Its graph (744 nodes) follows the real
    roads (the southern loop, the road north to Skaal Village, the east coast to Tel Mithryn); the snowy north-west
    has none and is crossed on wild edges. Routes between its towns are 1.3x-1.7x the straight line.
  - **Toughness** per kind divides the damage it takes: a dragon (8) is not one man; bears 2.5, sabre cats 2.
- **Position:** on a node, or on an edge at distance `t` from its start. World coordinates come from the edge's
  polyline. Moving is continuous in game hours: the hourly round moves everyone, and the plugin moves squads near the
  player more finely between hours, so an online squad and its record agree.
- **Travel:** A* over the graph, road edges at full speed, wild edges slower (rules). Speed in game units per game
  hour, from a walking speed in units per real second times the game's real seconds per game hour (the plugin passes
  the timescale), so a squad walks as far offline as its men would online.
- **Goals by weighted utility** (re-weighed when a goal ends and every few hours): Hold (stay at home), Patrol (a
  route of road nodes), Travel (to a town or site), Watch the road (bandits sit on a road edge near their camp), Take
  a camp (an empty one), Clear a camp (lawful, near roads and towns), Hunt (predators, toward weak squads), Raid march
  (see raids), Return home. Each weight is a rule times what the squad sees: its strength, morale, how far, who holds
  what.
- **Encounters:** hostile squads within reach of each other (rules) and not online fight by numbers: power =
  sum(member health) x kind power, a few rounds with randomness; losers take damage, rout (run home) or die. A fight
  leaves **remains** at the spot (bodies by kind, for a few days) and maybe a chronicle line.
- **Deaths:** members die and stay dead. A war band's dead come off its outfit's `men`; an outfit squad never draws
  men below its outfit's floor. A squad with nobody left is gone.
- **Named deaths** (user, 2026-12-18: "let off screen fights killed named npcs too"): each dead member of an outfit
  squad (patrols, war bands, raid parties; not dragons) is one of the outfit's named people with `kNamedDeathChance`
  (0.15, under a war battle's 0.22): one from the hold the fight was in (`lastSeenHold`), never its leader, a man away
  on a journey (after the player), the player's nemesis (his to settle), a locked lore officer or a wipeable outfit's
  last seats (`shieldedFromSim`). As in `killMembers`, a share are only wounded (an injury and a line in his story)
  and a patron may spare him; the rest go through `recordDeath` (kin, titles, jobs, raids, membership). The fight's
  chronicle line names them ("(X and Y among the dead)") and is always told, past the day's cap. His body lies among
  the remains as himself: a corpse of his own base (his outfit's list if never met), by name, in his kit; not his
  kept body (bodies.cpp), which goes once he is dead. A hold's guards are toned down (user, 2026-12-19: "toned down
  named guard deaths"): their dead are named only at `kNamedGuardChance` (0.04), and a hold loses at most one named
  guard (killed or wounded) in `kNamedGuardDays` (4; saved as "guardFell"). About 6 a week across Skyrim in the
  tests, half of them guards (10 before, mostly guards).
  INI `bNamedDeaths=0`: off-screen fights take only nameless men.
- **Population:** each kind has a daily budget of new squads per hold and a cap per hold. They appear at their homes
  (a camp they hold, a lair, a town or fort), never inside the player's online radius. Seeded at a new world, and on
  the first day of an older save.
- **Determinism:** squads roll on their own `Rng` (saved), so the rest of the world's draws stay as they were.

### Who owns what (no clash with the camps and wars)

- **Outfit camps** (`camps.json`): `world_camps.cpp`, the wars and the raids own them. A-Life takes one only through a
  raid of its own making ("for the ground", below), settled by the raids' own rules. A squad
  whose home camp changed hands goes to the nearest camp its outfit still holds, or breaks up. Garrisons are never
  brought online at their own camp: the game's own placed occupants already are them (except the new owners of a
  captured camp, below).
- **Bandit camps** (`camp_proposals.json`): owned by A-Life (they had no owner). Bandits hold them; hold guards clear
  them (empty for some days); bandits move back in. As with raids, emptying a camp in the sim empties it in the world
  only: the game's own occupants stay until its respawn. When the player clears one (the game's cleared flag, the
  existing LocationCleared event), its garrison squad is dead.
- **Raids** (`world_raids.cpp`): a planned raid also sends a raid party along the graph from the raiders' camp to the
  target, timed to arrive at the window. It is offline only: the raids plugin still owns the live march. If the party
  is cut down on the road by other squads, the raid falls through (`foilPlanned`, not by the player). A raid with no
  rank and file (`unnamed` 0) sends no party: its few named men are not put on the roads, and the sim settles it.
- **Quests:** a site whose Location a running quest owns (`AlifeContext::busy`) is never cleared or split into, and no
  squad is brought online within 6000 units of it. The plugin fills it every poll with the Locations of the player's
  quest targets (the quest markers he is following): the places a quest is sending him to. (Quest places with no
  marker shown are not covered; a squad at its own home is never brought online in any case.)

### Online and offline (`plugin/src/alife.cpp`)

- **Going online:** each poll the plugin tells the sim where the player is (worldspace, position, outdoors, the
  timescale). Squads within the online radius of an outdoor player in their worldspace are ordered online, nearest
  first, up to the caps (`iMaxSquads` 4, `iMaxActors` 16 by default). The plugin places each member from his kind's
  base out of sight: on the squad's graph point (a navmesh point), at least 50 m from the player, never in the camera's
  view cone when closer than ~100 m, else it waits. Health comes in as damage. Factions as Grudgeborn's other spawns
  (outfit factions, outlaws out of crime factions).
- **Driven by packages:** one invisible marker per live squad (an XMarker, Skyrim.esm 00003B, the plugin places and
  moves) is the squad's goal point. The leader gets `GB_AlifeTravel` or `GB_AlifeSandbox` on it (linked ref under
  `GB_LinkTarget`), the rest `GB_AlifeFollow` on the leader (`GB_LinkLeader`): packages with no conditions, set with
  `PutCreatedPackage` and re-asserted every poll unless the man is fighting, as the checkpoints do. The action layer's
  16 alias slots stay free for planned events.
- **Going offline:** when the squad is beyond the radius plus a margin, or its cell detaches, or the player goes
  indoors: health and deaths are read back, the leader's position snaps to the nearest graph point, and the refs are
  disabled and deleted. Only refs the plugin created are ever touched (it keeps their handles); dead members are left
  where they fell, marked for deletion, and their deaths are reported (by the player or not).
- **Saves:** live members' refs go to the co-save (record `ALIF`). After a load they are deleted (living ones
  disabled first, bodies left to their cell) and the squads, offline in the world JSON (the online flag is not saved),
  come online again fresh where their records stand. A squad's losses while online are told to the sim as they happen.
- **Remains:** bodies of offline fights are laid out (killed, never alive) when their spot comes into the loaded area
  within their days, once.
- **Aftermath** (user, 2026-12-19: "would it be possible for the player to see any possible aftermath of events that
  happen offline", then "dragons could leave behind scorched corpses"; INI `bAftermath`). What an off-screen event
  leaves for the player to find, besides the plain bodies and the chronicle:
  - *Burnt dead:* the victims of a dragon's attack lie burnt (`Remains::scorched`): the plugin darkens their body, skin
    and hair to char (`UpdateBodyTint`, `UpdateHairColor`, `TintScenegraph` on their 3D, again whenever it reloads),
    and lays the game's burning smoke (`MPSSmokeBurningVol`, Skyrim.esm 0CD4FF) over the spot while it is under a day
    old (`kSmokeHours`). The game has no charred corpse of its own.
  - *Dragon bones:* a dragon brought down off-screen leaves its bones for `kBonesDays` (60): Dragonborn.esm's loose
    bone pieces (`DLC2DragonBone*`, 031D50-031D57, each centred on itself by its OBND) laid out as a fallen skeleton,
    turned by the spot. Kept, not deleted on unload (a monument, a few statics a dragon). The chronicle tells it past
    the day's cap: "The guards of Hjaalmarch brought down a dragon near Fort Fellhammer. Its bones lie where it fell."
  - *Scavengers:* the fresh dead of men (not beasts) draw the world's scavenging kind (`"scavenges": true`: wolves)
    with `kScavengerChance` (0.4), 1-3 of them, placed alive by the bodies if the player comes within
    `kScavengerHours` (48). About a third of the fights' remains in the week test.
  - *Cleared camps' dead:* when the guards clear a bandit camp off-screen (`SiteHold::byGuards`), the garrison's dead
    are not laid as bodies of their own: the camp's own occupants are. When the player comes near (in the loaded
    area), the plugin kills the game's own occupants of that Location out of his sight: actors the game placed
    (not created refs), from leveled lists, never unique, essential, protected, a teammate or held by a quest alias,
    and hostile to him. Once per clearing (`alifeCampSettled`); they come back with the game's own respawn. Never a
    camp a running quest points him at or one of his own active jobs. The game may then call the camp cleared: that
    is not his deed (`alife::SettledByAlife` stops the CampCleared good deed).

### INI `[ALife]`

`bEnabled` (the whole layer; off: no squads tick, none come online), `bOnline` (off: offline only), `bBandits`,
`bPatrols`, `bWarBands`, `bTravellers`, `bWildlife`, `bDragons`, `bRaidParties`, `bRemains`, `bNamedDeaths`, `bAftermath`, `iMaxSquads`,
`iMaxActors`, `fSpawnScale` (daily budgets), `fOnlineRadius` (units; 0 = 7500, `rules_alife.h`).

### LoreRim compatibility

- **Extended Encounters** adds random encounter scenes at the game's own encounter markers. They coexist: ours are
  separate refs on the roads. If the roads feel crowded, lower `fSpawnScale` or turn `bTravellers` off.
- **Hand Placed Enemies** adds placed enemies to dungeons and the wilds. Ours never spawn inside interiors and never
  at a site's own cell when the game holds it, so there is no doubling at camps; only roads and wilds get more traffic.
- **Guards Attack Hostiles** makes guards attack hostile actors near them: our bandits and beasts near towns will be
  fought by town guards. That is wanted; our squads are ordinary hostiles to it.
- **Requiem**: bases are leveled lists, so Requiem's own lists (its levels and gear) win. Requiem's encounter zone
  changes don't touch ours (created refs take the level of the leveled list at the player's level, as any spawn).
- **Civil War** changes: guard patrols use the outfit data's sides, as the rest of Grudgeborn does.
- **Animal mods** (LoreRim's creature packs, Requiem's creature changes): our beasts come from the vanilla leveled
  lists, so whatever those mods put in the lists and on the races is what walks. SkyTEST is not in LoreRim and is not
  needed; it would clash with Requiem's creature records.

### Unverified in game

Placement on a navmesh point out of sight, `PutCreatedPackage` with GB packages on linked XMarkers, Follow keeping a
squad together, timing of going offline when cells detach, laying out remains (and the named dead by name, in
their kit), the aftermath (the char tint and smoke on burnt dead, the dragon bones' layout and height on the ground,
scavengers by the bodies, the cleared camps' own occupants found and laid dead, whether that sets the game's cleared
flag), deleting leftover refs after a load,
dragons placed in the air flying on their own AI, the camera-facing test for "in sight".

### The same men, their loot, half-fought fights, captured camps (2026-12-28)

`core/src/world_squadmen.cpp`, with the fights in `world_alife.cpp`. The spirit of S.T.A.L.K.E.R.'s A-Life; the design is ours.

- **Lasting men** (`bLastingMembers`). Everyone in a squad on two legs has a number, a name (his race's name set), a
  race, a sex, a purse, his kills and what he carries, for as long as he lives. All of it is worked out from his number,
  never from A-Life's own dice, so naming a man changes nothing that follows. In the game he keeps **one body for life**
  (`plugin/src/alife.cpp` `g_kept`, as `bodies.cpp` does for the named people): hidden while his squad is a record,
  shown again when it comes by, at most 80 waiting. The first time he is placed the game decides his face, race and sex,
  and the sim takes those over (and the name NPCs Names Distributor gave him, where it names him).
- **Loot** (`bLooting`). Whoever keeps the field strips the dead: what the game saw on them, else a piece or two of
  their outfit's gear (`data/gear.json`), and their coin. At most 6 pieces a man. Law and travellers sell in the towns
  they come to; bandits and war bands with 120 septims' worth or more go to a road outside the nearest town (`Sell`).
  Half its worth in coin, part of that to the outfit's chest. Kill them first and it is on their bodies.
- **Half-fought fights** (`bMidFight`). An off-screen fight is a `SquadBattle`: a round every quarter of an hour, slower
  within 25000 units of the player. Come near while it lasts and both sides are placed, at each other, the fallen so far
  on the ground. Both or neither: if one side has no room the fight is settled as it stands.
- **Captured camps** (`bCampOwners`). When a camp's new holders are not who the game placed there (a war band in a
  bandit camp, a camp won in a war or raid), the game's own occupants are laid dead out of sight, then the new owners
  stand in it. Never in a place a running quest or a job of the player's points at, never in gated or underground camps.
  After 10 days (the game's respawn) it is done again.
- **World log:** a big sale (250 septims' worth), a man who makes a name for himself (every 5 kills), a bandit camp taken
  over, and the fights as before ("You were there." when he was).
- **Crowd Engine:** with it loaded, up to 12 squads and 60 actors at once (`iMaxSquadsCrowd`, `iMaxActorsCrowd`); the
  squads' men get the `GB_PeopleQuest` slots the named people leave free, so its corpse merge leaves their bodies alone.

### The squad map and the rankings (2026-12-28)

`core/src/world_squadmap.cpp`; menu, World > Squads and World > Rankings (`bSquadMap`). **Only what the player's
character could know** (user, 2026-12-28).

| Source | How exact | Kept for |
|---|---|---|
| What he sees himself (line of sight, 8192 units) | the spot, how many stand | 24 h |
| His own outfit | the higher his rank the more exact and frequent; the lowest rank hears of its own hold only | 48 h |
| Its allies (from the second rank) | a rough area | 48 h |
| A prisoner who talks | close; a liar names a false place | 48 h |
| A hold's guard, a traveller | a rough area, up to 8 hours old; a guard's own patrols closer | 72 h |
| An innkeeper's rumour (every third) | a wide area, up to 8 hours old, no numbers | 72 h |

A mark shows what was known when he learned it and fades; it is not corrected when the squad moves or dies. Green is a
friend, yellow neutral, red a foe. A row of filters (user, 2026-12-28) switches kinds,
sides and word older than a day on and off; beasts start off, and the choice is kept with the menu's settings
(`mapHide`). The land is drawn from the road graph. 
The rankings: factions by men, camps and money; the 20 best fighters and the player wherever he stands. The first three
stand on a podium, the rest below, and whoever is picked is told of beside them (user, 2026-12-28: a plain list was too
simple): a faction's bars, leader, holds, wars and sworn allies (never a secret pact), its best fighters; a fighter's face,
stars, kills and what lies between him and the player; and the last three things heard, by the Chronicle's rule. A picks a
faction's Hierarchy or a man's page. Crests are the letters' wax seals (`SEALS`), with `CRESTS` for those that send none.
"Unknown" for the rest: a faction is known as in the Hierarchy, nobody from the start (user, 2026-12-19). Seeing a squad,
or being told of one, is hearing of its outfit (`discoverOutfit`).

### Squads that react (2026-12-29)

`core/src/world_squadwar.cpp`, `core/src/world_squadmeet.cpp`; plugin `alife.cpp`, `roads.cpp`. Each has its switch.

- **Marches** (`bMarches`). An outfit with a war band to spare plans a raid "for the ground" (`RaidMotive::Ground`) on an
  enemy's camp, and the band itself walks there: the raid is as strong as the men who arrive. One march at a time in a
  worldspace. Who wins is the raids' business; won, the camp is theirs and the band lives in it; lost, what is left goes
  home. Cut down on the road, by other squads or by the player, the raid never happens.
- **Land** (`bLandMatters`). An outfit is measured against the camps it began with: more ground, more men; less, some
  leave. Both have limits, and the last camp is never marched on, so nobody is wiped out and nobody swallows Skyrim.
- **Safeguards** (`bFactionSafeguards`, `World::safeguardDaily`). Nobody stays short of men or coin for long. Each outfit has a
  share of what it began with: armies and holds 70%, the Thalmor 70% (`backing` in outfits.json), everyone else 35%; beasts none.
  Below it, 10% of the start comes in a day (two men at least), and under 60% of that share the missing part is there the next day. What the player
  took from an outfit he can wipe out (`playerLosses`) is never made good, a last stand gets nothing, and neither does the army
  whose leader is dead once the civil war is over. In a war of its own an outfit gets coin but no men, or no war could end: a side
  under that 60% gives the war up (`bledOut`), and the men come then. Fuller camps are harder to take, so a march finds only 75% of the guard
  (`kMarchGuard`): 32 of 76 marches took their camp over nine worlds, 37 of 96 before the safeguards.
- **Reinforcements** (`bReinforcements`). Friends near an off-screen fight hurry to it and fight on their side's behalf
  (`SquadBattle::helpers`). Wolves and robbers go to where the dead lie; robbers go through what others left.
- **Calls for help** (`bCallsForHelp`, needs `bMidFight`). From a fight 9500-48000 units off in which the player's own
  side, or honest folk he has nothing against, are caught, one man may run to him (at most one in 40 hours). The fight
  waits while he is asked, and holds out three hours if he says he will come; it is marked on his squad map. Come and
  they live: coin, favour, a kindness. Promise and stay away: they remember. No is no, and costs nothing.
- **Rival hunters** (`bRivalHunters`). A day after he took a hunt, a camp to clear or a man to kill (never a nemesis, a
  leader or anyone the game protects), a band of hunters may go after the same. They ask about in a town first, walk
  there, work some hours (never settled off-screen with him within 12000 units), and carry the proof back. If they get
  there first the job ends **without blame**. Met on the road they can be asked to share (60% of the pay for him),
  warned off, or bought out once they have the proof (half the pay); killing them gives him the proof. His job's notes
  name them only once he has seen or heard of them.
- **From afar** (`bFarSigns`). A fight 6000-20000 units off is heard now and then from its direction (the game's own
  distant battle, a wolf's howl, a dragon's roar). A camp burnt in a raid smokes for 30 hours: the game draws the
  column only where the land is loaded, so it is seen from near, not across a hold.
- **Asking the player** goes through one place (`World::roadTalk` -> `roadAsk`/`roadAnswer` -> `roads.cpp`), one at a time,
  only when he is calm. Nothing in a poll rolls A-Life's dice: what must not depend on how often the game asks goes by
  a hash of the fight.

### Living among them (2026-12-29)

`core/src/world_squadlife.cpp`; plugin `roads.cpp`, `alife.cpp`; menu World > Squads. Each has its switch. Talking to a man
of a squad that is no enemy opens one box (`squadTalk`, the same way in as the asks above) with whatever applies.

- **Walking along** (`bTagAlong`). With 6000 units of road or more left he may go with them; travellers pay for it on a
  long road (30 septims and one more per 700 units). More than 1.5 hours out of their sight (9000 units) and they go on
  without him. At the end: a share of what they took on the way, a little favour, the fee if half of them live.
- **Work** (`bSquadWork`). By the day a squad may want a bandit camp gone, or a man found who never came back. The camp is
  an ordinary `clear_camp` job, the man a `creature_hunt` whose beasts lie where he does; he is a squad of one that waits
  (`lost_`). Alive he is worth the full pay, dead 40%. Such a job has no client or employer that must exist: it keeps who
  asked (`PlayerJob::from`), and the pay finds the player as a letter's does.
- **What the land gives** (`bGathering`, `data/alife.json` "goods"). Squads go out for pelts and herbs (wilds), ore
  (mines) and what a ruin holds; it is in their packs, on their bodies, for sale to the player, and sold in town.
  Now and then **a find** is said to lie in some ruin (one at a time, six days): innkeepers and squads tell of it, bands
  go for it, and the first there has it. It lies in a chest at the ruin's *door*, since squads live out of doors; the sim
  never lets a band take it off-screen with the player near.
- **Camp traders** (`bCampTraders`). Three days after a camp changed hands a trader sets out for it from the nearest
  town; he is shown where its new owners are, belongs to them while there, and leaves when it falls. His wares are the
  game's own caravan chest, through `GB_CampTrader`.
- **Men of his own** (`bOwnSquad`). The leader of an outfit that fields war bands, or a member at half its ranks or more,
  may call up five men for 250 septims. They are a war band of that outfit, always on his map, never against him:
  follow, patrol, hold a camp, take one (a march as above, under the same limits), go home. All lost costs him favour,
  and it is four days before he gets more.

**Unverified in game:** all of the plugin side of these sections: the box after a talk, the trader's barter menu, the chest at
a ruin's door, his own men keeping up with him; the runner's way to the player, the distant sounds'
loudness and direction, the smoke column's place, the asks on the road; kept bodies shown and hidden, names with NPCs Names
Distributor, loot on the men, both sides placed at each other, the owners of a taken camp, the pages in Magelight.

### Quests, animals, riders, remnants (2026-12-30)

`core/src/world_surges.cpp`, `data/alife.json`; plugin `alife.cpp`, `jobs.cpp` (`PollGates`). Each has its switch.

- **Surges** (`bQuestSurges`, "surges"). Some of the game's quests stir a faction up until another ends it, or for so many
  days: more bands (cap and daily rate), more raids, more of the vampires' night hunts. Vampires and Volkihar from Awakening to
  Kindred Judgment, the Dawnguard and the Vigilants with them; the Thalmor 45 days after Diplomatic Immunity; the Forsworn 60
  days after Madanach goes free; both armies from the player's joining one to the war's end; Miraak's cult from the first Black
  Book the player reads, whichever it is (user, 2026-12-29), known by his having stood in Apocrypha or by the books' quests.
  **Never dragons** (user: they attack too often as it is; the loader refuses it). Men still come out of the faction's own, so nobody
  is made of nothing. A world that first looks when a quest is long over doesn't start a timed one.
- **Soldiers.** The two armies had no squads at all. They now have small ones out of the forts they hold; these take no camps
  (`"marches": false`), and never fight each other off-screen (the war is the quests').
- **Riders** (`bRiders`, "riders"). A share of the patrols of three men or fewer. Each man has his own horse and his own travel
  package to the leader's marker (`GB_AlifeRide`; following on foot would put him off the horse). They get off to fight, as
  Skyrim has it, and are helped back on up to three times. The player's own horse is never touched, and one of theirs he
  has ridden is his to keep.
- **Animals** (`bPatrolAnimals`, "animals"). Decided once per squad by a hash. No names, no page, not counted as men; a dead one stays
  dead for that squad. In the game each joins its leader's factions. Armoured trolls only once Bolstering the Ranks is done.
- **Remnants** (`bWarRemnants`, `World::armyScatters`). The civil war over and the leader dead, the losing army becomes its own
  remnants: the same outfit under a new name, so its men, its members in the game and what lies between it and the player
  stay. The loyal, the proud and the hotheads stay (six at most), the timid go home, the rest look for someone who pays; at most two
  swear revenge if the player fought for the winner. 10 men, 14 at the very most, one fort; the others go to the winner.
  No help from home, so they never grow back (user, 2026-12-29: "stay small").

## Masks and hoods (2026-12-30)

`plugin/src/masks.cpp`, `World::maskedWrong` and `unmasked` in `core/src/world.cpp`; INI `[Masks] Mode`: 0 never, 1 masks and hoods, 2 closed
helmets too. Not helmets by default, or anyone in full plate would never make a nemesis. An open hood hides him only from some
way off, less by night. Whoever is wronged by a masked man hates the masked stranger: a grudge of its own that
fades, and every day he may find out whose face it was, sooner the more it hurts and the more were wronged. Not fooled: a
nemesis, one who hates him already, one who has fought him twice, one who saw the mask go on or off, and one he has
beaten to his knees.

## Carts on the roads (2026-12-23)

Every outfit that hauls goods has a cart on the road every day (`data/carts.json`: 28 outfits, what each carries and
where from). Outlaws, cults, dragons, Falmer and the like haul nothing; short of supplies, they get them off-screen at
the pace their own caravans used to bring them. Sim: `core/src/world_carts.cpp`; game: `plugin/src/carts.cpp`.

**The sim.** `caravansDaily` sends one cart per hauling outfit unless one of its carts still has half a day to go. Short
of supplies, it may be a supply run to its own supply camp (30% a day, 60 septims, as before); otherwise a trade run to
a market town. The road is A-Life's graph (`alifePath`), the pace A-Life's walking pace, so `cartAlong` gives its place
at any hour. A lieutenant and up to three soldiers walk with it. A rival on bad terms who shares a hold with the road may
wait for it (8% supply, 3% trade), else bandits (5%), and strike at a set point of the road. The robbery is told in the
chronicle with the place, and A-Life's `Remains` keep the wreck there for four days (`Remains::wagon`): a broken wagon,
its chest standing open with leftovers, the dead around it.

Only an outfit that may raid at all, and may raid that target, waits for a cart (`mayRaid`, `mayBeRaided`: not the
Legion on Stormcloak carts). A trade cart robbed costs less goodwill than a supply caravan (-3 against -8). The years of
back-story run no carts; the first set out as the player arrives.

A trade cart is held up, not raided in force: `linkRaidCaravans` takes supply runs only. (Taking both made raids half as
common again, with more wars.) Twenty worlds, forty days, against 0.1.5: named deaths 76 -> 78, raids 33 -> 32, wars
1.7 -> 1.2, robberies 19 -> 69, money and supplies unchanged.

**In front of the player.** `cartPoll` looks for a cart whose road runs 3,500-7,000 units from him at about this hour
(three hours either way; anywhere on its road if he has an active lead on it), and the plugin puts it on the first such
spot he can't see. One at a time, with an hour and a half between two. From then on the horse's real place is the
truth: `cartStep` moves the record along and gives the horse its next point. When he leaves it behind it goes back to
being a record at that spot. A cart that nobody planned to rob may still be set upon near him (30%): by an outfit of
that hold that hates its owner or is at war with it, else by bandits. A raid planned on that very cart is fought there.

**The wagon.** Not the engine's physics cart (it tips, flies off, and nothing can be fixed to it). A static wagon and a
real chest follow the horse's tracks 290 units behind, both driven by `ObjectReference.TranslateTo` with a new target a
second ahead every tick. While rolling it collides with nothing. It stops, and turns solid, when the player is within
420 units, when a fight starts, or when its horse or men are gone; it rolls on when he is 750 units off.

**The chest** lies lengthwise on the wagon's bed, with room to stand behind it. It is owned by the guards: taking from
it is theft, and any guard who sees it turns on him. Half the goods gone, or the guards dead by his or his followers'
hand, and it counts as his raid. Guards killed by anyone else no longer count against him (they used to).

**An attack** starts out of his sight within 6,500 units of him, with a notice. If the attackers win they spend about
twelve seconds at the chest, and their leader carries the goods off: killing him gets them back. If they are beaten and
he had a hand in it, the cart's owners owe him (`raidStandingMove`, as for a raid he helped beat off).

**INI** `[Camps]`: `bCaravans` (carts near the player), `bCartAttacks` (attacks near him). **Saves:** routes and wrecks
in the world JSON; the cart in the game in the co-save record `CART`, taken up again after a load.

Not yet seen in the game: how smoothly the wagon follows on slopes and bends, jumping onto it and opening the chest,
the horse keeping to the road, collision coming back when it stops, and all of it after a load.

## What happens around you (2026-12-23)

The street reacts to what is done in it. Sim: `core/src/world_street.cpp`, `world_collect.cpp` (debts in the wilds),
`world_standoffs.cpp`; types `core/include/gb/street.h`; data `data/street.json`, words in `data/minds.json`; game:
`plugin/src/street.cpp`. INI `[Street]`, one switch each. It has a random stream of its own (`streetRng_`), so the rest of
the world rolls on as it did without it. Who does what in front of the player goes out as `MindAct`s, one at a time.

- **Couriers are at work** (`news::IsCourier`: the letters' courier, the road couriers and ours in the inns). They are left out
  of all of it: no fight, favour, gossip or opinion (2026-12-26: the inn's courier called the player out). Someone nameless
  to us but named by another mod is called by that name in what he says and asks.
- **Aftermath.** People come to a body: they look, kneel, pray or weep, one of the greedy goes through its pockets, and a
  guard has it carried off. They bind the wounded, the player too when he is badly hurt and they like him.
- **Standoffs.** Two outfits that can't stand each other meet on a road near the player, under a truce (`truces_`), and
  talk themselves up to it. He can stand with either, send them all home (his name decides), or keep out of it.
- **Asked into feuds.** Stand by someone in a fight, find out who wronged him, warn someone off, make peace. Each is a
  `PlayerJob` (`plea_...`), so it stands in the journal and can fail there.
- **Debts.** Townsfolk lend and borrow. Who can't pay is called on, by the lender or by someone with fists; the player can
  pay, step in, or walk on. Who fears it slips out of town: he camps at a wild point of the road graph 5,500-15,000 units
  from the town and away from every road and place, for twenty days at most. Whoever is owed asks the player to fetch the
  money (`plea_collect`). Found, the debtor pays, begs or fights; the player can also pay for him, let him go, or keep the
  purse, which the lender does not forgive.
- **Moods, markets, festivals.** A killing weighs on a town for days: fewer people, more guards, wary words. Each town has
  a market day with stalls, and the calendar's festivals are kept (Heart's Day is left out).
- **Taprooms, kindness, copies.** A room falls quiet, cheers or picks a fight by what it thinks of the player. Those he
  helped when they had nothing remember it. The young dress like him, or like one of his enemies.
- **Burned on the Skyforge.** The Companions burn their dead there at nightfall, at least two days after (once the next paper is out), as they did Kodlak
  (`burnsAtSkyforge`, `World::pyreTonight`). The player can stand with the mourners; the paper prints it so.

### Funerals in the Halls of the Dead

`world_rites.cpp` and the plugin's `rites.cpp`; `bFunerals`. The paper says when and where (from midday until dusk); whoever
walks into the hall in those hours sees it held, once.

- **The place.** A closed coffin of the hall's own make stands on open floor by Arkay's shrine, else on open floor before the
  player. The floor and the walls round it are measured first, and doors and benches are kept clear. Where there is no room,
  the mourners just gather, as they used to. Cells with neither shrine nor priest (the catacombs) hold no rites.
- **Who.** The hall's own priest leads, if he is there and has nothing else to do. The mourners stand in a half ring facing
  him, with a gap in the middle for the player. Whoever hates the player enough to kill him is left to his own AI.
- **The words** (`World::riteSteps`; `rites.*` in `data/minds.json`). The opening and a prayer, then each mourner in turn, twice at
  most and eight speeches in all; kin speak as kin. Then a silence and the last words: a minute and a half with four to six
  mourners. With no priest one of them opens; if nobody came, the priest says the words alone. If the player killed the dead
  and it is known, one of them says it to his face. No line is said twice at one funeral. Text only.
- **Several on a day** follow one another in the same place. A fight, or leaving the hall, ends it; if less than half was said,
  it begins again when the player is back. All that was put down is taken away again, after a load too (co-save `RITE`).

### What a job pays

`World::jobPayScale`. The fees in `data/jobs.json` are what a nobody gets. Fame adds up to 60% to any work. On top of that
the work decides whose name is worth more: `suits` runs from 1 (an escort, a sealed letter: a trusted name) to -1 (a debt,
a threat, a contract: a feared one), and the employer's own leaning counts for a third of that. Work with no `suits` goes by
the employer alone, as before. The right name adds up to 40%, the wrong one takes off up to 25%. An outfit never pays more
than it has. The share of a fetched debt is 30%, moved the same way, 60% at most. The offer and the job's card say why.

## Questions, job cards and the follower list (2026-12-23)

**Questions** (`ui::Ask`, `menu.html` `gbAsk`). Every question of the mod is a card in the chosen theme, with the face of
whoever asks, over the paused game: jobs, the broadsheet, letters, joining, mercy, raids, checkpoints, captivity, the
townsfolk. They wait until the world is on screen and come one at a time. Esc answers the one named in `Prompt::cancel`;
with -1 the player must choose. Without Magelight UI, or if its page is taken away before he answers, Skyrim's own message
box asks instead, so an answer is never lost. The box about an old save stays Skyrim's: it comes before our page is up.

**Job cards.** `ui::playerPage` rows carry a title, the giver's and the mark's face, the days left and "What you know"
(`jobNotes`, ui_views.cpp): only what the player has learned.

**Followers** are a list like the people you have met, with everything about the chosen one beside it.

**Figures.** The stored picture is shown at once and the live one takes its place. When Phantasm refuses for a passing
reason the page asks again after 0.15 s, then ever more slowly; it used to wait 1, 2, 4 and 8 seconds.

## Everyone you meet has a mind (2026-12-23)

Asked for by the user after RDR2's enRAGE, whose people each have a "brain". Ours is our own design; nothing of theirs is
used. Core: `gb/minds.h`, `core/src/world_minds.cpp`, words in `data/minds.json`. Game: `plugin/src/minds.cpp`.
Settings: `[Minds]` in Grudgeborn.ini.

**What a mind is.** Anyone who sees the player within 12 m gets one: the game's named people too. It holds a temper, traits
and needs (from his reference and the playthrough's seed, so the same man is always the same man; his AI data has a say in
how brave and honest he is), what he makes of the player (regard -100..100, fear 0..100), and up to eight memories of what
he saw the player do or was told of, with the place, the victim and the teller.

**It stands apart from the world.** Minds are not Persons: no roster, no deaths, and their own random stream, so meeting a
crowd changes nothing else in the world (tested). Whoever comes to matter does become a Person (someone fond of the player after three talks,
or someone who hates the player), with the same name, temper and opinion (`adoptMind`). From then on his grudge and regard
are the Person's; the mind keeps only what the world does not weigh. Named people and children are never made Persons here.

**How the same deed looks different.** A killing is judged by each who saw it: one of his own (same outfit), a villain or an
enemy's man, someone who was attacking the player (unless the player struck first), else a murder. The wicked shrug at
crimes, the brave are not easily frightened, and the same thing again within a day is one memory, told louder.

**Time.** Needs rise as Persons' do. Regard, fear and memories fade; memories are told on in the town, at half strength and
with the teller's name. The unremarkable are forgotten after days, who cares most after months; at most 500 are kept.

**What shows.** Every two seconds the plugin tells the sim who is near and what the player is doing; one of them at most
does something about every 14 s (`fChatter`), and each keeps quiet for a while afterwards. What just happened in front of
them (a death, a theft, a beast) goes first and may be up to three at once.
- Speaks: greetings by opinion, what he remembers, what he needs. A line is a speech balloon, or his voice if a recording
  exists in the voice pack.
- Gestures: vanilla animations by FormID (checked against Skyrim.esm), stopped with `IdleStop`.
- Moves: up to the player, away from him, running, or to somebody else for a talk (where gossip passes). By the action
  toolkit's packages for seconds at a time, then given back. **Only nameless people** who are on their feet, in no scene and
  wanted by no running quest's packages; at most three at once. A save made meanwhile keeps who was sent (co-save 'MIND').
- Dialogue: prices, persuasion and intimidation shift with his own opinion and fear, on top of reputation. With
  `[Alignment]` off these stay as they were.
- A nameless man the player talks to gives his name.
- The menu: You, "People you've met"; the name card under the crosshair.

**The game's own friendships (2026-12-28, asked by a Nexus user).** For a named one the game's relationship rank with the
player (`GetRelationshipRank`) is part of his opinion (`bondOpinion`): friend +35, confidant +60, ally +75, lover +90;
rival -20, foe -40, enemy -60, archnemesis -90. It adds to his regard and doesn't fade; murder his friend and he may still turn.
It is read as he is looked at, as he is talked to, and for everyone met when the menu opens (`Backend::mindNow`), and
kept in the save ("bond"). The page shows the game's word for it.

**Names a mod hides.** NPCs Names Distributor shows "Female Nord" for someone the player hasn't been introduced to. A named
one's name is therefore taken anew on the same three occasions (`World::mindIsNow`), never only at the first meeting. A
nameless one is what his record says ("Farmer") until he gives his name.

Not proven without the game: that each gesture plays on every body and in every pose, how the walks look, and whether the
default pace feels right.

**Whom they are close to.** A mind has ties: the game's named people bring theirs from the game's own relationship records
(husband, sister, foe, with a strength), and talks between any two make them like each other more or less, by temper and a
constant of the pair. With someone they like they talk warmly, with someone they can't stand they quarrel. What they do for a
living comes from their job factions ("keeps an inn").

**Kill someone's friend** (`bAvenge`). Seen with his face bare, the player is known at once to those who loved the dead man,
in 3-24 h if others saw it, and otherwise in one case of four after 3-14 days ("someone puts two and two together"). Behind a
mask he frightens people, but nobody can name him. The world's own people learn it from the kill's case
(`world_witness.cpp`), as before. A nameless friend then becomes a Person with a grudge. A named one keeps to his own life,
but may once pay a gang to see the player dead (that outfit's heat rises). The dead man's enemies are glad of it.

## Lives of their own (2026-12-23)

Asked for by the user: people go to work if they have any, to the tavern after it or straight home, hang about, or live by
odd jobs for others; for some it is never quite the same. For the townsfolk (they are ours; the game's named people keep the
routines Bethesda gave them). Core: `core/src/world_lives.cpp`; hours, trades and odd jobs in `data/townsfolk.json`.

- **Work** (`Livelihood`): a trade with its hours and place, odd jobs, nothing at all, or the road. One day in seven is his own.
- **Evening**: home, his tavern, the temple, a walk. By temper, faith and vices.
- **Whim** (0..0.6): how often his day is unlike the others. 0 is clockwork.
- **Odd jobs**: he asks at someone's workplace, does it across town, comes back for his pay; some givers cheat him. After
  enough of them he may be taken on for good; a drunk or a hothead may lose his place.
- **Money** is put by and spent; with none left he does not drink.
- **Company**: hours spent in the same place make friends or rivals (`howClose`, `growClose`: Friend and Rival bonds form at
  a point and can end again). The two who are each other's closest friend spend many an evening together. Nothing here is romantic: friends, rivals and grudges only.

Nothing of a day is stored: it is worked out from the person, the day and the seed when asked for, so a save stays small and
the world's random stream is untouched. Stored are only money, closeness and the last six things that befell him.

## Wrongs and good turns (2026-12-23)

Also the user's: they sour each other, up to a duel; commit crimes against each other by nature and by how they get on; the
victim can go to the guard. Core: `gb/feuds.h`, `core/src/world_feuds.cpp`. `[Townsfolk] Feuds`.

- **A wrong**: insult, lies, cheating at cards, theft, a friend's secret given away, a beating, things smashed, and (only a
  violent man who hates him, and rarely) murder. Who does it: by temper, vices, stress and an empty purse. To whom: whoever
  he likes least, usually.
- **Who did it?** An insult is plain to see; a theft may stay a secret, and come out within twelve days or never.
- **The answer**, by the victim's temper: forgives, says nothing, waits his chance and pays it back, calls him out, or goes
  to the guard (crimes only).
- **Called out**: a place and an hour the next day, and the town knows. Fists, or blades where there is real hate. Both
  go there. With the player near it is fought in front of him (`townsfolk.cpp`: fists cannot kill, and it stops when one has
  had enough); otherwise skill, might and luck decide. A coward may not come. Some shake hands over it.
- **The guard** decides next day: no proof (and now the other knows who talked), a fine, or the cells for some days. Back
  out, he may have lost his work, and may be sorry or worse than before.
- **Good turns**: a loan, soup for the sick, a word in someone's defence.
- **Town talk**: what the town knows of all this. People tell each other, and the menu lists it (World, "Town talk"). The world
  log only gets deaths and murders, so it is not flooded.

It has its own random numbers (seed, town, day), so with `Feuds = 0` the rest of the world is the same but for what follows
from them. Not proven without the game: how the fights look, whether the guard keeps out of them (both men are put in the
game's own brawl faction for it), and how it is to walk in on one.

## Places Skyrim never marks cleared

The game marks a Location cleared when its boss dies, so it needs LocTypeClearable and a ref of type Boss. Movarth's Lair has no
boss, nor have Bthardamz, Ustengrav, Ruunvald, Karthspire and the civil war's forts. For a job there `PlaceTaken` (plugin
jobs.cpp) counts who stands and who lies dead: a fort from outside, any other place room by room (`RoomsWatch`,
gb/fort_watch.h; which rooms are done is saved, record `JRMS`). `"clears": false` in camps.json names the homes, guilds and
strongholds no job may send the player to clear. The base of an outfit in its last stand is judged the same way where he
stands (`LastStandTaken`), so an outfit whose home is never marked can still be finished. Locations are looked up by their
form in camps.json, since the game keeps no editor IDs for them.

## Who is really in the civil war's forts (0.2.3)

In this world the armies hold the eight forts from the start; the game keeps bandits and beasts in them until the war comes
there. Each fort's Location has three persistent markers its people hang on, by LocRefType: CWGarrisonEnableMarkerImperial
01C4F6, ...Sons 01C4F7 (both start disabled) and ...Monster 0D5F07 (starts enabled). `GameApi::fortHeldBy` reads which is on,
and `World::fortNotTheirs` compares it with the camp's holder. Then no defence, assault, rescue or extraction is offered there,
a notice already printed is taken back, and a raid the player has no part in is settled off-screen. A raid he defends in always
brings some of theirs (`st.withDefenders`, 4 to 8), so a job taken before 0.2.3 is not fought alone either.

Where a captive is put (rescue, extraction; `jobfield::SpotIn`, 0.2.5.1): by the place's boss chest, else its centre marker,
else its captive marker, and only once the player is in the room that one is in. The ground round a cave's mouth belongs to
the cave's Location too, so up to 0.2.5 a wait outside put him there, and a place without a boss chest put him at the map
marker. One found outside his place, or put away by `bodies::Tick` after a day unloaded, is put back when the player goes in.
The journal points at the place, and at him once none of his keepers is left (`CaptiveMark`).

Since 0.2.5.2 he is also in the game's `dunPrisonerFaction` (Skyrim.esm 0AA784) while he is held, which vampires, bandits,
necromancers, warlocks, the Forsworn and the Falmer are friendly to: the holder's own factions are not always those of whoever
lives there (Pinemoon Cave's `VampireFaction` has no tie to `DLC1VampireFaction`, and is Very Aggressive). He is Protected as
well, so only the player can kill him. A fight holds him back only while an enemy is near (`Fighting`), not for as long as the
game says the player is in combat. If his room is never found, he is brought behind the player after three quiet minutes in one
room of the place, one minute if it is marked cleared (`Brought`). The log says what each such job waits for (`Say`).

A hunt in the wilds has no Location: its journal marker is an XMarker put at the pack's spot (`jobfield::HuntMark`, saved in
`JFLD`), or one of the beasts once they stand there.

## 0.2.4: battles that end at once, other death mods, mail without couriers

- **Battles.** A raid the player rides with has defenders even when nobody was warned (`RaidStage::minDefenders`, 4 to 9).
  Indoors men come in one by one through the door he used, on the floor (`plugin/src/ground.cpp`); outdoors they stand on the
  ground, not at his height. A man who falls out of the world is brought back and is no loss. Nobody "left" before there was
  time to arrive, and a raid won with him there is work done, whether he struck anybody or not. Smoke and burned tents only at
  camps under the open sky (`"open"` in data/camps.json), at the ground's height.
- **Whose essential mark.** Grudgeborn takes the mark off the player only if it put it there (`g_ours`, one byte in the co-save
  record USED, version 2); a real death takes it off whoever's it is. With Acheron, Automatic leaves the player's defeat to
  Acheron, and whoever carries its keyword (Acheron.esm 0x801, looked up, nothing of it copied) is left alone.
- **Mail.** `[Letters] bCourierPosts=0`: no courier stands in the inns; after a talk the innkeeper hands over what came, and has
  the older papers behind the counter.
- **Memberships** are on the You page, with Leave (asked twice, 30 days until they have him back). `[Debug] bPage=1` adds a page
  to the settings: reputation up and down, in and out of any outfit without a trial.
- **Portraits.** The first picture waits up to 12 s for the person to stand in sight, two people are 4 s apart, nobody is taken
  again within a minute. In a fight he is taken as he is. What could leave the game's thread did.
- **Readers.** `plugin/api/GrudgebornReaderAPI.h`: another mod may show the papers and letters, and says when the player reads.
  `patches/crimson-books` is the first one, a plugin and a download of its own.
- **Face lists (0.2.5).** `resolve_townsfolk.py` named a donor after the file it was read from; Dawnguard's and Dragonborn's own copies of
  two people of Skyrim.esm so became wrong IDs (a faction, and nothing), which stops Requiem's Reqtificator. The form ID's master counts now.
  `tools/check_plugin.py` had called it clean because xEdit never got as far as checking (Dawnguard.esm wants Update.esm, which wasn't copied);
  a check that doesn't run to its end now fails. Run it after every build of the plugin, before it is packed.
- **Battles with people who can't die (0.2.5).** Whoever is essential or protected and has gone down is beaten: out of the fight, and counted
  with the dead in the report. A raid the player rides with is won once nobody is left against it. Attack jobs leave out places with
  `"clears": false` (guild halls, keeps, homes); raids the outfits plan themselves still go there.
- **Lent, not following.** `people::Lend` sets the game's teammate mark for one fight (raids, helpers); `IsFollower` doesn't count them, so nobody is
  blamed for "leading them to their death" and none is kidnapped as a follower.
- **Bodies for the holds, clans and guilds.** `people::Create` uses `camps::StrangerFor` too (a hold's guard, else a citizen), so a job's customer comes.
