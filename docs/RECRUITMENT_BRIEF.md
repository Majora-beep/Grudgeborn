# Brief: people join outfits and get recruited (branch npc-recruitment)

Written by the coordinating session for the session that builds this. Delete this file when the work is done
(its content belongs in DESIGN.md then).

## What the user asked

- "NPCs should also be able to join other factions within reason, there should be factors that influence it. For example
  due to poverty an NPC might become a bandit. Certain factions may try to recruit certain NPCs like the storm cloaks
  their success should depend on a few factors"
- "It should be more than just those factions, guild factions should be joinable"
- "Imperial legion should also recruit like the storm cloaks"
- "Well it should be strict depending on the faction like the Thalmor for example they would only allow certain races"

## Strict admission per faction (the user's last point: build this first)

Who a faction will take at all is a hard rule per outfit, checked before any of the soft factors below; the soft factors
only decide among those who pass. Data-driven (`data/outfits.json` or a new `data/recruitment.json`), with the lore
reason next to each rule like `data/jobs.json` does. The outfit's existing `races` list is the mix of its roster, not
its admission rule: keep them separate. Rule kinds, at least:

- **Races allowed**, strict: the Thalmor take Altmer only (others may be informants or hired hands through jobs, never
  members); the Forsworn take Reachmen (Bretons of the Reach, and Nords born there only if the data says so); orc
  strongholds take Orcs only (plus wives by marriage); the Stormcloaks take Nords, with rare exceptions only where the
  lore has them; Ulfric's men turn away Dunmer and Argonians; the Rieklings, Thirsk and Falmer take no one.
- **Closed / by blood or marriage only**: the great families (Battle-Born, Gray-Mane, Black-Briar...) take kin and
  in-laws, never strangers; clans the same.
- **By transformation only**: vampire covens and the Volkihar take only those they turn; werewolf packs only the ones
  given the blood. The Frostmoon pack always turns its recruits (the user: "the frostmoon pack will always make its
  recurits into werewolfs or werebears"): every one becomes a werewolf or a werebear (Solstheim's own beast,
  Dragonborn.esm; find its race/spell records and verify them), never stays a plain mortal member. Which beast is
  recorded on the person and kept. (Vampire feeding and turning NPCs is a separate branch, `vampire-hunger`: this branch
  only needs the hook "a person was turned by outfit X" that the vampire branch will call.)
- **Ranks inside an outfit can have their own rule**: the Companions take any worthy fighter of any race (Ria, Athis,
  Njada: a trial of honour, see "By deed" below) as a Whelp and then a full member; only promotion into their inner
  Circle needs the werewolf blood, given by the Circle. So a rule can apply to joining the outfit or to reaching a
  rank in it; most Companions are never in the Circle.
