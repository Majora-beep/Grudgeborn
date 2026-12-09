// Skyrim actors <-> the simulation's people, and the GameApi the simulation calls.
#include "state.h"

#include <random>

namespace grudge::people {
namespace {

gb::Race RaceOf(RE::Actor* a) {
    if (a && a->HasKeywordString("ActorTypeDragon")) return gb::Race::Dragon;
    const auto* race = a ? a->GetRace() : nullptr;
    const char* name = race ? race->GetFullName() : nullptr;
    const std::string_view n = name ? name : "";
    // Full names cover the vampire variants too ("Nord" for NordRaceVampire).
    if (n.find("Falmer") != n.npos) return gb::Race::Falmer;
    if (n.find("Riekling") != n.npos) return gb::Race::Riekling;
    if (n.find("Imperial") != n.npos) return gb::Race::Imperial;
    if (n.find("Breton") != n.npos) return gb::Race::Breton;
    if (n.find("Redguard") != n.npos) return gb::Race::Redguard;
    if (n.find("Dark Elf") != n.npos) return gb::Race::Dunmer;
    if (n.find("High Elf") != n.npos) return gb::Race::Altmer;
    if (n.find("Wood Elf") != n.npos) return gb::Race::Bosmer;
    if (n.find("Orc") != n.npos) return gb::Race::Orsimer;
    if (n.find("Khajiit") != n.npos) return gb::Race::Khajiit;
    if (n.find("Argonian") != n.npos) return gb::Race::Argonian;
    return gb::Race::Nord;
}

// The base to spawn him again from: the leveled list he came out of, if any.
RE::FormID SpawnBaseOf(RE::Actor* a) {
    if (auto* xl = a->extraList.GetByType<RE::ExtraLeveledCreature>(); xl && xl->originalBase) return xl->originalBase->GetFormID();
    auto* base = a->GetActorBase();
    return base ? base->GetFormID() : 0;
}

std::string NormalizeHold(std::string name) {
    if (name.starts_with("The ")) name.erase(0, 4);
    if (name.ends_with(" Hold")) name.erase(name.size() - 5);
    return name;
}

}  // namespace

std::string HoldOf(RE::TESObjectREFR* ref) {
    if (!ref) return {};
    for (auto* loc = ref->GetCurrentLocation(); loc; loc = loc->parentLoc) {
        if (loc->HasKeywordString("LocTypeHold")) {
            const char* n = loc->GetFullName();
            return NormalizeHold(n ? n : "");
        }
    }
    // Solstheim has no hold location: go by the worldspace.
    if (auto* ws = ref->GetWorldspace()) {
        const char* n = ws->GetFullName();
        if (n && std::string_view(n) == "Solstheim") return "Solstheim";
    }
    return {};
}

bool InTown(RE::TESObjectREFR* ref) {
    if (!ref) return false;
    for (auto* loc = ref->GetCurrentLocation(); loc; loc = loc->parentLoc) {
        if (loc->HasKeywordString("LocTypeCity") || loc->HasKeywordString("LocTypeTown") || loc->HasKeywordString("LocTypeSettlement")) return true;
        if (loc->HasKeywordString("LocTypeHold")) break;
    }
    return false;
}

gb::ActorInfo Describe(RE::Actor* a) {
    gb::ActorInfo info;
    if (!a) return info;
    info.gameRef = a->GetFormID();
    info.gameBase = SpawnBaseOf(a);
    if (const char* n = a->GetDisplayFullName()) info.gameName = n;
    info.factions = factions::KeysOf(a);
    info.race = RaceOf(a);
    auto* base = a->GetActorBase();
    info.female = base && base->GetSex() == RE::SEX::kFemale;
    info.unique = base && base->IsUnique();
    info.hold = HoldOf(a);
    return info;
}

namespace {

// A patron Power acting for an NPC: heal | restore:<AV> | spell:<ID> (on himself) | spell:<ID>@player | spell:<ID>@enemies.
void ActFor(RE::Actor* npc, const std::string& action) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!npc || !player || action.empty()) return;
    const auto colon = action.find(':');
    const std::string verb = action.substr(0, colon);
    std::string arg = colon == std::string::npos ? std::string{} : action.substr(colon + 1);
    auto* av = npc->AsActorValueOwner();
    auto avOf = [](const std::string& n) { return n == "Magicka" ? RE::ActorValue::kMagicka : n == "Stamina" ? RE::ActorValue::kStamina : RE::ActorValue::kHealth; };
    if (verb == "heal") {
        av->RestoreActorValue(RE::ActorValue::kHealth, av->GetPermanentActorValue(RE::ActorValue::kHealth));
    } else if (verb == "restore") {
        av->RestoreActorValue(avOf(arg), av->GetPermanentActorValue(avOf(arg)));
    } else if (verb == "spell") {
        std::string target = "self";
        if (const auto at = arg.find('@'); at != std::string::npos) {
            target = arg.substr(at + 1);
            arg.resize(at);
        }
        auto* spell = RE::TESForm::LookupByEditorID<RE::SpellItem>(arg);
        auto* caster = npc->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant);
        if (!spell || !caster) {
            spdlog::warn("patron: spell {} not found", arg);
            return;
        }
        if (target == "player") {
            caster->CastSpellImmediate(spell, false, player, 1.0f, false, 0.0f, npc);
        } else if (target == "enemies") {
            if (auto* lists = RE::ProcessLists::GetSingleton())
                for (auto& handle : lists->highActorHandles) {
                    auto a = handle.get();
                    if (a && a.get() != npc && !a->IsDead() && a->IsHostileToActor(npc) && a->GetPosition().GetDistance(npc->GetPosition()) < 2500.0f)
                        caster->CastSpellImmediate(spell, false, a.get(), 1.0f, false, 0.0f, npc);
                }
            if (npc->IsHostileToActor(player)) caster->CastSpellImmediate(spell, false, player, 1.0f, false, 0.0f, npc);
        } else {
            caster->CastSpellImmediate(spell, false, npc, 1.0f, false, 0.0f, npc);
        }
    } else {
        spdlog::warn("patron: unknown action '{}'", action);
        return;
    }
    spdlog::info("patron: {:08X} {}", npc->GetFormID(), action);
}

