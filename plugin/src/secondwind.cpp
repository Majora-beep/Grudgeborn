// Second wind (docs/DESIGN.md "Second wind"; the numbers: World::secondWind in core/src/world_traits.cpp).
//
// A named foe the sim sends carries his rally with him (SpawnRequest::secondWind). The first time his health falls to
// his own point (30-50%) in a fight, it is rolled once. If he rallies: he gets a share of his health back, hits harder
// for a while, won't run (the strong), draws the best weapon he carries if it beats the one in his hand (an heirloom,
// something he took from the player), and shouts a rally line (data/taunts.json "rally"). The player sees it: a heal
// flash and a berserker's red glow for as long as it lasts, the line as a subtitle and a notice. If not, he fights on.
//
// Forms, checked against the masters (tools/list_records.py EFSH, Skyrim.esm): BerserkerFXS 0FD7D9 (the Orc power's
// glow), HealFXS 012FD9; EQUP RightHand 013F42. Tuning in Grudgeborn.ini [SecondWind]; the effects are scaled so a
// heavily modded load order (Requiem) can turn them down.
//
// Unverified in game: EquipObject mid-fight on an NPC (draw animation, AI keeping the new weapon); a save made while he
// rages keeps his raised damage (the same holds for traits.cpp's values on a reused body).
#include "state.h"

#include <chrono>
#include <format>
#include <fstream>
#include <random>
#include <vector>

