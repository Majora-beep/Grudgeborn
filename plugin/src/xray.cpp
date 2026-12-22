// The X-ray, Skyrim side: every hit the player or a follower lands on a person
// or an animal is measured (weapon, attack, damage, health, where it struck and
// which way it was going), traced through the body by gb/xray.h, and queued for
// the simulation's X-ray log. A vital arrow drops a wild animal where it stands.
//
// Where the hit point comes from, best first (Entry::source says which was used):
//   impact  - an arrow, bolt or spell projectile: its own ImpactData (desiredTargetLoc, negativeVelocity, and
//             colObj->sceneObject, the bone node of the Havok body it struck). Read from Projectile::Manager.
//   hitdata - the target's MiddleHighProcessData::lastHitData (HitData::hitPosition / hitDirection), used only
//             when its aggressor is this attacker and the point is near the target.
//   weapon  - melee without either: the attacker's WEAPON (or SHIELD) node, put on the nearest body capsule.
//   guess   - none of those: the torso, from the attacker's side.
//
// The TESHitEvent sink only records handles; everything else runs as an SKSE task on the main thread, so the
// skeleton is read and the kill done there (a frame after the hit at most).
#include "state.h"

#include "gb/xray.h"

#include <fstream>
#include <unordered_set>

namespace grudge::xray {
namespace {

using gb::xray::Vec3;

struct Settings {
    bool enabled = true;
    bool followers = true;          // followers' hits are logged too
    bool logFile = true;            // Grudgeborn_XRay.log next to the SKSE logs
    bool notify = true;             // a hunter's verdict on screen when an animal falls
    bool animalDrop = true;         // a vital arrow/bolt drops a wild animal
    float animalMult = 0;           // 0 = it dies; > 0 = the vital hit does this many times its damage instead
    float animalMaxHealth = 600;    // above this (mammoths) a vital hit only does animalBigMult times its damage
    float animalBigMult = 2;
    bool peopleHeadshots = false;   // a sneak arrow/bolt through the skull drops a person (never essential/protected)
    float peopleMult = 0;           // 0 = dies; > 0 = this many times the damage
    int cap = 200;                  // log entries kept per save
};
Settings g_set;

float Num(const std::string& v, float def) {
    try {
        return std::stof(v);
    } catch (...) {
        return def;
    }
}

std::mutex g_mutex;
std::unordered_map<std::uint64_t, std::chrono::steady_clock::time_point> g_recent;  // (target, source) -> last logged
std::deque<RE::FormID> g_killed;                                                     // the killing hit is logged once
std::deque<const RE::Projectile*> g_usedProjectiles;                                 // an arrow is measured once

Vec3 V(const RE::NiPoint3& p) { return { p.x, p.y, p.z }; }

bool PlayerSide(RE::Actor* a) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    return a && (a == player || a->IsPlayerTeammate() || a->IsCommandedActor());
}

bool IsAnimal(RE::Actor* a) {
    if (!a->HasKeywordString("ActorTypeAnimal") || a->HasKeywordString("ActorTypeDragon")) return false;
    return true;
}

bool IsWildAnimal(RE::Actor* a) {
    if (!IsAnimal(a) || PlayerSide(a)) return false;
    const auto* race = a->GetRace();
    const char* rn = race ? race->GetFullName() : nullptr;
    return !(rn && std::string_view(rn).find("Horse") != std::string_view::npos);  // someone's horse is not game
}

float Health(RE::Actor* a) { return a->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth); }

// ---- the skeleton --------------------------------------------------------------------

struct Snapshot {
    gb::xray::Skeleton skel;
    std::unordered_map<const RE::NiAVObject*, int> index;
    std::unordered_set<const RE::NiAVObject*> nodes;  // every node walked: BoneOf only reads these
};

