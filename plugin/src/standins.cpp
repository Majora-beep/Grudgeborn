// People far away, drawn live in the menu (user, 2026-12-26: "i dont want farway people to just be pictures", "when you meet
// an npc you can save their 3d render so you can just use that one when the npc is far away").
//
// Phantasm draws a body, and someone in an unloaded place has none. What makes up his look is kept instead when he is met:
// the actor base his face and body come from, and what he wore (Learn, co-save 'LOOK'). While the menu shows him, a body
// made from that stands out of sight under the player, without a mind of its own, and the live view shows it. It is gone
// when the menu closes, before a save is written and before a load, and nothing in the world ever meets it.
//
// Someone drawn from a leveled list (most guards) gets a face by chance each time he is made: his real one is known only
// from what was kept of him, or from his own actor while the game still holds it. Known from neither, he keeps his picture;
// and with no picture either (nobody the player has stood before: most of a hierarchy), someone of his race, sex and kit
// stands in to be shown as a shadow (user, 2026-12-28: "it should still show a render of the npc but they should be blacked
// out by shadow"). The game's own officers are known by their records, so theirs is their own shape.
#include "state.h"

#include <chrono>
#include <algorithm>
#include <map>
#include <vector>

namespace grudge::standins {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr std::uint32_t kVersion = 1;
constexpr float kUnder = 1500.0f;      // below the player's feet
constexpr std::size_t kMost = 8;       // at a time; the one asked for longest ago goes first
constexpr auto kPatience = 8s;         // for his 3D to load
constexpr auto kLearnEvery = 60s;      // real time, for each person

struct Look {
    RE::FormID face = 0;               // the base his face and body come from: never a made-up (FF) one
    std::vector<RE::FormID> worn;      // armour and weapons on him
    bool operator==(const Look&) const = default;
};
std::map<std::uint32_t, Look> g_looks;  // by person, as in portraits.cpp

struct Copy {
    RE::ActorHandle actor;
    RE::FormID ref = 0;
    Clock::time_point made, asked;
    enum class Step { Loading, Dressing, Ready, Failed } step = Step::Loading;
    bool shape = false;                // not his looks, only someone like him
    std::vector<RE::FormID> kit;       // a shape: what he is dressed in
};
std::map<std::uint32_t, Copy> g_copies;
std::map<std::uint32_t, Clock::time_point> g_learnt;
std::uint32_t g_round = 0;              // a new one each time all are cleared: late tasks check it

bool Made(RE::FormID id) { return id >= 0xFF000000; }

// The base that gives him his face, if a new body from it is sure to have the same one.
RE::TESNPC* FaceOf(RE::TESNPC* npc) {
    if (!npc) return nullptr;
    if (auto* root = npc->GetRootFaceNPC()) npc = root;
    if (Made(npc->GetFormID())) return nullptr;
    // His looks come from a list of others: whoever is made from it is someone else.
    for (RE::TESForm* f = npc; f;) {
        const auto* n = f->As<RE::TESNPC>();
        if (!n) return nullptr;
        if (!n->actorData.templateUseFlags.any(RE::ACTOR_BASE_DATA::TEMPLATE_USE_FLAG::kTraits)) break;
        f = n->baseTemplateForm;
    }
    return npc;
}

std::vector<RE::FormID> WornBy(RE::Actor* a) {
    std::vector<RE::FormID> out;
    for (const auto& [obj, data] : a->GetInventory([](RE::TESBoundObject& o) { return o.IsArmor() || o.IsWeapon() || o.IsAmmo(); }))
        if (obj && data.second && data.second->IsWorn() && !Made(obj->GetFormID())) out.push_back(obj->GetFormID());
    std::ranges::sort(out);
    return out;
}

bool AnyArmour(const std::vector<RE::FormID>& ids) {
    return std::ranges::any_of(ids, [](RE::FormID id) { return RE::TESForm::LookupByID<RE::TESObjectARMO>(id) != nullptr; });
}

void Remove(const Copy& c) {
    if (auto a = c.actor.get(); a && !a->IsDeleted()) {
        removal::Take(a);
    }
}

// Dressed as he was. True: his 3D has to be made again.
bool Dress(RE::Actor* a, const std::vector<RE::FormID>& want) {
    auto* em = RE::ActorEquipManager::GetSingleton();
    if (!em || !AnyArmour(want)) return false;  // not known: his own outfit
    const auto has = WornBy(a);
    if (has == want) return false;
    for (const auto id : has)
        if (!std::ranges::contains(want, id))
            if (auto* o = RE::TESForm::LookupByID<RE::TESBoundObject>(id)) em->UnequipObject(a, o, nullptr, 1, nullptr, false, true, false, true);
    for (const auto id : want)
        if (!std::ranges::contains(has, id))
            if (auto* o = RE::TESForm::LookupByID<RE::TESBoundObject>(id)) {
                a->AddObjectToContainer(o, nullptr, 1, nullptr);
                em->EquipObject(a, o, nullptr, 1, nullptr, false, true, false, true);
            }
    return true;
}

// The base of one of the game's own (a leader, an officer) by what the data knows of him.
RE::TESNPC* OwnBase(const gb::Simulation::FigureBody& b) {
    if (auto* f = b.base.empty() ? nullptr : alife::BaseOf(b.base))
        if (auto* npc = FaceOf(f->As<RE::TESNPC>())) return npc;
    auto* dh = RE::TESDataHandler::GetSingleton();
    for (const auto& r : b.refs)
        if (auto* a = dh ? dh->LookupForm<RE::Actor>(r.ref, r.plugin) : nullptr)
            if (auto* npc = FaceOf(a->GetActorBase())) return npc;
    return nullptr;
}

// Someone who could pass for him in the dark: a citizen of his race and sex in his own kit; for the hold guards (whose
// uniform is their outfit's) and for those who are no citizens, one of his outfit's own.
RE::TESBoundObject* ShapeOf(const gb::Simulation::FigureBody& b, std::vector<RE::FormID>& kit) {
    if (b.race == gb::Race::Dragon) return nullptr;  // too big to be drawn
    auto* citizen = townsfolk::Citizen(b.race, b.female);
    if (citizen && !b.gear.weaponsOnly) kit = gear::Pieces(b.gear);
    std::ranges::sort(kit);  // as WornBy has them
    if (!citizen || !AnyArmour(kit))
        if (auto* own = b.outfitKey.empty() ? nullptr : camps::SpawnBaseFor(b.outfitKey)) {
            kit.clear();
            return own;
        }
    return citizen;
}

bool Make(std::uint32_t person, RE::Actor* real, bool fallen) {
    auto* pc = RE::PlayerCharacter::GetSingleton();
    if (!pc || !pc->GetParentCell() || !pc->GetParentCell()->IsAttached()) return false;
    const auto look = g_looks.find(person);
    RE::TESBoundObject* base = real ? FaceOf(real->GetActorBase()) : nullptr;
    std::vector<RE::FormID> kit;
    bool shape = false;
    if (!base && look != g_looks.end()) base = FaceOf(RE::TESForm::LookupByID<RE::TESNPC>(look->second.face));
    if (!base) base = FaceOf(RE::TESForm::LookupByID<RE::TESNPC>(S().sim->gameBaseOf(person)));
    if (!base && (fallen || !portraits::HasPicture(person)))
        if (const auto body = S().sim->figureBody(person)) {
            base = OwnBase(*body);
            if (!base) shape = (base = ShapeOf(*body, kit)) != nullptr;
        }
    if (!base) {
        static std::uint32_t told = 0;  // the page asks again every few seconds
        if (std::exchange(told, person) != person) spdlog::info("standins: {:#x}'s own face is not known; {}", person, portraits::HasPicture(person) ? "his picture stands" : "nothing to show of him");
        return false;
    }
    while (g_copies.size() >= kMost) {
        const auto old = std::ranges::min_element(g_copies, {}, [](const auto& kv) { return kv.second.asked; });
        if (phantasm::Drawing(old->second.ref)) return false;  // all of them are on the page
        Remove(old->second);
        g_copies.erase(old);
    }
    const auto placed = pc->PlaceObjectAtMe(base, false);
    auto* a = placed ? placed->As<RE::Actor>() : nullptr;
    if (!a) {
        spdlog::warn("standins: {:08X} for {:#x} makes no body", base->GetFormID(), person);
        if (placed) removal::Take(placed);
        return false;
    }
    a->EnableAI(false);
    auto at = pc->GetPosition();
    at.z -= kUnder;
    a->SetPosition(at, true);
    g_copies[person] = { a->GetHandle(), a->GetFormID(), Clock::now(), Clock::now(), Copy::Step::Loading, shape, std::move(kit) };
    spdlog::info("standins: {:#x} is far away; {:08X} stands in for him (base {:08X}{})", person, a->GetFormID(), base->GetFormID(), shape ? ", a shadow only" : "");
    return true;
}

}  // namespace

