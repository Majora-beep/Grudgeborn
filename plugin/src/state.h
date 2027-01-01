#pragma once
// Shared plugin state. Everything touching the simulation runs on Skyrim's main
// thread (SKSE tasks); event sinks only queue GameEvents.
#include "gb/backend.h"
#include "gb/text.h"
#include "gb/quest_state.h"
#include "gb/removal.h"
#include "gb/world.h"

#include <sstream>

struct ID3D11ShaderResourceView;  // phantasm::ViewState

struct ID3D11Device;
struct ID3D11DeviceContext;

namespace grudge {

struct State {
    gb::WorldData data;
    gb::WorldSettings settings;
    std::unique_ptr<gb::GameApi> game;
    std::unique_ptr<gb::Simulation> sim;
    bool dataOk = false;
    bool worldReady = false;      // a world exists for the current save
    bool loadedFromSave = false;  // the co-save carried one
    bool savedWithUs = false;     // the co-save had any Grudgeborn record: the save was made with Grudgeborn installed
};
State& S();

// What we do on the game's thread, in a word, for the log if the game stops there (ticker.cpp). Literals only.
inline std::atomic<const char*> g_doing{ "nothing" };
struct Doing {
    explicit Doing(const char* what) : before(g_doing.exchange(what)) {}
    ~Doing() { g_doing = before; }
    Doing(const Doing&) = delete;
    const char* before;
};

// factions.cpp: Skyrim faction FormID -> the faction key outfits.json uses.
namespace factions {
void Resolve(const gb::WorldData& data);
std::vector<std::string> KeysOf(RE::Actor* a);
std::vector<std::string> WaysOf(RE::Actor* a);  // villains' and jobs' factions (data/minds.json)
}

// people.cpp: turning Skyrim actors into ActorInfo, and the GameApi.
namespace kit {
void Equip(RE::Actor* a, const gb::SpawnRequest& req);  // kit.cpp: his style's weapon (or spells) and his heirloom
}

// config.cpp: Grudgeborn.ini with what the player picked in the menu's Settings tab laid over it. Whoever reads the INI
// reads it here. main.cpp's ApplySettings has everyone read it again after a pick.
namespace config {
std::istringstream Open();
std::string PageJson();                                         // what the Settings tab shows
bool Pick(const std::string& id, const std::string& value);     // "Section.Key"; false: not offered
void ClearPicks();                                              // back to what the INI says
}
void ApplySettings();  // main.cpp: every part reads its settings again, and the running world gets them

// removal.cpp: the one way out of the game for whoever or whatever we placed: hidden now, deleted a second or two later
// (gb/removal.h: both at once crashes). Never Disable() and SetDelete(true) in one go.
namespace removal {
void Take(RE::TESObjectREFR* r);
template <class T>
void Take(const RE::NiPointer<T>& r) { Take(r.get()); }
bool Going(const RE::TESObjectREFR* r);  // taken, and only waiting to be deleted
std::vector<RE::FormID> Waiting();       // for the save (alife.cpp keeps them with its own)
void Tick();                             // ticker, every pass of the running game
void Reset();
}

// A form of a plugin by its own ID there. Never TESDataHandler::LookupForm<T> for a T that stands for several record types
// (TESBoundObject, TESObjectREFR...): that wants the exact type, no record is a plain "bound object", and it found nothing,
// ever (until 2026-12-28: no A-Life squads, no goods for a delivery, no market stalls, no coffins).
namespace look {
template <class T>
T* Up(RE::FormID id, std::string_view plugin) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    auto* form = dh && id ? dh->LookupForm(id, plugin) : nullptr;
    return form ? form->As<T>() : nullptr;
}
}

// Never TESQuest::IsRunning(): it is true of a quest that never started (gb/quest_state.h).
namespace quests {
inline bool Running(const RE::TESQuest* q) { return q && gb::questRuns(q->data.flags.underlying(), static_cast<bool>(q->promoteTask)); }
// What a journal quest of ours still needs before it can be read in the quest log (intel.cpp, job_journal.cpp, kidnap.cpp).
inline gb::JournalStep Step(const RE::TESQuest* q, const RE::BGSQuestObjective* first, int open) {
    return gb::journalStep(q->data.flags.underlying(), static_cast<bool>(q->promoteTask), q->currentStage, open, first ? static_cast<int>(first->state.underlying()) : 1);
}
inline std::string Told(const RE::TESQuest* q, const RE::BGSQuestObjective* first) {  // for the log
    return std::format("flags {:X}, stage {}, objective {}", q->data.flags.underlying(), q->currentStage, first ? static_cast<int>(first->state.underlying()) : -1);
}
// One the player can follow: it has a type, or at least objectives.
inline bool Journal(RE::TESQuest* q) { return q && (q->GetType() != RE::QUEST_DATA::Type::kNone || !q->objectives.empty()); }
constexpr int kAskAgain = 5;  // passes (2 s each) an entry may take to show before the log says so
}

namespace people {
gb::ActorInfo Describe(RE::Actor* a);
const char* Shown(RE::TESObjectREFR* a);  // the name the game shows for him, as UTF-8 (gb/text.h); null when he has none
// An animal, a monster or a machine (Dwarven automatons carry neither of the others' keywords): no name, no grudge, no debt.
bool Creature(RE::Actor* a);
bool Mannequin(RE::Actor* a);  // a player home's armour stand: to the game it is a person
// The enemy or helper of a running quest that is not ours, or one whose own script waits for his death: never taken away.
bool QuestMan(RE::Actor* a);
std::string RoleOf(RE::Actor* a);  // his base's name ("Bandit"), whatever he goes by
// One of the game's (or a mod's) named people: the unique flag, or a name of his own that is not a role (names.json
// "Common" "generic"). Never renamed, adopted, re-dressed or taken down by Grudgeborn.
bool IsNamed(RE::Actor* a);
gb::MindNow MindNow(RE::Actor* a);  // a named one: the name the game shows for him, his relationship rank with the player
// Made by a mod: neither his reference nor his base comes from the game's own masters. A mod that changes one of the
// game's people leaves him the game's.
bool ModAdded(RE::Actor* a);
bool GaveUp(RE::Actor* a);   // he yielded for good (Combat Scars): out of the fight, though he stands
// Followers: player teammates and CurrentFollowerFaction members (Lydia, Serana, Hearthfire housecarls...), not summons.
bool IsFollower(RE::Actor* a);
// Fights on the player's side for one fight (a raid he rides with, a helper): the game's teammate mark, but he is no follower.
void Lend(RE::Actor* a, bool on);
// On the player's side in a fight: himself, his followers, his summons, and whoever walks with him without the game's
// follower marks (some mods' companions, someone he escorts). Neither debts nor grudges come of a fight among these.
bool OnPlayerSide(RE::Actor* a);
bool Foe(RE::Actor* a);  // hostile to the player, or fighting him right now: whatever helps him then is no kindness
void TickFollowing();  // main thread: who walks with him now
gb::FollowerInfo DescribeFollower(RE::Actor* a);
float HealthFraction(RE::Actor* a);
gb::Race RaceOf(RE::Actor* a);
std::string PlaceOf(RE::TESObjectREFR* ref);  // the town he is in, or the hold outside towns
std::string HoldOf(RE::TESObjectREFR* ref);
bool InTown(RE::TESObjectREFR* ref);
std::unique_ptr<gb::GameApi> MakeGameApi();
void TickRescues();
// His body (bodies.cpp: his own if he has one) at `at`, named, marked; onSpawned answered. inView: his own body was
// already where the player may see him, so it was left there (the caller must not move him).
RE::Actor* Create(const gb::SpawnRequest& req, RE::TESObjectREFR* at, bool* inView = nullptr);
void Engage(RE::Actor* actor, const gb::SpawnRequest& req);            // he got there: ally, combat, his patron's help
void ApplyGrowth(RE::Actor* actor, const gb::Growth& g);               // his skills and level gained in the world (world_levels.cpp)
void ReportEquipment(RE::Actor* actor);                                 // what he wears and carries -> Simulation::equipmentSeen
void ReportStats(RE::Actor* actor, gb::PersonId person = gb::kNoPerson, bool ownBody = true); // his real level and skills -> Simulation::actorStatsSeen
}

