// Whoever wants something of the player on the road (core/src/world_squadmeet.cpp): a man who ran from a fight to find
// help, the leader of a squad after the same work; and what of a fight reaches him from afar: its noise, a burnt camp's
// smoke. Placed people and smoke are left to alife.cpp's litter (taken away once the player is well off, across saves).
// Main thread only.
#include "state.h"

#include "plugin_forms.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace grudge::roads {
namespace {

using Clock = std::chrono::steady_clock;
const Clock::time_point g_t0 = Clock::now();
double Seconds() { return std::chrono::duration<double>(Clock::now() - g_t0).count(); }

constexpr float kReached = 380.0f;
constexpr double kRuns = 75;                       // seconds he looks for the player before he gives it up
constexpr double kNoAnswer = 90;                   // the box never came up, or was never answered
constexpr RE::FormID kGold = 0x00000F;
// Checked with tools/list_records.py SNDR / STAT.
constexpr RE::FormID kFighting = 0x100401;         // QSTDA16DistantFightingLPMSD (a loop: stopped by us)
constexpr RE::FormID kHowl = 0x0D8D4C;             // NPCWolfHowlDistant
constexpr RE::FormID kRoar[]{ 0x0FF7C9, 0x0FF7C8 };  // NPCDragonFlightRoarDistant01SD, 02SD
constexpr RE::FormID kSmokeStack = 0x0BB9AB;       // GiantSmokeStack01
constexpr double kHearEvery = 26, kHearFor = 9;
constexpr float kHearAt = 2600.0f;

RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }

struct Runner {
    RE::ActorHandle man;
    gb::RoadAsk ask;
    double until = 0, next = 0;
};
std::optional<Runner> g_runner;

struct Asked {
    std::uint32_t id = 0;
    double until = 0;
};
std::optional<Asked> g_asked;

double g_look = 0, g_hear = 0;
struct Noise {
    RE::BSSoundHandle handle;
    double until = 0;
};
std::optional<Noise> g_noise;
std::map<std::uint32_t, RE::FormID> g_smoke;

std::int32_t HasOf(RE::TESObjectREFR* r, const RE::TESBoundObject* item) {
    std::int32_t n = 0;
    for (const auto& [obj, count] : r->GetInventoryCounts([&](RE::TESBoundObject& o) { return &o == item; })) n += count;
    return n;
}

constexpr RE::FormID kChest = 0x020673;            // TreasBanditChestEMPTY (CONT, no items of its own)
constexpr RE::FormID kWares = 0x07434B;            // MerchantCaravanAChest (CONT: a caravan's wares and coin)
struct Hoard {
    std::uint32_t id = 0;
    RE::ObjectRefHandle chest;
    RE::TESBoundObject* item = nullptr;
};
std::optional<Hoard> g_hoard;
RE::ObjectRefHandle g_wares;                       // the camp trader's chest, under the ground he stands on
RE::FormID g_trader = 0;

// The camp trader's wares: he sells as GB_CampTrader, whose merchant chest is one of ours.
void Trade(RE::Actor* a) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    auto* f = dh ? dh->LookupForm<RE::TESFaction>(forms::GB_CampTrader, forms::kPlugin) : nullptr;
    auto* base = look::Up<RE::TESBoundObject>(kWares, "Skyrim.esm");
    if (!a || a->IsDead() || !f || !base) return spdlog::warn("roads: no trade ({})", !f ? "GB_CampTrader is missing" : "nobody to trade with");
    auto chest = g_wares.get();
    if (!chest || chest->IsDeleted() || g_trader != a->GetFormID()) {
        if (chest && !chest->IsDeleted()) chest->Disable(), chest->SetDelete(true);
        chest = a->PlaceObjectAtMe(base, false);
        if (!chest) return;
        auto at = a->GetPosition();
        at.z -= 900.0f;
        chest->SetPosition(at);
        alife::LeaveBehind(chest.get());
        g_wares = chest->GetHandle();
        g_trader = a->GetFormID();
    }
    f->vendorData.merchantContainer = chest.get();
    a->AddToFaction(f, 0);
    auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    if (!vm) return;
    RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> none;
    vm->DispatchMethodCall(vm->GetObjectHandlePolicy()->GetHandleForObject(a->GetFormType(), a), "Actor", "ShowBarterMenu", RE::MakeFunctionArguments(), none);
    spdlog::info("roads: trading with {:08X}", a->GetFormID());
}