bool Is(RE::FormID ref) {
    return beasts::Is(ref) || ref && std::ranges::any_of(g_copies, [ref](const auto& kv) { return kv.second.ref == ref; });
}

void Learn(std::uint32_t person, RE::Actor* a) {
    if (!person || !a || Is(a->GetFormID())) return;
    const auto now = Clock::now();
    if (const auto t = g_learnt.find(person); t != g_learnt.end() && now - t->second < kLearnEvery) return;
    g_learnt[person] = now;
    Look l;
    if (auto* face = FaceOf(a->GetActorBase())) l.face = face->GetFormID();
    l.worn = WornBy(a);
    if (!l.face) return;
    auto& kept = g_looks[person];
    if (!AnyArmour(l.worn)) l.worn = kept.worn;  // undressed for the moment
    kept = std::move(l);
}

bool Knows(std::uint32_t person) { return g_looks.contains(person); }

RE::FormID For(std::uint32_t person, std::uint32_t ref, bool* coming, bool* shape, bool fallen) {
    *coming = *shape = false;
    if (!person || !S().sim) return 0;
    auto* real = ref ? RE::TESForm::LookupByID<RE::Actor>(ref) : nullptr;
    if (real && (real->IsDead() || portraits::TooBig(real))) return 0;
    auto it = g_copies.find(person);
    if (it == g_copies.end()) {
        if (!Make(person, real, fallen)) return 0;
        *coming = true;
        return 0;
    }
    auto& c = it->second;
    c.asked = Clock::now();
    *shape = c.shape;
    auto a = c.actor.get();
    if (c.step == Copy::Step::Failed) return 0;
    if (!a || a->IsDeleted()) {
        g_copies.erase(it);
        return 0;
    }
    if (c.step == Copy::Step::Ready) return c.ref;
    const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - c.made).count();
    if (Clock::now() - c.made > kPatience) {
        spdlog::warn("standins: {:08X} for {:#x} has no body after {} ms; his picture stands", c.ref, person, waited);
        Remove(c);
        c.step = Copy::Step::Failed;
        return 0;
    }
    *coming = true;
    if (c.step == Copy::Step::Dressing || !a->Is3DLoaded() || !a->Get3D(false)) return 0;
    std::vector<RE::FormID> want = c.shape ? c.kit : real ? WornBy(real) : std::vector<RE::FormID>{};
    if (!c.shape && !AnyArmour(want))
        if (const auto l = g_looks.find(person); l != g_looks.end()) want = l->second.worn;
    if (!Dress(a.get(), want)) {
        spdlog::info("standins: {:08X} for {:#x} ready after {} ms", c.ref, person, waited);
        c.step = Copy::Step::Ready;
        *coming = false;
        return c.ref;
    }
    c.step = Copy::Step::Dressing;
    // The paused game leaves his model as it was. Never from this queue: RaceMenu's hook can lock up in it (Phantasm_API.h).
    SKSE::GetTaskInterface()->AddUITask([person, id = c.ref, round = g_round] {
        const auto now = g_copies.find(person);
        if (round != g_round || now == g_copies.end() || now->second.ref != id) return;
        const bool ok = phantasm::Rebuild(id);
        spdlog::info("standins: {:08X} for {:#x} dressed as he was{}", id, person, ok ? "" : " (his model could not be made again)");
        now->second.step = Copy::Step::Ready;
    });
    return 0;
}