void Walk(RE::NiAVObject* obj, int parent, Snapshot& out, int depth) {
    if (!obj || depth > 64 || out.skel.bones.size() >= 160) return;
    auto* node = obj->AsNode();
    if (!node) return;
    out.nodes.insert(node);
    int me = parent;
    const char* name = node->name.c_str();
    if (name && *name && gb::xray::classifyBone(name).tag != gb::xray::BoneTag::Ignore) {
        me = static_cast<int>(out.skel.bones.size());
        out.skel.bones.push_back({ name, parent, V(node->world.translate) });
        out.index[node] = me;
    }
    for (auto& child : node->GetChildren())
        if (child) Walk(child.get(), me, out, depth + 1);
}

bool Capture(RE::Actor* a, Snapshot& out) {
    auto* root = a->Get3D(false);
    if (!root) return false;
    Walk(root, -1, out, 0);
    out.skel.root = V(a->GetPosition());
    const float z = a->GetAngleZ();
    out.skel.forward = { std::sin(z), std::cos(z), 0 };
    out.skel.scale = a->GetScale();
    return out.skel.bones.size() >= 3;
}

// The node comes from a projectile's ImpactData, which can point at anything (a cone spell's impacts, a body freed
// since): only nodes found in the target's own 3D are read, never a stray pointer's parent.
int BoneOf(const Snapshot& s, const RE::NiAVObject* node) {
    for (int guard = 0; node && guard < 64 && s.nodes.contains(node); ++guard, node = node->parent) {
        if (auto it = s.index.find(node); it != s.index.end()) return it->second;
    }
    return -1;
}

// ---- the weapon ------------------------------------------------------------------------

gb::xray::WeaponClass Element(const RE::MagicItem* m) {
    const auto* fx = m ? m->GetAVEffect() : nullptr;
    if (!fx) return gb::xray::WeaponClass::Spell;
    switch (fx->data.resistVariable) {
    case RE::ActorValue::kResistFire: return gb::xray::WeaponClass::Fire;
    case RE::ActorValue::kResistFrost: return gb::xray::WeaponClass::Frost;
    case RE::ActorValue::kResistShock: return gb::xray::WeaponClass::Shock;
    default: return gb::xray::WeaponClass::Spell;
    }
}

gb::xray::WeaponClass Classify(RE::TESForm* src, RE::Actor* cause, const RE::Projectile* proj, bool bash) {
    using W = gb::xray::WeaponClass;
    if (bash) return W::Bash;
    if (auto* weap = src ? src->As<RE::TESObjectWEAP>() : nullptr) {
        switch (weap->GetWeaponType()) {
        case RE::WeaponTypes::kBow: return W::Arrow;
        case RE::WeaponTypes::kCrossbow: return W::Bolt;
        case RE::WeaponTypes::kOneHandSword: return W::Sword;
        case RE::WeaponTypes::kOneHandDagger: return W::Dagger;
        case RE::WeaponTypes::kOneHandAxe: return W::Axe;
        case RE::WeaponTypes::kOneHandMace: return W::Mace;
        case RE::WeaponTypes::kTwoHandSword: return W::Greatsword;
        case RE::WeaponTypes::kTwoHandAxe: return weap->HasKeywordString("WeapTypeWarhammer") ? W::Warhammer : W::Battleaxe;
        case RE::WeaponTypes::kStaff: return proj ? Element(const_cast<RE::Projectile*>(proj)->GetProjectileRuntimeData().spell) : W::Spell;
        case RE::WeaponTypes::kHandToHandMelee: return cause && cause->HasKeywordString("ActorTypeNPC") ? W::Fist : W::Claws;
        default: return W::Other;
        }
    }
    if (auto* magic = src ? src->As<RE::MagicItem>() : nullptr) return Element(magic);
    return cause && !cause->HasKeywordString("ActorTypeNPC") ? W::Claws : W::Other;
}

// ---- the hit point -----------------------------------------------------------------------

struct Measured {
    Vec3 point, dir;
    int bone = -1;
    std::string source = "guess";
    const RE::Projectile* projectile = nullptr;
    std::string ammo;
};

