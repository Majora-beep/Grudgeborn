// Townsfolk in the game (gb/townsfolk.h, docs/DESIGN.md "Townsfolk"): while the player walks a town's streets, the sim
// says every few seconds who is out and at which spot (Simulation::townsfolkOut). Each comes out of his spot's door as a
// Grudgeborn citizen (data/plugin/townsfolk.json: a vanilla generic person's face, our name, class and packages), dressed
// for his trade, under the hold's law, and mills about there (GB_TownsfolkFaction rank 2: sandbox around his linked
// door). When his next stop comes he walks there (rank 1) and mills about again; when his day is done he walks back to
// the door and goes in (is taken away). Leaving the town or going indoors takes them all away; the sim keeps them.
// They mill about a spot out in the street in front of the door (an XMarker ~6 m out), never in the doorway. Inns are
// the exception: whoever stops at an inn walks to its door and goes in, and while the player is inside the inn those
// whose stop it is are in there too, milling about its hall (sitting, drinking), and leave by its door.
//
// What each is about decides whether he is inside an inn or at its door (TownPresence::inside: at his supper, or asking
// the innkeeper for work). When one of them has called another out (gb/feuds.h) the two meet at a spot in the street and
// fight there if the player is near: fists, and nobody dies of it, or blades. The sim is told who won.
//
// They take none of GB_ActionsQuest's 16 action slots: their packages sit on their own base and their rank picks one.
#include "state.h"

#include "plugin_forms.h"

#include <span>
#include <cctype>
#include <unordered_map>
#include <unordered_set>

