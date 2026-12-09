#pragma once
// Shared plugin state. Everything touching the simulation runs on Skyrim's main
// thread (SKSE tasks); event sinks only queue GameEvents.
#include "gb/backend.h"
#include "gb/world.h"

namespace grudge {

struct State {
    gb::WorldData data;
    gb::WorldSettings settings;
    std::unique_ptr<gb::GameApi> game;
    std::unique_ptr<gb::Simulation> sim;
    bool dataOk = false;
    bool worldReady = false;      // a world exists for the current save
    bool loadedFromSave = false;  // the co-save carried one
};
State& S();

// factions.cpp: Skyrim faction FormID -> the faction key outfits.json uses.
namespace factions {
void Resolve(const gb::WorldData& data);
std::vector<std::string> KeysOf(RE::Actor* a);
}

// people.cpp: turning Skyrim actors into ActorInfo, and the GameApi.
namespace people {
gb::ActorInfo Describe(RE::Actor* a);
// Followers: player teammates and CurrentFollowerFaction members (Lydia, Serana, Hearthfire housecarls...), not summons.
bool IsFollower(RE::Actor* a);
gb::FollowerInfo DescribeFollower(RE::Actor* a);
float HealthFraction(RE::Actor* a);
std::string PlaceOf(RE::TESObjectREFR* ref);  // the town he is in, or the hold outside towns
std::string HoldOf(RE::TESObjectREFR* ref);
bool InTown(RE::TESObjectREFR* ref);
std::unique_ptr<gb::GameApi> MakeGameApi();
void TickRescues();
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
std::vector<Loot> RecentLoot();       // what he took from it in the last two minutes
void Install();
void Push(gb::GameEvent ev);
std::vector<gb::GameEvent> Drain();
}

// mercy.cpp: a beaten man drops to his knees instead of dying; the player decides.
namespace mercy {
void Install();
void Tick();
bool OnHit(RE::Actor* target, RE::Actor* cause, const RE::TESHitEvent& e);  // true: the hit was part of a mercy choice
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
}

// letters.cpp: the letters menu, couriers who find the player, a courier post in every inn.
namespace letters {
void Install();
void Reset();
void Tick();               // main thread, from the ticker (also while a dialogue is open)
void GiveGold(int amount); // GameApi::courierGold
}

// persistence.cpp: the world rides in the SKSE co-save.
namespace persistence {
void Register();
}

// news.cpp: innkeepers' rumours (vanilla Rumors topics), the broadsheet offer and reader, Halls of the Dead.
namespace news {
void Install();
void ResetSession();
std::string HallOf(RE::TESObjectREFR* ref);  // town of the Hall of the Dead ref stands in, "" if none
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
RE::TESBoundObject* SpawnBaseFor(const std::string& outfitKey);  // a leveled list from forms.json, or null
void MakeOutlaw(RE::Actor* a, const std::string& outfitKey);     // outfit factions in, crime faction out
// A camp a questline seals (Blackreach before Elder Knowledge, Castle Volkihar before Bloodline...): false until the
// quest is done. Anything that takes the player to a camp (defeat, capture) must ask this first.
bool CampOpen(const gb::CampView& v);
bool QuestDone(const std::string& questForm, int stage);  // "Skyrim.esm:02D516": completed or at/after that stage
void Save(SKSE::SerializationInterface* s);
bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t length);  // true: was ours
void Revert();
}

// defeat.cpp: the player's defeat (gb/defeat.h): catching the death, staging the outcome, a captive in progress.
namespace defeat {
void LoadConfig(gb::DefeatData& data);  // Grudgeborn.ini [Defeat], before the simulation is made
void Install();                         // kDataLoaded: other death mods, sinks
void OnGameLoaded();                    // new game / save loaded
void Tick();                            // every ticker pass
void GiveItems(std::uint32_t gameRef, const std::vector<gb::HeldItem>& items);
}

// gear.cpp: what a known person wears (gb/gear.h): tiers, spoils, trophies; the load order's own items by material.
namespace gear {
void LoadSettings();                    // Grudgeborn.ini [Gear], before the simulation is made
void PrepareData(gb::GearData& gear);   // kDataLoaded, before the world: cut lines at missing masters, runtime form ids
void Install();                         // kDataLoaded: the material pools, the actor-loaded sink
void Apply(RE::Actor* a, const gb::Loadout& l);
void EquipTrophies(std::uint32_t gameRef, const std::vector<gb::HeldItem>& items);  // after they were put in his pack
void Tick();                            // actors that loaded in: dress the ones we know
void Reset();                           // new game / load
}

// ticker.cpp: game time and the player, a few times a second on the main thread.
namespace ticker {
void Start();
void ResetClock();
}

// jobs.cpp: job gates, offers in a message box, marks and cleared Locations, paying the player.
namespace jobs {
void Install();
void Reset();
void Tick(const gb::PlayerState& st);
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

}  // namespace grudge
