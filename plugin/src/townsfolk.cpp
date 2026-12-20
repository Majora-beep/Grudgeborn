// Townsfolk in the game (gb/townsfolk.h, docs/DESIGN.md "Townsfolk"): while the player walks a town's streets, the sim
// says every few seconds who is out and at which spot (Simulation::townsfolkOut). Each comes out of his spot's door as a
// Grudgeborn citizen (data/plugin/townsfolk.json: a vanilla generic person's face, our name, class and packages), dressed
// for his trade, under the hold's law, and mills about there (GB_TownsfolkFaction rank 2: sandbox around his linked
// door). When his next stop comes he walks there (rank 1) and mills about again; when his day is done he walks back to
// the door and goes in (is taken away). Leaving the town or going indoors takes them all away; the sim keeps them.
//
// They take none of GB_ActionsQuest's 16 action slots: their packages sit on their own base and their rank picks one.
#include "state.h"

#include "plugin_forms.h"

#include <unordered_set>

namespace grudge::townsfolk {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr auto kEvery = 3s;              // how often the streets are looked at
constexpr float kArrived = 400.0f;       // this close to his stop's door: he mills about there
constexpr float kAtDoor = 220.0f;        // this close to the door he goes in by: he went in
constexpr float kOutOfSight = 5000.0f;   // going in, this far from the player: gone without walking all the way
constexpr auto kGoInWithin = 90s;        // still not at his door after this: he went in somewhere on the way
constexpr std::int8_t kWalk = 1, kMill = 2;

struct Out {
    RE::ActorHandle actor;
    int spot = -1;
    RE::ObjectRefHandle door;  // his stop (or, going in, the door he goes in by)
    bool leaving = false;
    Clock::time_point leaveSince{};
};

std::unordered_map<gb::PersonId, Out> g_out;
std::string g_town;
Clock::time_point g_next{};
bool g_sweep = true;          // after a load: citizens the save kept that nobody here knows are taken away
bool g_warnedBase = false;

RE::TESForm* LookupFormString(const std::string& s) {
    const auto colon = s.rfind(':');
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (colon == std::string::npos || !dh) return nullptr;
    const auto id = static_cast<RE::FormID>(std::strtoul(s.c_str() + colon + 1, nullptr, 16));
    return dh->LookupForm(id, s.substr(0, colon));
}

template <class T>
T* Own(std::uint32_t id) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    return dh && id ? dh->LookupForm<T>(id, forms::kPlugin) : nullptr;
}

RE::TESFaction* Faction() { return Own<RE::TESFaction>(forms::GB_TownsfolkFaction); }
RE::BGSKeyword* LinkKeyword() { return Own<RE::BGSKeyword>(forms::GB_LinkTarget); }

// The citizen of his race and sex (tools/resolve_townsfolk.py: the game has no generic Khajiit or Argonian women).
RE::TESNPC* BaseFor(gb::Race race, bool female) {
    using namespace forms;
    static constexpr std::uint32_t kBases[][2] = {
        { GB_TownsfolkNordM, GB_TownsfolkNordF },         { GB_TownsfolkImperialM, GB_TownsfolkImperialF },
        { GB_TownsfolkBretonM, GB_TownsfolkBretonF },     { GB_TownsfolkRedguardM, GB_TownsfolkRedguardF },
        { GB_TownsfolkDunmerM, GB_TownsfolkDunmerF },     { GB_TownsfolkAltmerM, GB_TownsfolkAltmerF },
        { GB_TownsfolkBosmerM, GB_TownsfolkBosmerF },     { GB_TownsfolkOrsimerM, GB_TownsfolkOrsimerF },
        { GB_TownsfolkKhajiitM, 0 },                      { GB_TownsfolkArgonianM, 0 },
    };
    const auto r = static_cast<std::size_t>(race);
    return r < std::size(kBases) ? Own<RE::TESNPC>(kBases[r][female ? 1 : 0]) : nullptr;
}

