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
