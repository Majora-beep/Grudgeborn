// Recruitment in the game: a man who changed outfits wears his new one when he is placed again (its factions, out of
// the old one's, and its look), and a man with the beast blood can turn in a fight, the way the game's own Frostmoon
// pack and the Circle do: the change effect cast on himself, then his race switched to the beast's; back to his own once
// the fight has been over a while. The battles the game's own quests win (a civil war fort taken) are watched here too.
// Every form is checked against the masters (tools/list_records.py RACE / SPEL); the beast's forms by plugin and local
// ID, so no editor-ID lookup is needed for them.
#include "state.h"

#include <chrono>
#include <unordered_map>

namespace grudge::recruit {
namespace {

RE::TESForm* Lookup(const char* plugin, RE::FormID local) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    return dh ? dh->LookupForm(local, plugin) : nullptr;
}

// Skyrim.esm WerewolfBeastRace 0CDD84 and WerewolfChangeFX 0F8208; Dragonborn.esm DLC2WerebearBeastRace 01E17B and
// DLC2WerebearChangeFX 01E178 (the werebear's own change effect).
RE::TESRace* BeastRace(bool bear) { return Lookup(bear ? "Dragonborn.esm" : "Skyrim.esm", bear ? 0x01E17B : 0x0CDD84)->As<RE::TESRace>(); }
RE::SpellItem* ChangeFx(bool bear) {
    auto* f = Lookup(bear ? "Dragonborn.esm" : "Skyrim.esm", bear ? 0x01E178 : 0x0F8208);
    return f ? f->As<RE::SpellItem>() : nullptr;
}

// The vampire form of each race, in gb::Race order (Skyrim.esm RACE records <Race>RaceVampire).
RE::TESRace* VampireRace(gb::Race r) {
    static constexpr RE::FormID ids[]{ 0x088794, 0x088844, 0x08883C, 0x088846, 0x08883D, 0x088840, 0x088884, 0x0A82B9, 0x088845, 0x08883A };
    const auto i = static_cast<std::size_t>(r);
    if (i >= std::size(ids)) return nullptr;
    auto* f = Lookup("Skyrim.esm", ids[i]);
    return f ? f->As<RE::TESRace>() : nullptr;
}

struct Beast {
    bool bear = false;
    RE::TESRace* own = nullptr;
    bool turned = false;
    bool reported = false;
    std::chrono::steady_clock::time_point calmSince{};
};
std::unordered_map<RE::FormID, Beast> g_beasts;

// War-event quests: the stage each one was at when last polled (a radiant siege comes round again and again).
std::unordered_map<std::string, int> g_questStage;

constexpr float kSeenUnits = 4000.0f;   // about 57 m: near enough for the player to see him change
constexpr float kCalmSeconds = 30.0f;   // the fight over this long: he turns back

void Turn(RE::Actor* a, Beast& b) {
    auto* race = BeastRace(b.bear);
    if (!race) {
        spdlog::warn("recruit: no beast race for {:08X} ({})", a->GetFormID(), b.bear ? "werebear" : "werewolf");
        return;
    }
    if (auto* fx = ChangeFx(b.bear))
        if (auto* caster = a->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) caster->CastSpellImmediate(fx, false, a, 1.0f, false, 0.0f, a);
    b.own = a->GetRace();
    a->SwitchRace(race, false);
    b.turned = true;
    spdlog::info("recruit: {:08X} turned into a {}", a->GetFormID(), b.bear ? "werebear" : "werewolf");
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!b.reported && player && a->GetParentCell() == player->GetParentCell() && a->GetPosition().GetDistance(player->GetPosition()) < kSeenUnits) {
        b.reported = true;  // the player saw it: the secret is out
        gb::GameEvent ev{ gb::GameEvent::Kind::BeastSeen, people::Describe(a) };
        ev.ctx.hold = people::HoldOf(a);
        events::Push(ev);
    }
}

}  // namespace

void Dress(RE::Actor* a, const gb::SpawnRequest& req) {
    if (!a) return;
    for (const auto& key : req.leaveFactions)
        if (auto* f = RE::TESForm::LookupByEditorID<RE::TESFaction>(key)) a->RemoveFromFaction(f);
    for (const auto& key : req.joinFactions)
        if (auto* f = RE::TESForm::LookupByEditorID<RE::TESFaction>(key)) a->AddToFaction(f, 0);
    if (!req.look.empty()) {
        if (auto* outfit = RE::TESForm::LookupByEditorID<RE::BGSOutfit>(req.look)) gear::Wear(a, outfit);
        else spdlog::warn("recruit: outfit {} not found for {}", req.look, req.displayName);
    }
    if (!req.joinFactions.empty() || !req.leaveFactions.empty() || !req.look.empty())
        spdlog::info("recruit: {} dressed for a new outfit ({} in, {} out, look {})", req.displayName, req.joinFactions.size(), req.leaveFactions.size(),
                     req.look.empty() ? "his own" : req.look);
    if (req.blood == "vampire") {
        if (auto* race = VampireRace(req.race); race && a->GetRace() != race) gear::WhenBuilt(a, [race](RE::Actor* x) { x->SwitchRace(race, false); });
    } else if (req.blood == "werewolf" || req.blood == "werebear") {
        g_beasts[a->GetFormID()] = { req.blood == "werebear", nullptr, false, false, std::chrono::steady_clock::now() };
    }
}

void Tick() {
    auto& s = S();
    if (!s.sim) return;
    // The beasts.
    const auto now = std::chrono::steady_clock::now();
    const float hour = RE::Calendar::GetSingleton() ? RE::Calendar::GetSingleton()->GetHour() : 12.0f;
    const bool night = hour >= 20.0f || hour < 5.0f;
    for (auto it = g_beasts.begin(); it != g_beasts.end();) {
        auto* a = RE::TESForm::LookupByID<RE::Actor>(it->first);
        if (!a || a->IsDead() || a->IsDisabled()) {
            it = g_beasts.erase(it);
            continue;
        }
        Beast& b = it->second;
        if (a->IsInCombat()) {
            b.calmSince = now;
            if (!b.turned && (people::HealthFraction(a) < 0.5f || night)) Turn(a, b);
        } else if (b.turned && std::chrono::duration<float>(now - b.calmSince).count() > kCalmSeconds && b.own) {
            a->SwitchRace(b.own, false);  // back to himself (unverified in game: his gear coming back with him)
            b.turned = false;
            spdlog::info("recruit: {:08X} turned back", a->GetFormID());
        }
        ++it;
    }
    // Battles the game's quests win: every new entry into the stage (the radiant fort sieges repeat).
    for (const auto& [quest, stage] : s.sim->warQuests()) {
        auto* q = RE::TESForm::LookupByEditorID<RE::TESQuest>(quest);
        if (!q) continue;
        const int cur = q->GetCurrentStageID();
        auto [it, fresh] = g_questStage.try_emplace(quest, cur);
        const int was = it->second;
        it->second = cur;
        if (fresh || cur == was || cur != stage) continue;
        gb::GameEvent ev{ gb::GameEvent::Kind::QuestStage };
        ev.quest = quest;
        ev.stage = cur;
        s.sim->handle(ev);
        spdlog::info("recruit: {} reached stage {} (a battle won)", quest, cur);
    }
}

void Reset() {
    g_beasts.clear();
    g_questStage.clear();
}

}  // namespace grudge::recruit
