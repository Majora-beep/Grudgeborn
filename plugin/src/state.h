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

// ticker.cpp: game time and the player, a few times a second on the main thread.
namespace ticker {
void Start();
void ResetClock();
}

}  // namespace grudge