void Speak(RE::Actor* a, const std::string& line) {
    if (a && !line.empty() && !a->IsDead()) minds::Says(a, Player(), people::Shown(a), line, {});
}

void Answered(const gb::RoadAnswer& r, RE::Actor* a) {
    auto* pc = Player();
    Speak(a, r.line);
    if (!r.notice.empty()) ui::Notice("street", r.notice);
    if (r.gold > 0) S().game->giveGold(r.gold);
    else if (r.gold < 0)
        if (auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(kGold)) pc->RemoveItem(gold, -r.gold, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
    for (const auto& [form, n] : r.gives)  // bought off them: from their own packs where the game has it there
        if (auto* b = alife::BaseOf(form)) {
            if (a) a->RemoveItem(b, n, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
            pc->AddObjectToContainer(b, nullptr, n, nullptr);
        }
    if (r.trade) Trade(a);
    if (r.fights)
        for (auto* m : alife::MenOf(r.fights))
            if (m && !m->IsDead()) m->StartCombat(pc);
}

void Ask(const gb::RoadAsk& ask, RE::Actor* a) {
    Speak(a, ask.line);
    g_asked = Asked{ ask.id, Seconds() + kNoAnswer };
    minds::AskPlayer(a ? a->GetFormID() : 0, ask.text, ask.buttons, [id = ask.id, h = a ? a->GetHandle() : RE::ActorHandle{}](int choice) {
        if (!S().sim) return;
        if (g_asked && g_asked->id == id) g_asked.reset();
        auto who = h.get();
        Answered(S().sim->roadAnswer(id, choice), who.get());
    });
}

void GiveUp(std::uint32_t id) {
    if (S().sim) S().sim->roadAnswer(id, -1);
}

// Out of the player's sight on the side the fight is on, on ground that is loaded.
std::optional<RE::NiPoint3> Spot(const gb::GraphPoint& toward) {
    const auto me = Player()->GetPosition();
    const float dir = std::atan2(toward.x - me.x, toward.y - me.y);
    auto* tes = RE::TES::GetSingleton();
    for (const float d : { 3200.0f, 2500.0f, 4200.0f })
        for (const float turn : { 0.0f, 0.5f, -0.5f, 1.0f, -1.0f, 1.6f, -1.6f, 2.4f, -2.4f, 3.1f }) {
            RE::NiPoint3 p{ me.x + std::sin(dir + turn) * d, me.y + std::cos(dir + turn) * d, me.z };
            if (!alife::InLoadedArea(p) || !tes) continue;
            float z = p.z;
            if (tes->GetLandHeight({ p.x, p.y, p.z + 2000.0f }, z) && std::abs(z - me.z) < 1500.0f) p.z = z;
            else continue;
            if (!alife::InSight(p)) return p;
        }
    return std::nullopt;
}

void Send(const gb::Messenger& m, gb::RoadAsk ask) {
    auto* pc = Player();
    auto* base = m.base.empty() ? camps::AnyoneFor(m.outfitKey) : alife::BaseOf(m.base);
    const auto at = base ? Spot(m.from) : std::nullopt;
    auto placed = at ? pc->PlaceObjectAtMe(base, false) : RE::NiPointer<RE::TESObjectREFR>{};
    auto* a = placed ? placed->As<RE::Actor>() : nullptr;
    if (!a) {
        spdlog::info("roads: nobody could run for help from fight {} ({})", m.id, base ? "no room" : "no base");
        return GiveUp(ask.id);
    }
    a->SetPosition(*at, true);
    a->MoveToNearestNavmesh();
    alife::LeaveBehind(a);
    if (auto* av = a->AsActorValueOwner()) {
        av->SetBaseActorValue(RE::ActorValue::kAggression, 0.0f);
        av->DamageActorValue(RE::ActorValue::kHealth, av->GetPermanentActorValue(RE::ActorValue::kHealth) * 0.6f);
    }
    ask.line = m.line + " " + ask.line;
    spdlog::info("roads: a man runs to the player from fight {}", m.id);
    g_runner = Runner{ a->GetHandle(), std::move(ask), Seconds() + kRuns, 0 };
}

void TickRunner() {
    if (!g_runner) return;
    auto p = g_runner->man.get();
    auto* a = p.get();
    const double now = Seconds();
    if (!a || a->IsDead() || a->IsDeleted() || now > g_runner->until) {
        if (a && !a->IsDead()) actions::Done(a, Player()->GetFormID());
        GiveUp(g_runner->ask.id);
        g_runner.reset();
        return;
    }
    auto* pc = Player();
    if (a->GetPosition().GetDistance(pc->GetPosition()) > kReached) {
        if (now >= g_runner->next && !a->IsInCombat()) {
            actions::Send(a, pc, true);
            g_runner->next = now + 4;
        }
        return;
    }
    if (pc->IsInCombat() || ui::Asking()) return;
    actions::Done(a, pc->GetFormID());
    const auto ask = std::exchange(g_runner, std::nullopt)->ask;
    Ask(ask, a);
}

// ---- from afar ------------------------------------------------------------------------------------------------------

void Hear() {
    const double now = Seconds();
    if (g_noise && now >= g_noise->until) {
        if (g_noise->handle.IsValid()) g_noise->handle.FadeOutAndRelease(2500);
        g_noise.reset();
    }
    if (g_noise || now < g_hear) return;
    const auto sign = S().sim->farSign();
    if (!sign) return;
    g_hear = now + kHearEvery;
    const auto me = Player()->GetPosition();
    const float dir = std::atan2(sign->p.x - me.x, sign->p.y - me.y);
    const auto id = sign->kind == "dragon" ? kRoar[sign->id % 2] : sign->kind == "beasts" ? kHowl : kFighting;
    auto* record = look::Up<RE::BGSSoundDescriptorForm>(id, "Skyrim.esm");
    auto* audio = RE::BSAudioManager::GetSingleton();
    Noise n;
    if (!record || !audio || !audio->GetSoundHandle(n.handle, record) || !n.handle.IsValid()) return;
    n.handle.SetPosition({ me.x + std::sin(dir) * kHearAt, me.y + std::cos(dir) * kHearAt, me.z + 200.0f });
    n.handle.SetVolume(std::clamp(1.1f - sign->distance / 24000.0f, 0.25f, 0.9f));
    n.handle.Play();
    n.until = now + kHearFor;
    spdlog::info("roads: fight {} ({}) heard, {:.0f} units off", sign->id, sign->kind, sign->distance);
    g_noise = std::move(n);
}

bool StandsAlready(const RE::TESBoundObject* base, const RE::NiPoint3& at) {
    bool there = false;
    if (auto* tes = RE::TES::GetSingleton())
        tes->ForEachCell([&](RE::TESObjectCELL* cell) {
            if (there || !cell || cell->IsInteriorCell() || !cell->IsAttached()) return;
            cell->ForEachReference([&](RE::TESObjectREFR* ref) {
                there = there || (ref && !ref->IsDeleted() && ref->GetBaseObject() == base && ref->GetPosition().GetDistance(at) < 600.0f);
                return there ? RE::BSContainer::ForEachResult::kStop : RE::BSContainer::ForEachResult::kContinue;
            });
        });
    return there;
}

void Smoke() {
    std::erase_if(g_smoke, [](const auto& s) {
        const auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(s.second);
        return !r || r->IsDeleted();
    });
    for (const auto& s : S().sim->smokes()) {
        RE::NiPoint3 at{ s.p.x, s.p.y, s.p.z };
        if (g_smoke.contains(s.id) || !alife::InLoadedArea(at)) continue;
        // On the land: the point is the road's, and may hang well above it (it floated over Ansilvund's door).
        auto* tes = RE::TES::GetSingleton();
        float land = at.z;
        if (!tes || !tes->GetLandHeight({ at.x, at.y, at.z + 2000.0f }, land)) continue;
        at.z = land;
        auto* base = look::Up<RE::TESBoundObject>(kSmokeStack, "Skyrim.esm");
        if (!base || StandsAlready(base, at)) continue;
        auto placed = Player()->PlaceObjectAtMe(base, false);
        if (!placed) continue;
        placed->SetPosition(at);
        placed->SetAngle({ 0, 0, 0 });
        alife::LeaveBehind(placed.get());
        g_smoke[s.id] = placed->GetFormID();
        spdlog::info("roads: smoke over a burnt camp at {:.0f}, {:.0f}", at.x, at.y);
    }
}

// What everyone talks of, in a chest at the ruin's door: empty of it, and it is the player's.
void Find() {
    const auto v = S().sim->findView();
    if (g_hoard) {
        auto chest = g_hoard->chest.get();
        if (chest && !chest->IsDeleted() && HasOf(chest.get(), g_hoard->item) <= 0) {
            spdlog::info("roads: find {} taken", g_hoard->id);
            S().sim->findTaken(g_hoard->id);
            g_hoard.reset();
            return;
        }
        if (!chest || chest->IsDeleted() || !v || v->id != g_hoard->id) g_hoard.reset();
        else return;
    }
    if (!v) return;
    RE::NiPoint3 at{ v->p.x, v->p.y, v->p.z };
    auto* item = alife::BaseOf(v->form);
    auto* base = look::Up<RE::TESBoundObject>(kChest, "Skyrim.esm");
    auto* tes = RE::TES::GetSingleton();
    if (!item || !base || !tes || !alife::InLoadedArea(at)) return;
    RE::ObjectRefHandle there;  // ours from before a load
    tes->ForEachCell([&](RE::TESObjectCELL* cell) {
        if (there || !cell || cell->IsInteriorCell() || !cell->IsAttached()) return;
        cell->ForEachReference([&](RE::TESObjectREFR* ref) {
            if (ref && !ref->IsDeleted() && ref->GetBaseObject() == base && ref->GetPosition().GetDistance(at) < 1200.0f && HasOf(ref, item) > 0) there = ref->GetHandle();
            return there ? RE::BSContainer::ForEachResult::kStop : RE::BSContainer::ForEachResult::kContinue;
        });
    });
    if (!there) {
        at.x += 160.0f * std::sin(static_cast<float>(v->id));
        at.y += 160.0f * std::cos(static_cast<float>(v->id));
        if (alife::InSight(at)) return;
        if (float z = at.z; tes->GetLandHeight({ at.x, at.y, at.z + 1000.0f }, z) && std::abs(z - at.z) < 400.0f) at.z = z;
        auto chest = Player()->PlaceObjectAtMe(base, false);
        if (!chest) return;
        chest->SetPosition(at);
        chest->SetAngle({ 0, 0, static_cast<float>(v->id % 6) });
        chest->AddObjectToContainer(item, nullptr, 1, nullptr);
        alife::LeaveBehind(chest.get());
        there = chest->GetHandle();
        spdlog::info("roads: {} lies at {:.0f}, {:.0f}", v->name, at.x, at.y);
    }
    g_hoard = Hoard{ v->id, there, item };
}

}  // namespace

void Order(gb::SquadTask task, const std::string& where) {
    if (S().sim && Player()) Answered(S().sim->squadOrder(task, where), nullptr);
}

void Tick() {
    if (!S().sim || !S().worldReady || !Player() || !S().sim->alifeOn()) return;
    if (g_asked && Seconds() > g_asked->until) GiveUp(std::exchange(g_asked, std::nullopt)->id);
    TickRunner();
    Hear();
    if (!g_runner && !g_asked) {
        if (const auto m = S().sim->messenger()) {
            if (auto ask = S().sim->roadAsk()) Send(*m, std::move(*ask));
        } else if (auto ask = S().sim->roadAsk()) {
            RE::Actor* lead = nullptr;
            for (auto* m2 : alife::MenOf(ask->squad))
                if (!lead && m2 && !m2->IsDead()) lead = m2;
            if (lead) Ask(*ask, lead);
            else GiveUp(ask->id);
        }
    }
    if (Seconds() < g_look) return;
    g_look = Seconds() + 2;
    Smoke();
    Find();
}

void Reset() {
    if (g_noise && g_noise->handle.IsValid()) g_noise->handle.Stop();
    g_noise.reset();
    g_runner.reset();
    g_asked.reset();
    g_smoke.clear();
    g_hoard.reset();
    g_wares = {};
    g_trader = 0;
    g_hear = g_look = 0;
}

}  // namespace grudge::roads
