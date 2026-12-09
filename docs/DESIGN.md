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
  of Namira, the Hunters of Hircine, Peryite's Afflicted; the Khajiit caravans; the Alik'r (should leave once MS08 is
  done: TODO); the Rieklings and the Thirsk tribe.
- Named seats scale with each outfit (officers / soldiers in outfits.json), so the Blades stay a handful.
- Outfits whose master isn't loaded are dropped at load; saves remap outfits by key, so adding or removing one is safe.
- Plain bandits have no outfit: they still get names and grudges.

To do: follow the game's own Jarl changes and the player's guild memberships (a Companion shouldn't be hunted by the
Companions); use the guilds' real named members as their roster instead of invented ones.

## Mercy: a beaten man at the player's feet (`core/src/world_mercy.cpp`, `plugin/src/mercy.cpp`)

Who goes down instead of dying (`World::goesDown`): nemeses, anyone whose grudge is past 60% of his breaking point, and
strangers the world knows who yield by temper (cowards 60%, the proud 8%; rolled afresh after each defeat). Unique NPCs
and the game's own essentials are never touched. The plugin sets the engine's per-actor essential flag on those actors,
and pins their health at 1: a blow that takes one to 1 or below sets him to exactly 1 and puts him in bleedout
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
  catches sight of him slipping away.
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
Healing, Service), where it came from, when it was made and last paid on. Entries of the same pair and kind merge. An
outfit's standing with someone (`World::standing`) is its own debt plus its members'. Numbers are in `rules.h`
(the favours section).

**Earning it.**
- A rescue: A kills C while C is fighting B (C's combat target at the moment of death), and B and A aren't hostile to
  each other. B owes A (x gratitude by temper); a life debt if B was in bleedout or under a quarter health. B's outfit
  owes A a quarter of that, and C's side holds it against A (outfit heat for the player, relations between outfits,
  and the man himself if he lives). Player to NPC, NPC to player, NPC to NPC (near the player only); followers' rescues
  are left for their own records.
- Saved by the one he hates: most soften; the proud and hotheads owe it resentfully (see below).
- A gift or help to someone the player doesn't owe: he owes a little.
- The mercy debts are ledger entries: a sworn debt (LifeDebt) is 100 favour, a resented one 60. Old saves get theirs
  converted on load.
- An honourable enemy who spares the beaten player (`recordSparedPlayer`, GameEvent::SparedPlayer) is owed a life.
- Off-screen: comrades in a war save each other (15% a day per war, 40% of those a life); a third outfit holding the
  ground and friendly to the defender relieves it (5%), and the defender owes it.

**Fading.** Favour owed fades daily by the debtor's temper: the loyal keep it (0.1 a day), the greedy (1.5) and cold
(1.2) forget fast; life debts fade at half speed, outfits slowly. The player's own debts don't fade: the creditor's
patience runs out instead.

**Paying back** (`World::repayAt`, `World::ambushFavour`, the daily round), picked by the debtor's means:
- **Hospitality** (5 favour): in the same inn as the player (LocTypeInn, same cell), he pays room and drink (15 gold).
- **Information** (15): one of the outfit sending an ambush, or a man of a covert outfit, a gang or a guild, or a greedy
  or drifting one: warns of the ambush (it's called off, or he names who sent it), or sends word where a nemesis was
  last seen (3% a day).
- **Muscle** (25): ambushed in a hold where he was last seen, he comes to the player's aid (brought in as an ally:
  teammate for the fight). Not cowards, not men still mending.
- **Influence** (1 per 25 gold of bounty, 10-80): the player meets a guard with a bounty in a hold where the debtor's
  outfit has ground and pull (a hold's own, a family, a guild, or he's a captain or better): the bounty is paid
  (`TESFaction::SetCrimeGold`) and the guards stand down.
- **Coin** (gold / 8): a lieutenant or better, or one of a rich outfit, sends a purse (4% a day).
- **Life** (50, only with 40+ owed): the player under a fifth of his health in a fight with the debtor right there:
  he pulls the player out (half health back) and joins the fight.
- Repaying uses up favour; a big debt pays several times. At zero: "We're even."

**Debts the player owes.** Someone who saves the player or spares him is owed. A kindness to him (a gift, help) pays it
back; saving one of his crew pays a share of it. Ignored past his patience (greedy 8 days ... loyal 45), it becomes a
grudge: "ingrate". Wronging him turns what's owed into grudge on the spot. Killing one who spared the player's life
earns the title "Oathbreaker" (the loyal and proud think half as much of what they owe him; his outfit's heat rises).

**The mercy ideas, folded in.**
- A sworn debtor repays: aid, a warning, a gift (above).
- A resented debtor won't buy you a drink, but he clears his debt by saving the player once: "Now we're even. Next
  time we meet, it's with swords." Then he's free to hunt with honour (the debt also lapses after its days run out).
- Under pressure: a sworn debtor whose outfit's heat for the player is 40+ may break his oath (he becomes "Oathbreaker",
  a nemesis again, in shame) or, if loyal, leave his outfit rather than break it.
- Indebted officers soften their outfit's heat for the player (1.5 a day each); an outfit whose leader owes the player
  his life keeps its heat at 25 or below unless provoked (+10 heat since yesterday).
- Debts between outfits and between their men raise relations; an outfit 30+ in a warring outfit's debt may send it men
  (30% a day; worsens its relation with the enemy).

Plugin triggers (`plugin/src/favors.cpp`): rescues from the death sink (C's combat target), inns by the LocTypeInn
location keyword, arrests when a guard opens dialogue while the player has a bounty with his crime faction, near death
from the player's health in combat, framing in town (guards nearby), allies through `GameApi::spawnNear` with `ally`
(an actor already in the world is moved in behind the player, otherwise one is placed) and released 20 s after the
fight. Gold through `GameApi::giveGold` (Gold001).

Not wired yet: a rescue by driving the attacker off (only kills count); an honourable enemy sparing the downed player
(the core takes `SparedPlayer`, but the player never goes down yet); paying someone's bounty, curing disease, healing a
stranger as earned favour (the core's `owe()` takes them; no game triggers yet); hospitality from a debtor who isn't in
the inn already (no placing).

Not verified in game: every trigger above. In particular the death sink seeing the dead man's combat target still set,
SetCrimeGold clearing the bounty mid-dialogue and closing the dialogue (the guard's arrest scene may carry on), the
teammate flag making an ally fight and then let go, MoveTo for an existing ally, and the inn keyword on every inn
location (some mod inns may lack it).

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
