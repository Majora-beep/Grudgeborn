// Carts on the roads, in the game (docs/DESIGN.md "Carts on the roads"; the sim is core/src/world_carts.cpp). One at a
// time: a horse walks down the cart's own road (A-Life's packages and the graph's navmesh points), a wagon follows in
// its tracks, guards walk beside it, and the goods lie in a chest on its bed. The game's physics cart is not used: it is
// known to tip over and fly off, and a chest can't be fixed to it. The wagon is the static one the stables use, moved
// along the horse's trail (ObjectReference.TranslateTo, a new target every tick, so it never runs out). While it rolls
// it collides with nothing, so it can't shove the horse, the guards or the player; it stops when anyone comes close or
// a fight starts, and then it is solid: he can jump on and open the chest.
#include "plugin_forms.h"
#include "state.h"

#include <cmath>
#include <deque>
#include <format>
#include <numbers>

namespace grudge::carts {
namespace {

constexpr RE::FormID kWagon = 0x0C7D3E;     // Skyrim.esm CartPassengerSTATIC (checked: 180 wide, 550 long with its shafts, facing +y)
constexpr RE::FormID kChest = 0x020673;     // Skyrim.esm TreasBanditChestEMPTY (CONT, no items of its own)
constexpr RE::FormID kHorse = 0x068D5B;     // Skyrim.esm, the pack horse of forms.json
constexpr RE::FormID kMarker = 0x00003B;    // Skyrim.esm XMarker
constexpr RE::FormID kGold = 0x00000F;
constexpr float kHitch = 290.0f;            // the wagon's middle this far behind the horse's (between its shafts)
constexpr float kChestAlong = 10.0f, kChestUp = 95.0f;  // on the bed, lengthwise between the benches (measured from the model)
constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kDeg = 180.0f / kPi;
constexpr float kStopNear = 420.0f;         // the player this close: the cart stops for him
constexpr float kGoAgain = 750.0f;          // ...and goes on once he is this far off
constexpr float kLeftBehind = 12000.0f;     // out of the loaded cells
constexpr float kAttackSeen = 6500.0f;      // an attack waits until he is this near
constexpr float kLootSeconds = 12.0f;       // the robbers go through the chest this long
constexpr float kLookAhead = 1.0f;          // seconds: the wagon always aims this far ahead of where it is

Ini g_ini;

struct Cart {
    std::uint32_t id = 0;
    std::string outfitKey, name, goods;
    bool hostile = false;
    RE::FormID wagon = 0, chest = 0, horse = 0, marker = 0;
    std::vector<RE::FormID> riders, foes;
    std::string foeName;
    int items = 0;                          // things in the chest when it set out (coin not counted)
    float taken = 0;                        // share of them the player has taken
    bool raided = false;                    // the sim has it as robbed (by him or by others)
    bool over = false;                      // it goes no further: arrived, robbed, or its horse or its men are dead
    bool attackDue = false, looted = false;
    // not saved
    bool fresh = false;                     // just loaded: check that everything is still there
    std::deque<RE::NiPoint3> trail;         // where the horse walked, oldest first
    bool rolling = false, solid = false, nearHim = false;
    int settle = 0;                         // ticks until the stopped wagon is made solid
    RE::NiAVObject* dressed[2]{};           // the 3D whose collision we set (again whenever it reloads)
    float speed = 0, farFor = 0, stepClock = 0, fightClock = 0, lootClock = 0, foeAge = 0;
};
Cart g;
float g_pollClock = 0;
std::chrono::steady_clock::time_point g_last;

RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }
template <class T = RE::TESObjectREFR>
T* Ref(RE::FormID id) {
    auto* r = id ? RE::TESForm::LookupByID<T>(id) : nullptr;
    return r && !r->IsDeleted() ? r : nullptr;
}
bool Alive(RE::FormID id) {
    auto* a = Ref<RE::Actor>(id);
    return a && !a->IsDead();
}
int Living(const std::vector<RE::FormID>& v) { return static_cast<int>(std::ranges::count_if(v, Alive)); }

template <class... Args>
void Papyrus(RE::TESObjectREFR* ref, const char* cls, const char* fn, Args&&... args) {
    auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    if (!vm || !ref) return;
    const auto handle = vm->GetObjectHandlePolicy()->GetHandleForObject(ref->GetFormType(), ref);
    RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> none;
    vm->DispatchMethodCall(handle, cls, fn, RE::MakeFunctionArguments(static_cast<std::decay_t<Args>>(args)...), none);
}

struct Packages {
    RE::TESPackage *travel = nullptr, *sandbox = nullptr, *follow = nullptr;
    RE::BGSKeyword *target = nullptr, *leader = nullptr;
    bool ok = false;
};
const Packages& P() {
    static Packages p = [] {
        Packages q;
        auto* dh = RE::TESDataHandler::GetSingleton();
        q.travel = dh->LookupForm<RE::TESPackage>(forms::GB_AlifeTravel, forms::kPlugin);
        q.sandbox = dh->LookupForm<RE::TESPackage>(forms::GB_AlifeSandbox, forms::kPlugin);
        q.follow = dh->LookupForm<RE::TESPackage>(forms::GB_AlifeFollow, forms::kPlugin);
        q.target = dh->LookupForm<RE::BGSKeyword>(forms::GB_LinkTarget, forms::kPlugin);
        q.leader = dh->LookupForm<RE::BGSKeyword>(forms::GB_LinkLeader, forms::kPlugin);
        q.ok = q.travel && q.sandbox && q.follow && q.target && q.leader;
        if (!q.ok) spdlog::warn("carts: {} lacks the travel packages: no carts on the roads", forms::kPlugin);
        return q;
    }();
    return p;
}

RE::TESObjectREFR* Put(RE::FormID base, const RE::NiPoint3& at, const RE::NiPoint3& angle) {
    auto* b = RE::TESForm::LookupByID<RE::TESBoundObject>(base);  // Skyrim.esm is always first: its IDs are the runtime ones
    auto placed = b && Player() ? Player()->PlaceObjectAtMe(b, false) : RE::NiPointer<RE::TESObjectREFR>{};
    if (!placed) return nullptr;
    placed->SetPosition(at);
    placed->SetAngle(angle);
    return placed.get();
}

void Delete(RE::FormID id) {
    if (auto* r = Ref(id)) {
        removal::Take(r);
    }
}

// ---- where the wagon stands ----------------------------------------------------------------------------------------

struct Pose {
    RE::NiPoint3 at, angle;                 // the wagon (radians)
    RE::NiPoint3 chest, chestAngle;
};

RE::NiPoint3 Sub(const RE::NiPoint3& a, const RE::NiPoint3& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }

// A point `back` units behind the horse along its tracks (negative: ahead of it, straight on).
RE::NiPoint3 OnTrail(float back) {
    const auto& t = g.trail;
    if (t.size() < 2) return t.empty() ? RE::NiPoint3{} : t.back();
    if (back < 0) {
        const auto d = Sub(t.back(), t[t.size() - 2]);
        const float len = std::max(1.0f, d.Length());
        return { t.back().x - d.x / len * back, t.back().y - d.y / len * back, t.back().z - d.z / len * back };
    }
    for (std::size_t i = t.size() - 1; i > 0; --i) {
        const auto d = Sub(t[i - 1], t[i]);
        const float len = d.Length();
        if (back <= len && len > 0.01f) return { t[i].x + d.x * back / len, t[i].y + d.y * back / len, t[i].z + d.z * back / len };
        back -= len;
    }
    return t.front();
}

Pose PoseFrom(const RE::NiPoint3& at, RE::NiPoint3 dir) {
    const float len = std::max(1.0f, dir.Length());
    dir = { dir.x / len, dir.y / len, std::clamp(dir.z / len, -0.45f, 0.45f) };
    const float yaw = std::atan2(dir.x, dir.y), pitch = -std::asin(dir.z);
    Pose p;
    p.at = at;
    // The game turns z first, then tilts about the world's own x and y (Creation Kit wiki, "Setting Local Rotation").
    p.angle = { pitch * std::cos(yaw), -pitch * std::sin(yaw), yaw };
    p.chestAngle = { p.angle.x, p.angle.y, yaw + kPi / 2 };
    const RE::NiPoint3 up{ -std::sin(yaw) * dir.z, -std::cos(yaw) * dir.z, std::cos(pitch) };
    p.chest = { at.x + dir.x * kChestAlong + up.x * kChestUp, at.y + dir.y * kChestAlong + up.y * kChestUp, at.z + dir.z * kChestAlong + up.z * kChestUp };
    return p;
}

Pose PoseBehind(float back) {
    const auto at = OnTrail(back);
    return PoseFrom(at, Sub(OnTrail(back - 250.0f), at));
}

// Where the wagon is now, with the chest where it belongs on it.
Pose PoseNow(RE::TESObjectREFR* wagon) {
    const float yaw = wagon->data.angle.z;
    const float pitch = wagon->data.angle.x * std::cos(yaw) - wagon->data.angle.y * std::sin(yaw);
    return PoseFrom(wagon->GetPosition(), { std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), -std::sin(pitch) });
}

