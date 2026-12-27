// A-Life in the game (docs/DESIGN.md "A-Life: squads on a road graph"; the sim is core/src/world_alife.cpp).
// Every poll the sim hears where the player is and answers with orders: a squad to place (out of sight, on the graph's
// navmesh point), one to steer (its leader's marker moved along its road), one to take away (its living men deleted,
// their health handed back). Only refs this file placed are ever touched; they are listed in the co-save, and a load
// deletes any left over (the squads come back fresh from the sim's records).
#include "gb/calendar.h"
#include "plugin_forms.h"
#include "state.h"

#include <cmath>
#include <format>
#include <numbers>
#include <set>

namespace grudge::alife {
namespace {

constexpr int kPollTicks = 4;               // ticks between polls (the ticker runs twice a second)
constexpr float kMinSpawnDistance = 3500;   // never closer to the player than this (units)
constexpr float kViewHalfAngle = 1.2f;      // radians either side of where the camera looks: in view
constexpr float kViewDistance = 9000;       // beyond this, in view or not, it is too far to see a man appear
constexpr float kSpread = 180;              // men stand this far apart around the squad's point
constexpr float kDragonHeight = 2500;       // dragons appear this high above their point
constexpr float kMarkerMove = 300;          // the leader's marker moves when its goal moved this far

struct Forms {
    bool looked = false, ok = false;
    RE::TESPackage* travel = nullptr;
    RE::TESPackage* sandbox = nullptr;
    RE::TESPackage* follow = nullptr;
    RE::BGSKeyword* target = nullptr;
    RE::BGSKeyword* leader = nullptr;
    RE::TESBoundObject* marker = nullptr;
};
Forms g_forms;

const Forms& F() {
    if (g_forms.looked) return g_forms;
    g_forms.looked = true;
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh) return g_forms;
    g_forms.travel = dh->LookupForm<RE::TESPackage>(forms::GB_AlifeTravel, forms::kPlugin);
    g_forms.sandbox = dh->LookupForm<RE::TESPackage>(forms::GB_AlifeSandbox, forms::kPlugin);
    g_forms.follow = dh->LookupForm<RE::TESPackage>(forms::GB_AlifeFollow, forms::kPlugin);
    g_forms.target = dh->LookupForm<RE::BGSKeyword>(forms::GB_LinkTarget, forms::kPlugin);
    g_forms.leader = dh->LookupForm<RE::BGSKeyword>(forms::GB_LinkLeader, forms::kPlugin);
    g_forms.marker = dh->LookupForm<RE::TESBoundObject>(0x00003B, "Skyrim.esm");  // XMarker (checked: tools/list_records.py STAT)
    g_forms.ok = g_forms.travel && g_forms.sandbox && g_forms.follow && g_forms.target && g_forms.leader && g_forms.marker;
    if (!g_forms.ok) spdlog::warn("alife: {} lacks the A-Life packages (GB_AlifeTravel...) or XMarker is missing: squads stay off-screen", forms::kPlugin);
    return g_forms;
}

// "Skyrim.esm:039CFC" -> the form.
RE::TESBoundObject* FormBase(const std::string& s) {
    const auto sep = s.find_last_of(":|");
    if (sep == std::string::npos) return nullptr;
    auto* dh = RE::TESDataHandler::GetSingleton();
    const auto id = static_cast<RE::FormID>(std::strtoul(s.c_str() + sep + 1, nullptr, 16));
    return dh && id ? dh->LookupForm<RE::TESBoundObject>(id, s.substr(0, sep)) : nullptr;
}

struct Live {
    gb::SquadId squad = 0;
    std::string kindKey;
    bool ownAi = false, sandbox = false;
    RE::ObjectRefHandle marker;
    std::vector<RE::ActorHandle> men;   // in the squad's member order
    std::vector<bool> reported;         // a death already told to the sim
    std::vector<float> temper;          // their aggression, laid aside for a truce (empty: none)
    RE::NiPoint3 goal;
};

std::vector<Live> g_live;
std::vector<RE::FormID> g_leftover;     // our refs from before a load: deleted on the next tick
int g_tick = 0;

// Aftermath (INI bAftermath). Burnt dead: tinted once their 3D is in (again after it reloads).
struct Scorched {
    RE::ActorHandle body;
    RE::NiAVObject* done = nullptr;     // the 3D last tinted
};
std::vector<Scorched> g_scorched;
std::set<RE::FormID> g_settled;         // camps whose own occupants we laid dead (the guards cleared them off-screen)

// A downed dragon's bones (Dragonborn.esm's loose bone pieces, each centred on itself; checked with
// tools/list_records.py STAT and their OBND): laid out as a fallen skeleton, head along +y.
struct Bone {
    RE::FormID id;
    float x, y, z, turn;                // offset from the spot (before the heading), lift, own turn (radians)
};
constexpr Bone kBones[]{
    { 0x031D57, 0, 0, 60, 0 },          // DLC2DragonBoneTorso
    { 0x031D51, 0, 230, 30, 0.15f },    // DLC2DragonBoneNeck
    { 0x031D54, 25, 420, 45, 0.5f },    // DLC2DragonBoneHead
    { 0x031D50, -40, -480, 40, -0.2f }, // DLC2DragonBoneTail_Full
    { 0x031D56, -330, 20, 20, 0 },      // DLC2DragonBoneWing_L
    { 0x031D55, 330, 20, 20, 0 },       // DLC2DragonBoneWing_R
    { 0x031D53, -120, -90, 60, 0.6f },  // DLC2DragonBoneLeg_L
    { 0x031D52, 120, -90, 60, -0.6f },  // DLC2DragonBoneLeg_R
};
constexpr RE::FormID kBrokenWagon = 0x07A612;  // Skyrim.esm DBBrokenWagon (STAT)
constexpr RE::FormID kChest = 0x020673;        // Skyrim.esm TreasBanditChestEMPTY (CONT)
constexpr RE::FormID kSmoke = 0x0CD4FF;  // Skyrim.esm MPSSmokeBurningVol (STAT, checked: tools/list_records.py)

RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }

// The graph key of the worldspace the player stands in ("" = none of ours: an interior, a walled city, another world).
std::string WorldKey(RE::TESWorldSpace* ws) {
    if (!ws) return {};
    auto* dh = RE::TESDataHandler::GetSingleton();
    for (const auto& g : S().data.alife.graphs) {
        const auto sep = g.form.find(':');
        if (sep == std::string::npos || !dh) continue;
        const auto id = static_cast<RE::FormID>(std::strtoul(g.form.c_str() + sep + 1, nullptr, 16));
        if (auto* w = dh->LookupForm<RE::TESWorldSpace>(id, g.form.substr(0, sep)); w == ws) return g.key;
    }
    return {};
}

bool Loaded(const RE::NiPoint3& p) {
    bool inside = false;
    if (auto* tes = RE::TES::GetSingleton()) {
        tes->ForEachCell([&](RE::TESObjectCELL* c) {
            if (inside || !c || c->IsInteriorCell() || !c->IsAttached()) return;
            const auto* ext = c->GetCoordinates();
            if (!ext) return;
            const float x0 = static_cast<float>(ext->cellX) * 4096.0f, y0 = static_cast<float>(ext->cellY) * 4096.0f;
            inside = p.x >= x0 && p.x < x0 + 4096.0f && p.y >= y0 && p.y < y0 + 4096.0f;
        });
    }
    return inside;
}

// Could the player see a man appear at p?
bool Seen(const RE::NiPoint3& p) {
    auto* pc = Player();
    if (!pc) return true;
    const auto me = pc->GetPosition();
    const float d = std::hypot(p.x - me.x, p.y - me.y);
    if (d < kMinSpawnDistance) return true;
    if (d > kViewDistance) return false;
    float look = pc->GetHeading(false);
    if (auto* cam = RE::PlayerCamera::GetSingleton(); cam && cam->cameraRoot) {
        const auto& m = cam->cameraRoot->world.rotate;
        look = std::atan2(m.entry[0][1], m.entry[1][1]);  // the camera's forward (y) axis in the world
    }
    float diff = std::atan2(p.x - me.x, p.y - me.y) - look;
    while (diff > std::numbers::pi_v<float>) diff -= 2 * std::numbers::pi_v<float>;
    while (diff < -std::numbers::pi_v<float>) diff += 2 * std::numbers::pi_v<float>;
    return std::abs(diff) < kViewHalfAngle;
}

RE::Actor* Man(const Live& l, std::size_t i) {
    if (i >= l.men.size()) return nullptr;
    auto p = l.men[i].get();
    return p ? p.get() : nullptr;
}