RE::TESFaction* CrimeFaction(const std::string& hold) {
    const auto& crime = S().data.checkpoints.crime;
    auto it = crime.find(hold);
    auto* f = it == crime.end() ? nullptr : LookupFormString(it->second);
    return f ? f->As<RE::TESFaction>() : nullptr;
}

void SetRank(RE::Actor* a, std::int8_t rank) {
    auto* f = Faction();
    if (!a || !f) return;
    if (auto* changes = a->extraList.GetByType<RE::ExtraFactionChanges>())
        for (auto& fr : changes->factionChanges)
            if (fr.faction == f) {
                fr.rank = rank;
                return;
            }
    a->AddToFaction(f, rank);
}

void Send(RE::Actor* a, RE::TESObjectREFR* door, std::int8_t rank) {
    if (auto* kw = LinkKeyword()) a->extraList.SetLinkedRef(door, kw);
    SetRank(a, rank);
    a->EvaluatePackage(true, false);
}

float Distance(RE::TESObjectREFR* a, RE::TESObjectREFR* b) { return a && b ? a->GetPosition().GetDistance(b->GetPosition()) : 1e9f; }

bool Usable(RE::Actor* a) { return a && !a->IsDeleted() && !a->IsDisabled() && !a->IsDead(); }

// Gone in: taken away, and the sim told (it says whether he is still only one of the townsfolk; if he has become
// someone's, a follower or an outfit's man, he is left where he is).
void TakeAway(gb::PersonId person, Out& o) {
    auto a = o.actor.get();
    const bool keep = !S().sim->townsfolkGone(person) || (a && a->IsPlayerTeammate());
    if (a && !keep && !a->IsDead()) {
        a->Disable();
        a->SetDelete(true);
    }
}

void AllIn() {
    for (auto& [person, o] : g_out) TakeAway(person, o);
    g_out.clear();
}

void Place(const gb::TownPresence& tp, RE::PlayerCharacter* player) {
    auto* door = LookupFormString(tp.door);
    auto* doorRef = door ? door->As<RE::TESObjectREFR>() : nullptr;
    if (!doorRef || !doorRef->Is3DLoaded()) return;  // that part of town isn't loaded: he comes out once it is
    RE::Actor* actor = nullptr;
    if (tp.gameRef)  // the save kept him: take him up again
        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(tp.gameRef); Usable(a) && a->IsInFaction(Faction())) actor = a;
    if (!actor) {
        auto* base = BaseFor(tp.race, tp.female);
        if (!base) {
            if (!g_warnedBase) spdlog::warn("townsfolk: no citizen for race {} ({}): is Grudgeborn.esp current?", gb::toString(tp.race), tp.female ? "F" : "M");
            g_warnedBase = true;
            return;
        }
        auto placed = doorRef->PlaceObjectAtMe(base, false);
        actor = placed ? placed->As<RE::Actor>() : nullptr;
        if (!actor) return;
        actor->SetDisplayName(tp.name.c_str(), true);
        if (!tp.outfit.empty()) {
            if (auto* outfit = RE::TESForm::LookupByEditorID<RE::BGSOutfit>(tp.outfit)) actor->SetDefaultOutfit(outfit, true);
            else spdlog::warn("townsfolk: outfit {} not found", tp.outfit);
        }
        if (auto* crime = CrimeFaction(tp.hold)) {  // the hold's law: guards answer for him, and killing him is murder
            actor->AddToFaction(crime, 0);
            if (auto* fc = actor->extraList.GetByType<RE::ExtraFactionChanges>()) fc->crimeFaction = crime;
        }
        S().sim->townsfolkPlaced(tp.person, actor->GetFormID());
        spdlog::info("townsfolk: {} out at {} as {:08X}", tp.name, tp.door, actor->GetFormID());
    }
    Out o;
    o.actor = actor->GetHandle();
    o.spot = tp.spot;
    o.door = doorRef->GetHandle();
    Send(actor, doorRef, Distance(actor, doorRef) < kArrived ? kMill : kWalk);
    g_out[tp.person] = o;
    (void)player;
}

