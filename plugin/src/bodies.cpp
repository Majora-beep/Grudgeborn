// One body for life (user, 2026-12-16: "i dont like the separate copy idea at all"; everyone the player has met).
//
// A named person of the sim gets one game actor, made the first time he is needed and kept for good (a persistent
// reference: the game never cleans it up). When he is done here (a journey given up, a scene over, the player gone)
// he is hidden once out of sight, never deleted, and the next time the sim sends him it is that same body that comes:
// shown again at the far place he starts from, or, if the player can already see him, left right where he is. Mods
// that remember an actor (scars, AI memory) keep remembering him.
//
// What his life adds to his stats (strength from his fights, injuries, traits) is added on the body's own values: a
// kept body is put back to the values it was made with before each visit, so nothing piles up.
//
// Unnamed men (no person) and the dead laid out for a scene are made as before: temporary, the game's to clean up.
#include "state.h"

#include <array>
#include <unordered_map>

namespace grudge::bodies {
namespace {

constexpr std::uint32_t kRecordVersion = 2;  // 2: kStats grew (skills, magicka, stamina); 1 still loads
constexpr float kSeenUnits = 8000.0f;   // a loaded body this near the player may be in view: never moved
constexpr float kLeaveUnits = 5000.0f;  // released: hidden once this far (or unloaded)
constexpr float kIdleHours = 24.0f;     // never released (a fight he walked away from): hidden after a game day unloaded

// The stats the spawners add to (people.cpp might, injuries and growth, traits.cpp). The first kStatsV1 are the ones
// record version 1 saved; the rest (the other skills, magicka, stamina: what a person's levels add, world_levels.cpp)
// came with version 2 and are read from the actor when an older record is loaded.
constexpr std::array kStats = { RE::ActorValue::kHealth, RE::ActorValue::kOneHanded, RE::ActorValue::kTwoHanded, RE::ActorValue::kArchery,
    RE::ActorValue::kBlock, RE::ActorValue::kSpeedMult, RE::ActorValue::kResistFire, RE::ActorValue::kResistMagic, RE::ActorValue::kPoisonResist,
    RE::ActorValue::kAttackDamageMult, RE::ActorValue::kConfidence, RE::ActorValue::kAggression,
    RE::ActorValue::kSmithing, RE::ActorValue::kHeavyArmor, RE::ActorValue::kLightArmor, RE::ActorValue::kPickpocket,
    RE::ActorValue::kLockpicking, RE::ActorValue::kSneak, RE::ActorValue::kAlchemy, RE::ActorValue::kSpeech,
    RE::ActorValue::kAlteration, RE::ActorValue::kConjuration, RE::ActorValue::kDestruction, RE::ActorValue::kIllusion,
    RE::ActorValue::kRestoration, RE::ActorValue::kEnchanting, RE::ActorValue::kMagicka, RE::ActorValue::kStamina };
constexpr std::size_t kStatsV1 = 12;

struct Body {
    gb::PersonId person = gb::kNoPerson;
    std::array<float, kStats.size()> made{};  // his stats as the body was made
    bool leaving = false;                     // released: hide him once out of sight
    bool own = true;                          // made here; false: the game's own NPC he is (stats only, never hidden)
    float takenAt = 0;                        // game hours he was last sent somewhere (Take)
};
std::unordered_map<RE::FormID, Body> g_bodies;  // main thread only

RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }

float GameHours() {
    auto* cal = RE::Calendar::GetSingleton();
    return cal ? cal->GetHoursPassed() : 0.0f;
}

bool Usable(RE::Actor* a) { return a && !a->IsDead() && !a->IsMarkedForDeletion() && !a->IsDeleted(); }

bool InView(RE::Actor* a) {
    auto* pc = Player();
    return pc && !a->IsDisabled() && a->Is3DLoaded() && a->GetPosition().GetDistance(pc->GetPosition()) < kSeenUnits;
}

void Remember(RE::Actor* a, gb::PersonId person) {
    Body b;
    b.person = person;
    b.own = a->GetFormID() >= 0xFF000000;
    b.takenAt = GameHours();
    if (auto* av = a->AsActorValueOwner())
        for (std::size_t i = 0; i < kStats.size(); ++i) b.made[i] = av->GetBaseActorValue(kStats[i]);
    g_bodies[a->GetFormID()] = b;
}

void PutBack(RE::Actor* a, const Body& b) {
    if (auto* av = a->AsActorValueOwner())
        for (std::size_t i = 0; i < kStats.size(); ++i) av->SetActorValue(kStats[i], b.made[i]);
}

// His own body, if he still has one: the sim's ref for him, else one kept for him here.
RE::Actor* Existing(const gb::SpawnRequest& req) {
    std::uint32_t ref = req.existingRef;
    if (!ref && S().sim) ref = S().sim->gameRefOf(req.person);
    if (auto* a = ref ? RE::TESForm::LookupByID<RE::Actor>(ref) : nullptr; Usable(a)) return a;
    for (const auto& [id, b] : g_bodies)
        if (b.person == req.person)
            if (auto* a = RE::TESForm::LookupByID<RE::Actor>(id); Usable(a)) return a;
    return nullptr;
}

void Delete(RE::Actor* a) {
    a->Disable();
    a->SetDelete(true);
}

}  // namespace

