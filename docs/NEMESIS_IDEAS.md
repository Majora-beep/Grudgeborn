# Nemesis ideas: closing the gap with the Shadow games

A design proposal, not code (branch `nemesis-ideas`, from main 5e50c46, 2026-12-09). It asks what makes the nemesis
system of *Shadow of Mordor* / *Shadow of War* feel the way it does, what Grudgeborn already has or is building, and
which ideas, fitted to Skyrim's world, would close the gap. The Shadow games' mechanics are taken as inspiration
only: none of their names, characters, art, text or audio.

## 1. What makes the Mordor system work

Boiled down, five things:

1. **A visible ladder that moves without you.** A screen of named captains, each with a face, a rank, a power level
   and a place in the chain of command (bodyguards under captains, captains under warchiefs). Empty seats fill, rivals
   rise, the board is different every time you open it. You see the world move before you meet it.
2. **Every enemy is a puzzle with a key.** Strengths, weaknesses, fears, immunities and rage triggers per captain.
   Most are hidden; intel (interrogation, documents, followers) reveals them. A captain who fears fire, is immune to
   stealth and goes berserk at the sight of beasts is a plan, not a health bar. This is what turns "kill the next
   guy" into "hunt *this* guy".
3. **The world remembers you, personally, out loud.** Each meeting opens with a short cinematic beat: the camera on
   him, his name and title, and a taunt that refers to your history ("You burned me. I came back."). Those who kill
   you are promoted. Those you "kill" come back with scars, stitches, metal and a grudge, and say so.
4. **Things to meddle in.** The ladder moves through events you can find and interfere with: duels, feasts,
   ambushes, executions, trials, recruitment drives, hunts. Interfering decides who rises: kill the favourite, save the
   underdog, crash the feast. You are a player in their politics, not only a target.
5. **Loyalty and betrayal.** Bodyguards and sworn brothers come to each other's aid and avenge each other. Your own
   recruited captains can betray you; enemy ranks can hide your spies, who turn at the decisive moment. Shame breaks a
   captain's standing and sometimes his mind. Death threats let you raise the stakes on purpose.

The feeling comes from **density and visibility**: the same few named men keep crossing your path, you can read the
board, and every meeting has a beat that tells you "this one is about you".

## 2. What Grudgeborn already has or is building

Grudgeborn is already deeper than Mordor in the simulation (lives, kin, debts, wars, couriers, gossip). What it
lacks is mostly *visibility*, *combat individuality* and *events the player can interfere with on the ladder*.

