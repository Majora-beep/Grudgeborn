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

// persistence.cpp: the world rides in the SKSE co-save.
namespace persistence {
void Register();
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

// ticker.cpp: game time and the player, a few times a second on the main thread.
namespace ticker {
void Start();
void ResetClock();
}

}  // namespace grudge