void Glide(RE::TESObjectREFR* r, const RE::NiPoint3& to, const RE::NiPoint3& angle, float seconds) {
    const float dist = r->GetPosition().GetDistance(to);
    if (dist < 1.0f) return;
    float turn = angle.z - r->data.angle.z;
    turn = std::remainder(turn, 2 * kPi);  // the short way round
    Papyrus(r, "ObjectReference", "TranslateTo", to.x, to.y, to.z, angle.x * kDeg, angle.y * kDeg, (r->data.angle.z + turn) * kDeg, dist / seconds, 0.0f);
}

// Rolling: driven by us and touching nothing. Standing: solid.
void Collision(bool solid, bool force = false) {
    RE::TESObjectREFR* refs[2]{ Ref(g.wagon), Ref(g.chest) };
    for (int i = 0; i < 2; ++i) {
        auto* root = refs[i] ? refs[i]->Get3D() : nullptr;
        if (!root || (root == g.dressed[i] && !force)) continue;
        root->SetMotionType(RE::hkpMotion::MotionType::kKeyframed, true, false, false);
        root->SetCollisionLayer(solid ? (i == 0 ? RE::COL_LAYER::kStatic : RE::COL_LAYER::kAnimStatic) : RE::COL_LAYER::kNonCollidable);
        g.dressed[i] = root;
    }
    g.solid = solid;
}