// Out and wanted: on to his next stop when it changes, milling about once he is there.
void Keep(Out& o, const gb::TownPresence& tp) {
    auto a = o.actor.get();
    if (!a || a->IsInCombat()) return;
    if (o.spot != tp.spot || o.leaving) {
        auto* door = LookupFormString(tp.door);
        auto* doorRef = door ? door->As<RE::TESObjectREFR>() : nullptr;
        if (!doorRef) return;
        o.spot = tp.spot;
        o.door = doorRef->GetHandle();
        o.leaving = false;
        Send(a.get(), doorRef, kWalk);
        return;
    }
    auto door = o.door.get();
    if (door && a->GetFactionRank(Faction(), false) == kWalk && Distance(a.get(), door.get()) < kArrived) Send(a.get(), door.get(), kMill);
}

// His day is done (or the town is full): back in by the door of his stop.
bool GoIn(gb::PersonId person, Out& o, RE::PlayerCharacter* player, Clock::time_point now) {
    auto a = o.actor.get();
    auto door = o.door.get();
    if (!o.leaving) {
        o.leaving = true;
        o.leaveSince = now;
        if (a && door && !a->IsInCombat()) Send(a.get(), door.get(), kWalk);
        return false;
    }
    if (a && a->IsInCombat()) return false;
    if (!a || !a->Is3DLoaded() || Distance(a.get(), door.get()) < kAtDoor || Distance(a.get(), player) > kOutOfSight || now - o.leaveSince > kGoInWithin) {
        TakeAway(person, o);
        return true;
    }
    return false;
}

// After a load: citizens the save kept standing in the streets whom nobody here took up again go away.
void Sweep(RE::PlayerCharacter* player) {
    auto* f = Faction();
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!f || !lists) return;
    std::unordered_set<RE::FormID> ours;
    for (auto& [person, o] : g_out)
        if (auto a = o.actor.get()) ours.insert(a->GetFormID());
    int n = 0;
    for (auto& handle : lists->highActorHandles) {
        auto a = handle.get();
        if (!a || a.get() == player || a->IsDead() || a->IsPlayerTeammate() || !a->IsInFaction(f) || ours.contains(a->GetFormID())) continue;
        if (!S().sim->townsfolkGoneRef(a->GetFormID())) continue;  // someone's now (an outfit took him): he stays
        a->Disable();
        a->SetDelete(true);
        ++n;
    }
    if (n) spdlog::info("townsfolk: {} left over from the save went in", n);
}

}  // namespace

void Tick() {
    auto& s = S();
    const auto now = Clock::now();
    if (!s.sim || now < g_next) return;
    g_next = now + kEvery;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !Faction()) return;
    auto* cell = player->GetParentCell();
    const std::string town = cell && !cell->IsInteriorCell() ? people::PlaceOf(player) : std::string{};
    if (town.empty() || !s.data.townsfolk.town(town)) {
        if (!g_out.empty()) AllIn();
        g_town.clear();
        return;
    }
    if (town != g_town) {
        AllIn();
        g_town = town;
    }
    const auto out = s.sim->townsfolkOut(town);
    std::unordered_set<gb::PersonId> wanted;
    for (const auto& tp : out) {
        wanted.insert(tp.person);
        if (auto it = g_out.find(tp.person); it != g_out.end()) Keep(it->second, tp);
        else Place(tp, player);
    }
    for (auto it = g_out.begin(); it != g_out.end();) {
        auto a = it->second.actor.get();
        if (!a || a->IsDeleted() || a->IsDead() || a->IsPlayerTeammate()) {  // dead (the death sink told the sim), or someone's now
            it = g_out.erase(it);
            continue;
        }
        if (!wanted.contains(it->first) && GoIn(it->first, it->second, player, now)) it = g_out.erase(it);
        else ++it;
    }
    if (g_sweep) {
        Sweep(player);
        g_sweep = false;
    }
}

void Reset() {
    g_out.clear();  // the handles of the old game are gone with it
    g_town.clear();
    g_next = {};
    g_sweep = true;
}

}  // namespace grudge::townsfolk