- **A rank can grant powers** (the user: "if an npc gets to the inner circle high ranks of the companions they should be
  given the werewolf ability"): a person promoted into the Circle is given the blood, and from then on he is a werewolf
  in the sim and in game.
  - In the sim: a `werewolf` flag on the person (saved), a story line ("took the blood of the Circle in 4E 201"),
    Hircine's attention (prince_hircine favour, the Hunters' and the Frostmoon pack's regard), the Silver Hand hunting
    him by name, and the secret: a witness who sees him turn spreads it (rumours, news), and Vigilants of Stendarr take
    an interest. A cured Circle member (Kodlak's wish, Glenmoril witch heads) loses it.
  - In game: when he is spawned or met, he can turn into a werewolf in a fight (badly hurt, or at night, a little like
    the game's own NPC werewolves). Find how the masters make an NPC transform (the Frostmoon pack and the Companions'
    quests turn NPCs: look for the spells, races and scripts, e.g. `WerewolfBeastRace`, the NPC change spells and the
    `DLC2dunFrostmoon*` records in Dragonborn.esm) and reuse that mechanism; verify every form against the masters, and
    report what only the game can confirm (the transform, the turn back, his gear surviving it).
  - Make the rule general: data can attach a power to a rank or an outfit (a vampire coven's turned members can be
    vampires the same way), not a Companions-only special case.
- **By faith**: Vigilants of Stendarr take the devout of the Divines, never Daedra worshippers; cults take only that
  Prince's devout or the lost they convert; the Thalmor never take Talos worshippers.
- **By deed or sponsor**: the Dark Brotherhood only after a killing or the Black Sacrament; the Thieves Guild through a
  member's word; the College through an entrance test (magical talent); the Companions through a trial of honour.
- **Never recruit**: outfits that are a people rather than a membership (the Falmer, dragons, Rieklings) or whose ranks
  the game fixes (the Psijics, the Blades before the main quest).

Look each rule up in the lore before writing it; where the lore is unclear, keep it strict and say so in the data note.
sim_test must show the rules hold: no non-Altmer ever joins the Thalmor, no stranger marries into nothing and joins a
family, no one joins the Volkihar unturned, and so on for every rule kind.

## The task

Design and build people changing outfits in Grudgeborn: the headless core (`core/`), data in `data/*.json`, tests in
`tests/sim_test.cpp`, and the plugin side where it shows in game. Worktree `Z:\Grudgeborn-recruitment`, branch
`npc-recruitment` (cut from main c972f35); `lib` is a junction to `Z:\Grudgeborn\lib`. Main has since gained
faction-jobs (1dfb6e1): `git merge main` first (main is moving to `Z:\Grudgeborn`) and use jobs where they fit
(a hired sellsword may stay on; guild work as a way in).

Read first: `docs/DESIGN.md`, Person (`core/include/gb/person.h`: traits, temper, faith, homeHold, trade, quirks, story,
debts/mercy, kin), outfits (`core/include/gb/outfit.h`, `data/outfits.json`: kinds, agendas, holds, races, men/menCap,
money, provokedOnly, storyWar), `core/src/history.cpp`, wars (`world_wars.cpp`), unaffiliated and remnant people
(kNoOutfit, `meetStranger`), faction jobs (`core/src/world_jobs.cpp`, `data/jobs.json`).

### Every outfit kind is joinable, within reason, each with its own way in

- **The civil war, both sides recruit:**
  - Stormcloaks: Talos-worshipping Nords, kin killed or shamed by the Empire or the Thalmor, the Markarth Incident, Ulfric's
    holds (Eastmarch, the Pale, Winterhold, the Rift...).
  - Imperial Legion, just as actively: Imperials, Legion-born families, loyalist Nords of Haafingar/Whiterun/Falkreath,
    Bretons and Redguards seeking pay, men who owe the Empire (a pardon or a debt: a prisoner offered service instead
    of the block), veterans of the Great War.
  - Both run drives in wartime, harder after a lost battle or a taken hold; a war going badly makes it harder for the
    losing side (desertions up). Pay and the outfit's money matter. Kin on the other side make it hard; brothers on
    opposite sides is a story.
- **Guilds:** the Companions (the worthy and strong, a test of honour; the Circle's werewolf secret), the College of
  Winterhold (magical talent, an entrance test; Altmer/Bretons/Dunmer common, Nords mistrust it), the Thieves Guild (the
  poor and light-fingered of Riften, sponsored by a member, luck rising and falling with the guild), the Dark Brotherhood
  (only through a killing, the Black Sacrament, or being sought out), the Bards College (talent), the
  Dawnguard/Vigilants (vampire and Daedra hunters, the devout and the bereaved), the Blades, the East Empire Company and
  caravans, any other guild in data.
- **Others:** the Thalmor among Altmer; clans, families and orc strongholds (marriage, blood, oaths, an orc winning a
  place); cults (the lost and the devout of that Prince); gangs and bandits (poverty, bounties, the desperate); the
  Forsworn (Reachmen).

### Factors

- Push: poverty and debt, a lost trade or home (a burned farm, a wiped-out outfit's remnants), grief and revenge, faith,
  crime and bounties, race and prejudice (Dunmer in Windhelm), addiction, the player's actions (robbing or sparing him).
- Pull and recruiting drives, success depending on traits/temper/skills, faith, race, hold, kin already in, the outfit's
  strength, money and pay, its standing with the person's current outfit, how the war goes, the player's renown/menace.
- Within reason, hard limits: lore leaders and named story NPCs never move; no Altmer Stormcloak zealot, no
  Talos-zealot Thalmor; each guild's requirements; rank resets on joining; outfits at menCap stop recruiting; deserters
  are hunted by their old outfit; spies and turncoats.

### Consequences

Chronicle/news/rumours ("a farmer from Rorikstead took up with the bandits at Valtheim", "a Breton hedge-mage was
admitted to the College", "the Legion took on three men at Solitude after the fall of Fort Hraggstad"), grudges carried
into the new outfit, kin following each other, a nemesis switching sides and keeping his grudge, in-game appearance on
the next spawn (gear and faction from the new outfit). Saves round-trip; INI switches and rates.

Verify every Skyrim form/editor ID against the masters (tools/list_factions.py, tools/list_records.py on
`X:/Modlists/LoreRim/Stock Game/Data`), never guess.

## Done

DESIGN.md section, data, core + plugin, sim_test checks: poverty pushes some into banditry gradually; Stormcloak and
Legion recruitment each favour their own kind of man and rise in war (the losing side struggles); each guild admits only
those who fit; hard limits hold; consequences logged; save round-trip. Full build, then `.\build\Release\sim_test.exe
data 10`, `40`, `80` all printing ALL CHECKS PASSED. Commit on `npc-recruitment`. Never merge into main, push, or
deploy to MO2. Report what only the game can verify.

## Context

Grudgeborn is the user's private Skyrim SE/AE SKSE nemesis and living-world mod (C++23 headless core gb::World behind a
Simulation/GameApi seam in `core/include/gb/backend.h`, CommonLibSSE-NG plugin in `plugin/`). All Grudgeborn files live
on Z:; never create files under X:\Grudgeborn*. The LoreRim modlist and its masters stay on X: (read-only reference).
Build with `C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe`:
configure a fresh `build` dir (same generator/options as `Z:\Grudgeborn\build\CMakeCache.txt`), then
`--build build --config Release -- /m`. sim_test does not compile the plugin, so always build everything. Inspired by
RDR2 enRAGE but no enRAGE code or files, never decompile it; separate from the user's OoT bridge project; don't share
the build; other sessions work in sibling worktrees, touch only this one. Write C++ string literals with an editor, not
shell heredocs.