// bodies.cpp: one body for life for every named person of the sim (kept, hidden while away, never a second copy).
namespace bodies {
constexpr std::uint32_t kRecord = 'BODY';  // co-save record: the kept bodies, whose they are, their stats as made
struct Taken {
    RE::Actor* actor = nullptr;
    bool fresh = true;    // a new body (false: his own, shown again)
    bool inView = false;  // his own body, already where the player may see him: the caller must not move him
};
// A named person's own body (shown again, moved to `at` unless in view, his stats put back as made), else a new one
// placed at `at`: kept for life when he is named, temporary as before when not (req.person 0, or a corpse).
Taken Take(const gb::SpawnRequest& req, RE::TESBoundObject* base, RE::TESObjectREFR* at);
Taken Take(gb::PersonId person, std::uint32_t knownRef, const std::string& name, RE::TESBoundObject* base, RE::TESObjectREFR* at);
bool Release(RE::Actor* a);  // a kept body: hidden once out of sight (true); false: not kept here
void Dismiss(RE::Actor* a);  // where a spawner used to delete a body: a kept one is released, any other deleted
bool Kept(RE::Actor* a);
void InUse(RE::Actor* a);    // a kept body put away by Tick is wanted again (the caller enables and moves him)
bool Has(RE::Actor* a);      // anyone's body here, the game's own NPCs we dress included
bool Made(RE::Actor* a, RE::ActorValue av, float& value);  // a kept body's stat as it was made (before anything of ours)
void Protect(std::vector<RE::FormID> men);  // others of ours out in the world (A-Life's squads): slots left over go to them
void Tick();  // hides bodies left behind, removes those of the dead
void Save(SKSE::SerializationInterface* s);
bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t length);
void Revert();
}

// scars.cpp: Procedural Combat Scars' API (optional). Bodies for life are kept by it; the sim's injuries go on as wounds.
namespace scars {
constexpr std::uint32_t kRecord = 'SCAR';  // co-save record: which injuries each body already wears
void Connect();                                       // kDataLoaded; nothing happens later without the mod
void Dress(RE::Actor* a, std::uint32_t injuries);     // a named body as he comes (main thread)
void Forget(RE::Actor* a);                            // his body is about to be removed
void Tick();                                          // every 2 s: nemeses near are kept, bodies no longer anyone's let go
void Save(SKSE::SerializationInterface* s);
bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t length);
void Revert();
}

// travel.cpp: everyone the sim sends starts out of sight and walks or rides to the player (GameApi::approach).
namespace travel {
void Approach(const gb::SpawnRequest& req, const gb::Approach& how);
void Tick();   // ticker, twice a second
void Reset();  // a save loaded, reverted, or a new game
std::string BoundHold();  // the hold of the player's tracked quest target ("" = none or unknown)
const std::vector<RE::ObjectRefHandle>& MapMarkers(RE::TESWorldSpace* ws);  // its map markers (cached)
RE::Actor* Saddle(RE::Actor* rider, const std::string& horseId, RE::TESObjectREFR* at, const RE::NiPoint3& pos);  // his horse, and him on it (nullptr: none)
bool Loaded(const RE::NiPoint3& p);                                       // inside an exterior cell loaded around the player
}

// events.cpp: Skyrim events -> queued GameEvents.
namespace events {
struct Loot {
    RE::FormID item;
    std::int32_t count;
    std::chrono::steady_clock::time_point at;
};
RE::ObjectRefHandle LastLock();       // what the player last started picking
RE::ObjectRefHandle LastContainer();  // what he last opened
void FightOver(RE::FormID who);       // the player let him go: a follower's next blow on him is the follower's alone
std::vector<Loot> RecentLoot();       // what he took from it in the last two minutes
void Install();
void Push(gb::GameEvent ev);
std::vector<gb::GameEvent> Drain();
}

// mercy.cpp: a beaten man drops to his knees instead of dying; the player decides.
namespace mercy {
void Install();
void Tick();
void Frame();  // every frame the world runs (main thread)
bool OnHit(RE::Actor* target, RE::Actor* cause, const RE::TESHitEvent& e);  // true: the hit was part of a mercy choice
void OnDying(RE::Actor* a, RE::Actor* killer);                              // one of ours dies all the same: how, for the log
bool Lying(RE::Actor* a);  // beaten and on the ground: undecided, or spared and the player still about
void Runners(std::vector<std::pair<RE::FormID, RE::FormID>>& out);  // for the save (minds.cpp gives them back after a load): who runs, and where to
void Revert();
}

// othernames.cpp: one man, one name, with NPCs Names Distributor installed; without it only the display name is set.
namespace othernames {
void Connect();                                      // kDataLoaded
std::string NameOf(RE::Actor* a);                    // the name it gave him, now revealed ("" = none)
void Give(RE::Actor* a, const std::string& name);    // he goes by this name from now on
bool Answers(RE::Actor* a, const std::string& name); // is this the name we gave him?
void Loaded();                                       // the co-save's world is read (before NND reads its own names)
void Revert();
}

// severed.cpp: heads and limbs cut off (Next-Gen Decapitations, Dismembering Framework, the engine's own beheadings).
namespace severed {
void Connect();                    // kDataLoaded
std::uint32_t Of(RE::Actor* a);    // gb::LostPart flags known so far; the mods' answers come a moment later: ask again
void Tick();                       // the bodies the sim wants looked at
void Reset();                      // new game / load
}

// favors.cpp: rescues, inns, arrests, near death; allies brought in by a debt.
namespace favors {
void Install();
void Tick();
void OnDeath(RE::Actor* dying, RE::Actor* killer);
void MakeAlly(RE::Actor* a);
void JoinAid(RE::Actor* a, bool sentBySim);  // a patrolman fights the player's attackers (never a follower)
void NoteHit(RE::Actor* target);  // the player hit him: no safe haven for a while
}

// reputation_events.cpp: crimes and witnesses, intimidation, kindness, healing, rescues, cleared camps.
namespace reputation {
void Install();
void CheckRescue(RE::Actor* dying, RE::Actor* killer);
void OnDying(RE::Actor* dying, RE::Actor* killer);               // the dying start: who follows the player, who was running
void OnDeath(RE::Actor* dying, RE::Actor* killer, bool byPlayer);  // dead: a follower lost, the family, a place's dead counted
void OnHit(RE::Actor* target, const RE::TESHitEvent& e);         // the player's blow: his spouse, his children
bool QuestDragon(RE::Actor* a);                                  // the main quest counts this dragon itself, or he is no foe
void DeedSoon(std::string key, std::string what = {});           // from any thread: seen by whoever stands about
int Adopted();                                                   // the player's adopted children (-1: no Hearthfire)
constexpr const char* kAdopted = "Children Adopted";             // alignment.json "stats": our own count, not one of the game's
}

// alignment.cpp: reputation in the game (gb/alignment.h): deeds, a hidden face, and the world's answer in dialogue
// (barter prices, persuasion and intimidation, remarks). Main thread.
// masks.cpp: a mask or a hood hides the player's face (INI [Masks]).
namespace masks {
bool HidesFrom(RE::Actor* seer);  // he can't tell who the player is now
void Tick();
void Reset();
}