RE::Actor* Leader(const Live& l) {
    for (std::size_t i = 0; i < l.men.size(); ++i)
        if (auto* a = Man(l, i); a && !a->IsDead() && !a->IsDisabled()) return a;
    return nullptr;
}

void Drive(Live& l) {
    if (l.ownAi) return;  // dragons fly their own way
    const Forms& f = F();
    auto* lead = Leader(l);
    auto marker = l.marker.get();
    if (!lead || !marker) return;
    for (std::size_t i = 0; i < l.men.size(); ++i) {
        auto* a = Man(l, i);
        if (!a || a->IsDead() || a->IsInCombat() || !a->GetActorRuntimeData().currentProcess) continue;  // a fight is the game's
        RE::TESPackage* want = nullptr;
        if (a == lead) {
            a->extraList.SetLinkedRef(marker.get(), f.target);
            want = l.sandbox ? f.sandbox : f.travel;
        } else {
            a->extraList.SetLinkedRef(lead, f.leader);
            want = f.follow;
        }
        if (a->GetCurrentPackage() != want) a->PutCreatedPackage(want, true, false, true);
    }
}

void Hold(Live& l, bool on) {
    if (on == !l.temper.empty()) return;
    for (std::size_t i = 0; i < l.men.size(); ++i) {
        auto* a = Man(l, i);
        auto* av = a ? a->AsActorValueOwner() : nullptr;
        if (on) l.temper.push_back(av ? av->GetBaseActorValue(RE::ActorValue::kAggression) : 1.0f);
        if (av && i < l.temper.size()) av->SetBaseActorValue(RE::ActorValue::kAggression, on ? 0.0f : l.temper[i]);
    }
    if (!on) l.temper.clear();
}

void Delete(RE::TESObjectREFR* r) {
    if (!r) return;
    auto* a = r->As<RE::Actor>();
    if (a && a->IsDead()) {
        r->SetDelete(true);  // a body stays to be looted; gone when its cell unloads
        return;
    }
    removal::Take(r);
}

void Spawn(const gb::SquadOrder& o) {
    const Forms& f = F();
    auto* pc = Player();
    gb::SquadReport rep;
    rep.squad = o.squad;
    rep.kind = gb::SquadReport::Kind::Refused;
    RE::NiPoint3 at{ o.at.x, o.at.y, o.at.z };
    if (!f.ok || !pc || !Loaded(at) || (!o.ownAi && Seen(at))) {
        S().sim->alifeReport(rep);  // tried again later (rules_alife.h kRefuseRetryHours)
        return;
    }
    if (o.ownAi) at.z += kDragonHeight;
    Live l;
    l.squad = o.squad;
    l.kindKey = o.kindKey;
    l.ownAi = o.ownAi;
    l.sandbox = o.sandbox;
    l.goal = { o.goal.x, o.goal.y, o.goal.z };
    if (!o.ownAi)
        if (auto m = pc->PlaceObjectAtMe(f.marker, false)) {
            m->SetPosition(l.goal);
            l.marker = m->GetHandle();
        }
    int placed = 0;
    for (std::size_t i = 0; i < o.members.size(); ++i) {
        const auto& mo = o.members[i];
        RE::TESBoundObject* base = mo.base.empty() ? camps::SpawnBaseFor(o.outfitKey) : FormBase(mo.base);
        RE::Actor* a = nullptr;
        if (base)
            if (auto r = pc->PlaceObjectAtMe(base, false)) a = r->As<RE::Actor>();
        if (!a) {
            spdlog::warn("alife: squad {}: no actor from {} ({})", o.squad, mo.base.empty() ? o.outfitKey : mo.base, o.kindKey);
            l.men.emplace_back();
            l.reported.push_back(true);
            continue;
        }
        const float ang = o.heading + static_cast<float>(i) * 2.4f;
        const float r = i == 0 ? 0.0f : kSpread;
        a->SetPosition({ at.x + std::sin(ang) * r, at.y + std::cos(ang) * r, at.z }, true);
        a->SetAngle({ 0, 0, o.heading });
        if (!o.ownAi && !o.outfitKey.empty() && o.outlaw) camps::MakeOutlaw(a, o.outfitKey);
        if (auto* av = a->AsActorValueOwner(); av && mo.health < 0.99f) {
            const float max = av->GetPermanentActorValue(RE::ActorValue::kHealth);
            av->DamageActorValue(RE::ActorValue::kHealth, max * (1.0f - std::max(0.1f, mo.health)));
        }
        l.men.push_back(a->GetHandle());
        l.reported.push_back(false);
        ++placed;
    }
    if (!placed) {
        if (auto m = l.marker.get()) Delete(m.get());
        S().sim->alifeReport(rep);
        return;
    }
    rep.kind = gb::SquadReport::Kind::Spawned;
    S().sim->alifeReport(rep);
    spdlog::info("alife: squad {} ({}, {}) in the game: {} men at ({:.0f}, {:.0f}), {:.0f} units off", o.squad, o.kindKey, o.name, placed, at.x, at.y,
                 at.GetDistance(pc->GetPosition()));
    g_live.push_back(std::move(l));
    Hold(g_live.back(), o.truce);
    Drive(g_live.back());
}