| Mordor pillar | Grudgeborn today (main or a branch) | Gap |
|---|---|---|
| Ladder that moves | Outfits with leader / captains / lieutenants / named soldiers; shake-ups every 3 days by ambition (main). Hierarchy tab with rank rows, threat diamonds, "Vacant", the Fallen (grudgeborn-menu). Portraits, black for the unknown (mod-197470-compat / Phantasm). | No "serves under" link (the menu notes it), no bodyguards. Ladder changes are told after the fact, not shown coming. |
| Strengths / weaknesses | Temper, traits (warmth, violence, wits, piety), quirks (Drunk, Gambler, Traitor, Superstitious, Sadist, SkoomaFiend...), `might` from close fights and injuries (mercy), gear tiers (gear-progression). On grudgeborn-menu (`world_kit.cpp`, "Leads"): **one fear per man** (fire, frost, lightning, the dead, daedra, beasts, dragons, spiders, deep water; the player after three beatings), drawn from his hash, scars and superstitions; a **fighting style** the game equips; an **heirloom**; a **routine**; his blood's resistances. The page shows weaknesses in blue (a limp, a coward, a routine) and strengths in red (an heirloom, a Power's favour). A man hit by the element he fears "flinches" in the X-ray record. | The fear changes nothing in the live fight (no flee or stagger in the plugin), and there is only one per man. No immunities, rage triggers or traits that grow from how the player beat him. |
| Intel | Interrogation and leads, informants (interrogation-leads). On grudgeborn-menu: **facts per person**, one bit each (look, old wounds, blood, temper, faith, haunt, secrets, kin, style, heirloom, routine, fear), "???" until learned, learned from meetings, spared men talking about who they answer to (`World::betrayal`), frightened or bribed witnesses, letters, X-ray hits, papers in cleared camps, rumours and broadsheets. | Little: the intel side is already Mordor-like. What is missing is intel *about combat traits* that don't exist yet (proposal 3). |
| Personal encounter beat | Title card when a nemesis is in sight: "Nemesis - Captain of the Forsworn / You robbed him. Third meeting." (grudgeborn-menu). Taunting letters (courier-letters). The coward's gloat beside the guard (mercy). | No spoken or subtitled taunt in the moment, no camera beat, no lines that quote the past (the scar, the fire, the robbery). |
| Promotion by killing you | Done: the victor climbs a seat, the Dragonborn-Breaker title, fame, glory hunters, admirers (player-defeat). | Little to add. |
| Coming back | Cheating death (~1 in 100), marks for life with names ("One-Eye"), scars from the X-ray log, Briarhearts raised by hagravens (faction-hunts brief), vampires turning (vampire-hunger). | Rare and invisible: it is a notification, not a face. No way for the player to make a death *stick*. |
| Power struggles | Rival bonds and a `powerStruggle` hook (player-defeat), off-screen duels, Black Sacrament on a rival (faction-jobs), planned events at a place and window with live/missed play (planned-events model in night-crimes/politics/hunts/vampires). faction-politics: Orc chiefs replaced by challenge, and **announced events** (executions, challenges, songs) with `plannedViews()` for the menu. Poison at officers' feasts (faction-night-crimes), raids (faction-raids), the player challenging a leader once a member (player-membership brief). | Mostly the glue: no general "officer A moves on officer B" event driven by ambition and the shake-up, across all outfits, shown on the Hierarchy page, whose outcome reshuffles the ladder. |
| Loyalty, avenging | Kin and friends take up a dead man's grudge; followers' nemeses; patrol turncoats, oathbreakers (favours). | Avenging is slow and off-screen; no sworn brothers who arrive in the same fight. |
| Betrayal, spies | Turncoats in patrols; LifeDebt and sworn debtors (mercy, favours). NPC turncoats who stay spies for their old outfit and can be caught (npc-recruitment); spy outfits in jobs (Thieves Guild, Brotherhood); the player joining factions, with "spies and turncoats" in scope (player-membership brief). | No spy the *player* places inside an enemy outfit, no betrayal at the decisive moment in the player's fight. |
| Shame | Humiliated / Broken outcomes, shame counts more when seen by his own (mercy). | No loss of rank, no madness. |
| Death threats | (none) | Whole idea missing. |
| Your own army | Joining factions (player-membership), NPCs joining factions (npc-recruitment), patrol aid from sworn outfits. | No band of the player's own made from beaten enemies. |
| Sieges | Camps, clearing, wipe-outs and last stands, raids, war checkpoints. | Officers aren't placed as named defenders of their own camps. |

## 3. Proposals, ranked by impact for effort

Sizes: **S** = a session or less, **M** = about one session, **L** = more than one. "First" marks the ones I'd build
first. Each builds on existing systems; none replaces one.

### 1. The meeting: an encounter beat that remembers (S-M) — First

**Player sees:** a named nemesis comes into view. Time slows for a moment (about 1.5 s at 30%, as the Slow Time
shout does), the screen letterboxes, he turns to face the player and plays a vanilla battle idle; the existing title
card shows, and a subtitled line is spoken *about their history*: "Last time you left me in the snow with nothing.
I kept the scar to remember you." Mid-fight he has a few more lines (when hurt, when a shield-brother falls, when he
flees), and a last line when he dies or yields. A man who came back from the dead says so.

