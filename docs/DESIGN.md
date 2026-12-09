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

## Next

1. **Resolver tool** (`tools/resolve_forms.py`): read Skyrim.esm and the load order for faction
   FormIDs (so editor-ID lookup isn't needed), Location editor IDs and holds for `camps.json`, and
   leveled actor bases per outfit (bandits, Forsworn, Silver Hand, Thalmor patrols...) for spawning.
2. **Spawning properly**: per-outfit bases, placement on navmesh out of sight, behaviour by temper
   and hate (talk first, back down, draw), name cards.
3. **More player deeds**: dialogue (greet, insult, intimidate, persuade), theft and pickpocketing,
   bleedout (downed and spared), surrender, horses, masks and hoods (face covered), witnesses.
4. **Menu**: roster and hierarchy, a person's page (story, temper, grudge, wounds), the world chronicle, the X-ray log
   with a turnable skeleton (pose + shot path from the log),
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