namespace grudge::secondwind {
namespace {

struct Settings {
    bool enabled = true;
    float chance = 1.0f;     // fChanceScale
    float heal = 1.0f;       // fHealScale
    float damage = 1.0f;     // fDamageScale
    float seconds = 1.0f;    // fDurationScale
    bool swapWeapon = true;  // bSwapWeapon
    bool glow = true;        // bGlow
} g_set;

std::string Trim(std::string s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    const auto b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string{} : s.substr(a, b - a + 1);
}

template <class T>
T* Skyrim(std::uint32_t local) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    return dh ? dh->LookupForm<T>(local, "Skyrim.esm") : nullptr;
}

enum class Phase { Waiting, Raging };

struct Watched {
    RE::ActorHandle actor;
    std::uint32_t person = 0;
    std::string name;
    gb::SecondWind wind;
    Phase phase = Phase::Waiting;
    float left = 0;           // seconds of rage left (game running, not paused)
    float damageAdded = 0;    // what we put on his AttackDamageMult, to take back
    float confidence = -1;    // his Confidence before he went fearless (-1 = untouched)
};

// Main thread only: spawns (people.cpp) and ui::Tick both run there.
std::vector<Watched> g_watched;
std::chrono::steady_clock::time_point g_last{};
std::mt19937 g_rng{ std::random_device{}() };

// How good a weapon is to him: its damage, an enchanted one a good deal more.
float Score(RE::TESObjectWEAP* w, RE::ExtraDataList* extra) {
    float s = static_cast<float>(w->GetAttackDamage());
    if (w->formEnchanting || (extra && extra->HasType<RE::ExtraEnchantment>())) s *= 1.3f;
    return s;
}

// Draw the best weapon he carries if it clearly beats the one in his hand. Same kind of fight only: a swordsman may
// take up a greatsword or a better axe, an archer a better bow; a mage and his staff are left alone.
void DrawBest(RE::Actor* a, const std::string& name) {
    auto* cur = a->GetEquippedObject(false);
    auto* curW = cur ? cur->As<RE::TESObjectWEAP>() : nullptr;
    if (curW && (curW->IsStaff() || curW->IsCrossbow() || curW->IsBound())) return;
    const bool archer = curW && curW->IsBow();
    float best = curW && !curW->IsHandToHandMelee() ? Score(curW, nullptr) * 1.15f : 0.0f;  // must beat it clearly
    RE::TESObjectWEAP* pick = nullptr;
    RE::ExtraDataList* pickExtra = nullptr;
    for (auto& [obj, entry] : a->GetInventory([](RE::TESBoundObject& o) { return o.IsWeapon(); })) {
        auto* w = obj ? obj->As<RE::TESObjectWEAP>() : nullptr;
        if (!w || entry.first <= 0 || w == curW || w->IsBound() || w->IsStaff() || w->IsCrossbow() || w->IsHandToHandMelee()) continue;
        if (archer != w->IsBow()) continue;
        RE::ExtraDataList* extra = nullptr;  // a named copy (his heirloom, the player's things) rides on its extra data
        if (auto* lists = entry.second ? entry.second->extraLists : nullptr; lists && !lists->empty()) extra = lists->front();
        if (const float s = Score(w, extra); s > best) best = s, pick = w, pickExtra = extra;
    }
    if (!pick) return;
    const bool twoHanded = pick->IsTwoHandedSword() || pick->IsTwoHandedAxe() || pick->IsBow();
    const RE::BGSEquipSlot* slot = twoHanded ? pick->GetEquipSlot() : Skyrim<RE::BGSEquipSlot>(0x013F42);  // RightHand
    RE::ActorEquipManager::GetSingleton()->EquipObject(a, pick, pickExtra, 1, slot, false, true, true, true);
    spdlog::info("second wind: {} draws {} ({:08X})", name, pick->GetName(), pick->GetFormID());
}

void Rally(RE::Actor* a, Watched& w) {
    auto* av = a->AsActorValueOwner();
    const float max = av->GetPermanentActorValue(RE::ActorValue::kHealth);
    av->RestoreActorValue(RE::ActorValue::kHealth, max * w.wind.heal * g_set.heal);
    w.damageAdded = w.wind.damage * g_set.damage;
    av->SetActorValue(RE::ActorValue::kAttackDamageMult, av->GetBaseActorValue(RE::ActorValue::kAttackDamageMult) + w.damageAdded);
    if (w.wind.fearless) {
        w.confidence = av->GetActorValue(RE::ActorValue::kConfidence);
        av->SetActorValue(RE::ActorValue::kConfidence, 4);  // Foolhardy: he won't run now
    }
    w.left = w.wind.seconds * g_set.seconds;
    w.phase = Phase::Raging;
    if (g_set.glow) {
        if (auto* heal = Skyrim<RE::TESEffectShader>(0x012FD9)) a->ApplyEffectShader(heal, 1.5f);         // HealFXS
        if (auto* rage = Skyrim<RE::TESEffectShader>(0x0FD7D9)) a->ApplyEffectShader(rage, w.left);       // BerserkerFXS
    }
    if (g_set.swapWeapon) DrawBest(a, w.name);
    a->EvaluatePackage();
    auto& s = S();
    const std::string line = s.sim ? s.sim->taunt(a->GetFormID(), gb::TauntMoment::Rally) : std::string{};
    // Spoken in his own voice (voice pack, data/voices.json "taunt.rally"), the text alongside; no recording: text only.
    if (!line.empty()) voice::Line(a, w.name, line, false, true);
    ui::Notice("nemesis.rally", std::format("{} finds a second wind!", w.name), w.person);
    spdlog::info("second wind: {} rallies ({} stars): +{:.0f}% health, +{:.2f} damage for {:.0f}s{}", w.name, w.wind.stars,
                 w.wind.heal * g_set.heal * 100, w.damageAdded, w.left, w.wind.fearless ? ", fearless" : "");
}

// The rage is over (or he is gone): take back what we gave him.
void Calm(RE::Actor* a, Watched& w) {
    auto* av = a ? a->AsActorValueOwner() : nullptr;
    if (!av) return;
    if (w.damageAdded != 0) {
        av->SetActorValue(RE::ActorValue::kAttackDamageMult, av->GetBaseActorValue(RE::ActorValue::kAttackDamageMult) - w.damageAdded);
        w.damageAdded = 0;
    }
    if (w.confidence >= 0) {
        if (av->GetActorValue(RE::ActorValue::kConfidence) == 4) av->SetActorValue(RE::ActorValue::kConfidence, w.confidence);  // unless a fear took it since
        w.confidence = -1;
    }
    if (!a->IsDead()) a->EvaluatePackage();
}

}  // namespace