**Why Mordor:** this beat is most of the system's personality. Grudgeborn already knows every fact the line needs;
it just never says it in the moment.

**Lore fit:** lines drawn from his memories, scars, temper, faith and race (a Nord swears by Ysmir, a Reachman curses
in the old tongue's spirit, a Thalmor speaks of "the Dominion's patience"). Written by Grudgeborn, never copied.

**Builds on:** the menu's title card (`SpawnRequest::titleCard`), memories and life story, marks for life, X-ray scars,
mercy outcomes, defeat records, letters' grievance quoting. A line-template table (`data/taunts.json`) keyed by
situation (first meeting, beat you, you beat him, spared him, robbed him, came back, killed his kin...) and filled from
the person's record.

**Game side:** the camera and bars from an external mod where installed (see section 4: BossCinematicIntro is already
in the LoreRim list), otherwise a time multiplier and a letterbox overlay (Magelight UI view); `SetHeadTracking`/look-at;
a vanilla idle (names checked against the masters); the subtitle through the HUD notice queue at Prompt loudness. Voice: trigger a vanilla
combat bark of his own voice type so the mouth moves and the tone fits, with Grudgeborn's text as the subtitle (the
words won't match the audio; acceptable, or text only if it jars). No custom voice.

**Risks:** slow-time in combat can feel cheap if repeated: once per meeting, never during a fight already under way,
INI switch. Barks may not fire while a scene runs: skip then.

### 2. A real chain of command: who serves whom, bodyguards, shield-brothers (M) — First

**Player sees:** the Hierarchy tab draws real lines: each captain has the lieutenants and sworn men under him, and
some have a **bodyguard** (Skyrim's housecarl idea: a sworn sword who goes where his master goes). Kill the bodyguard
and the captain is exposed, or the bodyguard swears revenge. **Shield-brothers** (two men who swore to each other)
come to each other's fights: when one is met, the other may arrive mid-fight, and the death of one makes the other a
nemesis on the spot. The leader keeps two or three guards and rarely rides out; kill or turn his captains and he must
come himself.

**Why Mordor:** a visible, readable command structure turns "kill the leader" into a campaign, and the arrival of a
sworn brother mid-fight is one of the series' best surprises.

**Lore fit:** housecarls and shield-brothers are Skyrim's own words. A Forsworn hagraven guarded by Briarhearts, a
justiciar's escort, an Orc chief's sons, a Companion's shield-sibling, a vampire master's thralls.

**Builds on:** outfits and ranks, shake-ups (fill a bodyguard seat like any other), `BondKind` (add `Sworn` beside
`Rival`, or reuse `Friend` with a flag), kin taking up grudges (made immediate for the sworn), encounters (a second
spawn joins with a delay), the menu's hierarchy tree.

**Game side:** a second actor spawned out of sight on the same journey (nemesis-travel already brings hunters in),
arriving 20-60 s into the fight; the menu draws the links.

**Risks:** save format (a `servesUnder` per person, defaulting to "his rank's leader" on old saves); merge with
grudgeborn-menu's tree code. Small.

### 3. Strengths, weaknesses, fears and rage triggers, learned through intel (M-L) — First

**Extends grudgeborn-menu's facts, does not replace them.** That branch already gives each man one fear, a style, an
heirloom and a routine, shows them as "???" until learned, and has most of the ways to learn them. What this adds:
more kinds (immunities, weaknesses, rage triggers), up to four per man instead of one fear, traits that *grow from how
the player fought him*, and the game-side effects that make them matter in the live fight.

**Player sees:** each named man has two to four **traits that matter in a fight**, shown as "???" in his page until
learned. Examples, all Skyrim:

- **Fears** (he breaks and flees for a few seconds): fire (if he was ever burned), the Voice (any shout), beasts and
  werewolves (if mauled), the walking dead and summoned Daedra (Superstitious), being alone (cowards when his men die).
- **Weaknesses** (extra damage or a stagger): silver for werebeasts, fire and sunlight for vampires, frost for a man
  frostbitten before, poison for a drinker, "a maimed hand: disarms easily", "drunk after dark" (Drunk quirk, worse
  after an inn night), "skooma-sick" (SkoomaFiend between doses).
- **Strengths / immunities**: "fire-scarred: no longer fears the flame, resists it", "arrow-proof" (a big shield; arrows
  barely hurt), "never sleeps" (can't be sneak-attacked, always detects), "unbending" (immune to fear, calm and fury
  spells: Proud, Loyal), "poisoned blade", "horn-caller" (summons his men when hurt), "knows a word of power" (rare;
  Nord outlaws who sought the old ways; a single Unrelenting Force), "Daedra-blessed" (from his Power, rare-factions).
- **Rage triggers** (he gets stronger and reckless): seeing the player wear his dead brother's armour (gear trophies),
  seeing the follower who scarred him, being hit by the kind of weapon that maimed him, a Talos amulet (for a Thalmor),
  a Thalmor (for a Talos man), his shield-brother falling.

Traits **grow from his history**, which is what makes them feel earned: burned once, he fears fire; burned twice and
survived, he becomes fire-scarred and immune. Beaten by arrows from the dark, he learns to "never sleep". This is the
Mordor "adapts to how you beat him" loop, done through Grudgeborn's own records.

**Learning them:** through the menu branch's existing fact sources (meetings, spared men, witnesses, letters, X-ray
hits, camp papers, rumours), each new trait becoming one more fact bit; plus interrogation (interrogation-leads) and a
spy (proposal 6), who reveals all. Learned traits show in the person's page and the title card's line.

**Why Mordor:** combat individuality is the pillar Grudgeborn has only the start of (one fear, no live effect), and
the one that makes each nemesis a different fight.

**Builds on:** grudgeborn-menu's `Fear`, `Style`, heirloom and `Person::intel` facts (`world_kit.cpp`,
`world_leads.cpp`), temper, quirks, `might`, marks for life, X-ray wounds (by damage type), followers' scars, gear
trophies, Powers' blessings, interrogation-leads. A `data/nemesis_traits.json` table: trait, what grants it (history
conditions), what reveals it, its game effect. Best started after grudgeborn-menu is on main.