namespace grudge::townsfolk {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr auto kEvery = 3s;              // how often the streets are looked at
constexpr float kArrived = 400.0f;       // this close to his stop's door: he mills about there
constexpr float kAtDoor = 220.0f;        // this close to the door he goes in by: he went in
constexpr float kMillOut = 420.0f;       // the spot they mill about: this far from the door, out along its way out (~6 m)
constexpr float kAtInnDoor = 300.0f;     // into his inn: his walk ends within 256 units of the door (GB_TownsfolkWalk)
constexpr float kOutOfSight = 5000.0f;   // going in, this far from the player: gone without walking all the way
constexpr auto kGoInWithin = 90s;        // still not at his door after this: he went in somewhere on the way
constexpr std::int8_t kWalk = 1, kMill = 2;

struct Out {
    RE::ActorHandle actor;
    int spot = -1;
    RE::ObjectRefHandle door;  // where he walks to: his stop's spot in the street, or the door he goes in by
    RE::ObjectRefHandle entrance;  // his stop's door: he goes in by it when his day is done
    bool leaving = false;
    bool goesIn = false;       // his stop is inside the inn there
    bool inside = false;       // in the streets' view: gone into his inn, no actor out here
    Clock::time_point leaveSince{};
};

std::unordered_map<gb::PersonId, Out> g_out;
std::unordered_map<RE::FormID, RE::ObjectRefHandle> g_spots;  // a street door -> the marker its people mill about
std::string g_town;           // the town whose streets are out, or "in:<cell>" inside one of its inns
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

// ---- whose face he has ---------------------------------------------------------------------------------------------
// The people of the player's own load order, so that they look like everyone else in it: any nameless person in the game
// with a face of his own can lend it, wherever he comes from. Nobody with a name does, nor anyone who looks just like one
// of them, and no two of those chosen pass for each other. Each townsperson keeps his (World::townsfolkFace).

RE::TESLevCharacter* FaceList(gb::Race race, bool female) {
    auto* base = BaseFor(race, female);
    return base && base->baseTemplateForm ? base->baseTemplateForm->As<RE::TESLevCharacter>() : nullptr;
}

bool OfTheGame(const RE::TESForm* f) {
    static constexpr std::string_view kOwn[] = { "skyrim.esm", "update.esm", "dawnguard.esm", "hearthfires.esm", "dragonborn.esm" };
    const auto* file = f ? f->GetFile(0) : nullptr;
    if (!file) return true;
    std::string name(file->GetFilename());
    std::ranges::transform(name, name.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return std::ranges::find(kOwn, name) != std::end(kOwn);
}

// How unlike two people look: the shape of the face, its kinds of nose, eyes and mouth, hair, beard and brows, the hair's colour.
float Unlike(const RE::TESNPC* a, const RE::TESNPC* b) {
    float d = 0;
    if (a->faceData && b->faceData) {
        for (int i = 0; i < RE::TESNPC::FaceData::Morphs::kUnk; ++i) d += std::min(2.0f, std::abs(a->faceData->morphs[i] - b->faceData->morphs[i]));
        for (int i = 0; i < RE::TESNPC::FaceData::Parts::kTotal; ++i) d += a->faceData->parts[i] != b->faceData->parts[i] ? 1.0f : 0.0f;
    } else if (a->faceData || b->faceData) {
        d += 3.0f;
    }
    const auto lacks = [](const RE::TESNPC* x, const RE::TESNPC* y) {
        const std::span<RE::BGSHeadPart* const> of(x->headParts, static_cast<std::size_t>(std::max<int>(0, x->numHeadParts)));
        const std::span<RE::BGSHeadPart* const> in(y->headParts, static_cast<std::size_t>(std::max<int>(0, y->numHeadParts)));
        return static_cast<float>(std::ranges::count_if(of, [&](auto* p) { return std::ranges::find(in, p) == in.end(); }));
    };
    d += lacks(a, b) + lacks(b, a);
    const auto hair = [](const RE::TESNPC* n) { return n->headRelatedData ? n->headRelatedData->hairColor : nullptr; };
    return d + (hair(a) != hair(b) ? 0.5f : 0.0f);
}
constexpr float kSameFace = 3.0f;  // nearer than this, two pass for one

bool WarPaint(const RE::TESNPC* n, const RE::TESRace* race, bool female) {
    const auto* face = race->faceRelatedData[female ? 1 : 0];
    if (!n->tintLayers || !face || !face->tintMasks) return false;
    for (const auto* l : *n->tintLayers) {
        if (!l || l->interpolationValue <= 10) continue;
        for (const auto* m : *face->tintMasks)
            if (m && m->texture.index == l->tintIndex && m->texture.skinTone == RE::TESRace::FaceRelatedData::TintAsset::TintLayer::SkinTone::kPaint) return true;
    }
    return false;
}

// The voices a townsperson may have: those Grudgeborn knows, less the watch's and the camps' (they talk of nothing else).
const std::unordered_set<const RE::BGSVoiceType*>& TownVoices() {
    static const auto voices = [] {
        static constexpr std::string_view kNot[] = { "MaleGuard", "MaleNordCommander", "MaleSoldier", "FemaleSoldier", "MaleBandit" };
        std::unordered_set<const RE::BGSVoiceType*> out;
        for (const auto& [name, ref] : voice::Types())
            if (std::ranges::find(kNot, name) == std::end(kNot))
                if (auto* f = LookupFormString(ref)) out.insert(f->As<RE::BGSVoiceType>());
        out.erase(nullptr);
        return out;
    }();
    return voices;
}

using Faces = std::vector<std::string>;  // "Plugin.esp:00ABCD"

const RE::TESForm* RaceOf(RE::TESLevCharacter* list) {
    for (const auto& e : list->entries)
        if (auto* n = e.form ? e.form->As<RE::TESNPC>() : nullptr) return n->GetRace();
    return nullptr;
}

Faces FindFaces(RE::TESLevCharacter* list, bool female) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    const auto* race = RaceOf(list) ? RaceOf(list)->As<RE::TESRace>() : nullptr;
    if (!dh || !race) return {};
    static const auto names = [&] {  // full name -> how many have it; a unique person's counts as his alone
        std::unordered_map<std::string, int> out;
        for (auto* n : dh->GetFormArray<RE::TESNPC>())
            if (n && n->GetFormID() < 0xFF000000 && n->GetFullNameLength()) {
                int& c = out[n->GetFullName()];
                c = n->IsUnique() ? -1 : c < 0 ? c : c + 1;
            }
        return out;
    }();
    std::vector<const RE::TESNPC*> named, plain, fromMods, painted;
    for (const auto* n : dh->GetFormArray<RE::TESNPC>()) {
        if (!n || n->GetFormID() >= 0xFF000000 || n->race != race || (n->GetSex() == RE::SEX::kFemale) != female || n->IsPlayer()) continue;
        if (n->actorData.templateUseFlags.any(RE::ACTOR_BASE_DATA::TEMPLATE_USE_FLAG::kTraits) || !n->headParts || n->numHeadParts <= 0) continue;  // not his own face
        const auto it = n->GetFullNameLength() ? names.find(n->GetFullName()) : names.end();
        if (n->IsUnique() || (it != names.end() && it->second < 3)) {
            named.push_back(n);
            continue;
        }
        if (n->IsPreset() || n->IsGhost() || !TownVoices().contains(n->voiceType)) continue;
        const bool looksOfMods = std::ranges::any_of(std::span(n->headParts, static_cast<std::size_t>(n->numHeadParts)), [](auto* p) { return p && !OfTheGame(p); });
        if (WarPaint(n, race, female)) painted.push_back(n);
        else if (looksOfMods || OfTheGame(n)) plain.push_back(n);  // someone the player's face mods have been at, or could
        else fromMods.push_back(n);  // a mod's own person with the plain game's features: only if there are few others
    }
    std::vector<const RE::TESNPC*> chosen;
    constexpr std::size_t kEnough = 12;
    for (const auto* from : { &plain, &fromMods, &painted }) {
        if (chosen.size() >= kEnough) break;
        for (const auto* n : *from) {
            const auto alike = [&](const RE::TESNPC* o) { return Unlike(n, o) < kSameFace; };
            if (std::ranges::none_of(named, alike) && std::ranges::none_of(chosen, alike)) chosen.push_back(n);
        }
    }
    Faces out;
    for (const auto* n : chosen)
        if (const auto* file = n->GetFile(0))
            out.push_back(std::format("{}:{:06X}", file->GetFilename(), n->GetFormID() & (file->IsLight() ? 0xFFFu : 0xFFFFFFu)));
    spdlog::info("townsfolk: {} faces for {} {} ({} nameless, {} more from mods, {} painted; {} with a name left alone)", out.size(),
                 race->GetFullName(), female ? "women" : "men", plain.size(), fromMods.size(), painted.size(), named.size());
    return out;
}

// His head was made for him (without it the game draws a dark, wrong face).
bool HasHead(const std::string& face) {
    const auto colon = face.rfind(':');
    RE::BSResourceNiBinaryStream head(std::format("meshes\\actors\\character\\facegendata\\facegeom\\{}\\00{}.nif", face.substr(0, colon), face.substr(colon + 1)));
    return head.good();
}

// Whoever is placed next from this race and sex's citizen gets this person's face: every entry of the list its looks are
// drawn from becomes that one. With no face for him, the list as Grudgeborn.esp has it.
RE::TESNPC* SetFace(const gb::TownPresence& tp) {
    auto* list = FaceList(tp.race, tp.female);
    if (!list || list->entries.empty()) return nullptr;
    struct Pool {
        std::vector<RE::TESForm*> own;  // the list's entries as the plugin has them
        Faces faces;
    };
    static std::unordered_map<RE::FormID, Pool> pools;
    auto [it, fresh] = pools.try_emplace(list->GetFormID());
    auto& pool = it->second;
    if (fresh) {
        for (const auto& e : list->entries) pool.own.push_back(e.form);
        pool.faces = FindFaces(list, tp.female);
    }
    RE::TESNPC* donor = nullptr;
    while (!donor && !pool.faces.empty()) {
        const std::string face = S().sim->townsfolkFace(tp.person, pool.faces);
        if (face.empty()) break;
        auto* form = LookupFormString(face);
        donor = form && HasHead(face) ? form->As<RE::TESNPC>() : nullptr;
        if (!donor) std::erase(pool.faces, face);
    }
    std::size_t i = 0;
    for (auto& e : list->entries) {
        e.form = donor ? donor : pool.own[i];
        ++i;
    }
    return donor;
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

// His stop is inside the inn there, not out at its door.
bool GoesIn(const gb::TownPresence& tp, const std::string& town) {
    const auto* def = S().data.townsfolk.town(town);
    if (!tp.inside || !def || tp.spot < 0 || tp.spot >= static_cast<int>(def->spots.size())) return false;
    const auto& tags = def->spots[static_cast<std::size_t>(tp.spot)].tags;
    return std::ranges::find(tags, std::string("inn")) != tags.end();
}

RE::TESBoundObject* XMarker() {
    return look::Up<RE::TESBoundObject>(0x00003B, "Skyrim.esm");  // XMarker (as alife.cpp)
}

// Where the people of a door's stop stand: out in the street in front of it, on the line from the door to where the game
// puts a player walking out of it, kMillOut from the door; never in the doorway. The door itself if it has no way out.
RE::TESObjectREFR* MillAt(RE::TESObjectREFR* door) {
    if (auto it = g_spots.find(door->GetFormID()); it != g_spots.end())
        if (auto m = it->second.get(); m && !m->IsDeleted()) return m.get();
    RE::NiPoint3 out;
    bool known = false;
    if (auto* there = door->extraList.GetByType<RE::ExtraTeleport>(); there && there->teleportData)
        if (auto inside = there->teleportData->linkedDoor.get())
            if (auto* back = inside->extraList.GetByType<RE::ExtraTeleport>(); back && back->teleportData) {
                out = back->teleportData->position;  // where the inside door puts you: just outside this one
                known = true;
            }
    RE::NiPoint3 dir = out - door->GetPosition();
    dir.z = 0;
    const float len = dir.Length();
    auto* base = XMarker();
    if (!known || len < 1.0f || !base) return door;
    dir *= 1.0f / len;
    auto placed = door->PlaceObjectAtMe(base, false);
    auto* m = placed.get();
    if (!m) return door;
    const RE::NiPoint3 from = door->GetPosition();
    m->SetPosition(from.x + dir.x * kMillOut, from.y + dir.y * kMillOut, out.z);  // the way-out point's height: on the ground
    if (auto* kw = LinkKeyword()) m->extraList.SetLinkedRef(door, kw);  // ours: a sweep after a load finds strays by it
    g_spots[door->GetFormID()] = m->GetHandle();
    return m;
}

void ClearSpots() {
    for (auto& [door, h] : g_spots)
        if (auto m = h.get()) {
            removal::Take(m);
        }
    g_spots.clear();
}

void Send(RE::Actor* a, RE::TESObjectREFR* door, std::int8_t rank) {
    if (auto* kw = LinkKeyword()) a->extraList.SetLinkedRef(door, kw);
    SetRank(a, rank);
    a->EvaluatePackage(true, false);
}

float Distance(RE::TESObjectREFR* a, RE::TESObjectREFR* b) { return a && b ? a->GetPosition().GetDistance(b->GetPosition()) : 1e9f; }

bool Usable(RE::Actor* a) { return a && !a->IsDeleted() && !a->IsDisabled() && !a->IsDead(); }

// ---- two who have called each other out -------------------------------------------------------------------------------

struct Fighting {
    std::uint32_t id = 0;
    RE::ActorHandle a, b;
    std::string aName, bName, aLine, bLine;
    bool blades = false, fought = false;
    Clock::time_point since{};
};
std::vector<Fighting> g_fights;

constexpr float kMeet = 1000.0f, kFightSeen = 4500.0f;  // this near each other they start; this near the player it is played
constexpr auto kFightLasts = 75s;
constexpr float kGivesUp = 0.3f;

void SetBrawling(RE::Actor* a, bool on) {
    // The game's own brawls: this faction keeps the guard and passers-by out of it.
    auto* dh = RE::TESDataHandler::GetSingleton();
    auto* f = dh ? dh->LookupForm<RE::TESFaction>(0x04CFA6, "Skyrim.esm") : nullptr;  // DGIntimidateFaction
    if (!a || !f) return;
    if (auto* changes = a->extraList.GetByType<RE::ExtraFactionChanges>())
        for (auto& fr : changes->factionChanges)
            if (fr.faction == f) {
                fr.rank = on ? 0 : -1;
                return;
            }
    if (on) a->AddToFaction(f, 0);
}

void Calm(RE::Actor* a) {
    if (!a) return;
    a->GetActorRuntimeData().boolFlags.reset(RE::Actor::BOOL_FLAGS::kEssential);
    SetBrawling(a, false);
}

void PutAway(RE::Actor* a) {  // fists
    auto* em = RE::ActorEquipManager::GetSingleton();
    for (const bool left : { false, true })
        if (auto* f = a->GetEquippedObject(left); em && f && f->IsBoundObject()) em->UnequipObject(a, static_cast<RE::TESBoundObject*>(f));
}

float HealthOf(RE::Actor* a) {
    auto* av = a->AsActorValueOwner();
    const float full = av->GetPermanentActorValue(RE::ActorValue::kHealth);
    return full > 0 ? av->GetActorValue(RE::ActorValue::kHealth) / full : 0.0f;
}

bool InFight(RE::Actor* a) {
    return std::ranges::any_of(g_fights, [&](const Fighting& f) { return f.a.get().get() == a || f.b.get().get() == a; });
}

void SayIt(RE::Actor* a, const std::string& who, const std::string& line) {
    if (!a || line.empty()) return;
    if (!voice::Say(a, line) || voice::ShowText(true)) ui::Remark(who, line);
}

void StartFights(const std::string& town, RE::PlayerCharacter* player) {
    for (auto& f : S().sim->townFights(town)) {
        auto* a = RE::TESForm::LookupByID<RE::Actor>(f.a);
        auto* b = RE::TESForm::LookupByID<RE::Actor>(f.b);
        if (!Usable(a) || !Usable(b) || !a->Is3DLoaded() || !b->Is3DLoaded() || a->IsInCombat() || b->IsInCombat() || actions::Busy(a) || actions::Busy(b)) continue;
        if (Distance(a, b) > kMeet || Distance(a, player) > kFightSeen) continue;
        S().sim->townFightBegan(f.id);
        spdlog::info("townsfolk: {} and {} fight ({})", f.aName, f.bName, f.blades ? "blades" : "fists");
        for (auto* x : { a, b }) {
            SetBrawling(x, true);
            if (!f.blades) {
                x->GetActorRuntimeData().boolFlags.set(RE::Actor::BOOL_FLAGS::kEssential);  // nobody dies of it
                PutAway(x);
            }
        }
        SayIt(a, f.aName, f.aLine);
        g_fights.push_back({ f.id, a->GetHandle(), b->GetHandle(), f.aName, f.bName, f.aLine, f.bLine, f.blades, false, Clock::now() });
    }
}

// Every pass: until one of them has had enough, or it has gone on too long, or the player took a hand in it.
void WatchFights() {
    std::erase_if(g_fights, [](Fighting& f) {
        auto a = f.a.get(), b = f.b.get();
        const auto end = [&](RE::Actor* winner, bool killed) {
            for (auto* x : { a.get(), b.get() })
                if (x) {
                    if (!x->IsDead()) x->StopCombat();
                    Calm(x);
                    x->EvaluatePackage(true, false);
                }
            S().sim->townFightEnded(f.id, winner ? winner->GetFormID() : 0, killed);
            spdlog::info("townsfolk: the fight is over, {} won", winner == a.get() && winner ? f.aName : winner ? f.bName : std::string("nobody"));
            return true;
        };
        if (!a || !b || a->IsDeleted() || b->IsDeleted() || !a->Is3DLoaded() || !b->Is3DLoaded()) return end(nullptr, false);
        const auto took = Clock::now() - f.since;
        if (took < 3s) return false;  // the words come first
        if (!f.fought) {
            SayIt(b.get(), f.bName, f.bLine);
            f.fought = true;
        }
        if (a->IsDead() || b->IsDead()) {
            auto* dead = a->IsDead() ? a.get() : b.get();
            auto* other = a->IsDead() ? b.get() : a.get();
            const auto killer = dead->GetActorRuntimeData().myKiller.get();
            return end(killer.get() == other && !other->IsDead() ? other : nullptr, true);
        }
        const float ha = HealthOf(a.get()), hb = HealthOf(b.get());
        if (std::min(ha, hb) < kGivesUp || a->AsActorState()->IsBleedingOut() || b->AsActorState()->IsBleedingOut()) return end(ha < hb ? b.get() : a.get(), false);
        if (took > kFightLasts) return end(std::abs(ha - hb) < 0.05f ? nullptr : ha < hb ? b.get() : a.get(), false);
        if (!a->IsInCombat()) a->StartCombat(b.get());  // (it may take a pass or two to stick)
        if (!b->IsInCombat()) b->StartCombat(a.get());
        return false;
    });
}

// Gone in: taken away, and the sim told (it says whether he is still only one of the townsfolk; if he has become
// someone's, a follower or an outfit's man, he is left where he is).
bool TakeAway(gb::PersonId person, Out& o) {
    auto a = o.actor.get();
    const bool keep = !S().sim->townsfolkGone(person) || (a && a->IsPlayerTeammate());
    if (a && !keep && !a->IsDead()) {
        removal::Take(a);
    }
    return !keep;
}

void AllIn() {
    int n = 0;
    for (auto& [person, o] : g_out) n += TakeAway(person, o) && !o.inside;
    if (n) spdlog::info("townsfolk: {} went in, the player left their street", n);
    g_out.clear();
    ClearSpots();
}

// His actor at `at`: the one the save kept, else a new citizen dressed and under the law. Null if none can be made.
RE::Actor* Spawn(const gb::TownPresence& tp, RE::TESObjectREFR* at) {
    RE::Actor* actor = nullptr;
    if (tp.gameRef)  // the save kept him: take him up again
        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(tp.gameRef); Usable(a) && a->IsInFaction(Faction())) actor = a;
    if (actor) Calm(actor);  // a save made in the middle of a fight
    if (actor && actor->GetParentCell() != at->GetParentCell()) actor->MoveTo(at);
    if (!actor) {
        auto* base = BaseFor(tp.race, tp.female);
        if (!base) {
            if (!g_warnedBase) spdlog::warn("townsfolk: no citizen for race {} ({}): is Grudgeborn.esp current?", gb::toString(tp.race), tp.female ? "F" : "M");
            g_warnedBase = true;
            return nullptr;
        }
        const auto* donor = SetFace(tp);
        auto placed = at->PlaceObjectAtMe(base, false);
        actor = placed ? placed->As<RE::Actor>() : nullptr;
        if (!actor) return nullptr;
        othernames::Give(actor, tp.name);
        if (!tp.outfit.empty()) {
            if (auto* outfit = RE::TESForm::LookupByEditorID<RE::BGSOutfit>(tp.outfit)) gear::Wear(actor, outfit);
            else spdlog::warn("townsfolk: outfit {} not found", tp.outfit);
        }
        if (auto* crime = CrimeFaction(tp.hold)) {  // the hold's law: guards answer for him, and killing him is murder
            actor->AddToFaction(crime, 0);
            if (auto* fc = actor->extraList.GetByType<RE::ExtraFactionChanges>()) fc->crimeFaction = crime;
        }
        S().sim->townsfolkPlaced(tp.person, actor->GetFormID());
        auto* made = actor->GetActorBase();
        const auto* face = made ? made->GetRootFaceNPC() : nullptr;
        spdlog::info("townsfolk: {} out at {} as {:08X}, face {:08X}{}", tp.name, tp.door, actor->GetFormID(), face ? face->GetFormID() : 0,
                     donor && face != donor ? std::format(" (meant {:08X})", donor->GetFormID()) : "");
    }
    return actor;
}

void Place(const gb::TownPresence& tp, RE::PlayerCharacter* player) {
    if (GoesIn(tp, g_town)) {  // already at his inn: inside it, not out here
        Out o;
        o.spot = tp.spot;
        o.inside = o.goesIn = true;
        g_out[tp.person] = o;
        return;
    }
    auto* door = LookupFormString(tp.door);
    auto* doorRef = door ? door->As<RE::TESObjectREFR>() : nullptr;
    if (!doorRef || !doorRef->Is3DLoaded()) return;  // that part of town isn't loaded: he comes out once it is
    RE::Actor* actor = Spawn(tp, doorRef);
    if (!actor) return;
    auto* spot = MillAt(doorRef);
    Out o;
    o.actor = actor->GetHandle();
    o.spot = tp.spot;
    o.door = spot->GetHandle();
    o.entrance = doorRef->GetHandle();
    o.goesIn = false;
    Send(actor, spot, Distance(actor, spot) < kArrived ? kMill : kWalk);
    g_out[tp.person] = o;
    (void)player;
}

// Out and wanted: on to his next stop when it changes, milling about once he is there; into his inn at its door.
void Keep(gb::PersonId person, Out& o, const gb::TownPresence& tp) {
    if (o.inside) {
        if (o.spot == tp.spot && tp.inside) return;
        // His next stop: out of the inn's door and on his way.
        const auto* def = S().data.townsfolk.town(g_town);
        auto* inn = def && o.spot >= 0 && o.spot < static_cast<int>(def->spots.size()) ? LookupFormString(def->spots[static_cast<std::size_t>(o.spot)].door) : nullptr;
        auto* innRef = inn ? inn->As<RE::TESObjectREFR>() : nullptr;
        auto* door = LookupFormString(tp.door);
        auto* doorRef = door ? door->As<RE::TESObjectREFR>() : nullptr;
        if (!innRef || !innRef->Is3DLoaded() || !doorRef) {  // that inn's street isn't loaded: he is just elsewhere now
            g_out.erase(person);  // (Tick's loop holds no iterator into g_out here)
            return;
        }
        RE::Actor* a = Spawn(tp, innRef);
        if (!a) return;
        auto* to = GoesIn(tp, g_town) ? doorRef : MillAt(doorRef);
        o.actor = a->GetHandle();
        o.inside = false;
        o.goesIn = tp.inside;
        o.leaving = false;
        o.spot = tp.spot;
        o.door = to->GetHandle();
        o.entrance = doorRef->GetHandle();
        Send(a, to, kWalk);
        return;
    }
    auto a = o.actor.get();
    if (!a || a->IsInCombat() || actions::Busy(a.get())) return;  // talking with someone (minds.cpp): he goes on after
    if (o.spot != tp.spot || o.goesIn != tp.inside || o.leaving) {
        auto* door = LookupFormString(tp.door);
        auto* doorRef = door ? door->As<RE::TESObjectREFR>() : nullptr;
        if (!doorRef) return;
        auto* to = GoesIn(tp, g_town) || !doorRef->Is3DLoaded() ? doorRef : MillAt(doorRef);
        o.spot = tp.spot;
        o.goesIn = tp.inside;
        o.door = to->GetHandle();
        o.entrance = doorRef->GetHandle();
        o.leaving = false;
        Send(a.get(), to, kWalk);
        return;
    }
    auto door = o.door.get();
    if (!door || a->GetFactionRank(Faction(), false) != kWalk) return;
    const float d = Distance(a.get(), door.get());
    if (GoesIn(tp, g_town)) {  // his inn: through its door
        if (d < kAtInnDoor && TakeAway(person, o)) {
            o.actor = {};
            o.inside = true;
        }
        return;
    }
    if (d < kArrived) Send(a.get(), door.get(), kMill);
}

// His day is done (or the town is full): back in by the door of his stop.
bool GoIn(gb::PersonId person, Out& o, RE::PlayerCharacter* player, Clock::time_point now) {
    if (o.inside) {  // already indoors: his day ends in there
        TakeAway(person, o);
        return true;
    }
    auto a = o.actor.get();
    auto door = o.entrance.get() ? o.entrance.get() : o.door.get();
    if (!o.leaving && a && actions::Busy(a.get())) return false;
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
        if (!a || a.get() == player || a->IsDead() || removal::Going(a.get()) || a->IsPlayerTeammate() || !a->IsInFaction(f) || ours.contains(a->GetFormID()) || standins::Is(a->GetFormID())) continue;
        if (!S().sim->townsfolkGoneRef(a->GetFormID())) continue;  // someone's now (an outfit took him): he stays
        removal::Take(a);
        ++n;
    }
    if (n) spdlog::info("townsfolk: {} left over from the save went in", n);
    // The street spots the save kept (markers placed by us, linked to their door by GB_LinkTarget) that nobody uses now.
    std::unordered_set<RE::FormID> spots;
    for (auto& [door, h] : g_spots)
        if (auto m = h.get()) spots.insert(m->GetFormID());
    auto* base = XMarker();
    auto* kw = LinkKeyword();
    std::vector<RE::ObjectRefHandle> stray;  // taken away after the search, which holds the cells
    if (auto* tes = RE::TES::GetSingleton(); tes && base && kw)
        tes->ForEachReferenceInRange(player, 12000.0f, [&](RE::TESObjectREFR* r) {
            if (r && r->GetFormID() >= 0xFF000000 && r->GetBaseObject() == base && !removal::Going(r) && !spots.contains(r->GetFormID()) && !r->IsDeleted() &&
                r->GetLinkedRef(kw))
                stray.push_back(r->GetHandle());
            return RE::BSContainer::ForEachResult::kContinue;
        });
    for (auto& h : stray) removal::Take(h.get());
    if (!stray.empty()) spdlog::info("townsfolk: {} street spot(s) left over from the save taken away", stray.size());
}