void TakeAway(std::vector<Live>::iterator it, bool report) {
    gb::SquadReport rep;
    rep.squad = it->squad;
    rep.kind = gb::SquadReport::Kind::Offline;
    if (auto* lead = Leader(*it)) {
        const auto p = lead->GetPosition();
        rep.p = { p.x, p.y, p.z };
        rep.valid = true;
    }
    for (std::size_t i = 0; i < it->men.size(); ++i) {
        auto* a = Man(*it, i);
        rep.health.push_back(!a || a->IsDead() ? 0.0f : std::clamp(people::HealthFraction(a), 0.0f, 1.0f));
        if (a) Delete(a);
    }
    if (auto m = it->marker.get()) Delete(m.get());
    if (report) S().sim->alifeReport(rep);
    spdlog::info("alife: squad {} back to a record", it->squad);
}

// Deaths among our men: told to the sim once each (its outfit loses him through the game's own Killed event).
void Deaths(Live& l) {
    auto* pc = Player();
    for (std::size_t i = 0; i < l.men.size(); ++i) {
        if (l.reported[i]) continue;
        auto* a = Man(l, i);
        if (a && !a->IsDead()) continue;
        l.reported[i] = true;
        gb::SquadReport rep;
        rep.squad = l.squad;
        rep.kind = gb::SquadReport::Kind::Died;
        rep.member = static_cast<int>(i);
        if (a) {
            auto killer = a->GetActorRuntimeData().myKiller.get();
            rep.byPlayer = killer && (killer.get() == pc || killer->IsPlayerTeammate());
        }
        S().sim->alifeReport(rep);
    }
}

// Placed at `at`, turned to `angle`; a static or an activator (not an actor).
RE::TESObjectREFR* PlaceThing(RE::TESBoundObject* base, const RE::NiPoint3& at, float angle) {
    auto* pc = Player();
    auto placed = base && pc ? pc->PlaceObjectAtMe(base, false) : RE::NiPointer<RE::TESObjectREFR>{};
    if (!placed) return nullptr;
    placed->SetPosition(at);
    placed->SetAngle({ 0, 0, angle });
    return placed.get();
}

// Burnt: the body, skin and hair darkened to char.
void Char(RE::NiAVObject* root) {
    root->UpdateBodyTint({ 0.10f, 0.08f, 0.07f });
    root->UpdateHairColor({ 0.05f, 0.04f, 0.04f });
    root->TintScenegraph({ 0.09f, 0.07f, 0.06f, 0.85f });
}

void TickScorched() {
    std::erase_if(g_scorched, [](Scorched& s) {
        auto p = s.body.get();
        if (!p || p->IsDeleted()) return true;
        auto* root = p->Get3D();
        if (root && root != s.done) {
            Char(root);
            s.done = root;
        }
        return false;
    });
}

void LayBones(const RE::NiPoint3& at) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh) return;
    const float heading = std::fmod(at.x * 0.013f + at.y * 0.007f, 6.2831853f);  // the same for the same spot
    const float c = std::cos(heading), sn = std::sin(heading);
    int laid = 0;
    for (const auto& b : kBones) {
        auto* base = dh->LookupForm<RE::TESBoundObject>(b.id, "Dragonborn.esm");
        const RE::NiPoint3 p{ at.x + b.x * c + b.y * sn, at.y - b.x * sn + b.y * c, at.z + b.z };
        if (PlaceThing(base, p, heading + b.turn)) ++laid;  // kept: bones lie on (the save keeps them)
    }
    spdlog::info("alife: a dragon's bones laid out ({} pieces)", laid);
}