void Settle(RE::TESObjectREFR* wagon, RE::TESObjectREFR* chest) {
    const Pose p = PoseNow(wagon);
    wagon->SetPosition(p.at);
    wagon->SetAngle(p.angle);
    wagon->Update3DPosition(true);
    if (chest) {
        chest->SetPosition(p.chest);
        chest->SetAngle(p.chestAngle);
        chest->Update3DPosition(true);
    }
    Collision(true, true);
}

// A ref that glided into another cell is handed over to it, or it would unload with the one it was placed in.
void KeepCell(RE::TESObjectREFR* r) {
    auto* cell = r ? r->GetParentCell() : nullptr;
    const auto* c = cell && !cell->IsInteriorCell() ? cell->GetCoordinates() : nullptr;
    if (!c) return;
    const auto p = r->GetPosition();
    if (static_cast<int>(std::floor(p.x / 4096.0f)) != c->cellX || static_cast<int>(std::floor(p.y / 4096.0f)) != c->cellY) r->SetPosition(p);
}

// ---- its people ----------------------------------------------------------------------------------------------------

void Give(RE::Actor* a, RE::TESPackage* want) {
    if (a && a->GetActorRuntimeData().currentProcess && a->GetCurrentPackage() != want) a->PutCreatedPackage(want, true, false, true);
}

void Drive() {
    auto* horse = Ref<RE::Actor>(g.horse);
    auto* marker = Ref(g.marker);
    if (!horse || !marker) return;
    if (!horse->IsDead()) {
        horse->extraList.SetLinkedRef(marker, P().target);
        Give(horse, g.over ? P().sandbox : P().travel);  // the cart stands: so does he
    }
    for (RE::FormID id : g.riders) {
        auto* a = Ref<RE::Actor>(id);
        if (!a || a->IsDead() || a->IsInCombat()) continue;
        if (g.over) {
            a->extraList.SetLinkedRef(marker, P().target);
            Give(a, P().sandbox);
        } else {
            a->extraList.SetLinkedRef(horse, P().leader);
            Give(a, P().follow);
        }
    }
}

void OnPlayer() {  // every guard still standing turns on him
    for (RE::FormID id : g.riders)
        if (auto* a = Ref<RE::Actor>(id); a && !a->IsDead() && !a->IsInCombat()) a->StartCombat(Player());
}

bool ByHim(RE::Actor* dead) {
    auto killer = dead ? dead->GetActorRuntimeData().myKiller.get() : nullptr;
    return killer && (killer.get() == Player() || killer->IsPlayerTeammate());
}

double Hours() { return alife::Where().hours; }

void Raided(bool byPlayer) {
    if (g.raided) return;
    g.raided = g.over = true;
    if (auto* chest = Ref(g.chest)) chest->SetOwner(nullptr);  // nobody left to call it theft
    S().sim->campEvent({ .kind = gb::CampEvent::Kind::CaravanRaided, .caravan = g.id, .byPlayer = byPlayer });
}

// ---- putting it there ----------------------------------------------------------------------------------------------