// ---- inside an inn ----

struct Inn {
    const gb::TownDef* town = nullptr;
    int spot = -1;
    RE::TESObjectREFR* door = nullptr;  // the inn's own side of its street door: they come in and leave by it
};

// The inn the player is in: a load door in his cell that leads to one of the towns' inn doors.
Inn InnOf(RE::TESObjectCELL* cell) {
    static std::unordered_map<RE::FormID, std::pair<const gb::TownDef*, int>> streetDoors;  // an inn's street door -> its spot
    static bool built = false;
    if (!built) {
        built = true;
        for (const auto& t : S().data.townsfolk.towns)
            for (std::size_t i = 0; i < t.spots.size(); ++i)
                if (std::ranges::find(t.spots[i].tags, std::string("inn")) != t.spots[i].tags.end())
                    if (auto* f = LookupFormString(t.spots[i].door)) streetDoors[f->GetFormID()] = { &t, static_cast<int>(i) };
    }
    Inn inn;
    if (!cell) return inn;
    cell->ForEachReference([&](RE::TESObjectREFR* r) {
        auto* b = r ? r->GetBaseObject() : nullptr;
        if (!b || !b->Is(RE::FormType::Door)) return RE::BSContainer::ForEachResult::kContinue;
        auto linked = r->extraList.GetTeleportLinkedDoor().get();
        auto it = linked ? streetDoors.find(linked->GetFormID()) : streetDoors.end();
        if (it == streetDoors.end()) return RE::BSContainer::ForEachResult::kContinue;
        inn = { it->second.first, it->second.second, r };
        return RE::BSContainer::ForEachResult::kStop;
    });
    return inn;
}