// A robbed cart: the game's own broken wagon, its goods chest standing open on the bed with what nobody wanted.
void LayWagon(const gb::RemainsView& r, const RE::NiPoint3& at) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh) return;
    RE::NiPoint3 ground = at;
    if (auto* tes = RE::TES::GetSingleton()) tes->GetLandHeight({ at.x, at.y, at.z + 500.0f }, ground.z);
    if (std::abs(ground.z - at.z) > 200.0f) ground.z = at.z;  // a bridge: the road, not the river under it
    auto* wagon = PlaceThing(dh->LookupForm<RE::TESBoundObject>(kBrokenWagon, "Skyrim.esm"), ground, r.heading);
    if (!wagon) return;
    wagon->SetDelete(true);
    const float s = std::sin(r.heading), c = std::cos(r.heading);
    const float x = 20.0f, y = -120.0f;  // on its bed (measured from the model: the bed is y -240..-40, about 92 high)
    auto* chest = PlaceThing(dh->LookupForm<RE::TESBoundObject>(kChest, "Skyrim.esm"), { ground.x + x * c + y * s, ground.y - x * s + y * c, ground.z + 100.0f },
                             r.heading + std::numbers::pi_v<float> / 2);
    if (!chest) return;
    chest->SetDelete(true);
    for (const auto& [form, n] : r.leftovers)
        if (auto* b = FormBase(form)) chest->AddObjectToContainer(b, nullptr, n, nullptr);
}

void LayRemains(const gb::AlifeContext& ctx) {
    auto* pc = Player();
    for (const auto& r : S().sim->alifeRemains(ctx)) {
        const RE::NiPoint3 at{ r.p.x, r.p.y, r.p.z };
        if (!Loaded(at) || Seen(at)) continue;
        if (r.bones) {
            LayBones(at);
            S().sim->alifeRemainsLaid(r.id);
            continue;
        }
        if (r.smoke)
            if (auto* dh = RE::TESDataHandler::GetSingleton())
                if (auto* smoke = PlaceThing(dh->LookupForm<RE::TESBoundObject>(kSmoke, "Skyrim.esm"), at, 0)) smoke->SetDelete(true);
        auto burn = [&](RE::Actor* a) {
            if (r.scorched && a) g_scorched.push_back({ a->GetHandle(), nullptr });
        };
        const float around = r.wagon ? 330.0f : 120.0f;  // clear of the wreck
        if (r.wagon) LayWagon(r, at);
        int i = 0;
        // The named dead as themselves: a body of their own base (the outfit's list if never met), by name. Not the
        // kept body of bodies.cpp: that one is the living man's, and goes once he is dead.
        for (const auto& n : r.named) {
            gb::SpawnRequest req;
            req.person = n.person;
            req.gameBase = n.gameBase;
            if (!req.gameBase)  // never met: one of his outfit's own (people::Create would lay a commoner for a corpse)
                if (auto* b = camps::SpawnBaseFor(r.outfitKey)) req.gameBase = b->GetFormID();
            req.outfitKey = r.outfitKey;
            req.race = n.race;
            req.female = n.female;
            req.displayName = n.name;
            req.corpse = true;
            req.role = "body";
            auto* a = people::Create(req, pc);
            if (!a) continue;
            const float ang = static_cast<float>(i++) * 2.1f;
            a->SetPosition({ at.x + std::sin(ang) * around, at.y + std::cos(ang) * around, at.z }, true);
            a->KillImmediate();
            a->SetDelete(true);  // gone when the cell unloads
            burn(a);
            spdlog::info("alife: {} lies where he fell", n.name);
        }
        for (const auto& b : r.bases) {
            RE::TESBoundObject* base = b.empty() ? camps::SpawnBaseFor(r.outfitKey) : FormBase(b);
            auto placed = base ? pc->PlaceObjectAtMe(base, false) : RE::NiPointer<RE::TESObjectREFR>{};
            auto* a = placed ? placed->As<RE::Actor>() : nullptr;
            if (!a) continue;
            const float ang = static_cast<float>(i++) * 2.1f;
            a->SetPosition({ at.x + std::sin(ang) * around, at.y + std::cos(ang) * around, at.z }, true);
            a->KillImmediate();
            a->SetDelete(true);  // gone when the cell unloads
            burn(a);
        }
        // Scavengers at the fresh dead: alive, the game's own beasts (hostile as ever), gone when the cell unloads.
        for (std::size_t k = 0; k < r.scavengers.size(); ++k) {
            auto* base = FormBase(r.scavengers[k]);
            auto placed = base ? pc->PlaceObjectAtMe(base, false) : RE::NiPointer<RE::TESObjectREFR>{};
            auto* a = placed ? placed->As<RE::Actor>() : nullptr;
            if (!a) continue;
            const float ang = static_cast<float>(k) * 2.4f + 0.7f;
            a->SetPosition({ at.x + std::sin(ang) * 260.0f, at.y + std::cos(ang) * 260.0f, at.z }, true);
            a->SetDelete(true);
        }
        // Or a hunter or two who came upon it first (minds.cpp: they look, pray, go through a pocket).
        const auto& look = S().data.street.onlookers;
        const bool who = S().sim->streetRules().aftermath && r.scavengers.empty() && !r.scorched && !look.empty() && !(r.bases.empty() && r.named.empty()) && r.id * 2654435761u >> 24 < 110;
        for (std::uint32_t k = 0; who && k < 1 + r.id % 2; ++k) {
            auto* base = FormBase(look[(r.id + k) % look.size()]);
            auto placed = base ? pc->PlaceObjectAtMe(base, false) : RE::NiPointer<RE::TESObjectREFR>{};
            auto* a = placed ? placed->As<RE::Actor>() : nullptr;
            if (!a) continue;
            const float ang = static_cast<float>(k) * 2.4f + static_cast<float>(r.id % 6);
            a->SetPosition({ at.x + std::sin(ang) * (around + 220.0f), at.y + std::cos(ang) * (around + 220.0f), at.z }, true);
            a->SetDelete(true);
        }
        S().sim->alifeRemainsLaid(r.id);
        spdlog::info("alife: remains {} laid out ({} bodies{}{}{})", r.id, r.bases.size() + r.named.size(), r.scorched ? ", burnt" : "",
                     r.smoke ? ", smoking" : "", r.scavengers.empty() ? "" : std::format(", {} scavengers", r.scavengers.size()));
    }
}