bool Place(std::uint32_t id, const gb::CartSpot& spot, double hours) {
    auto* pc = Player();
    auto enc = S().sim->cartPlace(id, spot, hours, g_ini.attacks);
    if (!enc) return false;
    g = {};
    g.id = enc->caravan;
    g.outfitKey = enc->outfitKey;
    g.name = enc->name;
    g.goods = enc->goods;
    g.hostile = enc->hostile;
    auto* tes = RE::TES::GetSingleton();
    for (const auto& q : enc->trail) {
        RE::NiPoint3 p{ q.x, q.y, q.z };
        float land = 0;
        if (tes && tes->GetLandHeight({ p.x, p.y, p.z + 500.0f }, land) && std::abs(land - p.z) < 150.0f) p.z = land;  // (a bridge keeps the road's height)
        if (g.trail.empty() || g.trail.back().GetDistance(p) > 15.0f) g.trail.push_back(p);
    }
    if (g.trail.size() < 2) {
        g.trail.clear();
        g.trail.push_back({ spot.p.x - std::sin(spot.heading) * 600.0f, spot.p.y - std::cos(spot.heading) * 600.0f, spot.p.z });
        g.trail.push_back({ spot.p.x, spot.p.y, spot.p.z });
    }
    const auto here = g.trail.back();
    const Pose pose = PoseBehind(kHitch);
    auto* marker = Put(kMarker, { spot.p.x + std::sin(spot.heading) * 1500.0f, spot.p.y + std::cos(spot.heading) * 1500.0f, spot.p.z }, {});
    auto* wagon = Put(kWagon, pose.at, pose.angle);
    auto* chest = Put(kChest, pose.chest, pose.chestAngle);
    auto* beast = Put(kHorse, here, { 0, 0, spot.heading });
    auto* horse = beast ? beast->As<RE::Actor>() : nullptr;
    for (auto [r, slot] : { std::pair{ marker, &g.marker }, { wagon, &g.wagon }, { chest, &g.chest }, { beast, &g.horse } })
        if (r) *slot = r->GetFormID();
    if (!marker || !wagon || !chest || !horse) {
        spdlog::warn("carts: a cart of {} could not be put on the road (wagon {}, chest {}, horse {})", enc->outfitKey, wagon != nullptr, chest != nullptr, horse != nullptr);
        for (RE::FormID f : { g.marker, g.wagon, g.chest, g.horse }) Delete(f);
        S().sim->cartEvent({ .kind = gb::CartEvent::Kind::Gone, .caravan = g.id, .p = spot.p, .heading = spot.heading, .hours = hours });
        g = {};
        return false;
    }
    horse->SetPosition(here, true);
    horse->MoveToNearestNavmesh();
    if (auto* av = horse->AsActorValueOwner()) {  // a cart horse: starts no fight and bolts from none
        av->SetActorValue(RE::ActorValue::kAggression, 0);
        av->SetActorValue(RE::ActorValue::kConfidence, 4);
    }
    for (const auto& it : enc->items)
        if (auto* b = alife::BaseOf(it.form)) {
            chest->AddObjectToContainer(b, nullptr, it.count, nullptr);
            g.items += it.count;
        } else {
            spdlog::warn("carts: {} is not in this game", it.form);
        }
    if (auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(kGold); gold && enc->coin > 0) chest->AddObjectToContainer(gold, nullptr, enc->coin, nullptr);
    chest->SetDisplayName(std::format("Chest of {}", enc->goods.empty() ? "supplies" : enc->goods), true);
    // The men walk on both sides of it.
    const float s = std::sin(spot.heading), c = std::cos(spot.heading);
    int i = 0;
    for (const auto& req : enc->riders) {
        const float side = i % 2 ? -190.0f : 190.0f, ahead = 160.0f - 230.0f * static_cast<float>(i / 2);
        if (auto* a = camps::Place(req, pc, { here.x + side * c + ahead * s, here.y - side * s + ahead * c, here.z + 10.0f })) {
            if (g.riders.empty()) chest->SetOwner(a->GetActorBase());  // taking from it is theft
            g.riders.push_back(a->GetFormID());
        }
        ++i;
    }
    if (g.riders.empty()) {  // no cart without its men: it stays a line on the map (its own record goes on)
        spdlog::warn("carts: none of the {} men of cart {} ({}) could be put on the road; no cart", enc->riders.size(), g.id, enc->outfitKey);
        for (RE::FormID f : { g.marker, g.wagon, g.chest, g.horse }) Delete(f);
        S().sim->cartEvent({ .kind = gb::CartEvent::Kind::Gone, .caravan = g.id, .p = spot.p, .heading = spot.heading, .hours = hours });
        g = {};
        return false;
    }
    spdlog::info("carts: {} {} of {} ({}) from {} to {}: {} men, {} things and {} coin in the chest, {:.0f} units from the player", enc->trade ? "trade cart" : "supply cart", g.id,
                 enc->outfitKey, enc->goods, enc->from, enc->to, g.riders.size(), g.items, enc->coin, here.GetDistance(pc->GetPosition()));
    Drive();
    return true;
}