// Somewhere to be when the player walks in on them: a seat or a bench of the hall, else the door.
RE::TESObjectREFR* SeatFor(gb::PersonId person, const Inn& inn) {
    std::vector<RE::TESObjectREFR*> seats;
    inn.door->GetParentCell()->ForEachReference([&](RE::TESObjectREFR* r) {
        auto* b = r ? r->GetBaseObject() : nullptr;
        const auto* seat = b ? b->As<RE::TESFurniture>() : nullptr;
        if (seat && !seat->furnFlags.any(RE::TESFurniture::ActiveMarker::kCanSleep) && !r->IsDisabled() && Distance(r, inn.door) < 1600.0f)
            seats.push_back(r);  // a bench, a chair, a stool, a bar counter: not a rented bed
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return seats.empty() ? inn.door : seats[(person * 2654435761u >> 8) % seats.size()];
}

void TickInside(const Inn& inn, RE::PlayerCharacter* player, Clock::time_point now) {
    const std::string key = std::format("in:{:08X}", inn.door->GetParentCell()->GetFormID());
    const bool walkedIn = key != g_town;
    if (walkedIn) {
        AllIn();
        g_town = key;
    }
    const auto out = S().sim->townsfolkOut(inn.town->town);
    std::unordered_set<gb::PersonId> wanted;
    for (const auto& tp : out) {
        if (tp.spot != inn.spot || !GoesIn(tp, inn.town->town)) continue;
        wanted.insert(tp.person);
        if (g_out.contains(tp.person)) continue;
        RE::TESObjectREFR* at = walkedIn ? SeatFor(tp.person, inn) : inn.door;  // here already, or just come in
        RE::Actor* a = Spawn(tp, at);
        if (!a) continue;
        Out o;
        o.actor = a->GetHandle();
        o.spot = tp.spot;
        o.goesIn = true;
        o.door = inn.door->GetHandle();
        o.entrance = o.door;
        Send(a, inn.door, kMill);
        g_out[tp.person] = o;
    }
    for (auto it = g_out.begin(); it != g_out.end();) {
        auto a = it->second.actor.get();
        if (!a || a->IsDeleted() || a->IsDead() || a->IsPlayerTeammate()) {
            it = g_out.erase(it);
            continue;
        }
        if (!wanted.contains(it->first) && GoIn(it->first, it->second, player, now)) it = g_out.erase(it);  // out by the inn's door
        else ++it;
    }
}

}  // namespace

void Tick() {
    auto& s = S();
    const auto now = Clock::now();
    if (!s.sim) return;
    WatchFights();
    if (now < g_next) return;
    g_next = now + kEvery;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !Faction()) return;
    auto* cell = player->GetParentCell();
    if (cell && cell->IsInteriorCell()) {
        if (const Inn inn = InnOf(cell); inn.town && s.data.townsfolk.town(inn.town->town)) {
            TickInside(inn, player, now);
            if (g_sweep) {
                Sweep(player);
                g_sweep = false;
            }
            return;
        }
    }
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
        if (auto it = g_out.find(tp.person); it != g_out.end()) Keep(tp.person, it->second, tp);
        else Place(tp, player);
    }
    for (auto it = g_out.begin(); it != g_out.end();) {
        auto a = it->second.actor.get();
        if (!it->second.inside && (!a || a->IsDeleted() || a->IsDead() || a->IsPlayerTeammate())) {  // dead (the death sink told the sim), or someone's now
            it = g_out.erase(it);
            continue;
        }
        if (!wanted.contains(it->first) && !(a && InFight(a.get())) && GoIn(it->first, it->second, player, now)) it = g_out.erase(it);
        else ++it;
    }
    StartFights(town, player);
    if (g_sweep) {
        Sweep(player);
        g_sweep = false;
    }
}

