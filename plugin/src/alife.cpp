// A-Life in the game (docs/DESIGN.md "A-Life: squads on a road graph"; the sim is core/src/world_alife.cpp).
// Every poll the sim hears where the player is and answers with orders: a squad to place (out of sight, on the graph's
// navmesh point), one to steer (its leader's marker moved along its road), one to take away (its living men hidden or
// deleted, their health, coin and goods handed back). Only refs this file placed are ever touched; they are listed in
// the co-save, and a load deletes any left over (the squads come back fresh from the sim's records). The dead, and what
// else is laid out for the player to find, lie on (across a load too) until he has left them well behind.
//
// The same men (INI bLastingMembers): a squad's man keeps one body for as long as he lives, hidden while his squad is a
// record, as bodies.cpp does for the named people. What he took off the dead is on him, and he takes more here.
#include "gb/calendar.h"
#include "plugin_forms.h"
#include "state.h"

#include <cmath>
#include <format>
#include <map>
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
constexpr float kSightRange = 8192;         // what the player makes out of a squad, with nothing in between (about 117 m)
constexpr float kFoeRange = 6000;           // two squads placed in the middle of their fight go for each other from here
constexpr float kLootReach = 250;           // a man strips a body this near...
constexpr float kLootUnseen = 1500;         // ...or this near where the player can't see him do it
constexpr int kLootPieces = 6;              // pieces one man will carry (rules_alife.h kLootPerMan)
constexpr std::size_t kKeptMost = 80;       // hidden bodies kept; past that the longest away go
constexpr RE::FormID kGold = 0x00000F;      // Skyrim.esm Gold001
constexpr float kFightKept = 20000;         // a squad in a fight this near is not taken away before it is over
constexpr float kLeftBehind = 12000;        // the player this far off: the dead and the wreckage go
constexpr float kLitterHours = 24;          // ...or out of the loaded world this long (game hours)

struct Forms {
    bool looked = false, ok = false;
    RE::TESPackage* travel = nullptr;
    RE::TESPackage* sandbox = nullptr;
    RE::TESPackage* run = nullptr;
    RE::TESPackage* follow = nullptr;
    RE::TESPackage* ride = nullptr;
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
    g_forms.run = dh->LookupForm<RE::TESPackage>(forms::GB_AlifeRun, forms::kPlugin);
    g_forms.follow = dh->LookupForm<RE::TESPackage>(forms::GB_AlifeFollow, forms::kPlugin);
    g_forms.ride = dh->LookupForm<RE::TESPackage>(forms::GB_AlifeRide, forms::kPlugin);  // missing: they walk
    g_forms.target = dh->LookupForm<RE::BGSKeyword>(forms::GB_LinkTarget, forms::kPlugin);
    g_forms.leader = dh->LookupForm<RE::BGSKeyword>(forms::GB_LinkLeader, forms::kPlugin);
    g_forms.marker = look::Up<RE::TESBoundObject>(0x00003B, "Skyrim.esm");  // XMarker (checked: tools/list_records.py STAT)
    g_forms.ok = g_forms.travel && g_forms.sandbox && g_forms.follow && g_forms.target && g_forms.leader && g_forms.marker;
    if (!g_forms.ok) spdlog::warn("alife: {} lacks the A-Life packages (GB_AlifeTravel...) or XMarker is missing: squads stay off-screen", forms::kPlugin);
    return g_forms;
}

// "Skyrim.esm:039CFC" -> the form; of a list of people, one of them.
RE::TESBoundObject* FormBase(const std::string& s) {
    const auto sep = s.find_last_of(":|");
    if (sep == std::string::npos) return nullptr;
    return camps::Someone(look::Up<RE::TESBoundObject>(static_cast<RE::FormID>(std::strtoul(s.c_str() + sep + 1, nullptr, 16)), s.substr(0, sep)));
}

struct Live {
    gb::SquadId squad = 0;
    std::string kindKey;
    bool ownAi = false, sandbox = false, run = false;
    RE::ObjectRefHandle marker;
    std::vector<RE::ActorHandle> men;   // in the squad's member order
    std::vector<bool> reported;         // a death already told to the sim
    std::vector<RE::ActorHandle> horses;   // each man's (empty: on foot)
    std::vector<int> mounted;           // how often each was helped back into the saddle
    std::vector<RE::ActorHandle> beasts;   // the animals out with them
    std::vector<bool> beastDead;        // ...told to the sim
    std::vector<std::uint32_t> ids;     // each man's own number in the sim (0: nobody in particular)
    std::vector<std::map<RE::FormID, int>> loot;  // what each took off the dead and carries
    gb::SquadId foe = 0;                // placed in the middle of a fight with them
    std::vector<float> temper;          // their aggression, laid aside for a truce (empty: none)
    RE::NiPoint3 goal;
};

std::vector<Live> g_live;

// The body a squad's man keeps for life.
struct Kept {
    RE::FormID ref = 0;
    float at = 0;                       // game hours he was last out
    std::map<RE::FormID, int> loot;     // what of the dead's was on him when he was hidden
};
std::map<std::uint32_t, Kept> g_kept;   // by his number in the sim
bool g_keptLoaded = false;              // fresh from a save: whoever stands about is hidden first
std::set<RE::FormID> g_stripped;        // bodies a squad already went through
std::vector<RE::FormID> g_leftover;     // our refs from before a load: deleted on the next tick
int g_tick = 0;