namespace alignment {
void Install();                                   // kDataLoaded: the dialogue and barter sink
void Reset();                                     // new game / load: anything still changed is put back
void Deed(const std::string& key, int witnesses, const std::string& what = {}); // a deed where the player stands, seen by this many
void TempleGift(int gold);                        // gold handed to a priest in dialogue
void Threat(RE::Actor* who);                      // the player just intimidated him: what he says about it
gb::Nature NatureOf(RE::Actor* a);
bool FaceHidden(RE::Actor* a);                    // a closed helmet or a mask
bool Misread(const gb::AlignQuest& q);            // it did not, but the quest went past its stage: counted wrongly before 0.2.1
bool StageDone(RE::TESQuest* quest, int stage);  // the stage itself ran (GetStageDone)
bool QuestOutcome(const gb::AlignQuest& q);       // data/alignment.json "quests": did it happen
}

// letters.cpp: the letters menu, couriers who find the player, a courier post in every inn.
namespace letters {
void Install();
void Reset();
void Tick();               // main thread, from the ticker (also while a dialogue is open)
void GiveGold(int amount); // GameApi::courierGold
void LoadSettings();       // Grudgeborn.ini [Letters], again after a change in the menu
bool Posts();              // a courier stands in every inn
bool AtCounter(RE::Actor* innkeeper);  // none does: the innkeeper hands over what came. False: nothing did
void Open();               // the letters menu, as the L key opens it (the Grudgeborn menu's "Write a letter")
bool IsPost(const RE::TESObjectREFR* ref);  // the courier standing in this inn: talking to him opens the letters menu
}

// persistence.cpp: the world rides in the SKSE co-save.
// alife.cpp: A-Life squads in the game (core/src/world_alife.cpp): placed out of sight near the player, driven along
// their road, taken back to records once he leaves. Only refs it placed itself are touched.
namespace alife {
constexpr std::uint32_t kRecord = 'ALIF';  // co-save record: our refs still in the game (deleted after a load)
void Tick();   // ticker, twice a second
void Reset();
void Save(SKSE::SerializationInterface* s);
bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t length);
void Revert();
bool Marches(RE::Actor* a);  // one of a squad's men in the game: A-Life walks him
std::vector<RE::Actor*> MenOf(gb::SquadId squad);
void Truce(gb::SquadId squad, bool on);     // they attack nobody of their own accord
gb::AlifeContext Where();                   // where the player is on the graphs, the hour and the timescale
bool InLoadedArea(const RE::NiPoint3& p);
bool InSight(const RE::NiPoint3& p);        // could he see something appear there
void LeaveBehind(RE::TESObjectREFR* r);     // ours to take away once the player is well off (kept across saves)
RE::TESBoundObject* BaseOf(const std::string& form);  // "Skyrim.esm:039CFC"
bool SettledByAlife(RE::BGSLocation* loc);  // the guards cleared this camp off-screen and we laid its dead: not the player's work
}

// carts.cpp: supply and trade carts on the roads (core/src/world_carts.cpp): a wagon behind a horse, its guards, the
// goods in a chest on its bed, whoever falls on it. One at a time.
namespace carts {
constexpr std::uint32_t kRecord = 'CART';  // co-save record: the cart in the game, taken up again after a load
struct Ini { bool on = true, attacks = true; };
Ini& Settings();                           // Grudgeborn.ini [Camps] bCaravans, bCartAttacks (camps.cpp reads them)
void Tick(const gb::PlayerState& st);      // ticker, twice a second
bool Has(RE::Actor* a);                    // he walks with the cart that is out, or fell on it
void Taken(RE::FormID from, RE::FormID to, RE::FormID base, int count);  // something left a container (camps.cpp's sink)
void Save(SKSE::SerializationInterface* s);
bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t length);
void Revert();
}

namespace persistence {
void Register();
}

// news.cpp: innkeepers' rumours (vanilla Rumors topics), the broadsheet offer and reader, Halls of the Dead.
namespace news {
void Install();
void ResetSession();
std::string HallOf(RE::TESObjectREFR* ref);  // town of the Hall of the Dead ref stands in, "" if none
int InnOf(RE::TESObjectREFR* ref);           // the inn (gb/inns.h kInns) ref stands in, -1 if none
bool IsCourier(RE::Actor* a);                // the letters' courier and the road couriers, ours in the inns included: always at work
void OlderPapers();                          // the courier's bundle of back issues, bought from his post in an inn
void OpenBook(const std::string& bookText);   // the game's Book Menu with this text (the reader the broadsheet uses)
}

// xray.cpp: every hit by the player or a follower, measured and traced (gb/xray.h); vital arrows drop animals.
namespace xray {
void LoadSettings();                    // Grudgeborn.ini [XRay]; before the simulation is made (log cap)
void Install();                         // the hit sink
void OnWorldReady();                    // rewrite Grudgeborn_XRay.log from this save's log
void AppendLog(const std::string& text);
}

// camps.cpp: cleared flags, strongboxes, supply caches, wary outlaw camps, supply caravans on the road.
namespace camps {
constexpr std::uint32_t kRecord = 'CAMP';  // co-save record: wary men's own aggression
void Install();
void Tick(const gb::PlayerState& st);
RE::TESBoundObject* SpawnBaseFor(const std::string& outfitKey);  // someone out of the outfit's lists in forms.json, or null
RE::TESBoundObject* AnyoneFor(const std::string& outfitKey);     // the same, or a hold's own guard
RE::TESBoundObject* StrangerFor(const gb::SpawnRequest& req);    // for an outfit with no lists: a hold's own guard, else a citizen of his race and sex
void Settle(RE::Actor* a, const gb::SpawnRequest& req, bool fresh);  // such a one, placed: his outfit's factions, and no townsman any more
RE::TESBoundObject* Someone(RE::TESBoundObject* form);           // one of a leveled list, which the game can't place itself; anything else as it is
void MakeOutlaw(RE::Actor* a, const std::string& outfitKey);     // outfit factions in, crime faction out
RE::Actor* Place(const gb::SpawnRequest& req, RE::TESObjectREFR* anchor, const RE::NiPoint3& pos);  // his body, name, dress and gear; told to the sim
// A camp a questline seals (Blackreach before Elder Knowledge, Castle Volkihar before Bloodline...): false until the
// quest is done. Anything that takes the player to a camp (defeat, capture) must ask this first.
bool CampOpen(const gb::CampView& v);
bool QuestDone(const std::string& questForm, int stage);  // "Skyrim.esm:02D516": completed or at/after that stage
void Save(SKSE::SerializationInterface* s);
bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t length);  // true: was ours
void Revert();
}

// ui.cpp: Grudgeborn's own UI (docs/DESIGN.md "The UI"): notices, the name card, the nemesis title card, the menu.
// Magelight UI pages when Magelight is installed; the game's notifications and Book Menu otherwise.
namespace intro {
void LoadSettings();                              // Grudgeborn.ini [Intro]
void Install();                                   // hooks the free camera's update (only while a shot runs does it act)
// His title card is due (in sight, leading an encounter): the camera shot out of combat, the small card and a shout (for a
// big rival now and then a glimpse of him) when the player is already fighting. False = not handled (switched off): show the plain card.
bool Begin(RE::Actor* nemesis, const gb::ui::TitleCard& card);
void Tick();                                      // main thread, twice a second: the shot's watchdog, lines in the fight
void End();                                       // a shot under way stops here: camera, time and controls given back
bool Filming();                                   // a shot has the camera and the controls
void Reset();
bool FreeCamReady();                              // the free camera's update is hooked
void AimFreeCam(RE::FreeCameraState* cam, float pitch, float yaw);  // pitch as an actor's angle X: negative = up
}  // namespace intro

// skyshot.cpp: out of doors after a defeat, the hours he lay there run by in the sky.
namespace skyshot {
bool Begin(float hours);                          // false: not now (indoors, no camera): the caller passes the hours
bool Frame(RE::FreeCameraState* self);            // intro.cpp's hook; true = the shot has the camera
bool Running();                                   // false once it is over, or was cut short
float End();                                      // everything given back; the hours still to pass
}  // namespace skyshot