void TakeAway() {
    auto* wagon = Ref(g.wagon);
    gb::CartEvent ev{ .kind = gb::CartEvent::Kind::Gone, .caravan = g.id };
    if (wagon) {
        const auto p = wagon->GetPosition();
        ev.p = { p.x, p.y, p.z };
        ev.heading = wagon->data.angle.z;
    }
    ev.hours = Hours();
    S().sim->cartEvent(ev);
    for (RE::FormID id : { g.wagon, g.chest, g.marker }) Delete(id);
    if (Alive(g.horse)) Delete(g.horse);
    for (RE::FormID id : g.riders)
        if (Alive(id)) bodies::Dismiss(Ref<RE::Actor>(id));  // a named man's body is kept; the dead stay where they fell
    for (RE::FormID id : g.foes)
        if (Alive(id)) Delete(id);
    spdlog::info("carts: cart {} left behind{}", g.id, g.raided ? " (robbed: its wreck stays)" : "");
    g = {};
}

// ---- the attack ----------------------------------------------------------------------------------------------------

void Attack(RE::TESObjectREFR* wagon) {
    auto* pc = Player();
    const auto at = wagon->GetPosition();
    if (at.GetDistance(pc->GetPosition()) > kAttackSeen) return;  // it waits for him to see it
    // From somewhere he isn't looking, a run away from the cart.
    auto* tes = RE::TES::GetSingleton();
    RE::NiPoint3 from;
    bool found = false;
    for (int i = 0; i < 24 && !found; ++i) {
        const float ang = static_cast<float>(i) * 2.399f, r = 1900.0f + 60.0f * static_cast<float>(i);
        from = { at.x + std::sin(ang) * r, at.y + std::cos(ang) * r, at.z };
        float land = 0;
        if (!alife::InLoadedArea(from) || !tes || !tes->GetLandHeight({ from.x, from.y, at.z + 2000.0f }, land) || std::abs(land - at.z) > 700.0f) continue;
        from.z = land;
        const auto me = pc->GetPosition();
        const float d = from.GetDistance(me);
        const float look = std::remainder(std::atan2(from.x - me.x, from.y - me.y) - pc->GetHeading(false), 2 * kPi);
        found = d > 1400.0f && (d > 5000.0f || std::abs(look) > 1.1f);
    }
    if (!found) return;  // next tick, he may look elsewhere
    g.attackDue = false;
    const auto a = S().sim->cartAttack(g.id);
    if (!a) return;
    int n = 0;
    for (const auto& form : a->bases) {
        auto* base = form.empty() ? camps::AnyoneFor(a->outfitKey) : alife::BaseOf(form);
        auto placed = base ? pc->PlaceObjectAtMe(base, false) : RE::NiPointer<RE::TESObjectREFR>{};
        auto* m = placed ? placed->As<RE::Actor>() : nullptr;
        if (!m) continue;
        const float ang = static_cast<float>(n++) * 2.4f;
        m->SetPosition({ from.x + std::sin(ang) * 130.0f, from.y + std::cos(ang) * 130.0f, from.z + 10.0f }, true);
        m->MoveToNearestNavmesh();
        if (a->outlaw && !a->outfitKey.empty()) camps::MakeOutlaw(m, a->outfitKey);
        g.foes.push_back(m->GetFormID());
    }
    if (g.foes.empty()) {
        spdlog::warn("carts: no attackers from {}", a->name);
        S().sim->cartEvent({ .kind = gb::CartEvent::Kind::Saved, .caravan = g.id });
        return;
    }
    g.foeName = a->name;
    g.fightClock = 10.0f;  // set on each other at once
    spdlog::info("carts: {} of {} fall on cart {}", g.foes.size(), a->name, g.id);
    std::string who = a->name;
    who[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(who[0])));
    ui::Notice("caravan", std::format("{} are falling on a cart of {} nearby!", who, g.name));
}