**Game side** (the real work): applied at spawn and in the hit sink.
- Resistances / weaknesses: `ModActorValue` on resist values, or extra `DamageActorValue` on matching hits.
- Fears: on a matching hit (fire damage, a shout's hit, a beast's attack) cast a vanilla fear spell on him (form
  checked against the masters) or push a flee package (action-layer's generator writes PACK).
- Arrow-proof: heal back most of an arrow's damage after the hit (approximate, no hook needed).
- Never sleeps: high detection (Sneak-related values) and no sneak bonus against him.
- Horn-caller: a vanilla horn sound, then proposal 2's delayed spawn.
- A word of power: a vanilla shout spell added for the encounter.
- Rage: a short buff (health regen, attack damage) and a taunt line.

**Risks:** balance on a heavily modded load order (Requiem in LoreRim): effects as multipliers with INI scales; some
effects only approximate (arrow-proof). Size L if done in full; one session can do the core table plus fears,
weaknesses and resistances, a second the rest.

### 4. Power struggles you can see coming and meddle in (L) — First, after 2

**Player sees:** the Hierarchy tab and rumours announce what is coming: "In two days, Hroki will challenge his captain
to a duel at Fort Greymoor." "The Forsworn will hold a feast at Druadach Redoubt; the hagraven means to raise a new
Briarheart." Go there and it plays live; skip it and it resolves off-screen. What the player does decides who rises:
kill the challenger, help him, poison the feast's mead, warn the target, or let it play out and kill the tired winner.

**Kinds, by outfit (Skyrim, not a reskin):**
- **Challenge duel** (Nords, Orcs, Companions-adjacent outfits; faction-politics already has the Orc chief's duel).
- **Feast** at a camp or mead hall: an officer celebrates; more men, drunk men (the Drunk quirk); a chance to strike
  many at once. The Forsworn's version is a hagraven rite (a Briarheart made at dawn: stop it or face him).
- **Ambush of a rival** on the road (bandits, Reavers, the Black-Briars' kind).
- **Denouncement**: a rival who keeps Talos is reported to the Thalmor (faction-jobs has it) and taken by justiciars on
  a road: free him and he owes you; let it happen and his seat opens.
- **Trial / execution**: the Legion's court-martial, a jarl's court, a Forsworn "trial by briar".
- **The Embrace**: a vampire master turns his favoured thrall (vampire-hunger), a pack turns a recruit (Frostmoon).
- **Black Sacrament / Morag Tong writ** on a superior (faction-jobs): stop the assassin or let it through.
- **Recruitment drive**: an officer swells his band in a town (npc-recruitment, Stormcloak speeches).

**Why Mordor:** this is how the ladder becomes *yours to shape*, the heart of the Shadow games' mid-game.

**Builds on:** the shared planned-events model (place + window, live or missed, evidence, `upcomingPlanned` /
`foilPlanned` for leads), shake-ups and `Goal::Rise`, the `powerStruggle` hook, Rival bonds, interrogation leads,
rumours, the broadsheet, faction-politics' behaviours.

**Game side:** each kind needs a live scene: two officers and their men placed at the spot, packages from action-layer
(sandbox and drink for the feast, a duel ring of men watching for the challenge), outcome reported back. Missed ones
resolve with `might` and traits.

**Risks:** the biggest one here; depends on the planned-events model and action-layer merging first. Do it as
"duel and feast" in one session, then the rest kind by kind.

### 5. Coming back wrong, and making death stick (M)

**Player sees:** a "killed" nemesis returns more often (say 1 in 15 for named men whose death the player didn't make
certain, instead of 1 in 100) and **looks it**: a vanilla scar head part on his face, burns, a missing eye (a blindfold
or eye-patch-like hood where one exists), heavier armour to cover a wound, his epithet changed ("the Unburied"). He
opens with a line about it (proposal 1). Some come back *changed*: raised as a Briarheart (Forsworn, faction-hunts), as
a vampire (vampire-hunger), as a necromancer's bound servant (a Dread-thrall: undead, slow, terrifying), bargained
back by a Daedric Prince (rare-factions: Molag Bal, Namira, Peryite) and now owing him.

**Making it stick, the Skyrim way:** there is no decapitation guarantee in Skyrim, so use its own lore of death:
**soul-trapping him** (his soul is in your gem: he cannot return, and a necromancer could buy it), **burning the body**
(a fire kill or a pyre; the Companions' funeral memory fits here), or **witnessing him die and looting him**. A
death the player didn't confirm (fell off a cliff, died off-screen, left in a burning camp) is the one that comes back.

**Why Mordor:** returners are the system's most memorable moments, and the scars are how you recognise them.

**Builds on:** cheating death (mercy), marks for life and their names, X-ray scars, gear (a return refit), hunts'
Briarhearts, vampires' turning, rare-factions' Powers, the death sink (soul trap / fire damage on the killing blow).

**Game side:** head parts via SKSE (vanilla scar HDPTs; face regeneration may need a 3D update; verify), a soul-trap
check on death (the killing hit's magic effects or a filled gem appearing), fire on the killing blow.

**Risks:** head-part changes on spawned leveled actors may not show without a reset; fall back to text and armour.
Keep the rate an INI value.

### 6. Sworn men inside: spies and the betrayal at the decisive moment (M)

**Player sees:** a man who owes the player his life (LifeDebt, sworn debtor) can be asked to **stay in his outfit and
serve the player in secret**. He reports his outfit's plans (free leads), reveals his officers' traits (proposal 3),
and when the player fights his captain, he can be told to turn: mid-fight he strikes his own master. He can be found
out (his comrades' suspicion grows with each lead he gives; a Traitor quirk in a comrade makes it likelier), and then
he is executed in a planned event the player can try to stop (proposal 4).

**Why Mordor:** the spy-in-the-ranks betrayal is the Shadow games' most satisfying trick.

**Lore fit:** oaths and life debts are Nordic to the bone; the Thieves Guild and the Morag Tong live on informants.

**Builds on:** mercy's LifeDebt, favours' sworn debtors and turncoats (the turn-on-his-own mechanics exist for
patrols), interrogation-leads' informants, oathbreakers (the risk he breaks the other way).

**Game side:** at the turn, set him hostile to his own side (faction swap like captivity's disguise, in reverse) and
show a line. Mostly core.

**Risks:** small; must never apply to the game's unique NPCs.

### 7. Death threats (S)

**Player sees:** "Write a letter" (courier-letters) gains "Send a threat" to a nemesis or officer, or the player leaves
a note pinned on his camp's door (a Dark Brotherhood echo). He reacts by temper: the proud and hotheads come in
person sooner, better armed (a gear refit), with a bodyguard and his shield-brother; cowards hire others or flee; the
cold set an ambush. Kill him anyway and the reward is greater: his gear's tier, more renown, the outfit's fear.

**Why Mordor:** choosing to raise the stakes is a great self-made challenge.

**Builds on:** courier-letters, gear-progression, reputation (fear), encounters, nemesis-travel.

**Risks:** none worth naming.

### 8. Rivals crash the fight (S)

**Player sees:** while fighting a nemesis, a second one who also wants the player (or wants *him*) arrives: a glory
hunter come to take the kill (the Dragonborn-Breaker's glory hunters), or his rival come to finish him while he's
weak. Three-way fights; the rival may thank the player afterwards, or claim the title.

**Builds on:** Rival bonds, glory hunters, encounter journeys, proposal 2's delayed second spawn.

### 9. Shame and madness (S)

**Player sees:** shaming a beaten officer before his men (spare and rob, a kick, mercy seen by his own) can **cost him
his seat** (he drops a rank at the next shake-up, a rival takes it). Shamed again, a proud man may **break in the
mind**: Sheogorath's touch, an epithet ("the Babbler"), a stronger but erratic fighter who laughs, talks to the air and
sometimes attacks his own (a frenzy effect).

**Builds on:** mercy (Humiliated, shame counts more when seen), shake-ups, `might`, rare-factions (Sheogorath as a Power).

### 10. A band of the player's own (L)

**Player sees:** the spared, the sworn and the broken can follow the player as **retainers** (not vanilla followers):
posted as bodyguards, sent to challenge an officer in a power struggle (proposal 4), placed as spies (proposal 6),
left to hold a cleared camp. They have their own grudges and can betray the player (Oathbreaker), and their deaths
are avenged by their shield-brothers.

**Why:** the *Shadow of War* army fantasy, but by oath and debt rather than mind control, which suits Skyrim.

**Builds on:** player-membership (ranks), npc-recruitment, favours, followers' grudges and titles, camps.

**Risks:** large: a player-led outfit needs runtime outfits (player-defeat notes that saves remap outfits by key, so a
runtime outfit needs that first). Later.

### 11. Strongholds held by named officers (L)

**Player sees:** clearing a camp means facing the men on the Hierarchy page: each camp's garrison is drawn from the
officers whose seat is there, with their traits, bodyguards and a leader in the keep. Kill or turn officers
beforehand and the assault is easier (Mordor's "weaken the fortress first").

**Builds on:** camps-hideouts (garrisons, clearing), wipe-outs and last stands, raids, proposal 2.

**Risks:** placing named actors inside camps that respawn their own leveled occupants; later.

### Order

| Rank | Proposal | Size | One session? |
|---|---|---|---|
| 1 | The meeting: a beat that remembers | S-M | yes |
| 2 | Chain of command, bodyguards, shield-brothers | M | yes |
| 3 | Strengths, weaknesses, fears, triggers + intel | M-L | core + first effects in one; the rest in a second |
| 4 | Power struggles you can meddle in | L | duel + feast in one; more kinds later |
| 5 | Coming back wrong; making death stick | M | yes |
| 6 | Sworn men inside: spies and betrayal | M | yes |
| 7 | Death threats | S | yes (could share a session with 8 or 9) |
| 8 | Rivals crash the fight | S | yes |
| 9 | Shame and madness | S | yes |
| 10 | A band of the player's own | L | no |
| 11 | Strongholds held by named officers | L | no |

### How each proposal compares with what exists

| Proposal | Already on main | Being built (branch) | What is actually new |
|---|---|---|---|
| 1. The meeting | Memories, scars, mercy and defeat records to quote | Title card on sight (grudgeborn-menu); taunting letters (courier-letters) | The spoken/subtitled line in the moment, the camera beat (BossCinematicIntro or slow time + bars), mid-fight and last lines, a TrueHUD boss bar |
| 2. Chain of command | Ranks, shake-ups, kin taking up grudges | Hierarchy tree by rank (grudgeborn-menu: "no serves-under link"); a spared man telling who he answers to (grudgeborn-menu) | `servesUnder`, bodyguards, shield-brothers arriving mid-fight, a leader who must be drawn out |
| 3. Traits | Temper, quirks, `might` | One fear, style, heirloom, routine, all learnable, "???" until known (grudgeborn-menu) | Immunities, weaknesses, rage triggers; traits grown from how he was beaten; live combat effects for all of them (fears included) |
| 4. Power struggles | Rival bonds, `powerStruggle` hook, off-screen duels | Planned-events model; Orc challenges, announced executions and challenges (faction-politics); feast poisonings (faction-night-crimes); raids | Ambition-driven officer-vs-officer events for every outfit, on the Hierarchy page, that reshuffle the ladder |
| 5. Coming back | Cheating death (1 in 100), marks for life, X-ray scars | Briarhearts (faction-hunts), turning (vampire-hunger) | Higher rate for unconfirmed deaths, visible marks (head parts), Daedric bargains, soul trap / fire to make death stick |
| 6. Spies | Turncoats, sworn debtors, oathbreakers | NPC spies for their old outfit (npc-recruitment); leads from informants (interrogation-leads) | A spy the player places in an enemy outfit, who feeds facts and turns on his captain mid-fight |
| 7. Death threats | (none) | Letters to anyone (courier-letters) | The threat and the outfit's response |
| 8. Rivals crash the fight | Rival bonds | Glory hunters (player-defeat) | A second nemesis joining the same fight |
| 9. Shame and madness | Humiliated / Broken outcomes | (none) | Losing rank; Sheogorath's touch |
| 10. A band of your own | Patrol aid from sworn outfits | Joining factions (player-membership), NPCs joining (npc-recruitment) | A player-led outfit of retainers |
| 11. Strongholds | Camps, clearing, last stands | Raids (faction-raids), checkpoints | Named officers as the camp's garrison |

**Build first: 1, 2 and 3**, in that order. 1 is cheap and changes how every meeting feels. 2 gives the ladder its
shape and is what 4, 6, 8 and 11 hang on. 3 is the missing pillar. 4 next, once the planned-events model and the
action layer are on main. 1, 2, 5, 6, 7, 8 and 9 can each be one session, independent of each other once 2 is in
(7, 8 and 9 touch little but shared encounter code).

## 4. Presentation in game

**The encounter moment.** Vanilla Skyrim gives mods no cutscene camera (the free camera is a console toggle; the
kill camera only fires on killing blows), but SKSE plugins can drive the camera, and the user's LoreRim list already
has ones that do. So the beat can lean on **external mods as soft requirements**, the way Grudgeborn already treats
Magelight UI and Phantasm (used when present, a plain fallback when not):

- **BossCinematicIntro** (Nexus 194003, v2.1.0 in LoreRim; SKSE, CommonLibSSE-NG, GPL-3.0 with a modding exception,
  source published with each release). When combat starts with a boss within its trigger distance it moves the camera
  to frame him (presets such as BustUp, Angled, BehindBoss), with a black transition, a vignette, his name on screen
  and a sound, then returns the camera (about 1.2 + 1.5 + 0.6 s by default). That is the Mordor intro shot. What needs
  checking in its source before relying on it: **how it decides who is a boss** (its DLL reads keywords and hints at a
  Papyrus native class, `BossIntroNative`), and whether another plugin can start an intro for a chosen actor or at
  least mark him a boss. If it can, Grudgeborn marks the lead of a nemesis encounter (the same moment as the title
  card) and shows its subtitle taunt during the hold. If it can't, ask its author or skip it. Runtime interop only, no
  copied code.
- **TrueHUD** (in LoreRim, with boss-bar lists): a boss health bar with the nemesis's name and epithet across the
  bottom of the screen for the length of the fight. TrueHUD has a plugin API for other SKSE plugins (check its header
  for the boss-bar calls). Cheap and very Mordor.
- **CinematicClash** (in LoreRim): weapon-clash standoffs, optionally only with bosses, recognising bosses from its own
  lists and TrueHUD's. If nemeses count as TrueHUD bosses, a clash with a nemesis gets the standoff for free.
- **Letterbox bars**: if none of those draws them, Magelight UI (already a soft dependency) draws two black bars in
  Grudgeborn's own HUD view, timed with the camera shot.

Without any of them: slow time (the Slow Time shout's global time multiplier) for about 1.5 s, the actor turns and
head-tracks the player, a vanilla idle, the title card and the subtitle; a Prompt-level notice without Magelight UI. Once
per meeting either way.

Requirement or soft dependency: soft, as with Magelight UI and Phantasm. A hard requirement would stop the DLL loading
on a load order without the mod; a soft one only loses the camera shot. Grudgeborn is private and LoreRim has all
three, so in practice the user always gets them.

**Voice.** No new voice acting. Vanilla combat barks of the actor's voice type for the sound (tone, lip movement), with
Grudgeborn's own text as the subtitle; text only where no bark fits. Copying vanilla voice files into Grudgeborn's own
dialogue records is possible in a private mod but means a dialogue plugin and lines per voice type; not worth it
before the subtitle version proves itself.

**The lineup (Hierarchy tab).** Extend the menu that grudgeborn-menu built, don't replace it:
- lines from each officer to the men under him (proposal 2), bodyguards as small cards beside their master, sworn pairs
  joined by a short double line;
- under each card a row of trait icons: learned traits named, unlearned ones as "?" (proposal 3), the count known of
  the total;
- a strip above the tree for **what's coming** (proposal 4): "In 2 days: Hroki challenges Captain Vigdis, Fort
  Greymoor", each opening the lead; and recent moves ("Rose: Hroki, after Vigdis fell to your blade");
- returners marked ("came back"), the shamed ("shamed"), spies of the player's ("yours", only to the player);
- the leader's card shows his guards and how many captains stand between him and the player.

**Intel.** grudgeborn-menu's person page already lists every fact ("???" until learned) and "How you know of him".
New traits join those lists as more facts, with how each was learned ("seen at Valtheim", "Hroki talked") and how many
remain. The title card's one line prefers a learned weakness
when there is one ("Fears fire. You burned him once.") so the intel lands at the moment it is useful.

## 5. Not proposed (already built or being built)

Promotion for beating the player and the Dragonborn-Breaker title (player-defeat), kin taking up grudges, followers'
nemeses, the title card and the hierarchy menu, portraits, interrogation and leads, raids, Orc challenge duels,
Briarhearts and vampire turning, joining and recruiting into factions, wipe-outs. The proposals above extend these
where noted.