// The guards cleared a bandit camp off-screen: the game's own occupants (placed in the camp by the game, from leveled
// lists, nobody's unique, essential or quest-held man) lie dead there when the player comes, out of his sight. They
// come back with the game's own respawn, as after the player clears it.
bool CampOccupant(RE::Actor* a, RE::BGSLocation* loc, RE::Actor* pc) {
    if (!a || a == pc || a->IsDead() || a->IsDisabled() || a->IsDynamicForm() || a->IsPlayerTeammate()) return false;
    if (a->GetCurrentLocation() != loc && a->GetEditorLocation() != loc) return false;
    auto* npc = a->GetActorBase();
    if (!npc || npc->IsUnique() || a->IsEssential() || a->IsProtected()) return false;
    if (!a->extraList.HasType(RE::ExtraDataType::kLeveledCreature) || a->extraList.HasType(RE::ExtraDataType::kAliasInstanceArray)) return false;
    return a->IsHostileToActor(pc);
}

void SettleCamps(const gb::AlifeContext& ctx) {
    auto* pc = Player();
    auto* tes = RE::TES::GetSingleton();
    if (!pc || !tes) return;
    for (const auto& c : S().sim->alifeClearedCamps(ctx)) {
        const RE::NiPoint3 at{ c.p.x, c.p.y, c.p.z };
        if (!Loaded(at)) continue;
        auto* loc = RE::TESForm::LookupByEditorID<RE::BGSLocation>(c.location);
        if (!loc) {
            spdlog::warn("alife: cleared camp {} has no Location in the game", c.location);
            S().sim->alifeCampSettled(c.location);
            continue;
        }
        std::vector<RE::Actor*> occupants;
        tes->ForEachCell([&](RE::TESObjectCELL* cell) {
            if (!cell || cell->IsInteriorCell() || !cell->IsAttached()) return;
            cell->ForEachReference([&](RE::TESObjectREFR* ref) {
                if (auto* a = ref ? ref->As<RE::Actor>() : nullptr; a && CampOccupant(a, loc, pc)) occupants.push_back(a);
                return RE::BSContainer::ForEachResult::kContinue;
            });
        });
        int laid = 0, seen = 0;
        for (auto* a : occupants) {
            if (Seen(a->GetPosition())) {
                ++seen;  // he would see it happen: next time
                continue;
            }
            a->KillImmediate();
            ++laid;
        }
        if (laid) g_settled.insert(loc->GetFormID());
        if (seen == 0) S().sim->alifeCampSettled(c.location);
        if (laid || seen == 0) spdlog::info("alife: {} cleared by the guards: {} of its own lie dead{}", c.location, laid, seen ? " (more once out of sight)" : "");
    }
}