bool FromImpact(RE::Actor* target, RE::Actor* cause, RE::FormID projBase, const Snapshot& snap, Measured& m) {
    auto* mgr = RE::Projectile::Manager::GetSingleton();
    if (!mgr || !projBase) return false;
    RE::BSSpinLockGuard guard(mgr->projectileLock);
    const RE::Projectile* best = nullptr;
    const RE::Projectile::ImpactData* bestImpact = nullptr;
    float bestAge = 1e9f;
    auto scan = [&](RE::BSTArray<RE::ProjectileHandle>& list) {
        for (auto& h : list) {
            auto ptr = h.get();
            auto* proj = ptr.get();
            if (!proj) continue;
            // Cones, flames, beams and barriers sweep an area: no single impact point, and their impact data is not
            // safe to follow (For Honor's cone spells crashed here).
            switch (proj->GetFormType()) {
            case RE::FormType::ProjectileCone:
            case RE::FormType::ProjectileFlame:
            case RE::FormType::ProjectileBeam:
            case RE::FormType::ProjectileBarrier: continue;
            default: break;
            }
            auto& rd = proj->GetProjectileRuntimeData();
            const auto* base = proj->GetProjectileBase();
            if (!base || base->GetFormID() != projBase || rd.shooter.get().get() != cause) continue;
            if (std::find(g_usedProjectiles.begin(), g_usedProjectiles.end(), proj) != g_usedProjectiles.end()) continue;
            for (const auto* imp : rd.impacts) {
                if (!imp || imp->collidee.get().get() != target) continue;
                if (rd.livingTime < bestAge) best = proj, bestImpact = imp, bestAge = rd.livingTime;
            }
        }
    };
    scan(mgr->unlimited);
    scan(mgr->limited);
    scan(mgr->pending);
    if (!best) return false;
    auto& rd = const_cast<RE::Projectile*>(best)->GetProjectileRuntimeData();
    m.point = V(bestImpact->desiredTargetLoc);
    // negativeVelocity is taken to be the arrow's velocity negated; checked against the shooter's side either way.
    Vec3 d = V(bestImpact->negativeVelocity) * -1.0f;
    if (d.length() < 1e-3f) d = V(rd.linearVelocity);
    const Vec3 fromShooter = m.point - V(cause->GetPosition());
    if (d.length() < 1e-3f) d = fromShooter;
    else if (d.dot(fromShooter) < 0) d = d * -1.0f;
    m.dir = d;
    const RE::NiAVObject* node = bestImpact->colObj ? bestImpact->colObj->sceneObject : nullptr;
    if (!node) node = bestImpact->damageRootNode;
    m.bone = BoneOf(snap, node);
    m.source = "impact";
    m.projectile = best;
    if (rd.ammoSource) m.ammo = rd.ammoSource->GetName();
    return true;
}

const RE::HitData* LastHit(RE::Actor* target, RE::Actor* cause) {
    auto* proc = target->GetActorRuntimeData().currentProcess;
    auto* mh = proc ? proc->middleHigh : nullptr;
    const RE::HitData* hd = mh ? mh->lastHitData : nullptr;
    if (!hd || hd->aggressor.get().get() != cause) return nullptr;
    if (auto t = hd->target.get(); t && t.get() != target) return nullptr;
    return hd;
}

// ---- the X-ray comes true -------------------------------------------------------------------

bool Drop(RE::Actor* target, RE::Actor* cause, float damage, float mult, bool big) {
    if (target->IsDead() || target->IsEssential() || target->IsProtected()) return false;
    const float h = Health(target);
    if (h <= 0) return false;
    const float extra = big ? damage * std::max(0.0f, g_set.animalBigMult - 1) : mult > 0 ? damage * (mult - 1) : h + 10;
    if (extra <= 0) return false;
    // The game's own damage, credited to the shooter: the death, loot, crime and skills all go the usual way.
    target->DoDamage(extra, cause, true);
    return target->IsDead() || Health(target) <= 0;
}

// ---- one hit ---------------------------------------------------------------------------------

struct Pending {
    RE::ActorHandle target, cause;
    RE::FormID source = 0, projectile = 0;
    std::uint8_t evFlags = 0;
    float healthAtEvent = 0;
};