void Foes(RE::TESObjectREFR* wagon, float dt) {
    if (g.foes.empty()) return;
    g.foeAge += dt;
    const int foes = Living(g.foes), men = Living(g.riders);
    if (foes == 0) {
        bool him = false;
        for (RE::FormID id : g.foes) him |= ByHim(Ref<RE::Actor>(id));
        if (!g.raided) S().sim->cartEvent({ .kind = gb::CartEvent::Kind::Saved, .caravan = g.id, .byPlayer = him });
        spdlog::info("carts: the attack on cart {} was beaten off{}", g.id, him ? " (the player helped)" : "");
        g.foes.clear();
        return;
    }
    g.fightClock += dt;
    if (men > 0) {
        if (g.fightClock < 3.0f) return;
        g.fightClock = 0;
        // Each to his nearest enemy, whoever has none.
        auto set = [](const std::vector<RE::FormID>& us, const std::vector<RE::FormID>& them) {
            for (RE::FormID id : us) {
                auto* a = Ref<RE::Actor>(id);
                if (!a || a->IsDead() || a->IsInCombat()) continue;
                RE::Actor* best = nullptr;
                float d = 1e9f;
                for (RE::FormID e : them)
                    if (auto* b = Ref<RE::Actor>(e); b && !b->IsDead() && a->GetPosition().GetDistance(b->GetPosition()) < d) {
                        d = a->GetPosition().GetDistance(b->GetPosition());
                        best = b;
                    }
                if (best) a->StartCombat(best);
            }
        };
        set(g.foes, g.riders);
        set(g.riders, g.foes);
        return;
    }
    // The guards are dead. They go through the chest, then make off with it.
    auto* marker = Ref(g.marker);
    RE::Actor* lead = nullptr;
    bool busy = false;
    for (RE::FormID id : g.foes) {
        auto* a = Ref<RE::Actor>(id);
        if (!a || a->IsDead()) continue;
        busy |= a->IsInCombat();
        if (!lead) lead = a;
    }
    if (!marker || !lead || busy) return;
    if (!g.looted) {
        g.over = true;
        if (marker->GetPosition().GetDistance(wagon->GetPosition()) > 50.0f) marker->SetPosition(wagon->GetPosition());
        const float d = lead->GetPosition().GetDistance(wagon->GetPosition());
        if (d < 600.0f) g.lootClock += dt;
        if (g.lootClock >= kLootSeconds || g.foeAge > 240.0f) {
            g.looted = true;
            if (auto* chest = Ref(g.chest)) {
                chest->SetOwner(nullptr);
                for (const auto& [obj, count] : chest->GetInventoryCounts())
                    if (obj && count > 0) chest->RemoveItem(obj, count, RE::ITEM_REMOVE_REASON::kStoreInContainer, nullptr, lead);  // he carries it: kill him and it is yours
            }
            if (!g.raided) {
                g.raided = true;
                S().sim->cartEvent({ .kind = gb::CartEvent::Kind::Robbed, .caravan = g.id });
            }
            // Away from the player, over the fields.
            const auto p = wagon->GetPosition(), me = Player()->GetPosition();
            const float ang = std::atan2(p.x - me.x, p.y - me.y);
            marker->SetPosition({ p.x + std::sin(ang) * 9000.0f, p.y + std::cos(ang) * 9000.0f, p.z });
            spdlog::info("carts: {} emptied cart {} and make off", g.foeName, g.id);
        }
    }
    for (RE::FormID id : g.foes)
        if (auto* a = Ref<RE::Actor>(id); a && !a->IsDead()) {
            a->extraList.SetLinkedRef(a == lead ? marker : static_cast<RE::TESObjectREFR*>(lead), a == lead ? P().target : P().leader);
            Give(a, a == lead ? P().travel : P().follow);
        }
}

// ---- rolling and stopping ------------------------------------------------------------------------------------------

void Stop(RE::TESObjectREFR* wagon, RE::TESObjectREFR* chest) {
    if (!g.rolling) return;
    g.rolling = false;
    g.speed = 0;
    g.settle = 2;  // the calls below go through the script engine: made solid a tick or two later
    for (auto* r : { wagon, chest })
        if (r) Papyrus(r, "ObjectReference", "StopTranslation");
    if (auto* h = Ref<RE::Actor>(g.horse)) Papyrus(h, "Actor", "SetDontMove", true);
}

void Roll(RE::Actor* horse, RE::TESObjectREFR* wagon, RE::TESObjectREFR* chest, float dt) {
    if (!g.rolling) {
        g.rolling = true;
        g.settle = 0;
        Papyrus(horse, "Actor", "SetDontMove", false);
        Collision(false, true);
        // The tracks start again from where both stand.
        const Pose p = PoseNow(wagon);
        g.trail.clear();
        g.trail.push_back(p.at);
        g.trail.push_back(horse->GetPosition());
    }
    Collision(false);
    const auto now = horse->GetPosition();
    const float moved = g.trail.back().GetDistance(now);
    if (moved > 8.0f) g.trail.push_back(now);
    while (g.trail.size() > 200) g.trail.pop_front();
    if (dt > 0.01f) g.speed = g.speed * 0.6f + std::min(400.0f, moved / dt) * 0.4f;
    const float reach = g.speed * kLookAhead;
    const Pose to = PoseBehind(kHitch - reach);
    const float dist = wagon->GetPosition().GetDistance(to.at);
    if (g.speed < 6.0f && dist < 40.0f) return;  // standing in the shafts
    // Both parts in the same time, so the chest stays on the bed.
    const float seconds = std::max(kLookAhead, dist / 300.0f);
    Glide(wagon, to.at, to.angle, seconds);
    if (chest) Glide(chest, to.chest, to.chestAngle, seconds);
}