// voice.cpp: written lines spoken in the speaker's own Skyrim voice type (gb/voice.h, docs/DESIGN.md "Voices").
namespace voice {
void LoadSettings();                              // Grudgeborn.ini [Voices]; voices.json and voice_clips.json
void Install();                                   // kDataLoaded: Grudgeborn.esp's topic and global, the voice types
const std::unordered_map<std::string, std::string>& Types();  // "MaleNord" -> "Skyrim.esm:013AE6"
void Tick();                                      // main thread: the next queued line
void Reset();
// Speak this written line in his voice if his voice type has a recording of it; true = voiced (queued).
// urgent (a rally): skips the speaker cooldown and goes ahead of the queue.
bool Say(RE::Actor* a, const std::string& text, bool urgent = false);
// A line of a category (borrowed vanilla lines, docs/DESIGN.md "Voices"): his voice type, his tags; the words if voiced.
std::optional<std::string> SayCategory(RE::Actor* a, std::string_view category, const std::vector<std::string>& tags = {});
bool ShowText(bool voiced);                       // [Voices] bTextWithVoice: show the text too?
// Say it, and show it as ui::Say does unless it was voiced and the text is off.
void Line(RE::Actor* a, const std::string& who, const std::string& text, bool cinematic, bool urgent = false);
}  // namespace voice

namespace traits {
void LoadSettings();                              // Grudgeborn.ini [Traits]
void Install();                                   // the hit sink (fears)
void Apply(RE::Actor* a, const std::vector<std::string>& traits);  // at spawn: World::combatTraits keys
void Tick();                                      // main thread: frightened men get their nerve back
void Reset();
}  // namespace traits

// secondwind.cpp: a strong foe half beaten may rally once (World::secondWind): heals, rages, glows, draws his best weapon.
namespace secondwind {
void LoadSettings();                              // Grudgeborn.ini [SecondWind]
void Watch(RE::Actor* a, const gb::SpawnRequest& req);  // at spawn: his rally rides on the request
void Tick();                                      // main thread: his health, the roll, the rage running out
void Reset();
}  // namespace secondwind

namespace ui {
void LoadSettings();                              // Grudgeborn.ini [UI], then GrudgebornUI.json (what the player changed)
void Install();                                   // kDataLoaded: views, hotkey, crosshair and menu sinks
void Reset();                                     // new world / loaded save
void Tick();                                      // main thread, from the ticker (also while paused)
// Every line Grudgeborn shows goes through here: a category key from data/notices.json (gb/notices.h), the text, and
// the man it is about. The level-only form is for lines without a category ("general", or "system" for prompts).
void Notice(gb::NoticeMsg m);
void Notice(const std::string& key, const std::string& text, std::uint32_t person = 0);
void Notice(const std::string& text, gb::Notice level);
void NoticeDone(const std::string& key);  // a prompt was answered: take it off the screen
// A broadsheet to read (news.cpp, letters.cpp): the menu opens on the printed sheet alone (menu.html gbPaper) and
// closes with it; without Magelight UI, the game's Book Menu with bookText.
void ShowBroadsheet(const std::string& pageJson, const std::string& bookText);
// A question (or a word that wants an answer) in the mod's own look, over the paused game (menu.html gbAsk); without
// Magelight UI, or when another mod's page holds the screen, the game's own message box. It waits until the world is on
// screen, one at a time. `then` gets the button's number on the main thread, once the question is gone.
constexpr int kLeave = 255;                       // Prompt::cancel: Back leaves it without picking any button (then(255))
struct Prompt {
    std::string title, sub, text;                 // text: paragraphs parted by a blank line; one in quotes is speech
    std::vector<std::pair<std::string, std::string>> facts;  // "Pay", "120 septims"
    std::string note;
    std::uint32_t person = 0;                     // whose face stands beside it (a PersonId)
    std::string name;                             // ...and what he is called
    std::vector<std::string> buttons;
    // Things to pick from, listed like a container's: then() gets kRow + the row's place. The page scrolls; the game's own
    // box shows the first few.
    struct Row {
        std::string group;                        // a heading above the first row of each group
        std::string text, sub, right;             // "No. 1347", its date and lead, "5 septims"
        bool off = false;                         // shown, but not to be had
    };
    static constexpr int kRow = 100;
    std::vector<Row> rows;
    int focus = 0;                                // the row picked out at first
    int cancel = -1;                              // the button Esc / B stands for; -1 = he must choose
    std::function<void(int)> then;
};
void Ask(Prompt p);                               // any thread
// Another mod that shows papers and letters its own way (plugin/api/GrudgebornReaderAPI.h).
void ListenToReaders();                           // kPostLoad
bool OfferToReader(const std::string& bookText, bool letter);  // main thread. True: it has taken it, show nothing
bool Reading();                                   // the player reads something in that mod: no questions, no scenes
void Tell(const std::string& text, const std::string& title = {});  // something to read, with one button
bool Asking();                                    // a question is up or about to be, ours or a message box of the game's
std::uint32_t PersonOf(RE::Actor* a);             // his PersonId, 0 = nobody the sim knows
void WatchTitle(RE::Actor* nemesis);              // he leads an encounter: his title card when he comes into view
// The meeting (intro.cpp paints through these). Cinematic: big and centred, with the bars; Compact: small at the top,
// for a nemesis joining a fight already under way.
enum class TitleStyle { Cinematic, Compact };
void ShowTitleCard(const gb::ui::TitleCard& card, TitleStyle style, float seconds = 0);  // seconds: how long it stays (0 = the page's own)
bool CanPaint();                                  // the HUD page is up
// The frame of a camera shot: the bars, how dark the edges go (0..1), all black, and how fast that comes and goes.
void ShotFrame(bool on, bool bars, float edge, bool black, float fadeSeconds);
void HoldBlack(bool on, float fadeSeconds);  // the screen black under our own page until let go, whatever fades the game itself in
void Say(const std::string& who, const std::string& text, bool cinematic);  // a spoken line, as a subtitle
bool MenuOpen();
// Faces for the menu (Nemeses rows, the life-story page): a data: URL for <img src>, and whether the player has seen
// him. Set by whatever takes portraits (mod-197470-compat's portraits::ImageUrl / portraits::Seen); unset, the menu
// shows black silhouettes.
using PortraitUrlFn = std::string (*)(std::uint32_t person, bool known);
using PortraitSeenFn = bool (*)(std::uint32_t person);
void SetPortraitSource(PortraitUrlFn url, PortraitSeenFn seen);
// Faces drawn for the papers (portraits::Sketches); unset, the notices have no pictures.
struct SketchAsk {
    std::uint32_t person = 0;
    bool scaly = false;  // an Argonian
};
using SketchDoneFn = std::function<void(std::uint32_t person, const std::string& url)>;
using SketchFn = void (*)(const std::vector<SketchAsk>& people, std::uint32_t ink, SketchDoneFn done);
void SetSketchSource(SketchFn sketches);
using BeastFn = void (*)(const std::string& key, std::uint32_t ink, std::function<void(const std::string& url, bool coming)> done);
void SetBeastSource(BeastFn beasts);
// Figures for the character lineup and the person page (mod-197470-compat: Phantasm's live views shown on the page,
// and its stored full-figure stills for people too far to draw). Unset, the lineup shows names only: Grudgeborn draws
// no stand-in figures of its own. Wired in main.cpp (kDataLoaded, after ui::Install):
//   ui::SetFigureSource({ .show = liveview::Show,
//       .open = [](std::string_view s, std::uint32_t p, std::uint32_t w, std::uint32_t h, bool faceOn, bool known) {
//           return liveview::OpenPerson(s, p, w, h, { .faceOn = faceOn, .known = known }); },
//       .stage = liveview::SetStage, .close = liveview::Close, .orbit = phantasm::Orbit, .zoom = liveview::Zoom,
//       .still = [](std::uint32_t p, bool known) -> std::optional<ui::FigureStill> {
//           auto f = portraits::FigureFor(p, known);
//           if (!f) return std::nullopt;
//           return ui::FigureStill{ f->url, f->width, f->height, f->standingPx, f->silhouette }; } });
//   liveview::SetStatusSink(ui::FigureStatus);
struct FigureStill {
    std::string url;  // data: URL
    std::uint32_t width = 0, height = 0;
    float standingPx = 0;  // how tall he stands in the picture
    bool silhouette = false;  // his blacked-out figure: the player hasn't seen him
    std::uint32_t top = 0, bottom = 0, left = 0, right = 0;  // the box he fills in the picture
    std::uint32_t turns = 0;  // pictures going round him, this one the first
};
struct FigureSource {
    void (*show)(bool on) = nullptr;  // the menu opened / closed
    bool (*open)(std::string_view slot, std::uint32_t person, std::uint32_t wDevicePx, std::uint32_t hDevicePx, bool faceOn, bool known) = nullptr;
    void (*stage)(std::string_view slot, std::uint32_t wDevicePx, std::uint32_t hDevicePx, float radiusDevicePx, std::string_view light) = nullptr;
    void (*close)(std::string_view slot) = nullptr;
    void (*orbit)(std::string_view slot, float yawDegrees, float pitchPixels) = nullptr;
    void (*zoom)(std::string_view slot, float wheel, float u, float v) = nullptr;
    std::optional<FigureStill> (*still)(std::uint32_t person, bool known) = nullptr;
    bool (*coming)(std::uint32_t person) = nullptr;  // not drawn live yet, but in a moment
    void (*turns)(std::uint32_t person, std::function<void(std::vector<std::string>)> done) = nullptr;
};
void SetFigureSource(const FigureSource& src);
void FigureStatus(const std::string& slot, const std::string& state, const std::string& imageUrl);  // the live views' status sink
// What someone says about the player's reputation (reputation): a speech balloon on the HUD view (shown over
// dialogue too), else the game's notification.
void Remark(const std::string& speaker, const std::string& text);
}

