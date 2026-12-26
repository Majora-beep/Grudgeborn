// The funerals in the Halls of the Dead (gb/street.h RiteView, core/src/world_rites.cpp has who and what is said;
// docs/DESIGN.md "Funerals in the Halls of the Dead"): a closed coffin by Arkay's shrine, the mourners in a half ring round
// it, the hall's own priest at its head, and the words, one after the other.
//
// Everything put down here is taken away again and everyone told where to stand gets his own AI back; what a save keeps of
// it is listed in the co-save ('RITE') and undone after a load. Main thread only.
#include "state.h"

#include <chrono>
#include <cmath>

namespace grudge::rites {
namespace {

using Clock = std::chrono::steady_clock;

// Skyrim.esm, every one checked against the master (editor ID, model, bounds). The coffins are the halls' own; `lengthwise`:
// the long side runs along the model's Y, not its X; `lift`: how far its origin lies above its underside.
struct Hall {
    const char* town;
    RE::FormID priest;
    const char* coffin;
    bool lengthwise;
    float lift;
};
constexpr Hall kHalls[]{
    { "Whiterun", 0x013BA8, "Skyrim.esm:0E4AE9", true, 0 },    // Andurs, WRCoffin01
    { "Solitude", 0x0132A8, "Skyrim.esm:08618C", false, 0 },   // Styrr, SCoffin01
    { "Riften", 0x013347, "Skyrim.esm:0EC74D", true, 0 },      // Alessandra, RTCoffin01
    { "Windhelm", 0x014124, "Skyrim.esm:0F6A96", false, 15 },  // Helgird, WHcoffin01
    { "Markarth", 0x01338C, "Skyrim.esm:0F6891", true, 0 },    // BrotherVerulus, MarkarthCoffin01container
    { "Falkreath", 0x01364D, "Skyrim.esm:0EB093", false, 0 },  // Runil, CommonCoffin01
};
constexpr RE::FormID kShrineOfArkay = 0x071854;          // ShrineofArkay
constexpr const char* kMarker = "Skyrim.esm:00003B";     // XMarker

constexpr float kPi = 3.1415927f;
constexpr float kRing = 185.0f, kHead = 112.0f;          // how far from the coffin they stand, and the priest
constexpr float kNear = 1000.0f;                         // the player is with them
constexpr double kSettle = 5, kGather = 40, kGiveUp = 300, kStray = 60, kBetween = 15, kAfterFight = 30;

struct Man {
    RE::FormID ref = 0, marker = 0;                      // marker 0: he has his place, or stays where he is
    gb::PersonId who = gb::kNoPerson;                    // none: the priest
    float face = 0;                                      // which way he turns when he stands there
    bool standing = false;
};
struct Spot {
    RE::NiPoint3 at;
    float front = 0;                                     // the way from the priest over the coffin to the mourners
    RE::NiPoint3 head;
    std::vector<RE::NiPoint3> stands;
};
struct Rite {
    gb::RiteView view;
    RE::FormID cell = 0;
    Spot spot;
    std::vector<RE::ObjectRefHandle> markers;
    std::vector<Man> men;                                // the priest among them, if he leads
    std::vector<RE::FormID> asked;                       // mourners who have a place already
    double placed = 0, close = 0, away = 0, next = 0;
    std::vector<gb::RiteStep> steps;
    std::size_t step = 0;
    bool speaking = false;
};

std::optional<Rite> g_rite;
RE::ObjectRefHandle g_coffin;                            // outlives its rites until nobody is looking
RE::FormID g_coffinCell = 0;
std::optional<Spot> g_spot;                              // where it stands: the next of the day is laid there too
std::vector<gb::PersonId> g_done;                        // their rites have been held (in the save)
std::vector<RE::FormID> g_undoThings, g_undoPeople;      // from a save: to be deleted, to be given back to their own AI
double g_now = 0, g_wait = 0;                            // seconds spent in the game itself: no menus, no talk
Clock::time_point g_last = Clock::now();
RE::FormID g_cell = 0;
double g_cellSince = 0;
struct {
    RE::NiPoint3 from;
    int times = 0;
} g_tried;

RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }

RE::Actor* Living(RE::FormID ref) {
    auto* a = ref ? RE::TESForm::LookupByID<RE::Actor>(ref) : nullptr;
    return a && !a->IsDead() && !a->IsDisabled() && !a->IsDeleted() && a->Is3DLoaded() ? a : nullptr;
}

void Remove(RE::ObjectRefHandle& h) {
    if (auto r = h.get(); r && !r->IsDeleted()) {
        r->Disable();
        r->SetDelete(true);
    }
    h = {};
}

RE::TESObjectREFR* Put(const char* form, const RE::NiPoint3& at, float angle) {
    auto* base = alife::BaseOf(form);
    auto placed = base ? Player()->PlaceObjectAtMe(base, false) : RE::NiPointer<RE::TESObjectREFR>{};
    if (!placed) return nullptr;
    placed->SetPosition(at);
    placed->SetAngle({ 0, 0, angle });
    return placed.get();
}

const Hall* HallIn(const std::string& town) {
    const auto it = std::ranges::find_if(kHalls, [&](const Hall& h) { return town == h.town; });
    return it == std::end(kHalls) ? nullptr : it;
}

// ---- who can come -------------------------------------------------------------------------------------------------------

// A quest or a scene has given him something to do.
bool Taken(RE::Actor* a) {
    if (a->GetCurrentScene()) return true;
    auto* aliases = a->extraList.GetByType<RE::ExtraAliasInstanceArray>();
    if (!aliases) return false;
    RE::BSReadLockGuard lock(aliases->lock);
    return std::ranges::any_of(aliases->aliases, [](const auto* d) { return d && d->quest && d->quest->IsRunning() && d->instancedPackages && !d->instancedPackages->empty(); });
}

bool Free(RE::Actor* a) {
    return a->GetParentCell() == Player()->GetParentCell() && !a->IsInCombat() && !a->IsHostileToActor(Player()) && !actions::Busy(a) && !a->GetCurrentScene() && !people::IsFollower(a) &&
           !people::GaveUp(a) && a->AsActorState()->GetSitSleepState() < RE::SIT_SLEEP_STATE::kWantToSleep;
}

RE::Actor* PriestOf(const Hall& hall) {
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return nullptr;
    for (auto& h : lists->highActorHandles) {
        auto a = h.get();
        auto* base = a ? a->GetActorBase() : nullptr;
        if (base && base->GetFormID() == hall.priest && Living(a->GetFormID()) && a->GetParentCell() == Player()->GetParentCell()) return a.get();
    }
    return nullptr;
}

// ---- where the coffin stands -----------------------------------------------------------------------------------------------

struct Room {                                            // the cell, as far as it is in the way
    RE::bhkWorld* world = nullptr;
    RE::CFilter filter;
    RE::TESObjectREFR* shrine = nullptr;
    std::vector<std::pair<RE::NiPoint3, float>> keep;    // keep this far from it
};

std::optional<RE::NiPoint3> Ray(const Room& r, const RE::NiPoint3& from, const RE::NiPoint3& to) {
    RE::bhkPickData pick;
    const float k = RE::bhkWorld::GetWorldScale();
    pick.rayInput.from = from * k;
    pick.rayInput.to = to * k;
    pick.rayInput.filterInfo = r.filter;
    RE::BSReadLockGuard lock(r.world->worldLock);
    r.world->PickObject(pick);
    if (!pick.rayOutput.HasHit()) return std::nullopt;
    return from + (to - from) * pick.rayOutput.hitFraction;
}

RE::NiPoint3 Along(const RE::NiPoint3& p, float heading, float reach, float up = 0) { return { p.x + std::sin(heading) * reach, p.y + std::cos(heading) * reach, p.z + up }; }

std::optional<RE::NiPoint3> Floor(const Room& r, const RE::NiPoint3& p, float down = 160.0f) { return Ray(r, { p.x, p.y, p.z + 70.0f }, { p.x, p.y, p.z - down }); }

// Somebody can stand there and see the coffin: floor at its height, nothing between, and no wall in his back.
std::optional<RE::NiPoint3> Stand(const Room& r, const RE::NiPoint3& mid, float heading, float reach) {
    const auto floor = Floor(r, Along(mid, heading, reach), 70.0f);
    if (!floor || std::abs(floor->z - mid.z) > 28.0f) return std::nullopt;
    for (const float up : { 45.0f, 100.0f })
        if (Ray(r, { mid.x, mid.y, mid.z + up }, Along(mid, heading, reach + 30.0f, up))) return std::nullopt;
    return floor;
}

std::optional<Spot> Try(const Room& r, const RE::NiPoint3& about, float front) {
    const auto mid = Floor(r, about);
    if (!mid || mid->GetDistance(Player()->GetPosition()) < 130.0f) return std::nullopt;
    for (const auto& [p, reach] : r.keep)
        if (std::abs(p.z - mid->z) < 150.0f && std::hypot(p.x - mid->x, p.y - mid->y) < reach) return std::nullopt;
    // The coffin's own place, across the way they look: level, and clear.
    for (int i = 0; i < 12; ++i) {
        const float turn = static_cast<float>(i) * kPi / 6, h = front + turn;
        const float reach = 1.0f / std::hypot(std::sin(turn) / 125.0f, std::cos(turn) / 70.0f);
        const auto floor = Floor(r, Along(*mid, h, reach * 0.85f), 70.0f);
        if (!floor || std::abs(floor->z - mid->z) > 12.0f) return std::nullopt;
        for (const float up : { 18.0f, 50.0f })
            if (Ray(r, { mid->x, mid->y, mid->z + up }, Along(*mid, h, reach, up))) return std::nullopt;
    }
    Spot s{ .at = *mid, .front = front };
    const auto head = Stand(r, *mid, front + kPi, kHead);
    if (!head) return std::nullopt;
    s.head = *head;
    for (const float a : { 0.42f, -0.42f, 0.84f, -0.84f, 1.26f, -1.26f, 1.68f, -1.68f })  // the gap in the middle is the player's
        if (const auto p = Stand(r, *mid, front + a, kRing)) s.stands.push_back(*p);
    return s;
}

std::optional<Spot> FindSpot(const Room& r, std::size_t want) {
    std::optional<Spot> best;
    const auto keep = [&](std::optional<Spot> s) {
        if (s && s->stands.size() >= 2 && (!best || s->stands.size() > best->stands.size())) best = std::move(s);
        return best && best->stands.size() >= std::min<std::size_t>(want, 8);
    };
    if (r.shrine) {
        const auto from = r.shrine->GetPosition();
        for (const float reach : { 215.0f, 270.0f, 340.0f, 430.0f })
            for (int i = 0; i < 16; ++i) {
                const float h = static_cast<float>(i) * kPi / 8;
                const auto at = Along(from, h, reach);
                if (Ray(r, { at.x, at.y, at.z + 75.0f }, Along(from, h, 45.0f, 75.0f))) continue;  // another room
                if (keep(Try(r, at, h))) return best;
            }
        if (best) return best;
    }
    const auto from = Player()->GetPosition();
    for (const float reach : { 260.0f, 340.0f, 430.0f })
        for (const float a : { 0.0f, 0.4f, -0.4f, 0.8f, -0.8f, 1.3f, -1.3f, 2.0f, -2.0f, kPi }) {
            const float h = Player()->GetAngleZ() + a;
            const auto at = Along(from, h, reach);
            if (Ray(r, { from.x, from.y, from.z + 90.0f }, { at.x, at.y, at.z + 90.0f })) continue;
            if (keep(Try(r, at, h + kPi))) return best;
        }
    return best;
}

Room Look(RE::TESObjectCELL* cell) {
    Room r;
    r.world = cell->GetbhkWorld();
    Player()->GetCollisionFilterInfo(r.filter);
    r.filter.filter = (r.filter.filter & ~0x7Fu) | static_cast<std::uint32_t>(RE::COL_LAYER::kLOS);
    const auto me = Player()->GetPosition();
    const auto own = g_coffin.get();
    cell->ForEachReference([&](RE::TESObjectREFR* ref) {
        auto* b = ref && ref != own.get() && !ref->IsDisabled() && !ref->IsDeleted() ? ref->GetBaseObject() : nullptr;
        if (!b) return RE::BSContainer::ForEachResult::kContinue;
        const auto p = ref->GetPosition();
        if (b->GetFormID() == kShrineOfArkay) {
            if (p.GetDistance(me) < 3500.0f && (!r.shrine || p.GetDistance(me) < r.shrine->GetPosition().GetDistance(me))) r.shrine = ref;
        } else if (b->Is(RE::FormType::Door)) {
            r.keep.push_back({ p, 240.0f });
        } else if (b->Is(RE::FormType::Furniture) || b->Is(RE::FormType::Container)) {
            r.keep.push_back({ p, 110.0f });
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return r;
}

// ---- the ceremony ---------------------------------------------------------------------------------------------------------

void GiveBack(const Man& m) {
    if (auto* a = RE::TESForm::LookupByID<RE::Actor>(m.ref)) actions::Done(a, m.standing ? 0 : m.marker);
}

void Held(gb::PersonId dead) {
    if (std::ranges::find(g_done, dead) != g_done.end()) return;
    g_done.push_back(dead);
    if (g_done.size() > 64) g_done.erase(g_done.begin());
}

void CoffinOut() {
    Remove(g_coffin);
    g_coffinCell = 0;
    g_spot.reset();
}

// Over, or broken off: everyone goes his way. The coffin stays until nobody is looking at it (Tick).
void Out(const char* why, double wait) {
    if (!g_rite) return;
    auto& r = *g_rite;
    for (const auto& m : r.men) GiveBack(m);
    for (auto& h : r.markers) Remove(h);
    if (r.speaking && r.step * 2 >= r.steps.size()) Held(r.view.dead);
    spdlog::info("rites: {} for {} ({} of {} said)", why, r.view.name, r.step, r.steps.size());
    g_wait = g_now + wait;
    g_rite.reset();
}

void Ask(Rite& r, RE::Actor* a, gb::PersonId who, const RE::NiPoint3& at) {
    auto* marker = Put(kMarker, at, 0);
    if (!marker) return;
    r.markers.push_back(marker->GetHandle());
    if (!actions::Send(a, marker, false)) return;
    r.men.push_back({ .ref = a->GetFormID(), .marker = marker->GetFormID(), .who = who, .face = std::atan2(r.spot.at.x - at.x, r.spot.at.y - at.y) });
}

void Begin(const Hall& hall, gb::RiteView view, RE::TESObjectCELL* cell) {
    const auto me = Player()->GetPosition();
    if (g_tried.times && (g_tried.times >= 6 || me.GetDistance(g_tried.from) < 400.0f)) return;  // no room here; he may walk on
    const Room room = Look(cell);
    auto* priest = PriestOf(hall);
    if (!room.world || (!room.shrine && !priest)) return;  // the catacombs: nobody is buried from there
    const bool again = g_spot && g_coffin.get() && g_coffinCell == cell->GetFormID();
    const auto spot = again ? g_spot : FindSpot(room, std::max<std::size_t>(4, view.mourners.size()));
    if (!spot) {
        ++g_tried.times;
        g_tried.from = me;
        spdlog::info("rites: no room for a coffin in {} yet (try {})", hall.town, g_tried.times);
        return;
    }
    if (!again) {
        CoffinOut();
        auto* coffin = Put(hall.coffin, { spot->at.x, spot->at.y, spot->at.z + hall.lift }, hall.lengthwise ? spot->front + kPi / 2 : spot->front);
        if (!coffin) return;
        coffin->SetActivationBlocked(true);  // it is a container to the game: nobody goes through it
        g_coffin = coffin->GetHandle();
        g_coffinCell = cell->GetFormID();
        g_spot = spot;
    }
    Rite r;
    r.view = std::move(view);
    r.cell = cell->GetFormID();
    r.spot = *spot;
    r.placed = g_now;
    if (priest && Free(priest) && !Taken(priest)) Ask(r, priest, gb::kNoPerson, spot->head);
    spdlog::info("rites: a coffin for {} in {} at ({:.0f}, {:.0f}, {:.0f}), {} places, {}", r.view.name, hall.town, spot->at.x, spot->at.y, spot->at.z, spot->stands.size(),
                 r.men.empty() ? "no priest" : "the priest leads");
    if (spot->at.GetDistance(me) > 700.0f) ui::Notice("street", std::format("The rites for {} are held at the shrine of Arkay.", r.view.name));
    g_rite = std::move(r);
}

// Who came takes his place; whoever is there turns to the coffin.
void Gather(Rite& r) {
    for (const auto& m : r.view.mourners) {
        auto* a = Living(m.ref);
        if (!a || r.asked.size() >= r.spot.stands.size() || std::ranges::find(r.asked, m.ref) != r.asked.end() || !Free(a) || a->GetPosition().GetDistance(r.spot.at) > 4500.0f) continue;
        Ask(r, a, m.who, r.spot.stands[r.asked.size()]);
        r.asked.push_back(m.ref);
    }
    for (auto& m : r.men) {
        auto* a = m.standing ? nullptr : Living(m.ref);
        auto* at = a ? RE::TESForm::LookupByID<RE::TESObjectREFR>(m.marker) : nullptr;
        if (!at || a->GetPosition().GetDistance(at->GetPosition()) > 150.0f || a->IsMoving()) continue;
        actions::Done(a, m.marker);
        if (!actions::Stay(a)) continue;
        m.standing = true;
        a->SetHeading(m.face);
    }
}

void Speak(Rite& r) {
    const auto& s = r.steps[r.step++];
    r.next = g_now + s.seconds;
    auto* coffin = g_coffin.get().get();
    if (s.all) {
        for (const auto& m : r.men)
            if (auto* a = Living(m.ref)) minds::Says(a, coffin, {}, {}, m.who == gb::kNoPerson ? "pray" : s.gesture);
        return;
    }
    const auto it = std::ranges::find(r.men, s.who, &Man::who);
    auto* a = it == r.men.end() ? nullptr : Living(it->ref);
    if (!a) {
        r.next = g_now;  // he is gone: whoever is next
        return;
    }
    for (const auto& m : r.men)
        if (auto* other = m.ref == it->ref ? nullptr : Living(m.ref)) minds::Looks(other, a, 5);
    minds::Says(a, s.toPlayer ? static_cast<RE::TESObjectREFR*>(Player()) : coffin, a->GetDisplayFullName(), s.line, s.gesture);
}

void Hold(const std::string& town, RE::TESObjectCELL* cell) {
    auto& r = *g_rite;
    if (cell->GetFormID() != r.cell || town.empty() || !g_coffin.get()) return Out("the player left", 0);
    if (Player()->IsInCombat()) return Out("a fight", kAfterFight);
    for (auto& m : r.men)
        if (auto* a = Living(m.ref); a && (a->IsInCombat() || a->IsHostileToActor(Player()))) return Out("a fight", kAfterFight);
    // Someone the game wants elsewhere is let go.
    std::erase_if(r.men, [&](const Man& m) {
        auto* a = Living(m.ref);
        if (a && !a->GetCurrentScene()) return false;
        GiveBack(m);
        return true;
    });

    const float reach = Player()->GetPosition().GetDistance(r.spot.at);
    if (reach > kNear) {
        if (r.away == 0) r.away = g_now;
        if (g_now - r.away > (r.speaking ? kStray : kGiveUp)) {
            Held(r.view.dead);  // they went on without him
            return Out("the player stayed away", kBetween);
        }
    } else {
        r.away = 0;
        if (r.close == 0) r.close = g_now;
    }

    if (!r.speaking) {
        if (const auto now = S().sim->ritesAt(town); true)  // those still coming in through the door
            for (const auto& v : now)
                if (v.dead == r.view.dead) r.view = v;
        Gather(r);
        const bool ready = g_now - r.placed > kSettle * 2 && std::ranges::all_of(r.men, &Man::standing);
        if (r.close == 0 || g_now - r.close < kSettle || reach > kNear || (!ready && g_now - r.placed < kGather)) return;
        std::vector<gb::PersonId> there;
        bool priest = false;
        for (auto& m : r.men) {
            auto* a = Living(m.ref);
            if (!m.standing && a) {  // he found no way to his place: he speaks from where he is, if that is close enough
                actions::Done(a, m.marker);
                m.standing = actions::Stay(a);
                if (a->GetPosition().GetDistance(r.spot.at) > kNear) continue;
            }
            if (m.who == gb::kNoPerson) priest = true;
            else there.push_back(m.who);
        }
        r.steps = S().sim->riteSteps(r.view, there, priest);
        if (r.steps.empty()) {
            Held(r.view.dead);
            return Out("nobody came", kBetween);
        }
        r.speaking = true;
        r.next = g_now + 1;
        spdlog::info("rites: they begin for {}: {} mourners, {}, {} words{}", r.view.name, there.size(), priest ? "the priest" : "no priest", r.steps.size(), r.view.byPlayer ? ", his killer among them" : "");
        return;
    }
    if (g_now < r.next || reach > kNear * 1.3f) return;
    if (r.step >= r.steps.size()) {
        Held(r.view.dead);
        return Out("over", kBetween);
    }
    Speak(r);
}

}  // namespace

void Tick() {
    const auto real = Clock::now();
    const double passed = std::chrono::duration<double>(real - std::exchange(g_last, real)).count();
    if (!S().sim || !S().worldReady || !Player()) return;
    for (const auto id : std::exchange(g_undoThings, {}))
        if (auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(id); r && !r->IsDeleted()) {
            r->Disable();
            r->SetDelete(true);
        }
    for (const auto id : std::exchange(g_undoPeople, {}))
        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(id)) actions::Done(a, 0), actions::Done(a, 0xFFFFFFFF);

    auto* ui = RE::UI::GetSingleton();
    if (!ui || ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) return;  // they wait
    g_now += std::min(passed, 1.0);
    static int pass = 0;
    if (++pass % 2) return;  // once a second

    auto* cell = Player()->GetParentCell();
    if (!cell) return;
    if (cell->GetFormID() != g_cell) {
        g_cell = cell->GetFormID();
        g_cellSince = g_now;
        g_tried = {};
    }
    const std::string town = cell->IsInteriorCell() ? news::HallOf(Player()) : std::string{};
    if (g_rite) return Hold(town, cell);
    if (g_coffin.get() && g_coffinCell != g_cell) CoffinOut();
    if (g_now < g_wait) return;
    if (const Hall* hall = town.empty() ? nullptr : HallIn(town))
        for (auto& v : S().sim->ritesAt(town))
            if (std::ranges::find(g_done, v.dead) == g_done.end()) {
                if (g_now - g_cellSince >= 2 && !Player()->IsInCombat() && cell->GetbhkWorld()) Begin(*hall, std::move(v), cell);
                return;
            }
    if (auto c = g_coffin.get(); c && !alife::InSight(c->GetPosition())) CoffinOut();  // the last of the day, and nobody is looking
}

void Reset() {  // a new game or a load: what we put down is in the save, and listed there
    g_rite.reset();
    g_coffin = {};
    g_coffinCell = g_cell = 0;
    g_spot.reset();
    g_wait = 0;
    g_tried = {};
    g_last = Clock::now();
}

void Save(SKSE::SerializationInterface* s) {
    std::vector<std::uint32_t> things = g_undoThings, people = g_undoPeople;
    if (auto c = g_coffin.get()) things.push_back(c->GetFormID());
    if (g_rite) {
        for (auto& h : g_rite->markers)
            if (auto m = h.get()) things.push_back(m->GetFormID());
        for (const auto& m : g_rite->men) people.push_back(m.ref);
    }
    if ((things.empty() && people.empty() && g_done.empty()) || !s->OpenRecord(kRecord, 1)) return;
    for (const auto* list : { &things, &people, &g_done }) {
        const auto n = static_cast<std::uint32_t>(list->size());
        s->WriteRecordData(&n, sizeof(n));
        for (const std::uint32_t id : *list) s->WriteRecordData(&id, sizeof(id));
    }
}

bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t) {
    if (type != kRecord) return false;
    if (version != 1) return true;
    for (auto* list : { &g_undoThings, &g_undoPeople, &g_done }) {
        std::uint32_t n = 0;
        if (!s->ReadRecordData(&n, sizeof(n))) break;
        for (std::uint32_t i = 0; i < n && i < 256; ++i) {
            std::uint32_t id = 0, now = 0;
            if (!s->ReadRecordData(&id, sizeof(id))) return true;
            if (list == &g_done || (id >> 24) == 0xFF) list->push_back(id);  // made in the game: it keeps its ID across saves
            else if (s->ResolveFormID(id, now)) list->push_back(now);
        }
    }
    return true;
}

void Revert() {
    Reset();
    g_undoThings.clear();
    g_undoPeople.clear();
    g_done.clear();
}

}  // namespace grudge::rites