void Process(const Pending& p) {
    auto targetPtr = p.target.get();
    auto causePtr = p.cause.get();
    RE::Actor* target = targetPtr.get();
    RE::Actor* cause = causePtr.get();
    if (!target || !cause) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    const bool animal = IsAnimal(target);

    Snapshot snap;
    if (!Capture(target, snap)) return;
    RE::TESForm* src = p.source ? RE::TESForm::LookupByID(p.source) : nullptr;
    const bool bash = p.evFlags & static_cast<std::uint8_t>(RE::TESHitEvent::Flag::kBashAttack);

    Measured m;
    const bool impact = FromImpact(target, cause, p.projectile, snap, m);
    const RE::HitData* hd = LastHit(target, cause);
    if (!impact && hd) {
        const Vec3 hp = V(hd->hitPosition);
        if (hp.length() > 1 && (hp - V(target->GetPosition())).length() < 400) {
            m.point = hp;
            m.dir = V(hd->hitDirection);
            if (m.dir.length() < 1e-3f) m.dir = hp - V(cause->GetPosition());
            m.source = "hitdata";
        }
    }
    if (m.source == "guess") {
        auto* c3d = cause->Get3D(false);
        auto* wnode = c3d ? c3d->GetObjectByName(bash ? "SHIELD" : "WEAPON") : nullptr;
        if (wnode) {
            m.point = gb::xray::closestOnBody(snap.skel, V(wnode->world.translate));
            m.dir = m.point - V(wnode->world.translate);
            if (m.dir.length() < 1e-3f) m.dir = V(target->GetPosition()) - V(cause->GetPosition());
            m.source = "weapon";
        } else {
            const Vec3 from = V(cause->GetPosition()) + Vec3{ 0, 0, 90 };
            m.point = gb::xray::closestOnBody(snap.skel, from);
            m.dir = m.point - from;
        }
    }
    if (m.projectile) {
        std::lock_guard lock(g_mutex);
        g_usedProjectiles.push_back(m.projectile);
        if (g_usedProjectiles.size() > 64) g_usedProjectiles.pop_front();
    }

    gb::xray::Shot shot;
    shot.weapon = Classify(src, cause, m.projectile, bash);
    if (p.evFlags & static_cast<std::uint8_t>(RE::TESHitEvent::Flag::kPowerAttack)) shot.flags |= gb::xray::HPower;
    if (p.evFlags & static_cast<std::uint8_t>(RE::TESHitEvent::Flag::kSneakAttack)) shot.flags |= gb::xray::HSneak;
    if (p.evFlags & static_cast<std::uint8_t>(RE::TESHitEvent::Flag::kHitBlocked)) shot.flags |= gb::xray::HBlocked;
    if (bash) shot.flags |= gb::xray::HBash;
    if (hd && hd->flags.any(RE::HitData::Flag::kCritical)) shot.flags |= gb::xray::HCritical;
    shot.point = m.point;
    shot.dir = m.dir;
    shot.boneHit = m.bone;

    // Damage and health: HitData's total when it is this hit's, else what the health bar lost.
    const float healthNow = Health(target);
    const float healthMax = target->GetActorValueMax(RE::ActorValue::kHealth);
    float before = p.healthAtEvent;
    if (hd && hd->totalDamage > 0) {
        shot.damage = hd->totalDamage;
        before = std::max(p.healthAtEvent, healthNow + hd->totalDamage);
    } else {
        shot.damage = std::max(0.0f, p.healthAtEvent - healthNow);
    }

    const gb::xray::Trace t = gb::xray::trace(snap.skel, shot);

    // The X-ray comes true.
    bool dropped = false;
    if (animal && g_set.animalDrop && IsWildAnimal(target) && gb::xray::vitalShot(t, shot))
        dropped = Drop(target, cause, std::max(shot.damage, 1.0f), g_set.animalMult, healthMax > g_set.animalMaxHealth);
    else if (!animal && g_set.peopleHeadshots && gb::xray::sneakHeadshot(t, shot) && !PlayerSide(target))
        dropped = Drop(target, cause, std::max(shot.damage, 1.0f), g_set.peopleMult, false);
    const float after = Health(target);
    const bool killed = target->IsDead() || after <= 0;
    if (killed) {
        std::lock_guard lock(g_mutex);
        g_killed.push_back(target->GetFormID());
        if (g_killed.size() > 128) g_killed.pop_front();
    }

    const gb::xray::Outcome out{ animal, killed, dropped, healthMax };
    const gb::xray::Description d = gb::xray::describe(t, shot, out);
    gb::xray::Entry e = gb::xray::makeEntry(snap.skel, shot, t, d);
    e.animal = animal;
    e.gameRef = target->GetFormID();
    if (const char* n = target->GetDisplayFullName()) e.target = n;
    if (const auto* race = target->GetRace(); race && race->GetFullName()) e.kind = race->GetFullName();
    e.byPlayer = cause == player;
    // The player: the sim names him (World::xrayPlayerName: his name until his first dragon soul, then the Dragonborn).
    e.attacker = e.byPlayer ? std::string(player->GetName() ? player->GetName() : "the player") : std::string(cause->GetDisplayFullName() ? cause->GetDisplayFullName() : "a companion");
    e.weaponName = src && src->GetName() ? src->GetName() : "";
    if (!m.ammo.empty()) e.weaponName += (e.weaponName.empty() ? "" : ", ") + m.ammo;
    e.healthBefore = before;
    e.healthAfter = std::max(0.0f, after);
    e.healthMax = healthMax;
    e.killed = killed;
    e.dropped = dropped;
    e.source = m.source;

    spdlog::info("xray: {} <- {} | {} {} | src {} point ({:.0f},{:.0f},{:.0f}) dir ({:.2f},{:.2f},{:.2f}) bone {} | hp event {:.0f} now {:.0f} after {:.0f}, "
                 "hitdata {} ({:.1f}) | {} | {}",
                 e.target, e.attacker, gb::xray::toString(shot.weapon), e.weaponName, m.source, m.point.x, m.point.y, m.point.z, m.dir.x, m.dir.y, m.dir.z,
                 t.bone >= 0 ? snap.skel.bones[static_cast<std::size_t>(t.bone)].name : std::string("?"), p.healthAtEvent, healthNow, after, hd != nullptr,
                 hd ? hd->totalDamage : 0.0f, d.wound, d.verdict);

    if (animal && killed && g_set.notify) ui::Notice("xray", d.verdict);

    gb::GameEvent ev{ gb::GameEvent::Kind::Shot, people::Describe(target) };
    ev.byPlayer = e.byPlayer;
    ev.shot = std::move(e);
    events::Push(std::move(ev));
}