// defeat.cpp: the player's defeat (gb/defeat.h): catching the death, staging the outcome, a captive in progress.
namespace defeat {
void LoadConfig(gb::DefeatData& data);  // Grudgeborn.ini [Defeat], before the simulation is made
void Install();                         // kDataLoaded: other death mods, sinks
void ModeChanged();                     // after LoadConfig, mid-game: who takes his deaths from now on
void OnGameLoaded();                    // new game / save loaded
void Tick();                            // every ticker pass
void TellOn();                          // the telling of a defeat, every 50 ms while Hurry()
bool Hurry();                           // any thread
bool Staging();                         // a defeat is being told (black, or the sky): the controls are taken
bool OtherHas(RE::Actor* a);            // another mod's defeat (Acheron) has him down: hands off
void Guard(bool on);                    // nothing harms the player while a camera shot has his hands tied (intro.cpp)
void GiveItems(std::uint32_t gameRef, const std::vector<gb::HeldItem>& items);
constexpr std::uint32_t kRecord = 'USED';  // co-save record: when the player last wore each thing (a robber may leave those); 2: and whose his essential mark is
constexpr std::uint32_t kRecordVersion = 2;
void Save(SKSE::SerializationInterface* s);
bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t length);  // true: was ours
void Revert();
}

// gear.cpp: what a known person wears (gb/gear.h): tiers, spoils, trophies; the load order's own items by material.
namespace gear {
void LoadSettings();                    // Grudgeborn.ini [Gear], before the simulation is made
void PrepareData(gb::GearData& gear);   // kDataLoaded, before the world: cut lines at missing masters, runtime form ids
void Install();                         // kDataLoaded: the material pools, the actor-loaded sink
void Apply(RE::Actor* a, const gb::Loadout& l);  // now, or as soon as his body stands
// What changes an actor's clothes, arms or race: at once if his body stands, else once the game has built it, in the order asked.
void WhenBuilt(RE::Actor* a, std::function<void(RE::Actor*)> what);
void Wear(RE::Actor* a, RE::BGSOutfit* outfit);  // his outfit from now on, put on him WhenBuilt
std::vector<RE::FormID> Pieces(const gb::Loadout& l);      // what Apply would dress him in
void EquipTrophies(std::uint32_t gameRef, const std::vector<gb::HeldItem>& items);  // after they were put in his pack
void Tick();                            // actors that loaded in: dress the ones we know
void Reset();                           // new game / load
}

// witness.cpp: who saw a kill and what the body tells (gb/witness.h), corpses moved or looted, search parties walking in.
namespace witness {
void Install();
void Tick(const gb::PlayerState& st);
void Reset();
void NoteHit(RE::Actor* target, RE::Actor* cause, const RE::TESHitEvent& e);  // the last blow, for the clues at death
void Scan(RE::Actor* dying, RE::Actor* killer, gb::GameEvent& ev);           // a kill by the player's side: fills the sight
}

// ground.cpp: where somebody can be put down: on the floor, on this side of the walls, or in at the door.
namespace ground {
struct Gate {
    RE::ObjectRefHandle door;  // a load door
    RE::NiPoint3 at;           // where it puts whoever comes in by it
};
bool Indoors(RE::TESObjectREFR* r);
RE::FormID Space(RE::TESObjectREFR* r);                                                 // the interior he is in; 0 = the open world
RE::NiPoint3 Under(const RE::NiPoint3& at);                                             // the floor or the land at that spot
std::optional<RE::NiPoint3> Inside(RE::TESObjectREFR* from, float heading, float reach);  // up to `reach` that way, short of a wall
std::optional<Gate> GateNear(RE::TESObjectREFR* from, float reach);                     // the nearest load door (his own, if he just came in)
}

// raids.cpp: raids between outfits (gb/raids.h): signs, calls for help, warning or joining in dialogue, raids played live.
namespace raids {
void LoadSettings(gb::RaidRules& r);    // Grudgeborn.ini [Raids], before the simulation is made
void Install();                         // the dialogue sink
void Tick();                            // every ticker pass
void OnSpawned(RE::Actor* a, const gb::SpawnRequest& req);  // people.cpp: a raider, defender or courier placed
void OnDeath(RE::Actor* dying, bool byPlayerSide);           // events.cpp death sink
void Reset();                           // new game / load
}

// hunts.cpp: planned hunts and raids played live where the player is (gb/planned.h, gb/hunts.h), and their evidence.
namespace hunts {
void Tick(const gb::PlayerState& st);
void Reset();
void Register(std::uint32_t planned, int side, bool corpse, bool named, RE::Actor* actor);  // from spawnNear (role "planned")
// planned.cpp polls the sim for every planned event; hunts claims its own kinds and says how they ended.
bool SceneStarted(const gb::PlannedScene& scene);          // true: a hunt, watched here
std::optional<gb::PlannedReport> Watch();                   // every pass while it plays: the report once it ended
void Extend(gb::PlanContext& ctx);                          // the hunting grounds, roads, farms and lairs the player is in
void LayOutEvidence(const std::vector<gb::Evidence>& found);  // torn livestock (bodies and words are the sim's)
int OnDeath(RE::Actor* dying, RE::Actor* killer);  // -1: a body laid out (evidence, an altar), 1: a hunt's actor, 0: neither
}

// townsfolk.cpp: more people in the towns' streets (docs/DESIGN.md "Townsfolk")
namespace townsfolk {
void Tick();
void Resume(RE::Actor* a);  // back to what he was about, if he is one of the townsfolk (after actions.cpp had him)
void Brawls(RE::Actor* a, bool on);  // in the game's own brawl faction: the guard and passers-by keep out of it
void Fists(RE::Actor* a, bool on);   // the same, his weapons away, and he can't die of it
void Unarm(RE::Actor* a);
RE::TESNPC* Citizen(gb::Race race, bool female);  // the plain citizen of that race and sex, or null
void Leave(RE::Actor* a);                         // a citizen made for something else (a cart's man): no longer one of the streets
RE::Actor* Settle(const gb::TownPresence& who, RE::TESObjectREFR* at);  // one of them put down at `at`, to live around it (a camp in the wilds)
void Reset();
}