// What lies about: the squads' dead, the bodies, wrecks and beasts of an off-screen fight. Not marked deleted while the
// player can reach it (a deleted body is nobody's to loot, mourn or burn); taken away once he is far off.
struct Litter {
    RE::FormID ref = 0;
    float since = 0;                    // game hours
};
std::vector<Litter> g_litter;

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
constexpr int kMountTries = 3, kMountEvery = 8;      // back into the saddle: so often, every so many passes
constexpr float kMountReach = 1500.0f;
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
        if (auto* a = Man(l, i); a && !a->IsDead() && !a->IsDisabled() && !people::GaveUp(a)) return a;
    return nullptr;
}

bool Talking(RE::Actor* a) {
    auto* ui = RE::UI::GetSingleton();
    auto* mtm = RE::MenuTopicManager::GetSingleton();
    return ui && mtm && ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) && mtm->speaker.get().get() == a;
}

// Something else has him: a fight, a beating (mercy.cpp), a word with the player, a scene, an errand (actions.cpp).
bool Taken(RE::Actor* a) { return a->IsInCombat() || people::GaveUp(a) || Talking(a) || a->GetCurrentScene() || actions::Busy(a); }

void PutMarker(Live& l) {
    auto* pc = Player();
    if (l.ownAi || !pc) return;
    // Kept: its road runs on past the loaded cells, and a marker that unloads with one leaves them standing.
    if (auto m = pc->PlaceObjectAtMe(F().marker, true)) {
        m->SetPosition(l.goal);
        l.marker = m->GetHandle();
    }
}

// Nobody else's: the player is on it, or has made it his.
bool Spoken(RE::Actor* horse) {
    auto* pc = Player();
    RE::NiPointer<RE::Actor> rider;
    if (!horse || !pc) return false;
    return (horse->GetMountedBy(rider) && rider.get() == pc) || pc->QLastRiddenMount().get().get() == horse;
}

RE::Actor* Horse(const Live& l, std::size_t i) {
    auto h = i < l.horses.size() ? l.horses[i].get() : RE::NiPointer<RE::Actor>{};
    return h && !h->IsDead() && !Spoken(h.get()) ? h.get() : nullptr;
}

// Off his horse after a fight: back on it, if it is near. Not for ever: a horse he can't reach is left to stand.
void Remount(Live& l, std::size_t i, RE::Actor* a) {
    auto* h = Horse(l, i);
    if (!h || a->IsOnMount() || !h->Is3DLoaded() || l.mounted[i] >= kMountTries * kMountEvery || a->GetPosition().GetDistance(h->GetPosition()) > kMountReach) return;
    if (l.mounted[i]++ % kMountEvery == 0) h->ActivateRef(a, 0, nullptr, 0, false);
}