struct HitSink : RE::BSTEventSink<RE::TESHitEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent* e, RE::BSTEventSource<RE::TESHitEvent>*) override {
        if (!g_set.enabled || !e || !e->target || !e->cause) return RE::BSEventNotifyControl::kContinue;
        auto* target = e->target->As<RE::Actor>();
        auto* cause = e->cause->As<RE::Actor>();
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!target || !cause || target == player || PlayerSide(target)) return RE::BSEventNotifyControl::kContinue;
        if (cause != player && !(g_set.followers && PlayerSide(cause))) return RE::BSEventNotifyControl::kContinue;
        if (!target->HasKeywordString("ActorTypeNPC") && !IsAnimal(target)) return RE::BSEventNotifyControl::kContinue;  // people and animals
        auto* src = e->source ? RE::TESForm::LookupByID(e->source) : nullptr;
        if (src && (src->Is(RE::FormType::Enchantment) || src->Is(RE::FormType::AlchemyItem))) return RE::BSEventNotifyControl::kContinue;  // the weapon's own hit is logged
        const bool magic = src && src->As<RE::MagicItem>() != nullptr;
        {
            std::lock_guard lock(g_mutex);
            if (target->IsDead() && std::find(g_killed.begin(), g_killed.end(), target->GetFormID()) != g_killed.end()) return RE::BSEventNotifyControl::kContinue;
            // A flamethrower spell hits every frame: one entry a second and a half. A swing or an arrow hits once.
            const std::uint64_t key = (static_cast<std::uint64_t>(target->GetFormID()) << 32) | e->source;
            const auto now = std::chrono::steady_clock::now();
            auto& last = g_recent[key];
            if (now - last < (magic ? 1500ms : 80ms)) return RE::BSEventNotifyControl::kContinue;
            last = now;
            if (g_recent.size() > 512) g_recent.clear();
        }
        Pending p;
        p.target = target->CreateRefHandle();
        p.cause = cause->CreateRefHandle();
        p.source = e->source;
        p.projectile = e->projectile;
        p.evFlags = e->flags.underlying();
        p.healthAtEvent = Health(target);
        if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask([p] { Process(p); });
        return RE::BSEventNotifyControl::kContinue;
    }
};