// ticker.cpp: game time and the player, a few times a second on the main thread.
namespace ticker {
void Start();
void ResetClock();
}

// actions.cpp: the action layer in game: planned events played out by real actors (gb/plan.h, Grudgeborn.esp).
namespace actions {
void Install();                                  // Grudgeborn.ini [Actions]
void Reset();                                    // new game / load
void Tick(const gb::PlayerState& st, float dtHours);
bool Patrol(RE::Actor* a, RE::TESObjectREFR* at);  // he walks about near `at` (GB_ActSandbox) until Free: a captive's jailer
void Free(RE::Actor* a);                            // back to his own AI (only from a Patrol)
RE::TESObjectREFR* CampSpot(const std::string& campName);  // a camp's map marker
RE::TESObjectREFR* CampSpot(const gb::CampView& camp);     // ...without going through all the camps for it
// For a few seconds (minds.cpp): sent to `to`, or standing where he is; then given back. Nobody already doing an action.
bool Busy(RE::Actor* a);
bool Send(RE::Actor* a, RE::TESObjectREFR* to, bool run);
bool Stay(RE::Actor* a);
void Done(RE::Actor* a, RE::FormID to);             // to: where he was sent, 0 = he was told to stay; not if something else took him since
bool Idle(RE::Actor* a, const std::string& form);   // one of the game's animations ("Skyrim.esm:03EA32")
}

// minds.cpp: everyone the player meets has a mind (gb/minds.h): who is near him -> the sim -> what they do about it.
// roads.cpp: whoever wants something of the player on the road (world_squadmeet.cpp): the man who ran for help, the leader
// of a squad; and a fight heard, a burnt camp's smoke seen from afar.
namespace roads {
void Tick();
void Order(gb::SquadTask task, const std::string& where);  // to the player's own men, from the menu
void Reset();
}

namespace street {
constexpr std::uint32_t kRecord = 'STRT';  // co-save record: what of ours stands in the save, to be undone after a load
void LoadSettings(gb::StreetRules& r);     // Grudgeborn.ini [Street], before the simulation is made
void Tick();
void Reset();
bool StartBrawl(RE::Actor* foe, std::uint32_t id);  // fists with the player; the sim hears how it ends (brawlEnded)
bool Brawling();                           // the player is in one now
bool Fights(RE::Actor* a, RE::Actor* b);   // these two, any thread: their blows are no crime
RE::TESObjectREFR* HideoutOf(gb::PersonId who);  // the marker of his camp in the wilds, if he has one and the player walks the same world
bool Watches(RE::Actor* a);                // one of the extra guards, or a mourner at the pyre: he has something to do
void Save(SKSE::SerializationInterface* s);
bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t length);
void Revert();
}
// rites.cpp: the funerals in the Halls of the Dead: a coffin, the mourners round it, and what is said (gb/street.h RiteView).
namespace rites {
constexpr std::uint32_t kRecord = 'RITE';  // co-save record: what of ours stands in the save, and whose rites are over
void Tick();
void Reset();
void Save(SKSE::SerializationInterface* s);
bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t length);
void Revert();
}
// tendrils.cpp: Hermaeus Mora's blessing, while his champion's title is worn (gb/titles.h): once a day, in a big fight.
namespace tendrils {
constexpr std::uint32_t kRecord = 'TEND';  // co-save record: the tentacles standing in the save, to be taken away after a load
void Tick();
void Reset();
void Save(SKSE::SerializationInterface* s);
bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t length);
void Revert();
}
namespace minds {
void Says(RE::Actor* a, RE::TESObjectREFR* to, const std::string& who, const std::string& line, const std::string& gesture);  // turns to `to` and says it
void Looks(RE::Actor* a, RE::TESObjectREFR* at, double seconds);
void AskPlayer(std::uint32_t from, const std::string& text, const std::vector<std::string>& buttons, std::function<void(int)> then);  // a box, when nothing else is on the screen
void Answered(const gb::StreetAnswer& a);  // what came of an answer or a fist fight: said, paid, done
constexpr std::uint32_t kRecord = 'MIND';  // co-save record: who was sent where when the save was made
void LoadSettings(gb::MindRules& r);       // Grudgeborn.ini [Minds], before the simulation is made
void Tick(const gb::PlayerState& st);
void Reset();
void Save(SKSE::SerializationInterface* s);
bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t length);
void Revert();
}

// jobs.cpp: job gates, offers in a message box, marks and cleared Locations, paying the player.
namespace jobs {
constexpr std::uint32_t kRecord = 'JRMS';  // co-save record: which rooms of a place the player has emptied
void Install();
void Reset();
void Save(SKSE::SerializationInterface* s);
bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t length);
void Revert();
bool LastStandTaken(RE::BGSLocation* loc, const std::string& holderKey);  // every 2 s while he is there
void Tick(const gb::PlayerState& st);
RE::TESBoundObject* ItemOf(const std::string& key);  // jobs.json's itemForms
}

// jobfield.cpp: the jobs that need something put into the world: a hunt's pack, a prisoner, someone in disguise.
namespace jobfield {
constexpr std::uint32_t kRecord = 'JFLD';  // co-save record: whom we placed for which job
RE::TESObjectREFR* CaptiveMark(std::uint32_t job);  // a prisoner still held, once no one is left to keep the player from him
RE::TESObjectREFR* HuntMark(std::uint32_t job);  // where the pack of a hunt in the wilds is: one of the beasts, else a marker at the spot
void Install();
void Tick();   // every ticker pass
void Save(SKSE::SerializationInterface* s);
bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t length);
void Revert();
}

// beasts.cpp: the load order's creatures for hunting notices, and their drawings for the papers.
namespace beasts {
void AddFromLoadOrder(gb::JobsData& jobs);  // once, before the simulation is made
using DoneFn = std::function<void(const std::string& url, bool coming)>;
void Sketch(const std::string& key, std::uint32_t ink, DoneFn done);  // coming: ask again in a moment
bool Is(RE::FormID ref);  // one standing for its picture: nobody the mod should know
void Tick();
void Clear();             // before a save is written, a load, the menu closed
}

// The player's jobs in the journal: one quest of GB_Job00..07 per job (job_journal.cpp).
namespace job_journal {
void Reset();  // new game / load: take the quests as the save has them
void Tick();   // every ticker pass (does its work every 2 s)
}