// The Locations the player's running quests point him at (their targets' places): busy, so no squad comes online
// around them and none is cleared or split into there. (Location editor IDs as raids.cpp and defeat.cpp read them.)
std::vector<std::string> QuestPlaces() {
    std::vector<std::string> out;
    auto* pc = Player();
    if (!pc) return out;
    RE::BSSpinLockGuard guard(pc->GetQuestTargetsLock());
    for (const auto& [quest, targets] : pc->GetQuestTargets()) {
        if (!quest || !targets) continue;
        for (auto* target : *targets) {
            if (!target) continue;
            auto ref = quest->GetAliasedRef(target->alias).get();
            auto* loc = ref ? ref->GetCurrentLocation() : nullptr;
            const char* id = loc ? loc->GetFormEditorID() : nullptr;
            if (id && *id && std::ranges::find(out, id) == out.end()) out.emplace_back(id);
        }
    }
    return out;
}

gb::AlifeContext Context() {
    gb::AlifeContext ctx;
    auto* pc = Player();
    auto* cal = RE::Calendar::GetSingleton();
    if (!pc || !cal) return ctx;
    auto* cell = pc->GetParentCell();
    ctx.outdoors = !(cell && cell->IsInteriorCell());
    ctx.world = ctx.outdoors ? WorldKey(pc->GetWorldspace()) : std::string{};
    const auto p = pc->GetPosition();
    ctx.x = p.x;
    ctx.y = p.y;
    ctx.z = p.z;
    const double h = cal->GetHoursPassed();
    ctx.hours = static_cast<double>(gb::fromSkyrimHours(h)) + (h - std::floor(h));
    ctx.busy = QuestPlaces();
    const float ts = cal->GetTimescale();
    ctx.secondsPerHour = ts > 0 ? 3600.0f / ts : 180.0f;
    for (const auto& l : g_live) {
        gb::AlifeContext::Live lv;
        lv.squad = l.squad;
        if (auto* lead = Leader(l); lead && lead->GetWorldspace() == pc->GetWorldspace()) {
            const auto q = lead->GetPosition();
            lv.x = q.x;
            lv.y = q.y;
            lv.z = q.z;
            lv.valid = true;
        } else {
            // All dead (or gone): their last spot is the squad's.
            lv.valid = false;
            for (std::size_t i = 0; i < l.men.size(); ++i)
                if (auto* a = Man(l, i)) {
                    const auto q = a->GetPosition();
                    lv.x = q.x;
                    lv.y = q.y;
                    lv.z = q.z;
                    lv.valid = a->GetWorldspace() == pc->GetWorldspace();
                    break;
                }
        }
        ctx.live.push_back(lv);
    }
    return ctx;
}

}  // namespace