void Clear() {
    beasts::Clear();
    ++g_round;
    for (const auto& [person, c] : g_copies) Remove(c);
    if (!g_copies.empty()) spdlog::info("standins: {} gone", g_copies.size());
    g_copies.clear();
}

void Save(SKSE::SerializationInterface* s) {
    std::erase_if(g_looks, [](const auto& kv) { return !S().sim || (!S().sim->gameBaseOf(kv.first) && !S().sim->personFallen(kv.first)); });  // forgotten; the dead are still shown
    if (g_looks.empty() || !s->OpenRecord(kRecord, kVersion)) return;
    const auto n = static_cast<std::uint32_t>(g_looks.size());
    s->WriteRecordData(&n, sizeof(n));
    for (const auto& [person, l] : g_looks) {
        const auto worn = static_cast<std::uint32_t>(l.worn.size());
        s->WriteRecordData(&person, sizeof(person));
        s->WriteRecordData(&l.face, sizeof(l.face));
        s->WriteRecordData(&worn, sizeof(worn));
        for (const auto id : l.worn) s->WriteRecordData(&id, sizeof(id));
    }
}

bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t) {
    if (type != kRecord) return false;
    std::uint32_t n = 0;
    if (version != kVersion || !s->ReadRecordData(&n, sizeof(n))) return true;
    for (std::uint32_t i = 0; i < n; ++i) {
        std::uint32_t person = 0, worn = 0;
        RE::FormID id = 0, now = 0;
        Look l;
        if (!s->ReadRecordData(&person, sizeof(person)) || !s->ReadRecordData(&id, sizeof(id)) || !s->ReadRecordData(&worn, sizeof(worn)) || worn > 256) break;
        if (s->ResolveFormID(id, now)) l.face = now;
        bool cut = false;
        for (std::uint32_t k = 0; k < worn && !cut; ++k) {
            cut = !s->ReadRecordData(&id, sizeof(id));
            if (!cut && s->ResolveFormID(id, now)) l.worn.push_back(now);
        }
        if (cut) break;
        std::ranges::sort(l.worn);
        if (l.face) g_looks[person] = std::move(l);
    }
    spdlog::info("standins: the looks of {} people kept", g_looks.size());
    return true;
}

void Revert() {
    ++g_round;
    g_copies.clear();  // the load takes the bodies with it
    g_learnt.clear();
    g_looks.clear();
}

}  // namespace grudge::standins
