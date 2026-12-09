// Combat traits in the fight (docs/NEMESIS_IDEAS.md, proposal 3; the traits themselves: core/src/world_traits.cpp).
//
// At spawn: resistances, weaknesses, rage and a madman's frenzy as actor values. In the fight: a man who fears fire,
// frost or lightning loses his nerve for a few seconds when a matching hit lands (his Confidence dropped to Cowardly,
// then restored by the ticker). Tuning in Grudgeborn.ini [Traits]; the effects are scaled so a heavily modded load
// order (Requiem) can turn them down.
#include "state.h"

#include <chrono>
#include <fstream>
#include <mutex>
#include <unordered_map>

namespace grudge::traits {
namespace {

struct Settings {
    bool enabled = true;
    float scale = 1.0f;       // fResistScale: resistances and weaknesses (50 = half)
    bool frenzy = true;       // bMadFrenzy: a madman strikes at anyone
    float fearSeconds = 5.0f; // fFearSeconds
} g_set;

std::string Trim(std::string s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    const auto b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string{} : s.substr(a, b - a + 1);
}

enum class Element : std::uint8_t { None, Fire, Frost, Shock };

struct Afraid {
    Element of = Element::None;
    std::chrono::steady_clock::time_point until{};
    float confidence = -1;  // what to restore (-1 = not frightened now)
};
std::mutex g_mutex;
std::unordered_map<RE::FormID, Afraid> g_afraid;  // men with a fear, by actor

Element ElementOf(RE::FormID source) {
    auto* form = RE::TESForm::LookupByID(source);
    RE::MagicItem* item = form ? form->As<RE::MagicItem>() : nullptr;
    if (!item)
        if (auto* weap = form ? form->As<RE::TESObjectWEAP>() : nullptr; weap && weap->formEnchanting) item = weap->formEnchanting;
    if (!item) return Element::None;
    for (auto* fx : item->effects) {
        auto* base = fx ? fx->baseEffect : nullptr;
        if (!base) continue;
        switch (base->data.resistVariable) {
        case RE::ActorValue::kResistFire: return Element::Fire;
        case RE::ActorValue::kResistFrost: return Element::Frost;
        case RE::ActorValue::kResistShock: return Element::Shock;
        default: break;
        }
    }
    return Element::None;
}

struct HitSink : RE::BSTEventSink<RE::TESHitEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent* e, RE::BSTEventSource<RE::TESHitEvent>*) override {
        if (!e || !e->target || !g_set.enabled) return RE::BSEventNotifyControl::kContinue;
        const RE::FormID id = e->target->GetFormID();
        std::lock_guard lock(g_mutex);
        auto it = g_afraid.find(id);
        if (it == g_afraid.end() || it->second.confidence >= 0 || ElementOf(e->source) != it->second.of) return RE::BSEventNotifyControl::kContinue;
        auto* a = e->target->As<RE::Actor>();
        auto* av = a ? a->AsActorValueOwner() : nullptr;
        if (!av || a->IsDead()) return RE::BSEventNotifyControl::kContinue;
        it->second.confidence = av->GetActorValue(RE::ActorValue::kConfidence);
        it->second.until = std::chrono::steady_clock::now() + std::chrono::milliseconds(static_cast<int>(g_set.fearSeconds * 1000));
        av->SetActorValue(RE::ActorValue::kConfidence, 0);  // Cowardly: he runs
        a->EvaluatePackage();
        return RE::BSEventNotifyControl::kContinue;
    }
};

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
        if (eq == std::string::npos || section != "Traits") continue;
        const std::string key = Trim(line.substr(0, eq)), v = Trim(line.substr(eq + 1));
        try {
            if (key == "bEnabled") g_set.enabled = std::stoi(v) != 0;
            else if (key == "fResistScale") g_set.scale = std::stof(v);
            else if (key == "bMadFrenzy") g_set.frenzy = std::stoi(v) != 0;
            else if (key == "fFearSeconds") g_set.fearSeconds = std::stof(v);
        } catch (...) {
        }
    }
    spdlog::info("traits: {} (scale {}, frenzy {}, fear {}s)", g_set.enabled ? "on" : "off", g_set.scale, g_set.frenzy, g_set.fearSeconds);
}

void Install() {
    static HitSink hit;
    if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) events->AddEventSink<RE::TESHitEvent>(&hit);
}

void Apply(RE::Actor* a, const std::vector<std::string>& traits) {
    auto* av = a ? a->AsActorValueOwner() : nullptr;
    if (!av || !g_set.enabled || traits.empty()) return;
    const auto mod = [&](RE::ActorValue v, float by) { av->SetActorValue(v, av->GetBaseActorValue(v) + by); };
    const float s = g_set.scale;
    for (const auto& t : traits) {
        if (t == "fireScarred") mod(RE::ActorValue::kResistFire, 50 * s);
        else if (t == "weakFire") mod(RE::ActorValue::kResistFire, -50 * s);
        else if (t == "bargain") mod(RE::ActorValue::kResistMagic, 25 * s);
        else if (t == "weakPoison") mod(RE::ActorValue::kPoisonResist, -50 * s);
        else if (t == "briarheart") mod(RE::ActorValue::kHealth, av->GetBaseActorValue(RE::ActorValue::kHealth) * 0.3f * s);
        else if (t == "rage") mod(RE::ActorValue::kAttackDamageMult, 0.25f * s);
        else if (t == "unbending") av->SetActorValue(RE::ActorValue::kConfidence, 4);  // Foolhardy
        else if (t == "mad") {
            mod(RE::ActorValue::kAttackDamageMult, 0.2f * s);
            if (g_set.frenzy) av->SetActorValue(RE::ActorValue::kAggression, 3);  // Frenzied: anyone near, his own too
        } else if (t == "fearFire" || t == "fearFrost" || t == "fearShock") {
            std::lock_guard lock(g_mutex);
            g_afraid[a->GetFormID()] = { t == "fearFire" ? Element::Fire : t == "fearFrost" ? Element::Frost : Element::Shock };
        }
    }
}

void Tick() {
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard lock(g_mutex);
    for (auto it = g_afraid.begin(); it != g_afraid.end();) {
        auto* a = RE::TESForm::LookupByID<RE::Actor>(it->first);
        if (!a || a->IsDead()) {
            it = g_afraid.erase(it);
            continue;
        }
        if (it->second.confidence >= 0 && now >= it->second.until) {  // his nerve comes back
            if (auto* av = a->AsActorValueOwner()) av->SetActorValue(RE::ActorValue::kConfidence, it->second.confidence);
            it->second.confidence = -1;
            a->EvaluatePackage();
        }
        ++it;
    }
}

void Reset() {
    std::lock_guard lock(g_mutex);
    g_afraid.clear();
}

}  // namespace grudge::traits