Taken Take(const gb::SpawnRequest& req, RE::TESBoundObject* base, RE::TESObjectREFR* at) {
    Taken t;
    const bool named = req.person != gb::kNoPerson && !req.corpse;
    if (named) {
        if (auto* a = Existing(req)) {
            t.actor = a;
            t.fresh = false;
            t.inView = InView(a);
            if (a->IsDisabled()) a->Enable(false);
            if (!t.inView && at) a->MoveTo(at);  // out of view: to where he sets out from (the caller places him there)
            if (auto it = g_bodies.find(a->GetFormID()); it != g_bodies.end()) {
                it->second.leaving = false;
                it->second.takenAt = GameHours();
                it->second.person = req.person;
                PutBack(a, it->second);  // what his life adds goes on the body as made, not on top of last time
            } else {
                Remember(a, req.person);  // first time we dress him (the game's own NPC, or a body from before this)
            }
            spdlog::info("bodies: {} comes in his own body {:08X}{}", req.displayName, a->GetFormID(), t.inView ? " (in view: left where he is)" : "");
            scars::Dress(a, req.injuries);  // his scars stay with this body; new injuries go on it
            return t;
        }
    }
    if (!base || !at) return t;
    auto placed = at->PlaceObjectAtMe(base, named);  // a named man's body is kept for good
    t.actor = placed ? placed->As<RE::Actor>() : nullptr;
    if (t.actor && named) {
        Remember(t.actor, req.person);
        spdlog::info("bodies: {} gets his body for life {:08X}", req.displayName, t.actor->GetFormID());
        scars::Dress(t.actor, req.injuries);
    }
    return t;
}

Taken Take(gb::PersonId person, std::uint32_t knownRef, const std::string& name, RE::TESBoundObject* base, RE::TESObjectREFR* at) {
    gb::SpawnRequest req;
    req.person = person;
    req.existingRef = knownRef;
    req.displayName = name;
    return Take(req, base, at);
}

bool Release(RE::Actor* a) {
    if (!a) return false;
    auto it = g_bodies.find(a->GetFormID());
    if (it == g_bodies.end()) return false;
    if (!it->second.own) return true;  // the game's own NPC: left to the game
    it->second.leaving = true;
    return true;
}

void Dismiss(RE::Actor* a) {
    if (!a || Release(a)) return;
    if (a->GetFormID() < 0xFF000000) return;  // the game's own people (a plugin's NPC): never ours to delete
    Delete(a);
}

bool Made(RE::Actor* a, RE::ActorValue av, float& value) {
    const auto it = a ? g_bodies.find(a->GetFormID()) : g_bodies.end();
    if (it == g_bodies.end()) return false;
    for (std::size_t i = 0; i < kStats.size(); ++i)
        if (kStats[i] == av) {
            value = it->second.made[i];
            return true;
        }
    return false;
}

bool Kept(RE::Actor* a) {
    const auto it = a ? g_bodies.find(a->GetFormID()) : g_bodies.end();
    return it != g_bodies.end() && it->second.own;
}