void Tick() {
    auto& s = S();
    if (!s.sim || !s.worldReady) return;
    for (RE::FormID id : g_leftover)
        if (auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(id)) Delete(r);
    g_leftover.clear();
    if (!s.sim->alifeOn()) {
        for (auto it = g_live.begin(); it != g_live.end(); ++it) TakeAway(it, true);
        g_live.clear();
        return;
    }
    for (auto& l : g_live) Deaths(l);
    if (++g_tick < kPollTicks) return;
    g_tick = 0;
    const gb::AlifeContext ctx = Context();
    for (const auto& o : s.sim->alifePoll(ctx)) {
        auto it = std::ranges::find_if(g_live, [&](const Live& l) { return l.squad == o.squad; });
        switch (o.kind) {
        case gb::SquadOrder::Kind::Spawn:
            if (it == g_live.end()) Spawn(o);
            break;
        case gb::SquadOrder::Kind::Move:
            if (it == g_live.end()) {  // the sim thinks it is here but we have nothing of it (a load): back to a record
                gb::SquadReport rep;
                rep.squad = o.squad;
                rep.kind = gb::SquadReport::Kind::Offline;
                s.sim->alifeReport(rep);
                break;
            }
            it->sandbox = o.sandbox;
            Hold(*it, o.truce);
            if (auto m = it->marker.get()) {
                const RE::NiPoint3 g{ o.goal.x, o.goal.y, o.goal.z };
                if (g.GetDistance(it->goal) > kMarkerMove) {
                    m->SetPosition(g);
                    it->goal = g;
                }
            }
            Drive(*it);
            break;
        case gb::SquadOrder::Kind::Despawn:
            if (it != g_live.end()) {
                TakeAway(it, true);
                g_live.erase(it);
            } else {
                gb::SquadReport rep;
                rep.squad = o.squad;
                rep.kind = gb::SquadReport::Kind::Offline;
                s.sim->alifeReport(rep);
            }
            break;
        }
    }
    if (ctx.outdoors && !ctx.world.empty()) {
        LayRemains(ctx);
        SettleCamps(ctx);
    }
    TickScorched();
}

void Reset() {
    // A load or a new game: what we placed is in the save (or gone with the old game); the co-save names it.
    g_live.clear();
    g_scorched.clear();
    g_settled.clear();
    g_tick = 0;
}

gb::AlifeContext Where() { return Context(); }
bool InLoadedArea(const RE::NiPoint3& p) { return Loaded(p); }
bool InSight(const RE::NiPoint3& p) { return Seen(p); }
RE::TESBoundObject* BaseOf(const std::string& form) { return FormBase(form); }

bool Marches(RE::Actor* a) {
    for (const auto& l : g_live)
        for (std::size_t i = 0; i < l.men.size(); ++i)
            if (a && Man(l, i) == a) return true;
    return false;
}

std::vector<RE::Actor*> MenOf(gb::SquadId squad) {
    std::vector<RE::Actor*> out;
    for (const auto& l : g_live)
        if (l.squad == squad)
            for (std::size_t i = 0; i < l.men.size(); ++i)
                if (auto* a = Man(l, i)) out.push_back(a);
    return out;
}

void Truce(gb::SquadId squad, bool on) {
    for (auto& l : g_live)
        if (l.squad == squad) Hold(l, on);
}

bool SettledByAlife(RE::BGSLocation* loc) { return loc && g_settled.contains(loc->GetFormID()); }

void Save(SKSE::SerializationInterface* s) {
    std::vector<RE::FormID> ids;
    for (const auto& l : g_live) {
        if (auto m = l.marker.get()) ids.push_back(m->GetFormID());
        for (std::size_t i = 0; i < l.men.size(); ++i)
            if (auto* a = Man(l, i)) ids.push_back(a->GetFormID());
    }
    for (const auto id : removal::Waiting()) ids.push_back(id);  // hidden, not deleted yet
    if (!s->OpenRecord(kRecord, 1)) return;
    const auto n = static_cast<std::uint32_t>(ids.size());
    s->WriteRecordData(&n, sizeof(n));
    if (n) s->WriteRecordData(ids.data(), n * static_cast<std::uint32_t>(sizeof(RE::FormID)));
}

bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t length) {
    if (type != kRecord) return false;
    if (version != 1 || length < sizeof(std::uint32_t)) return true;
    std::uint32_t n = 0;
    s->ReadRecordData(&n, sizeof(n));
    for (std::uint32_t i = 0; i < n && i < 4096; ++i) {
        RE::FormID id = 0, now = 0;
        if (s->ReadRecordData(&id, sizeof(id)) != sizeof(id)) break;
        if ((id >> 24) == 0xFF) g_leftover.push_back(id);  // a ref made in the game keeps its ID across saves
        else if (s->ResolveFormID(id, now)) g_leftover.push_back(now);
    }
    spdlog::info("alife: {} refs of an earlier session to delete", g_leftover.size());
    return true;
}

void Revert() {
    removal::Reset();
    g_live.clear();
    g_leftover.clear();
    g_scorched.clear();
    g_settled.clear();
    g_tick = 0;
}

}  // namespace grudge::alife
