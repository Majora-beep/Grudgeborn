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
}

// events.cpp: Skyrim events -> queued GameEvents.
namespace events {
void Install();
void Push(gb::GameEvent ev);
std::vector<gb::GameEvent> Drain();
}

// reputation_events.cpp: crimes and witnesses, intimidation, kindness, healing, rescues, cleared camps.
namespace reputation {
void Install();
void CheckRescue(RE::Actor* dying, RE::Actor* killer);
}

// persistence.cpp: the world rides in the SKSE co-save.
namespace persistence {
void Register();
}

// ticker.cpp: game time and the player, a few times a second on the main thread.
namespace ticker {
void Start();
void ResetClock();
}

}  // namespace grudge