void Drive(Live& l) {
    if (l.ownAi) return;  // dragons fly their own way
    const Forms& f = F();
    auto* lead = Leader(l);
    auto marker = l.marker.get();
    if (!lead || !marker) return;
    for (const auto& b : l.beasts)
        if (auto a = b.get(); a && !a->IsDead() && a->GetActorRuntimeData().currentProcess && !Taken(a.get())) {
            a->extraList.SetLinkedRef(lead, f.leader);
            if (a->GetCurrentPackage() != f.follow) a->PutCreatedPackage(f.follow, true, false, true);
        }
    for (std::size_t i = 0; i < l.men.size(); ++i) {
        auto* a = Man(l, i);
        if (!a || a->IsDead() || !a->GetActorRuntimeData().currentProcess) continue;
        if (a->IsInCombat() && i < l.mounted.size()) l.mounted[i] = 0;
        if (Taken(a)) continue;
        RE::TESPackage* want = nullptr;
        if (f.ride && !l.sandbox && Horse(l, i)) {
            Remount(l, i, a);
            a->extraList.SetLinkedRef(marker.get(), f.target);
            want = f.ride;
        } else if (a == lead) {
            a->extraList.SetLinkedRef(marker.get(), f.target);
            want = l.sandbox ? f.sandbox : l.run && f.run ? f.run : f.travel;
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

float GameHours() {
    auto* cal = RE::Calendar::GetSingleton();
    return cal ? cal->GetHoursPassed() : 0.0f;
}

void Leave(RE::TESObjectREFR* r) {
    if (r && std::ranges::find(g_litter, r->GetFormID(), &Litter::ref) == g_litter.end()) g_litter.push_back({ r->GetFormID(), GameHours() });
}

// Out of the game: a body stays to be looted; a man with a body for life (bodies.cpp) keeps it; the player's own man stays.
void Delete(RE::TESObjectREFR* r) {
    if (!r) return;
    auto* a = r->As<RE::Actor>();
    if (a && a->IsDead()) return Leave(a);
    if (a && people::IsFollower(a)) return;
    if (a) bodies::Dismiss(a);
    else removal::Take(r);
}

void TickLitter() {
    auto* pc = Player();
    if (!pc) return;
    std::erase_if(g_litter, [&](const Litter& l) {
        auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(l.ref);
        if (!r || r->IsDeleted() || removal::Going(r)) return true;
        auto* a = r->As<RE::Actor>();
        if (a && !a->IsDead() && people::IsFollower(a)) return true;
        const bool here = r->GetWorldspace() && r->GetWorldspace() == pc->GetWorldspace();
        if (here ? r->GetPosition().GetDistance(pc->GetPosition()) < kLeftBehind : (r->Is3DLoaded() || GameHours() - l.since < kLitterHours)) return false;
        if (a && bodies::Release(a)) return true;
        removal::Take(r);
        return true;
    });
}

// ---- the men and what they carry ----

// The other way of FormBase; "" for a form of no file.
std::string FormKey(const RE::TESForm* f) {
    const auto* file = f && f->GetFormID() < 0xFF000000 ? f->GetFile(0) : nullptr;
    return file ? std::format("{}:{:06X}", file->GetFilename(), f->GetLocalFormID()) : std::string{};
}

bool Usable(RE::Actor* a) { return a && !removal::Going(a) && !a->IsDead() && !a->IsDeleted() && !a->IsMarkedForDeletion(); }

RE::Actor* KeptBody(std::uint32_t man) {
    const auto it = man ? g_kept.find(man) : g_kept.end();
    auto* a = it != g_kept.end() ? RE::TESForm::LookupByID<RE::Actor>(it->second.ref) : nullptr;
    return Usable(a) ? a : nullptr;
}

bool Arms(RE::TESBoundObject* o) { return o && o->GetPlayable() && (o->Is(RE::FormType::Weapon) || o->Is(RE::FormType::Armor)); }

RE::TESBoundObject* Gold() { return RE::TESForm::LookupByID<RE::TESBoundObject>(kGold); }

int GoldOn(RE::Actor* a) {
    auto* gold = Gold();
    if (!a || !gold) return 0;
    const auto n = a->GetInventoryCounts([&](RE::TESBoundObject& o) { return &o == gold; });
    const auto it = n.find(gold);
    return it != n.end() ? it->second : 0;
}

void SetGold(RE::Actor* a, int want) {
    auto* gold = Gold();
    if (!a || !gold) return;
    const int have = GoldOn(a);
    if (want > have) a->AddObjectToContainer(gold, nullptr, want - have, nullptr);
    else if (want < have) a->RemoveItem(gold, have - want, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
}

// He carries what the sim says he took off the dead: sold pieces go, new ones come.
std::map<RE::FormID, int> SetLoot(RE::Actor* a, const std::map<RE::FormID, int>& had, const std::vector<gb::SquadItem>& now) {
    std::map<RE::FormID, int> want;
    for (const auto& it : now)
        if (auto* b = FormBase(it.form)) want[b->GetFormID()] += it.count;
    std::map<RE::FormID, int> change = want;
    for (const auto& [id, n] : had) change[id] -= n;
    gear::WhenBuilt(a, [change](RE::Actor* x) {
        for (const auto& [id, n] : change) {
            auto* b = RE::TESForm::LookupByID<RE::TESBoundObject>(id);
            if (!b || !n) continue;
            if (n > 0) x->AddObjectToContainer(b, nullptr, n, nullptr);
            else x->RemoveItem(b, -n, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
        }
    });
    return want;
}

// What the sim remembers of him while he is a record.
gb::SquadReport::Man Look(RE::Actor* a, const std::map<RE::FormID, int>& loot) {
    gb::SquadReport::Man m;
    if (!a) return m;
    m.valid = true;
    m.ref = a->GetFormID();
    m.race = people::RaceOf(a);
    if (const auto* base = a->GetActorBase()) m.female = base->GetSex() == RE::SEX::kFemale;
    m.gold = GoldOn(a);
    for (const auto& [obj, n] : a->GetInventoryCounts([](RE::TESBoundObject& o) { return Arms(&o); })) {
        const std::string key = n > 0 ? FormKey(obj) : std::string{};
        if (key.empty()) continue;
        const auto it = loot.find(obj->GetFormID());
        const int taken = it != loot.end() ? std::min(it->second, n) : 0;
        if (taken) m.items.push_back({ key, taken, obj->GetGoldValue(), true });
        if (n > taken) m.items.push_back({ key, n - taken, obj->GetGoldValue(), false });
    }
    return m;
}

// Robbed: no coin and no weapon left on him.
void Strip(RE::Actor* a) {
    SetGold(a, 0);
    for (const auto& [obj, n] : a->GetInventoryCounts([](RE::TESBoundObject& o) { return o.Is(RE::FormType::Weapon) && o.GetPlayable(); }))
        if (n > 0) a->RemoveItem(obj, n, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
}

// A man of a squad: his own body if he has one, else a new one, kept from now on.
RE::Actor* Body(const gb::SquadMemberOrder& mo, RE::TESBoundObject* base, std::map<RE::FormID, int>& loot) {
    auto* pc = Player();
    if (auto* a = KeptBody(mo.man)) {
        Kept& k = g_kept[mo.man];
        if (a->IsDisabled()) a->Enable(false);
        a->MoveTo(pc);  // to this worldspace; the caller places him
        if (auto* av = a->AsActorValueOwner()) av->RestoreActorValue(RE::ActorValue::kHealth, 100000.0f);  // as hurt as the sim says, from here
        loot = SetLoot(a, k.loot, mo.loot);
        gear::WhenBuilt(a, [gold = mo.gold](RE::Actor* x) { SetGold(x, gold); });
        return a;
    }
    auto r = base ? pc->PlaceObjectAtMe(base, mo.man != 0) : RE::NiPointer<RE::TESObjectREFR>{};
    auto* a = r ? r->As<RE::Actor>() : nullptr;
    if (!a || !mo.man) return a;
    g_kept[mo.man] = { a->GetFormID(), GameHours(), {} };
    loot = SetLoot(a, {}, mo.loot);
    gear::WhenBuilt(a, [gold = mo.gold](RE::Actor* x) { SetGold(x, gold); });
    return a;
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
    l.run = o.run;
    l.goal = { o.goal.x, o.goal.y, o.goal.z };
    l.foe = o.foe;
    PutMarker(l);
    int placed = 0;
    for (std::size_t i = 0; i < o.members.size(); ++i) {
        const auto& mo = o.members[i];
        RE::TESBoundObject* base = mo.base.empty() ? camps::AnyoneFor(o.outfitKey) : FormBase(mo.base);
        std::map<RE::FormID, int> loot;
        RE::Actor* a = Body(mo, base, loot);
        l.ids.push_back(mo.man);
        l.loot.push_back(loot);
        if (!a) {
            spdlog::warn("alife: squad {}: no actor from {} ({})", o.squad, mo.base.empty() ? o.outfitKey : mo.base, o.kindKey);
            l.men.emplace_back();
            l.reported.push_back(true);
            continue;
        }
        const float ang = o.heading + static_cast<float>(i) * 2.4f;
        const float r = i == 0 ? 0.0f : kSpread;
        a->SetPosition({ at.x + std::sin(ang) * r, at.y + std::cos(ang) * r, at.z }, true);
        if (!o.ownAi) a->MoveToNearestNavmesh();  // not inside the rock beside the road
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
    if (placed && f.ride && !o.horse.empty()) {
        l.mounted.assign(l.men.size(), 0);
        for (std::size_t i = 0; i < l.men.size(); ++i) {
            auto* a = Man(l, i);
            if (a) {  // one behind the other
                const float back = static_cast<float>(i) * 320.0f;
                a->SetPosition({ at.x - std::sin(o.heading) * back, at.y - std::cos(o.heading) * back, at.z }, true);
                a->MoveToNearestNavmesh();
            }
            auto* h = a ? travel::Saddle(a, o.horse, a, a->GetPosition()) : nullptr;
            l.horses.push_back(h ? h->GetHandle() : RE::ActorHandle{});
        }
    }
    if (placed)
        for (std::size_t i = 0; i < o.animals.size(); ++i) {
            auto* lead = Leader(l);
            auto* base = FormBase(o.animals[i]);  // nullptr: its plugin isn't loaded
            auto r = lead && base ? pc->PlaceObjectAtMe(base, false) : RE::NiPointer<RE::TESObjectREFR>{};
            auto* a = r ? r->As<RE::Actor>() : nullptr;
            if (!a) continue;
            const float ang = o.heading + 1.6f + static_cast<float>(i) * 3.1f;
            a->SetPosition({ at.x + std::sin(ang) * kSpread, at.y + std::cos(ang) * kSpread, at.z }, true);
            a->MoveToNearestNavmesh();
            a->SetAngle({ 0, 0, o.heading });
            if (auto* npc = lead->GetActorBase())  // of theirs, whatever its record says
                for (const auto& fr : npc->factions)
                    if (fr.faction && fr.rank >= 0) a->AddToFaction(fr.faction, 0);
            l.beasts.push_back(a->GetHandle());
            l.beastDead.push_back(false);
        }
    if (!placed) {
        if (auto m = l.marker.get()) Delete(m.get());
        S().sim->alifeReport(rep);
        return;
    }
    rep.kind = gb::SquadReport::Kind::Spawned;
    for (std::size_t i = 0; i < l.men.size(); ++i) {
        auto* a = l.ids[i] ? Man(l, i) : nullptr;
        rep.men.push_back(Look(a, l.loot[i]));
        if (a && !othernames::Answers(a, o.members[i].name)) rep.men.back().name = othernames::NameOf(a);
    }
    S().sim->alifeReport(rep);
    for (std::size_t i = 0; i < l.men.size(); ++i)  // his name, now that the sim knows whose body this is
        if (auto* a = l.ids[i] ? Man(l, i) : nullptr)
            if (const auto name = S().sim->squadManName(o.squad, static_cast<int>(i)); !name.empty() && !othernames::Answers(a, name)) othernames::Give(a, name);
    spdlog::info("alife: squad {} ({}, {}) in the game: {} men at ({:.0f}, {:.0f}), {:.0f} units off{}{}", o.squad, o.kindKey, o.name, placed, at.x, at.y,
                 at.GetDistance(pc->GetPosition()), l.horses.empty() ? "" : ", mounted", l.beasts.empty() ? std::string{} : std::format(", {} animals", l.beasts.size()));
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
        const bool alive = a && !a->IsDead();
        rep.health.push_back(!alive ? 0.0f : std::clamp(people::HealthFraction(a), 0.0f, 1.0f));
        const std::uint32_t man = i < it->ids.size() ? it->ids[i] : 0;
        rep.men.push_back(alive && man ? Look(a, it->loot[i]) : gb::SquadReport::Man{});
        if (!a) continue;
        if (alive && man && g_kept.contains(man) && !bodies::Kept(a) && !people::IsFollower(a)) {  // hidden until his squad comes by again
            a->StopCombat();
            a->Disable();
            g_kept[man] = { a->GetFormID(), GameHours(), it->loot[i] };
            continue;
        }
        g_kept.erase(man);
        Delete(a);
    }
    for (const auto& h : it->horses)
        if (auto a = h.get(); a && !Spoken(a.get())) Delete(a.get());
    for (const auto& b : it->beasts)
        if (auto a = b.get()) Delete(a.get());
    if (auto m = it->marker.get()) Delete(m.get());
    if (report) S().sim->alifeReport(rep);
    spdlog::info("alife: squad {} back to a record", it->squad);
}

// In a fight the player can still see something of (a dragon circles wide): it is seen through first.
bool Fighting(const Live& l) {
    auto* pc = Player();
    for (std::size_t i = 0; i < l.men.size(); ++i)
        if (auto* a = Man(l, i); a && !a->IsDead() && a->IsInCombat() && a->Is3DLoaded() && a->GetWorldspace() == pc->GetWorldspace() &&
                                 a->GetPosition().GetDistance(pc->GetPosition()) < kFightKept)
            return true;
    return false;
}

// Deaths among our men: told to the sim once each (its outfit loses him through the game's own Killed event). One who
// goes with the player now is out of the squad the same way, and ours no longer.
void Deaths(Live& l) {
    auto* pc = Player();
    for (std::size_t i = 0; i < l.beasts.size(); ++i) {
        auto a = l.beasts[i].get();
        if (l.beastDead[i] || !a || !a->IsDead()) continue;
        l.beastDead[i] = true;
        gb::SquadReport rep;
        rep.squad = l.squad;
        rep.kind = gb::SquadReport::Kind::AnimalDied;
        S().sim->alifeReport(rep);
    }
    for (std::size_t i = 0; i < l.men.size(); ++i) {
        if (l.reported[i]) continue;
        auto* a = Man(l, i);
        const bool joined = a && !a->IsDead() && people::IsFollower(a);
        if (a && !a->IsDead() && !joined) continue;
        l.reported[i] = true;
        gb::SquadReport rep;
        rep.squad = l.squad;
        rep.kind = gb::SquadReport::Kind::Died;
        rep.member = static_cast<int>(i);
        if (joined) {
            spdlog::info("alife: {:08X} of squad {} goes with the player now", a->GetFormID(), l.squad);
            l.men[i] = {};
            g_kept.erase(l.ids[i]);  // the player's man now: never hidden, never taken back
            l.ids[i] = 0;
        } else if (a) {
            auto killer = a->GetActorRuntimeData().myKiller.get();
            rep.byPlayer = killer && (killer.get() == pc || killer->IsPlayerTeammate());
            for (const auto& other : g_live)
                for (std::size_t k = 0; killer && k < other.men.size(); ++k)
                    if (Man(other, k) == killer.get()) {
                        rep.killer = other.squad;
                        rep.killerMember = static_cast<int>(k);
                    }
        }
        S().sim->alifeReport(rep);
    }
}

// Two squads placed in the middle of their fight: at each other at once, whatever their factions think.
void Clash(Live& l) {
    if (!l.foe) return;
    const auto them = std::ranges::find_if(g_live, [&](const Live& x) { return x.squad == l.foe; });
    if (them == g_live.end() || !Leader(*them) || !Leader(l)) {
        l.foe = 0;  // over
        return;
    }
    for (std::size_t i = 0; i < l.men.size(); ++i) {
        auto* a = Man(l, i);
        if (!a || a->IsDead() || !a->Is3DLoaded() || Taken(a)) continue;
        RE::Actor* best = nullptr;
        float bestD = kFoeRange;
        for (std::size_t k = 0; k < them->men.size(); ++k)
            if (auto* b = Man(*them, k); b && !b->IsDead() && b->Is3DLoaded() && !people::GaveUp(b))
                if (const float d = a->GetPosition().GetDistance(b->GetPosition()); d < bestD) best = b, bestD = d;
        if (best) a->StartCombat(best);
    }
}

// The fight over, they go through the pockets of the other side's dead: coin and weapons, and whatever else of worth was
// not on the body. Beside it, or anywhere near when the player can't see it done.
void Rob(Live& l) {
    if (l.ownAi || std::ranges::all_of(l.ids, [](std::uint32_t id) { return id == 0; })) return;
    auto* pc = Player();
    for (std::size_t i = 0; i < l.men.size(); ++i)
        if (auto* a = Man(l, i); a && !a->IsDead() && a->IsInCombat()) return;
    for (const auto& other : g_live) {
        if (other.squad == l.squad || other.ownAi) continue;
        for (std::size_t k = 0; k < other.men.size(); ++k) {
            auto* dead = other.ids[k] ? Man(other, k) : nullptr;
            if (!dead || !dead->IsDead() || !dead->Is3DLoaded() || g_stripped.contains(dead->GetFormID())) continue;
            for (std::size_t i = 0; i < l.men.size(); ++i) {
                auto* a = l.ids[i] ? Man(l, i) : nullptr;
                if (!a || a->IsDead() || !a->Is3DLoaded()) continue;
                const float d = a->GetPosition().GetDistance(dead->GetPosition());
                bool los = false;
                if (d > kLootUnseen || (d > kLootReach && pc && (pc->HasLineOfSight(dead, los) || pc->GetPosition().GetDistance(dead->GetPosition()) < 1000.0f))) continue;
                g_stripped.insert(dead->GetFormID());
                int room = kLootPieces;
                for (const auto& [id, n] : l.loot[i]) room -= n;
                int pieces = 0;
                for (auto& [obj, entry] : dead->GetInventory([](RE::TESBoundObject& o) { return Arms(&o); })) {
                    if (room <= 0) break;
                    if (entry.first <= 0 || !entry.second || entry.second->IsQuestObject() || FormKey(obj).empty()) continue;
                    if (obj->Is(RE::FormType::Armor) && entry.second->IsWorn()) continue;  // nobody undresses the dead
                    dead->RemoveItem(obj, 1, RE::ITEM_REMOVE_REASON::kStoreInContainer, nullptr, a);
                    ++l.loot[i][obj->GetFormID()];
                    --room;
                    ++pieces;
                }
                const int coin = GoldOn(dead);
                if (coin > 0) dead->RemoveItem(Gold(), coin, RE::ITEM_REMOVE_REASON::kStoreInContainer, nullptr, a);
                spdlog::info("alife: a man of squad {} robs a dead man of squad {}: {} pieces, {} septims", l.squad, other.squad, pieces, coin);
                break;
            }
        }
    }
}

// The kept bodies nobody needs any more: his man is dead or gone, or too many wait and he has waited longest.
void TickKept() {
    std::set<std::uint32_t> out;
    std::vector<RE::FormID> about;
    for (const auto& l : g_live)
        for (std::size_t i = 0; i < l.men.size(); ++i) {
            out.insert(l.ids[i]);
            if (auto* a = Man(l, i)) about.push_back(a->GetFormID());
        }
    bodies::Protect(std::move(about));
    std::vector<std::pair<float, std::uint32_t>> waiting;
    for (auto it = g_kept.begin(); it != g_kept.end();) {
        if (out.contains(it->first)) {
            ++it;
            continue;
        }
        auto* a = RE::TESForm::LookupByID<RE::Actor>(it->second.ref);
        if (a && (bodies::Kept(a) || people::IsFollower(a))) {  // somebody by name now (bodies.cpp), or the player's man
            it = g_kept.erase(it);
            continue;
        }
        if (!Usable(a) || !S().sim->squadManAlive(it->first)) {
            if (a) Delete(a);
            it = g_kept.erase(it);
            continue;
        }
        waiting.emplace_back(it->second.at, it->first);
        ++it;
    }
    if (waiting.size() <= kKeptMost) return;
    std::ranges::sort(waiting);
    for (std::size_t i = 0; i + kKeptMost < waiting.size(); ++i) {  // he comes back in another body, by the same name
        if (auto* a = KeptBody(waiting[i].second)) Delete(a);
        g_kept.erase(waiting[i].second);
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
    const float heading = std::fmod(at.x * 0.013f + at.y * 0.007f, 6.2831853f);  // the same for the same spot
    const float c = std::cos(heading), sn = std::sin(heading);
    int laid = 0;
    for (const auto& b : kBones) {
        auto* base = look::Up<RE::TESBoundObject>(b.id, "Dragonborn.esm");
        const RE::NiPoint3 p{ at.x + b.x * c + b.y * sn, at.y - b.x * sn + b.y * c, at.z + b.z };
        if (PlaceThing(base, p, heading + b.turn)) ++laid;  // kept: bones lie on (the save keeps them)
    }
    spdlog::info("alife: a dragon's bones laid out ({} pieces)", laid);
}

// A robbed cart: the game's own broken wagon, its goods chest standing open on the bed with what nobody wanted.
void LayWagon(const gb::RemainsView& r, const RE::NiPoint3& at) {
    RE::NiPoint3 ground = at;
    if (auto* tes = RE::TES::GetSingleton()) tes->GetLandHeight({ at.x, at.y, at.z + 500.0f }, ground.z);
    if (std::abs(ground.z - at.z) > 200.0f) ground.z = at.z;  // a bridge: the road, not the river under it
    auto* wagon = PlaceThing(look::Up<RE::TESBoundObject>(kBrokenWagon, "Skyrim.esm"), ground, r.heading);
    if (!wagon) return;
    Leave(wagon);
    const float s = std::sin(r.heading), c = std::cos(r.heading);
    const float x = 20.0f, y = -120.0f;  // on its bed (measured from the model: the bed is y -240..-40, about 92 high)
    auto* chest = PlaceThing(look::Up<RE::TESBoundObject>(kChest, "Skyrim.esm"), { ground.x + x * c + y * s, ground.y - x * s + y * c, ground.z + 100.0f },
                             r.heading + std::numbers::pi_v<float> / 2);
    if (!chest) return;
    Leave(chest);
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
            Leave(PlaceThing(look::Up<RE::TESBoundObject>(kSmoke, "Skyrim.esm"), at, 0));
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
            Leave(a);
            burn(a);
            spdlog::info("alife: {} lies where he fell", n.name);
        }
        for (std::size_t n = 0; n < r.bases.size(); ++n) {
            const auto& b = r.bases[n];
            const std::uint32_t man = n < r.men.size() ? r.men[n] : 0;
            auto* a = KeptBody(man);  // someone the player has met: himself
            if (a) {
                if (a->IsDisabled()) a->Enable(false);
                a->MoveTo(pc);
            } else {
                RE::TESBoundObject* base = b.empty() ? camps::AnyoneFor(r.outfitKey) : FormBase(b);
                auto placed = base ? pc->PlaceObjectAtMe(base, false) : RE::NiPointer<RE::TESObjectREFR>{};
                a = placed ? placed->As<RE::Actor>() : nullptr;
            }
            g_kept.erase(man);
            if (!a) continue;
            if (r.stripped) gear::WhenBuilt(a, Strip);
            const float ang = static_cast<float>(i++) * 2.1f;
            a->SetPosition({ at.x + std::sin(ang) * around, at.y + std::cos(ang) * around, at.z }, true);
            a->KillImmediate();
            Leave(a);
            burn(a);
        }
        // Scavengers at the fresh dead: alive, the game's own beasts (hostile as ever).
        for (std::size_t k = 0; k < r.scavengers.size(); ++k) {
            auto* base = FormBase(r.scavengers[k]);
            auto placed = base ? pc->PlaceObjectAtMe(base, false) : RE::NiPointer<RE::TESObjectREFR>{};
            auto* a = placed ? placed->As<RE::Actor>() : nullptr;
            if (!a) continue;
            const float ang = static_cast<float>(k) * 2.4f + 0.7f;
            a->SetPosition({ at.x + std::sin(ang) * 260.0f, at.y + std::cos(ang) * 260.0f, at.z }, true);
            a->MoveToNearestNavmesh();
            Leave(a);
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
            a->MoveToNearestNavmesh();
            Leave(a);
        }
        S().sim->alifeRemainsLaid(r.id);
        spdlog::info("alife: remains {} laid out ({} bodies{}{}{})", r.id, r.bases.size() + r.named.size(), r.scorched ? ", burnt" : "",
                     r.smoke ? ", smoking" : "", r.scavengers.empty() ? "" : std::format(", {} scavengers", r.scavengers.size()));
        return;  // one fight's dead a pass: a dozen bodies at once would be felt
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
        if (laid || seen == 0) spdlog::info("alife: {} cleared or taken off-screen: {} of its own lie dead{}", c.location, laid, seen ? " (more once out of sight)" : "");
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
    auto* ui = RE::UI::GetSingleton();
    ctx.gold = pc->GetGoldAmount();
    ctx.calm = !pc->IsInCombat() && ui && !ui->GameIsPaused() && !ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) && !ui::Asking();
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
        for (std::size_t i = 0; i < l.men.size(); ++i) {  // what the player sees of them, for his squad map
            auto* a = Man(l, i);
            if (!a) continue;
            lv.standing += !a->IsDead();
            bool los = false;
            lv.seen = lv.seen || (a->Is3DLoaded() && a->GetPosition().GetDistance(p) < kSightRange && pc->HasLineOfSight(a, los));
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
    if (g_keptLoaded) {  // a load: the squads are records again, so their men are away until one comes near
        g_keptLoaded = false;
        for (const auto& [man, k] : g_kept)
            if (auto* a = RE::TESForm::LookupByID<RE::Actor>(k.ref); Usable(a) && !a->IsDisabled() && !bodies::Kept(a) && !people::IsFollower(a)) {
                a->StopCombat();
                a->Disable();
            }
    }
    if (g_tick == 0) TickLitter();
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
            it->run = o.run;
            if (o.foe) it->foe = o.foe;  // come to help in a fight
            Hold(*it, o.truce);
            if (const RE::NiPoint3 g{ o.goal.x, o.goal.y, o.goal.z }; g.GetDistance(it->goal) > kMarkerMove) {
                it->goal = g;
                if (auto m = it->marker.get()) m->SetPosition(g);
            }
            if (!it->marker.get()) PutMarker(*it);
            Drive(*it);
            break;
        case gb::SquadOrder::Kind::Despawn:
            if (it != g_live.end() && ctx.outdoors && Fighting(*it)) break;  // asked again next pass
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
    for (auto& l : g_live) Clash(l);
    if (s.sim->alifeRules().looting)
        for (auto& l : g_live) Rob(l);
    TickKept();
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
    g_stripped.clear();
    g_tick = 0;
}

gb::AlifeContext Where() { return Context(); }
bool InLoadedArea(const RE::NiPoint3& p) { return Loaded(p); }
bool InSight(const RE::NiPoint3& p) { return Seen(p); }
void LeaveBehind(RE::TESObjectREFR* r) { Leave(r); }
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
    auto kept = g_kept;
    for (const auto& l : g_live) {
        if (auto m = l.marker.get()) ids.push_back(m->GetFormID());
        for (const auto& h : l.horses)
            if (auto a = h.get(); a && !Spoken(a.get())) ids.push_back(a->GetFormID());
        for (const auto& b : l.beasts)
            if (auto a = b.get()) ids.push_back(a->GetFormID());
        for (std::size_t i = 0; i < l.men.size(); ++i) {
            auto* a = Man(l, i);
            if (!a) continue;
            if (const auto k = kept.find(l.ids[i]); l.ids[i] && !a->IsDead() && k != kept.end()) k->second.loot = l.loot[i];
            else {
                ids.push_back(a->GetFormID());
                kept.erase(l.ids[i]);
            }
        }
    }
    for (const auto id : removal::Waiting()) ids.push_back(id);  // hidden, not deleted yet
    // The squads' dead lie on after a load; their living come back from the sim's records.
    std::vector<Litter> lies = g_litter;
    std::erase_if(ids, [&](RE::FormID id) {
        auto* a = RE::TESForm::LookupByID<RE::Actor>(id);
        if (!a || !a->IsDead() || removal::Going(a)) return false;
        if (std::ranges::find(lies, id, &Litter::ref) == lies.end()) lies.push_back({ id, GameHours() });
        return true;
    });
    if (!s->OpenRecord(kRecord, 3)) return;  // 2: and what lies about; 3: and the bodies kept for life
    const auto n = static_cast<std::uint32_t>(ids.size()), m = static_cast<std::uint32_t>(lies.size());
    s->WriteRecordData(&n, sizeof(n));
    if (n) s->WriteRecordData(ids.data(), n * static_cast<std::uint32_t>(sizeof(RE::FormID)));
    s->WriteRecordData(&m, sizeof(m));
    for (const auto& l : lies) {
        s->WriteRecordData(&l.ref, sizeof(l.ref));
        s->WriteRecordData(&l.since, sizeof(l.since));
    }
    const auto put = [s](std::uint32_t v) { s->WriteRecordData(&v, sizeof(v)); };
    put(static_cast<std::uint32_t>(kept.size()));
    for (const auto& [man, k] : kept) {
        put(man);
        put(k.ref);
        s->WriteRecordData(&k.at, sizeof(k.at));
        put(static_cast<std::uint32_t>(k.loot.size()));
        for (const auto& [form, count] : k.loot) {
            put(form);
            put(static_cast<std::uint32_t>(count));
        }
    }
}

bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t length) {
    if (type != kRecord) return false;
    if (version < 1 || version > 3 || length < sizeof(std::uint32_t)) return true;
    std::uint32_t n = 0;
    s->ReadRecordData(&n, sizeof(n));
    for (std::uint32_t i = 0; i < n && i < 4096; ++i) {
        RE::FormID id = 0, now = 0;
        if (s->ReadRecordData(&id, sizeof(id)) != sizeof(id)) break;
        if ((id >> 24) == 0xFF) g_leftover.push_back(id);  // a ref made in the game keeps its ID across saves
        else if (s->ResolveFormID(id, now)) g_leftover.push_back(now);
    }
    if (std::uint32_t m = 0; version >= 2 && s->ReadRecordData(&m, sizeof(m)) == sizeof(m))
        for (std::uint32_t i = 0; i < m && i < 4096; ++i) {
            Litter l;
            if (s->ReadRecordData(&l.ref, sizeof(l.ref)) != sizeof(l.ref) || s->ReadRecordData(&l.since, sizeof(l.since)) != sizeof(l.since)) break;
            if ((l.ref >> 24) == 0xFF) g_litter.push_back(l);
        }
    if (version >= 3) {
        const auto get = [s](std::uint32_t& v) { return s->ReadRecordData(&v, sizeof(v)) == sizeof(v); };
        std::uint32_t men = 0;
        get(men);
        for (std::uint32_t i = 0; i < men && i < 4096; ++i) {
            std::uint32_t man = 0, pieces = 0;
            Kept k;
            if (!get(man) || !get(k.ref) || s->ReadRecordData(&k.at, sizeof(k.at)) != sizeof(k.at) || !get(pieces)) break;
            for (std::uint32_t j = 0; j < pieces && j < 256; ++j) {
                std::uint32_t form = 0, count = 0;
                RE::FormID now = 0;
                if (!get(form) || !get(count)) break;
                if (s->ResolveFormID(form, now)) k.loot[now] = static_cast<int>(count);
            }
            if (man && (k.ref >> 24) == 0xFF) g_kept[man] = std::move(k);
        }
        g_keptLoaded = true;
        spdlog::info("alife: {} men of the squads have a body waiting", g_kept.size());
    }
    spdlog::info("alife: {} refs of an earlier session to delete, {} dead or wrecks still lying", g_leftover.size(), g_litter.size());
    return true;
}

void Revert() {
    removal::Reset();
    g_live.clear();
    g_leftover.clear();
    g_litter.clear();
    g_scorched.clear();
    g_settled.clear();
    g_kept.clear();
    g_keptLoaded = false;
    g_stripped.clear();
    g_tick = 0;
}

}  // namespace grudge::alife