// phantasm.cpp: optional live 3D views and portrait stills of actors from Phantasm.dll (Nexus 197470), for the menu.
// Everything here is a no-op returning false when Phantasm is absent, too old or off ([Phantasm] bEnabled=0).
// Game thread only. Grudgeborn opens no view by itself: whoever opens one closes it before its page goes away.
namespace phantasm {
bool Drawing(RE::FormID actor);  // a view of ours is open on him
bool Rebuild(RE::FormID actor);  // his 3D made again at once; only from SKSE's UI tasks
struct ViewOptions {
    bool faceOn = false;   // camera on the face (aim=face, Phantasm 1.1.0+), else the whole figure
    bool live = true;      // their live pose and idles; false: the classic rest pose
    bool still = false;    // with live: the pose they are in now, held; no idle plays
    bool hostless = false; // the client draws the SRV itself (liveview.cpp's keyed figures); false: Phantasm's Magelight image
    bool floor = true;
    std::string lighting;  // studio, daylight, hearth, torchlight, moonlight, here; "" = Phantasm's default (hearth)
    // Phantasm's idle hint (needs live): "file:<path under meshes>" loops that animation while the view is open, ""
    // puts his own idles back; unset leaves whatever stands (another client's choice for the same actor).
    std::optional<std::string> idle;
};
struct ViewState {
    enum class Kind { Shown, Waiting, Ended } kind = Kind::Waiting;
    std::string slot;
    RE::FormID actor = 0;
    std::string reason;     // Waiting / Ended: Phantasm's token ("busy", "not-loaded", "game-load", "closed"...)
    std::string imageUrl;   // Shown: Magelight URL for <img src>; "" for a hostless view
    ID3D11ShaderResourceView* srv = nullptr;  // Shown: alive for the call only; AddRef to keep, Release at the next event
    std::uint32_t width = 0, height = 0;      // the supersampled offscreen, not the size to show it at
    bool lastSeen = false;  // Shown: their last look this session (they are too far to draw live)
};
using ViewFn = std::function<void(const ViewState&)>;
struct Portrait {
    bool ok = false;
    std::string reason;
    std::uint32_t width = 0, height = 0;
    std::vector<std::uint8_t> rgba;  // premultiplied alpha, transparent ground
    float standingPx = 0;            // the figure's standing height in the picture's pixels
};
using PortraitFn = std::function<void(const Portrait&)>;

struct Settings {
    bool enabled = true;        // bEnabled: talk to Phantasm at all
    bool portraits = true;      // bPortraits: take portraits of known people during play
    float portraitRange = 40;   // fPortraitRange, metres: how near a loaded person must be for his portrait
    float seenRange = 25;       // fSeenRange, metres: in line of sight this near, the player has seen him
};
void LoadSettings();  // Grudgeborn.ini [Phantasm]
const Settings& GetSettings();
void Connect();       // kDataLoaded: find Phantasm.dll, register client "grudgeborn"
void OnGameLoad();    // kNewGame / kPostLoadGame: Phantasm ended our views; forget them
bool Available();
std::uint32_t Version();  // MAJOR*10000 + MINOR*100 + PATCH, 0 when absent
// Slots are a small fixed set reused per place on a page ("person", "card0".."card3"): 1-24 of a-z 0-9 - _.
// Opening a held slot points it at the new actor. width/height: device pixels it is shown at.
bool OpenActorView(std::string_view slot, RE::FormID actor, std::uint32_t width, std::uint32_t height, const ViewOptions& opt,
                   ViewFn onChange);
void CloseView(std::string_view slot);
void CloseAll();
void Orbit(std::string_view slot, float yawDegrees, float pitchPixels);
void Zoom(std::string_view slot, float wheel, float u, float v);
// One of the slot's view hints set again while it is open ("" removes it: Phantasm's default).
void Hint(std::string_view slot, const char* key, const char* value);
void RefreshActor(RE::FormID actor);  // their look changed: our open views take it on the next frame
// One head-and-shoulders picture on a transparent ground, handed to done later on the game thread. The actor must be
// loaded (near the player); a far one answers "not-loaded".
bool RequestPortrait(RE::FormID actor, std::uint32_t width, std::uint32_t height, bool faceOn, PortraitFn done);
// The whole figure standing on his own, transparent ground (Phantasm's Cutout), weapons drawn as carried.
// `turn`: degrees round him from Phantasm's own slight turn (kCutoutTurn), positive towards his left.
constexpr float kCutoutTurn = 14.0f;
// Phantasm of its own would paint an effect on him that does not show in the game (phantasm.cpp, Quiet).
bool DrawnWrong(RE::FormID actor);
bool Bloody(RE::FormID actor);  // blood from a hit shows on him now
bool RequestCutout(RE::FormID actor, std::uint32_t width, std::uint32_t height, PortraitFn done, float turn = 0);
bool RequestFromInFront(RE::FormID actor, std::uint32_t width, std::uint32_t height, PortraitFn done);  // facing us, in the pose it stands in
}

// liveview.cpp: Phantasm's live views of people in the menu page, each slot a Magelight texture image of Grudgeborn's
// own (the page shows it in an <img>; its size and colour come with SetStage). Someone the player hasn't seen yet is
// drawn as a live black figure, the locked-character look. Game thread only; everything is a no-op returning false
// without Phantasm or without Magelight's GPU texture images.
namespace liveview {
struct PersonViewOptions {
    bool faceOn = false;   // head and shoulders, else the whole figure
    std::string lighting;  // seen people only; "" = Phantasm's default. Silhouettes use studio.
    bool known = false;    // the caller knows the player has seen him
    bool glow = false;     // he stands against a glow (the Reputation page): drawn in Phantasm's studio light
};
constexpr std::uint32_t kPlayerFigure = 0xFFFFFFFFu;  // OpenPerson's "person" for the player himself
// slot, then "shown", "shown:last-seen", "shown:silhouette", "waiting:<reason>" or "ended:<reason>" (Phantasm's
// tokens: "not-loaded" = too far to draw, show his stored portrait instead), and with "shown..." the slot's image URL.
using StatusFn = std::function<void(const std::string& slot, const std::string& state, const std::string& imageUrl)>;
bool Standing(const RE::Actor* actor);  // on his feet and doing nothing: his body as it is makes a picture
void Register();  // kDataLoaded, after phantasm::Connect
void Prepare();   // kDataLoaded: its shaders are compiled on another thread
bool Ready();     // Phantasm found, the drawing menu registered and Magelight takes GPU texture images
void SetStatusSink(StatusFn fn);
void Show(bool on);  // the menu opened / closed (closing ends every view)
void Reset();        // a game load
void LetGo();        // a save is about to be written: the bodies that stand in for people far away go first
// Opens (or re-targets) a slot on a person: width/height in device pixels (CSS px x devicePixelRatio). False: he has
// no actor in the world, or no Phantasm; show portraits::ImageUrl instead.
bool OpenPerson(std::string_view slot, std::uint32_t person, std::uint32_t width, std::uint32_t height, const PersonViewOptions& opt);
bool Coming(std::uint32_t person);  // OpenPerson said no only because the body that stands in for him is still loading
// The slot's size on the page in device pixels (its image is drawn at that size), its corner radius in device pixels,
// and his light: "top:1" in shadow under a light from above (the lineups), "top:0.3" seen clearly and fading out at the
// foot, "near:0.3" the same and close, from the hips up (his own page), "back:#rrggbb" against a glow of that colour. Round him the image is see-through. Send it on open
// and whenever the slot's size changes.
void SetStage(std::string_view slot, std::uint32_t width, std::uint32_t height, float radius, std::string_view light);
// The wheel: notches, up is closer, towards (u, v) of the slot. Close up, out shows more of the picture before the camera moves.
void Zoom(std::string_view slot, float wheel, float u, float v);
void Orbit(std::string_view slot, float yawDegrees, float pitchPixels);  // but not someone shown from behind for want of his face
void Close(std::string_view slot);
}

// facepaint.cpp: the marks a man carries for life, painted on his face while a view of him is open.
namespace facepaint {
void Prepare();  // as liveview::Prepare
void Put(std::string_view slot, RE::Actor* actor, std::uint32_t injuries, std::uint32_t person);  // before the view opens; main thread
void Off(std::string_view slot);  // his own face again
void AllOff();
void Paint(ID3D11Device* device, ID3D11DeviceContext* ctx);  // inside liveview's draw: changes shaders, target, viewport, blending
}

// standins.cpp: a body for someone too far away to have one, while the menu shows him, made from the look kept when he was met.
namespace standins {
constexpr std::uint32_t kRecord = 'LOOK';
void Learn(std::uint32_t person, RE::Actor* actor);  // keep his look: he stands near the player, dressed
// The body that stands in for him, 0: none. coming: one is on its way, ask again in a moment. ref: his own (0 = none known).
// shape: his looks are not known, so this is only someone of his race, sex and kit: to be shown as a shadow, never as him.
// fallen: he is dead, and no picture of him stands in for a body.
RE::FormID For(std::uint32_t person, std::uint32_t ref, bool* coming, bool* shape, bool fallen = false);
bool Knows(std::uint32_t person);  // his look is kept
bool Is(RE::FormID ref);   // one of these bodies: nobody the mod should know
void Clear();              // the menu closed, or a save is about to be written
void Save(SKSE::SerializationInterface* s);
bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t length);
void Revert();
}