struct Rescue {
    RE::ActorHandle actor;
    std::string action, text;
};
std::vector<Rescue> g_rescues;  // main thread only (spawns and the ticker both run there)

class SkyrimGame final : public gb::GameApi {
public:
    void notify(const std::string& text) override { RE::SendHUDMessage::ShowHUDMessage(text.c_str()); }

    void setDisplayName(std::uint32_t gameRef, const std::string& name) override {
        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(gameRef)) a->SetDisplayName(name.c_str(), true);
    }

    void spawnNear(const gb::SpawnRequest& req, float minDist, float maxDist) override {
        // Framework stage: spawning needs per-outfit actor bases (a resolved table, see docs/DESIGN.md).
        // Until then, only people who were met in the world (gameBase known) can be brought back.
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* base = req.gameBase ? RE::TESForm::LookupByID<RE::TESBoundObject>(req.gameBase) : nullptr;
        if (!player || !base) {
            spdlog::info("spawn: skipped {} ({}): no actor base yet", req.displayName, req.outfitKey);
            return;
        }
        auto placed = player->PlaceObjectAtMe(base, false);
        auto* actor = placed ? placed->As<RE::Actor>() : nullptr;
        if (!actor) {
            spdlog::warn("spawn: PlaceObjectAtMe failed for {:08X}", req.gameBase);
            return;
        }
        // Out of sight, behind the player.
        const float angle = player->GetAngleZ() + RE::NI_PI + (static_cast<float>(std::rand() % 1000) / 1000.0f - 0.5f) * 1.6f;
        const float dist = (minDist + (maxDist - minDist) * static_cast<float>(std::rand() % 1000) / 1000.0f) * 70.0f;  // metres -> units
        auto pos = player->GetPosition();
        pos.x += std::sin(angle) * dist;
        pos.y += std::cos(angle) * dist;
        actor->SetPosition(pos, true);
        actor->SetDisplayName(req.displayName.c_str(), true);
        spdlog::info("spawn: {} ({}, hate {}) as {:08X}", req.displayName, req.outfitKey, gb::toString(req.hate), actor->GetFormID());
        if (!req.blessing.empty()) {
            ActFor(actor, req.blessing);
            if (!req.blessingText.empty()) RE::SendHUDMessage::ShowHUDMessage(req.blessingText.c_str());
        }
        if (!req.rescue.empty()) g_rescues.push_back({ actor->GetHandle(), req.rescue, req.rescueText });
        if (S().sim) S().sim->onSpawned(req.requestId, actor->GetFormID());
    }

    void log(const std::string& line) override { spdlog::info("sim: {}", line); }

    // A Power steps in. Every form is looked up by editor ID (checked against the masters with tools/list_records.py);
    // a missing one is logged and skipped, never guessed.
    void intervene(const gb::Intervention& iv) override {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return;
        const auto colon = iv.action.find(':');
        const std::string verb = iv.action.substr(0, colon);
        std::string arg = colon == std::string::npos ? std::string{} : iv.action.substr(colon + 1);
        auto avOf = [](const std::string& n) {
            return n == "Magicka" ? RE::ActorValue::kMagicka : n == "Stamina" ? RE::ActorValue::kStamina : RE::ActorValue::kHealth;
        };
        auto* av = player->AsActorValueOwner();
        if (verb == "heal") {
            av->RestoreActorValue(RE::ActorValue::kHealth, av->GetPermanentActorValue(RE::ActorValue::kHealth));
        } else if (verb == "restore") {
            av->RestoreActorValue(avOf(arg), av->GetPermanentActorValue(avOf(arg)));
        } else if (verb == "drain") {
            av->DamageActorValue(avOf(arg), av->GetActorValue(avOf(arg)) * 0.9f);
        } else if (verb == "spell") {
            const bool atEnemies = arg.ends_with("@enemies");
            if (atEnemies) arg.resize(arg.size() - 8);
            auto* spell = RE::TESForm::LookupByEditorID<RE::SpellItem>(arg);
            auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant);
            if (!spell || !caster) {
                spdlog::warn("intervene: spell {} not found ({})", arg, iv.power);
                return;
            }
            if (!atEnemies) {
                caster->CastSpellImmediate(spell, false, player, 1.0f, false, 0.0f, player);
            } else if (auto* lists = RE::ProcessLists::GetSingleton()) {
                int hit = 0;
                for (auto& handle : lists->highActorHandles) {
                    auto actor = handle.get();
                    if (!actor || actor.get() == player || actor->IsDead() || !actor->IsHostileToActor(player)) continue;
                    if (actor->GetPosition().GetDistance(player->GetPosition()) > 2500.0f) continue;  // ~35 m
                    caster->CastSpellImmediate(spell, false, actor.get(), 1.0f, false, 0.0f, player);
                    ++hit;
                }
                spdlog::info("intervene: {} on {} enemies", arg, hit);
            }
        } else if (verb == "unlock") {
            // Nocturnal opens the lock he is picking, and the lockpicking screen goes away.
            auto ref = events::LastLock().get();
            if (!ref || !ref->IsLocked()) return;
            if (auto* lock = ref->GetLock()) lock->SetLocked(false);
            if (auto* q = RE::UIMessageQueue::GetSingleton()) q->AddMessage(RE::LockpickingMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide, nullptr);
        } else if (verb == "relock") {
            auto ref = events::LastLock().get();
            if (!ref || ref->IsLocked()) return;
            if (auto* lock = ref->GetLock()) lock->SetLocked(true);
        } else if (verb == "loot") {
            // More in the chest. The container screen is usually already open and won't refresh, so the coin
            // goes straight to the player's purse (the text says it was found in there).
            auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(0x0000000F);
            const int n = arg.empty() ? 100 : std::max(1, std::atoi(arg.c_str()));
            if (gold) player->AddObjectToContainer(gold, nullptr, n, nullptr);
            RE::SendHUDMessage::ShowHUDMessage(std::format("{} gold added", n).c_str());
        } else if (verb == "unloot") {
            // The most valuable thing he just took from that container, gone. Quest items are never touched.
            const auto loot = events::RecentLoot();
            RE::TESBoundObject* best = nullptr;
            std::int32_t count = 0;
            auto inv = player->GetInventory();
            for (const auto& l : loot) {
                auto* obj = RE::TESForm::LookupByID<RE::TESBoundObject>(l.item);
                if (!obj) continue;
                auto it = inv.find(obj);
                if (it == inv.end() || it->second.first <= 0 || (it->second.second && it->second.second->IsQuestObject())) continue;
                if (!best || obj->GetGoldValue() * l.count > best->GetGoldValue() * count) {
                    best = obj;
                    count = std::min(l.count, it->second.first);
                }
            }
            if (!best) return;
            player->RemoveItem(best, count, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
            RE::SendHUDMessage::ShowHUDMessage(std::format("{} removed", best->GetName()).c_str());
        } else if (verb == "forget") {
            // Progress toward the next level in N skills, gone (levels themselves stay).
            static constexpr const char* kSkillNames[] = { "One-Handed", "Two-Handed", "Archery", "Block", "Smithing", "Heavy Armor",
                                                           "Light Armor", "Pickpocket", "Lockpicking", "Sneak", "Alchemy", "Speech",
                                                           "Alteration", "Conjuration", "Destruction", "Illusion", "Restoration", "Enchanting" };
            auto* skills = player->GetPlayerRuntimeData().skills;
            if (!skills || !skills->data) return;
            std::vector<std::size_t> learning;
            for (std::size_t i = 0; i < std::size(kSkillNames); ++i)
                if (skills->data->skills[i].xp > 0) learning.push_back(i);
            std::ranges::shuffle(learning, std::mt19937{ std::random_device{}() });
            const std::size_t n = std::min<std::size_t>(learning.size(), arg.empty() ? 5 : static_cast<std::size_t>(std::max(1, std::atoi(arg.c_str()))));
            std::string lost;
            for (std::size_t k = 0; k < n; ++k) {
                skills->data->skills[learning[k]].xp = 0;
                lost += (k ? ", " : "") + std::string{ kSkillNames[learning[k]] };
            }
            if (!lost.empty()) RE::SendHUDMessage::ShowHUDMessage(std::format("Forgotten: {}", lost).c_str());
        } else if (verb == "weather") {
            if (auto* w = RE::TESForm::LookupByEditorID<RE::TESWeather>(arg); w && RE::Sky::GetSingleton()) RE::Sky::GetSingleton()->SetWeather(w, false, true);
            else spdlog::warn("intervene: weather {} not found", arg);
        } else if (verb == "gold") {
            auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(0x0000000F);
            const int n = std::atoi(arg.c_str());
            if (gold && n > 0) player->AddObjectToContainer(gold, nullptr, n, nullptr);
            if (gold && n < 0) player->RemoveItem(gold, std::min(-n, player->GetGoldAmount()), RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
        } else if (verb == "item" || verb == "spawn") {
            const auto c2 = arg.find(':');
            const std::string id = arg.substr(0, c2);
            const int n = c2 == std::string::npos ? 1 : std::max(1, std::atoi(arg.c_str() + c2 + 1));
            auto* form = RE::TESForm::LookupByEditorID<RE::TESBoundObject>(id);
            if (!form) {
                spdlog::warn("intervene: {} {} not found ({})", verb, id, iv.power);
                return;
            }
            if (verb == "item") {
                player->AddObjectToContainer(form, nullptr, n, nullptr);
            } else {
                for (int k = 0; k < n; ++k) {
                    auto placed = player->PlaceObjectAtMe(form, false);
                    if (!placed) continue;
                    const float angle = player->GetAngleZ() + static_cast<float>(k) * 2.1f;  // around the player, a few metres out
                    auto pos = player->GetPosition();
                    pos.x += std::sin(angle) * 500.0f;
                    pos.y += std::cos(angle) * 500.0f;
                    if (auto* a = placed->As<RE::Actor>()) a->SetPosition(pos, true);
                    else placed->SetPosition(pos);
                }
            }
        } else {
            spdlog::warn("intervene: unknown action '{}' ({})", iv.action, iv.power);
            return;
        }
        spdlog::info("intervene: {} did {}", iv.power, iv.action);
    }
};

}  // namespace

std::unique_ptr<gb::GameApi> MakeGameApi() { return std::make_unique<SkyrimGame>(); }

// Favoured NPCs whose patron will step in once the player has them nearly beaten. Called by the ticker.
void TickRescues() {
    std::erase_if(g_rescues, [](const Rescue& r) {
        auto a = r.actor.get();
        if (!a || a->IsDead() || !a->Is3DLoaded()) return true;  // gone: the chance passed
        auto* av = a->AsActorValueOwner();
        const float maxHealth = av->GetPermanentActorValue(RE::ActorValue::kHealth);
        if (maxHealth <= 0 || av->GetActorValue(RE::ActorValue::kHealth) / maxHealth >= 0.25f) return false;
        ActFor(a.get(), r.action);
        if (!r.text.empty()) RE::SendHUDMessage::ShowHUDMessage(r.text.c_str());
        return true;
    });
}

}  // namespace grudge::people