void Leave(RE::Actor* a) {
    if (auto* f = Faction(); a && f) a->RemoveFromFaction(f);
}

RE::TESNPC* Citizen(gb::Race race, bool female) {
    auto* base = BaseFor(race, female);
    return base ? base : BaseFor(race, !female);  // no Khajiit or Argonian women of that kind
}

RE::Actor* Settle(const gb::TownPresence& who, RE::TESObjectREFR* at) {
    auto* a = at && Faction() ? Spawn(who, at) : nullptr;
    if (a) Send(a, at, kMill);
    return a;
}

void Brawls(RE::Actor* a, bool on) { SetBrawling(a, on); }
void Unarm(RE::Actor* a) { PutAway(a); }
void Fists(RE::Actor* a, bool on) {
    if (!a) return;
    if (!on) return Calm(a);
    SetBrawling(a, true);
    a->GetActorRuntimeData().boolFlags.set(RE::Actor::BOOL_FLAGS::kEssential);
    PutAway(a);
}

// Someone else had him do something (a word with a passer-by: actions.cpp): on with his own day. Both ways of sending a
// man about link him to where he goes by the same keyword, so his has to be set again.
void Resume(RE::Actor* a) {
    if (!a || g_out.empty() || !Usable(a)) return;
    for (auto& [person, o] : g_out) {
        if (o.inside || o.actor.get().get() != a) continue;
        auto to = o.leaving && o.entrance.get() ? o.entrance.get() : o.door.get();
        if (to) Send(a, to.get(), !o.leaving && Distance(a, to.get()) < kArrived ? kMill : kWalk);
        return;
    }
}

void Reset() {
    g_fights.clear();
    g_out.clear();  // the handles of the old game are gone with it
    g_spots.clear();
    g_town.clear();
    g_next = {};
    g_sweep = true;
}

}  // namespace grudge::townsfolk