// portraits.cpp: portraits of known people taken with Phantasm during play, kept per save (co-save names the PNGs under
// My Games/.../SKSE/Grudgeborn/Portraits/<world>/). People the player hasn't seen show as black silhouettes.
namespace portraits {
constexpr std::uint32_t kRecord = 'PORT';
void Tick();  // from the ticker
// For the menu's <img src>: a data: URL of his Phantasm portrait once the player has seen him (or `known`: the caller
// knows he has), of that portrait blacked out until then, or "" when Phantasm never pictured him.
std::string ImageUrl(std::uint32_t person, bool known = false);
// The whole standing figure for the character lineup (Phantasm's Cutout, 320x640), the same seen / blacked-out rule.
// standingPx: how tall he stands in the picture, so the page can stand everyone on one floor at true relative heights.
struct Figure {
    std::string url;  // data: URL
    std::uint32_t width = 0, height = 0;
    float standingPx = 0;
    bool silhouette = false;
    std::uint32_t top = 0, bottom = 0, left = 0, right = 0;  // the box he fills in the picture, inclusive
    std::uint32_t turns = 0;  // how many pictures go round him, the first one this (0: only this one)
};
std::optional<Figure> FigureFor(std::uint32_t person, bool known = false);
// The pictures round him, 1 .. turns - 1, as data: URLs: read off the game thread, `done` on it, once.
void Turns(std::uint32_t person, std::function<void(std::vector<std::string>)> done);
// Too big for a picture framed for people (a dragon): neither a still nor a live view shows more than a piece of him.
bool TooBig(const RE::Actor* a);
// Charcoal drawings for the papers (gb/sketch.h), made from the stored portraits, in the paper's ink (0xRRGGBB). `done` is
// called on the game thread once per person: a data: URL, or "" (no portrait, or none that can be drawn from). A drawing is
// made once, off the game thread, and kept beside its portrait ("-sketch.png"); a new portrait gets a new drawing.
void Sketches(const std::vector<ui::SketchAsk>& people, std::uint32_t ink, ui::SketchDoneFn done);
// A creature's picture from in front, cut to its head and shoulders (or all of it, low as it goes) and kept on disk.
bool KeepBeast(const std::string& key, const phantasm::Portrait& picture);
void BeastSketch(const std::string& key, std::uint32_t ink, std::function<void(const std::string& url, bool coming)> done);  // "": none kept
bool Seen(std::uint32_t person);
bool HasPicture(std::uint32_t person);
void Save(SKSE::SerializationInterface* s);
bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t length);  // true: was ours
void Revert();
}

// nightcrimes.cpp: the night crimes' part of planned scenes (planned.cpp), risen thralls, the taken at keeps.
namespace nightcrimes {
void LoadSettings(gb::NightRules& r);   // Grudgeborn.ini [NightCrimes], before the simulation is made
void OnSpawned(RE::Actor* a, const gb::SpawnRequest& req);  // people.cpp, after placing anyone the sim asked for
void Extend(gb::PlanContext& ctx);      // planned.cpp: the night crimes' places where the player is, quests that own places
void SceneStarted(const gb::PlannedScene& scene, std::vector<RE::ActorHandle>& actors);  // planned.cpp: unnamed men join actors
void SceneEnded(std::uint32_t id, gb::PlannedReport& r);  // planned.cpp, before the sim hears: target, clean-up
void Tick();
void Reset();                           // new game / load
}

// planned.cpp: planned events (gb/planned.h) played live where the player stands, watched, reported; evidence laid out.
namespace planned {
void Install();
void Reset();
void Tick(const gb::PlayerState& st);
void NoteSpawn(const gb::SpawnRequest& req, RE::Actor* a);  // people.cpp spawnNear: an actor of a planned event placed
bool LiveActor(RE::Actor* a);
}

// vampires.cpp: vampires dressed (race, factions, invisibility), feeding on a sleeper, bodies laid out (gb/vampire.h).
namespace vampires {
RE::TESBoundObject* CorpseBase(gb::Race race, bool female);  // a commoner's corpse of that race and sex
void Dress(RE::Actor* a, const gb::SpawnRequest& req);       // people.cpp spawnNear, after placing
void SceneStarted(const gb::PlannedScene& scene);
bool FedInScene(std::uint32_t scene);
void Reset();
void Tick();
}

// planned.cpp: the one in-game pipeline of the shared planned-event model (gb/planned.h), the same interface as
// faction-night-crimes' planned.cpp; each system stages its own part through hooks (politics:: below).
namespace planned {
void Install();
void Reset();
void Tick(const gb::PlayerState& st);
void NoteSpawn(const gb::SpawnRequest& req, RE::Actor* a);  // people.cpp spawnNear: an actor of a planned event placed
bool LiveActor(RE::Actor* a);
}

// politics.cpp: faction politics' scenes (directions: fights between sides, an execution, talk as lines).
namespace politics {
void Extend(gb::PlanContext& ctx);                            // the politics places in the player's Location chain
void NoteSpawn(const gb::SpawnRequest& req, RE::Actor* a);    // a politics scene's actor, with his side
bool SceneStarted(const gb::PlannedScene& scene);             // true: a politics scene, staged and watched here
std::optional<gb::PlannedReport> Watch();                     // every pass while it plays: the report once it ended
void Reset();
}

// checkpoints.cpp: roadblocks in the game: the barricade and its soldiers where the world has a post, the guard who stops
// the player, raids on posts, a post broken or sneaked round.
namespace checkpoints {
void LoadSettings();                    // Grudgeborn.ini [Checkpoints]
void Install();
void Reset();                           // new game / load: everything placed is gone with the old world
void Tick(const gb::PlayerState& st);
}

// intel.cpp: interrogation leads as journal quests (Grudgeborn.esp's GB_Lead pool), and reaching them in time.
namespace intel {
void Reset();                          // new game / load: take the quests as the save has them
void Tick(const gb::PlayerState& st);  // every ticker pass (does its work every 2 s)
}

// kidnap.cpp: followers left behind taken by the player's enemies (gb/kidnap.h): vetting, taking and holding them, the
// journal (GB_Kidnap), the demand and the rescue at the captor's place, and what the captive was changed by.
namespace kidnap {
constexpr std::uint32_t kRecord = 'KDNP';  // co-save record: what was changed on the captive, rattled followers
void LoadSettings(gb::KidnapRules& r);  // Grudgeborn.ini [Kidnapping], before the simulation is made
void Tick();                            // every ticker pass (does its work every 2 s)
void Reset();                           // new game / load
void Save(SKSE::SerializationInterface* s);
bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t length);  // true: was ours
void Revert();
bool Needed(RE::Actor* a);              // a running story quest has him in an alias (or the INI names him): leave him where he is
}

// membership.cpp: the player's profile for the sim, asking a leader to take him in (or challenging him), and the game
// factions he is put in or taken out of.
namespace membership {
void Install();
void Tick();   // every ticker pass (0.5 s)
void Reset();  // new game / load
}

// recruit.cpp: a man who changed outfits wears the new one; the beast blood turns in a fight; the civil war's battles.
namespace recruit {
void Dress(RE::Actor* a, const gb::SpawnRequest& req);  // right after he is placed
void Tick();
void Reset();
}

// story.cpp: the player's story (gb/story.h): which rules of data/player_story.json hold, every 2 s from the ticker.
namespace story {
void Reset();  // a save loaded or a new game: the next look is a catch-up (no dates of its own), stats asked again
void Poll();
}

}  // namespace grudge