void Tick() {
    auto* pc = Player();
    if (!pc) return;
    for (auto it = g_bodies.begin(); it != g_bodies.end();) {
        auto* a = RE::TESForm::LookupByID<RE::Actor>(it->first);
        if (!a || a->IsDeleted() || a->IsMarkedForDeletion() || (!it->second.own && a->IsDead())) {
            it = g_bodies.erase(it);
            continue;
        }
        if (!it->second.own || a->IsPlayerTeammate() || people::IsFollower(a)) {  // the game's own NPC, or the player's man now
            ++it;
            continue;
        }
        const bool loaded = a->Is3DLoaded();
        // Dead, or no longer his (he died off-screen, or came back in another body that is about): gone once no one
        // can see it. A body of the fallen stays where he fell while the player is near, like any corpse.
        bool gone = false;
        if (S().worldReady && S().sim) {
            const auto other = S().sim->gameRefOf(it->second.person);
            gone = !S().sim->personAlive(it->second.person) ||
                   (other && other != it->first && Usable(RE::TESForm::LookupByID<RE::Actor>(other)));
        }
        if (a->IsDead() || gone) {
            if (!loaded || a->GetPosition().GetDistance(pc->GetPosition()) > kLeaveUnits) {
                spdlog::info("bodies: {:08X} {} - removed", it->first, a->IsDead() ? "dead" : "no longer anyone's");
                Delete(a);
                it = g_bodies.erase(it);
                continue;
            }
            ++it;
            continue;
        }
        // Done here (released), or never released and left a game day unloaded (a fight he walked away from, a camp
        // the player left): hidden until the sim sends him again. A man on the road far away is unloaded on purpose
        // (travel.cpp starts him out of sight): he is in use, never hidden for that alone.
        const bool distant = !loaded || a->GetPosition().GetDistance(pc->GetPosition()) > kLeaveUnits;
        const bool idle = !loaded && GameHours() - it->second.takenAt > kIdleHours;
        if (!a->IsDisabled() && ((it->second.leaving && distant) || idle)) {
            a->StopCombat();
            a->Disable();
            it->second.leaving = false;
            spdlog::info("bodies: {:08X} away until he is needed again", it->first);
        }
        ++it;
    }
}

void Save(SKSE::SerializationInterface* s) {
    if (!s->OpenRecord(kRecord, kRecordVersion)) return;
    const auto n = static_cast<std::uint32_t>(g_bodies.size());
    s->WriteRecordData(&n, sizeof(n));
    for (const auto& [id, b] : g_bodies) {
        s->WriteRecordData(&id, sizeof(id));
        s->WriteRecordData(&b.person, sizeof(b.person));
        s->WriteRecordData(b.made.data(), static_cast<std::uint32_t>(sizeof(float) * b.made.size()));
        const std::uint8_t flags = (b.leaving ? 1 : 0) | (b.own ? 2 : 0);
        s->WriteRecordData(&flags, sizeof(flags));
        s->WriteRecordData(&b.takenAt, sizeof(b.takenAt));
    }
}

bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t) {
    if (type != kRecord) return false;
    g_bodies.clear();
    if (version != kRecordVersion && version != 1) return true;
    const std::size_t stored = version == 1 ? kStatsV1 : kStats.size();
    std::uint32_t n = 0;
    if (!s->ReadRecordData(&n, sizeof(n))) return true;
    for (std::uint32_t i = 0; i < n; ++i) {
        RE::FormID id = 0, now = 0;
        Body b;
        std::uint8_t leaving = 0;
        if (!s->ReadRecordData(&id, sizeof(id)) || !s->ReadRecordData(&b.person, sizeof(b.person)) ||
            !s->ReadRecordData(b.made.data(), static_cast<std::uint32_t>(sizeof(float) * stored)) || !s->ReadRecordData(&leaving, sizeof(leaving)) ||
            !s->ReadRecordData(&b.takenAt, sizeof(b.takenAt)))
            break;
        b.leaving = (leaving & 1) != 0;
        b.own = (leaving & 2) != 0;
        if (!s->ResolveFormID(id, now)) continue;
        if (stored < kStats.size())  // an older record: the stats it did not keep, as the body is now (nothing of ours on them yet)
            if (auto* a = RE::TESForm::LookupByID<RE::Actor>(now); a && a->AsActorValueOwner())
                for (std::size_t k = stored; k < kStats.size(); ++k) b.made[k] = a->AsActorValueOwner()->GetBaseActorValue(kStats[k]);
        g_bodies[now] = b;
    }
    spdlog::info("bodies: {} kept bodies", g_bodies.size());
    return true;
}

void Revert() { g_bodies.clear(); }

}  // namespace grudge::bodies