void TickCart(const gb::PlayerState& st, float dt) {
    auto* pc = Player();
    auto* wagon = Ref(g.wagon);
    auto* chest = Ref(g.chest);
    auto* horse = Ref<RE::Actor>(g.horse);
    if (g.fresh) {  // after a load
        g.fresh = false;
        spdlog::info("carts: cart {} taken up again after the load ({})", g.id, wagon && chest ? "all there" : "gone");
        g.dressed[0] = g.dressed[1] = nullptr;
        g.rolling = true;  // whatever it was doing: stopped and made solid, then on its way
        if (wagon) Stop(wagon, chest);
    }
    if (!wagon) {
        TakeAway();
        return;
    }
    // Left behind: out of the loaded cells for a while, or the player went in somewhere for good.
    const float dist = wagon->GetPosition().GetDistance(pc->GetPosition());
    const bool away = !st.outdoors || wagon->GetWorldspace() != pc->GetWorldspace() || dist > kLeftBehind;
    g.farFor = away ? g.farFor + dt : 0.0f;
    if (g.farFor > (st.outdoors ? 20.0f : 90.0f)) {
        TakeAway();
        return;
    }
    if (away) return;

    // Who is left of its men, and who saw to that.
    if (!g.riders.empty() && Living(g.riders) == 0 && g.foes.empty() && !g.raided) {
        bool him = false;
        for (RE::FormID id : g.riders) him |= ByHim(Ref<RE::Actor>(id));
        Raided(him);
    }
    if (!horse || horse->IsDead()) g.over = true;
    if (g.hostile && dist < 2200.0f && !g.raided && !st.inDialogue) OnPlayer();
    if (g.attackDue) Attack(wagon);
    Foes(wagon, dt);

    bool fight = false;
    for (RE::FormID id : g.riders)
        if (auto* a = Ref<RE::Actor>(id); a && !a->IsDead() && a->IsInCombat()) fight = true;
    g.nearHim = dist < (g.nearHim ? kGoAgain : kStopNear);
    const bool stop = g.over || fight || g.nearHim || !g.foes.empty();
    if (stop) {
        Stop(wagon, chest);
        if (g.settle > 0 && --g.settle == 0) Settle(wagon, chest);
        if (g.settle == 0) Collision(true);  // (again if its 3D came back)
        if (!g.rolling && !g.solid && g.settle == 0) Settle(wagon, chest);  // put down standing
    } else if (horse) {
        Roll(horse, wagon, chest, dt);
        KeepCell(wagon);
        KeepCell(chest);
    }

    g.stepClock += dt;
    if (g.stepClock >= 1.5f) {
        g.stepClock = 0;
        if (!g.over && horse && !stop) {
            const auto p = horse->GetPosition();
            const auto step = S().sim->cartStep(g.id, { p.x, p.y, p.z }, Hours());
            if (!step.known || step.arrived) {
                g.over = true;
                spdlog::info("carts: cart {} {}", g.id, step.arrived ? "reached the end of its road" : "is off the sim's roads");
            } else if (auto* m = Ref(g.marker)) {
                const RE::NiPoint3 goal{ step.goal.x, step.goal.y, step.goal.z };
                if (m->GetPosition().GetDistance(goal) > 300.0f) m->SetPosition(goal);
            }
            if (step.ambush) g.attackDue = true;
        }
        Drive();
    }
}

void WriteString(SKSE::SerializationInterface* s, const std::string& v) {
    const auto n = static_cast<std::uint32_t>(v.size());
    s->WriteRecordData(&n, sizeof(n));
    if (n) s->WriteRecordData(v.data(), n);
}
std::string ReadString(SKSE::SerializationInterface* s) {
    std::uint32_t n = 0;
    if (!s->ReadRecordData(&n, sizeof(n)) || n > 512) return {};
    std::string v(n, '\0');
    if (n) s->ReadRecordData(v.data(), n);
    return v;
}
RE::FormID ReadRef(SKSE::SerializationInterface* s) {
    RE::FormID id = 0, now = 0;
    if (!s->ReadRecordData(&id, sizeof(id)) || !id) return 0;
    if ((id >> 24) == 0xFF) return id;  // a ref made in the game keeps its ID across saves
    return s->ResolveFormID(id, now) ? now : 0;
}

}  // namespace