std::filesystem::path LogPath() {
    auto dir = SKSE::log::log_directory();
    return dir ? *dir / "Grudgeborn_XRay.log" : std::filesystem::path{};
}

}  // namespace

void LoadSettings() {
    std::ifstream in("Data/SKSE/Plugins/Grudgeborn/Grudgeborn.ini");
    std::string line, section;
    while (std::getline(in, line)) {
        if (auto c = line.find(';'); c != std::string::npos) line.erase(c);
        auto trim = [](std::string s) {
            const auto a = s.find_first_not_of(" \t\r\n");
            const auto b = s.find_last_not_of(" \t\r\n");
            return a == std::string::npos ? std::string{} : s.substr(a, b - a + 1);
        };
        line = trim(line);
        if (line.empty()) continue;
        if (line.front() == '[') {
            section = trim(line.substr(1, line.find(']') - 1));
            continue;
        }
        const auto eq = line.find('=');
        if (section != "XRay" || eq == std::string::npos) continue;
        const std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
        const bool on = v == "1" || v == "true";
        if (k == "bEnabled") g_set.enabled = on;
        else if (k == "bFollowers") g_set.followers = on;
        else if (k == "bLogFile") g_set.logFile = on;
        else if (k == "bNotifyHunterVerdict") g_set.notify = on;
        else if (k == "bAnimalVitalShots") g_set.animalDrop = on;
        else if (k == "fAnimalVitalDamageMult") g_set.animalMult = Num(v, 0);
        else if (k == "fAnimalMaxHealthForDrop") g_set.animalMaxHealth = Num(v, 600);
        else if (k == "fBigAnimalVitalDamageMult") g_set.animalBigMult = Num(v, 2);
        else if (k == "bPeopleSneakHeadshots") g_set.peopleHeadshots = on;
        else if (k == "fPeopleHeadshotDamageMult") g_set.peopleMult = Num(v, 0);
        else if (k == "iLogCap") g_set.cap = std::clamp(static_cast<int>(Num(v, 200)), 10, 5000);
    }
    S().settings.xrayCap = g_set.cap;
    spdlog::info("xray: {} (followers {}, animal drops {} x{:.1f}, people headshots {}, log cap {})", g_set.enabled ? "on" : "off", g_set.followers,
                 g_set.animalDrop, g_set.animalMult, g_set.peopleHeadshots, g_set.cap);
}

void Install() {
    auto* events = RE::ScriptEventSourceHolder::GetSingleton();
    if (!events || !g_set.enabled) return;
    static HitSink sink;
    events->AddEventSink<RE::TESHitEvent>(&sink);
    spdlog::info("xray: hit sink installed");
}

void OnWorldReady() {
    if (!g_set.logFile) return;
    const auto path = LogPath();
    if (path.empty()) return;
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << "Grudgeborn X-ray log (this save)\n\n";
    if (S().sim) out << S().sim->xrayText();
}

void AppendLog(const std::string& text) {
    if (!g_set.logFile) return;
    const auto path = LogPath();
    if (path.empty()) return;
    std::ofstream out(path, std::ios::binary | std::ios::app);
    out << text << "\n";
}

}  // namespace grudge::xray
