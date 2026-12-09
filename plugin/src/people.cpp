// Skyrim actors <-> the simulation's people, and the GameApi the simulation calls.
#include "state.h"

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
        if (S().sim) S().sim->onSpawned(req.requestId, actor->GetFormID());
    }

    void log(const std::string& line) override { spdlog::info("sim: {}", line); }

    // Wipe-out aftermath. Globals keep their editor IDs at runtime and are saved in the game's own save.
    void setGlobal(const std::string& editorId, float value) override {
        auto* g = RE::TESForm::LookupByEditorID<RE::TESGlobal>(editorId);
        if (!g) {
            spdlog::warn("global: {} not found", editorId);
            return;
        }
        spdlog::info("global: {} {} -> {}", editorId, g->value, value);
        g->value = value;
    }
};

}  // namespace

std::unique_ptr<gb::GameApi> MakeGameApi() { return std::make_unique<SkyrimGame>(); }

}  // namespace grudge::people