Ini& Settings() { return g_ini; }

void Tick(const gb::PlayerState& st) {
    const auto now = std::chrono::steady_clock::now();
    const float dt = g_last.time_since_epoch().count() ? std::min(2.0f, std::chrono::duration<float>(now - g_last).count()) : 0.0f;
    g_last = now;
    auto& s = S();
    auto* ui = RE::UI::GetSingleton();
    if (!s.sim || !s.worldReady || !Player() || !P().ok || (ui && ui->GameIsPaused())) return;
    if (g.id) {
        TickCart(st, dt);
        return;
    }
    g_pollClock += dt;
    if (!g_ini.on || g_pollClock < 4.0f || st.inTown || st.inQuestScene || !st.outdoors) return;
    g_pollClock = 0;
    const auto ctx = alife::Where();
    const auto offer = s.sim->cartPoll(ctx);
    if (!offer) return;
    for (const auto& spot : offer->spots) {
        const RE::NiPoint3 p{ spot.p.x, spot.p.y, spot.p.z };
        if (!alife::InLoadedArea(p) || alife::InSight(p)) continue;
        Place(offer->caravan, spot, ctx.hours);
        return;
    }
}

void Taken(RE::FormID from, RE::FormID, RE::FormID base, int count) {
    if (!g.id || from != g.chest || g.raided) return;
    // Seen at it: they come for him.
    bool seen = false;
    for (RE::FormID id : g.riders)
        if (auto* a = Ref<RE::Actor>(id); a && !a->IsDead() && a->RequestDetectionLevel(Player()) > 0) seen = true;
    if (base != kGold && g.items > 0) {
        const float share = static_cast<float>(count) / static_cast<float>(g.items);
        g.taken += share;
        S().sim->cartEvent({ .kind = gb::CartEvent::Kind::Pilfered, .caravan = g.id, .share = share });
        if (g.taken >= 0.5f) Raided(true);  // too little left to bring anyone
    }
    if (seen) OnPlayer();
}

void Save(SKSE::SerializationInterface* s) {
    if (!g.id || !s->OpenRecord(kRecord, 1)) return;
    s->WriteRecordData(&g.id, sizeof(g.id));
    for (const auto* v : { &g.outfitKey, &g.name, &g.goods, &g.foeName }) WriteString(s, *v);
    const std::uint8_t flags = static_cast<std::uint8_t>((g.hostile ? 1 : 0) | (g.raided ? 2 : 0) | (g.over ? 4 : 0) | (g.attackDue ? 8 : 0) | (g.looted ? 16 : 0));
    s->WriteRecordData(&flags, sizeof(flags));
    s->WriteRecordData(&g.items, sizeof(g.items));
    s->WriteRecordData(&g.taken, sizeof(g.taken));
    for (RE::FormID id : { g.wagon, g.chest, g.horse, g.marker }) s->WriteRecordData(&id, sizeof(id));
    for (const auto* v : { &g.riders, &g.foes }) {
        const auto n = static_cast<std::uint32_t>(v->size());
        s->WriteRecordData(&n, sizeof(n));
        for (RE::FormID id : *v) s->WriteRecordData(&id, sizeof(id));
    }
}

bool Has(RE::Actor* a) {
    const RE::FormID id = a ? a->GetFormID() : 0;
    return id && (std::ranges::find(g.riders, id) != g.riders.end() || std::ranges::find(g.foes, id) != g.foes.end());
}

bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t) {
    if (type != kRecord) return false;
    if (version != 1) return true;
    g = {};
    s->ReadRecordData(&g.id, sizeof(g.id));
    for (auto* v : { &g.outfitKey, &g.name, &g.goods, &g.foeName }) *v = ReadString(s);
    std::uint8_t flags = 0;
    s->ReadRecordData(&flags, sizeof(flags));
    g.hostile = flags & 1;
    g.raided = flags & 2;
    g.over = flags & 4;
    g.attackDue = flags & 8;
    g.looted = flags & 16;
    s->ReadRecordData(&g.items, sizeof(g.items));
    s->ReadRecordData(&g.taken, sizeof(g.taken));
    for (auto* id : { &g.wagon, &g.chest, &g.horse, &g.marker }) *id = ReadRef(s);
    for (auto* v : { &g.riders, &g.foes }) {
        std::uint32_t n = 0;
        s->ReadRecordData(&n, sizeof(n));
        for (std::uint32_t i = 0; i < n && i < 64; ++i)
            if (const RE::FormID id = ReadRef(s)) v->push_back(id);
    }
    g.fresh = g.id != 0;
    return true;
}

void Revert() {
    g = {};
    g_pollClock = 0;
}

}  // namespace grudge::carts