void LoadSettings() {
    std::ifstream in("Data/SKSE/Plugins/Grudgeborn/Grudgeborn.ini");
    std::string line, section;
    while (in && std::getline(in, line)) {
        line = Trim(line.substr(0, line.find_first_of(";#")));
        if (line.empty()) continue;
        if (line.front() == '[') {
            section = Trim(line.substr(1, line.find(']') - 1));
            continue;
        }
        const auto eq = line.find('=');
        if (eq == std::string::npos || section != "SecondWind") continue;
        const std::string key = Trim(line.substr(0, eq)), v = Trim(line.substr(eq + 1));
        try {
            if (key == "bEnabled") g_set.enabled = std::stoi(v) != 0;
            else if (key == "fChanceScale") g_set.chance = std::stof(v);
            else if (key == "fHealScale") g_set.heal = std::stof(v);
            else if (key == "fDamageScale") g_set.damage = std::stof(v);
            else if (key == "fDurationScale") g_set.seconds = std::stof(v);
            else if (key == "bSwapWeapon") g_set.swapWeapon = std::stoi(v) != 0;
            else if (key == "bGlow") g_set.glow = std::stoi(v) != 0;
        } catch (...) {
        }
    }
    spdlog::info("second wind: {} (chance x{}, heal x{}, damage x{}, duration x{}, swap {}, glow {})", g_set.enabled ? "on" : "off", g_set.chance,
                 g_set.heal, g_set.damage, g_set.seconds, g_set.swapWeapon, g_set.glow);
}

void Watch(RE::Actor* a, const gb::SpawnRequest& req) {
    if (!a || !g_set.enabled || req.corpse || req.secondWind.chance <= 0) return;
    std::erase_if(g_watched, [&](const Watched& w) { return w.actor.get().get() == a; });  // a reused body: his new rally only
    g_watched.push_back({ a->GetHandle(), req.person, req.displayName.empty() ? std::string(a->GetName()) : req.displayName, req.secondWind });
}

void Tick() {
    const auto now = std::chrono::steady_clock::now();
    const float dt = g_last.time_since_epoch().count() ? std::chrono::duration<float>(now - g_last).count() : 0.0f;
    g_last = now;
    if (g_watched.empty()) return;
    if (auto* ui = RE::UI::GetSingleton(); ui && ui->GameIsPaused()) return;  // the rage waits with the game
    std::erase_if(g_watched, [&](Watched& w) {
        auto ptr = w.actor.get();
        auto* a = ptr.get();
        if (!a) return true;
        if (a->IsDead() || a->IsDisabled()) {
            Calm(a, w);
            return true;
        }
        if (w.phase == Phase::Raging) {
            w.left -= dt;
            if (w.left > 0) return false;
            Calm(a, w);
            spdlog::info("second wind: {}'s rage is spent", w.name);
            return true;  // once a fight
        }
        if (!a->IsInCombat() || a->AsActorState()->IsBleedingOut()) return false;
        auto* av = a->AsActorValueOwner();
        const float max = av->GetPermanentActorValue(RE::ActorValue::kHealth), hp = av->GetActorValue(RE::ActorValue::kHealth);
        if (max <= 0 || hp <= 1.5f || hp / max > w.wind.at) return false;  // 1 health is mercy's (on his knees)
        const float chance = std::clamp(w.wind.chance * g_set.chance, 0.0f, 1.0f);
        if (std::uniform_real_distribution<float>(0, 1)(g_rng) >= chance) {
            spdlog::info("second wind: {} ({} stars) doesn't rally ({:.0f}% chance)", w.name, w.wind.stars, chance * 100);
            return true;  // rolled once: he fights on as he is
        }
        Rally(a, w);
        return false;
    });
}

void Reset() {
    g_watched.clear();
    g_last = {};
}

}  // namespace grudge::secondwind
