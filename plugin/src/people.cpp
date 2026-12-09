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

}  // namespace

bool IsFollower(RE::Actor* a) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!a || a == player || a->IsDead() || a->IsSummoned() || a->IsCommandedActor()) return false;
    if (a->IsPlayerTeammate()) return true;
    static auto* current = RE::TESForm::LookupByEditorID<RE::TESFaction>("CurrentFollowerFaction");
    return current && a->IsInFaction(current);
}

gb::FollowerInfo DescribeFollower(RE::Actor* a) {
    gb::FollowerInfo f;
    if (!a) return f;
    f.gameRef = a->GetFormID();
    auto* base = a->GetActorBase();
    f.gameBase = base ? base->GetFormID() : 0;
    f.name = a->GetDisplayFullName() ? a->GetDisplayFullName() : "";
    f.female = base && base->GetSex() == RE::SEX::kFemale;
    if (auto* loc = a->GetCurrentLocation(); loc && loc->GetName() && *loc->GetName()) f.where = loc->GetName();
    else f.where = HoldOf(a);
    return f;
}

std::string PlaceOf(RE::TESObjectREFR* ref) {
    for (auto* loc = ref ? ref->GetCurrentLocation() : nullptr; loc; loc = loc->parentLoc)
        if ((loc->HasKeywordString("LocTypeCity") || loc->HasKeywordString("LocTypeTown")) && loc->GetName() && *loc->GetName()) return loc->GetName();
    return HoldOf(ref);
}

float HealthFraction(RE::Actor* a) {
    auto* av = a ? a->AsActorValueOwner() : nullptr;
    if (!av) return 1.0f;
    const float max = av->GetPermanentActorValue(RE::ActorValue::kHealth);
    return max > 0 ? av->GetActorValue(RE::ActorValue::kHealth) / max : 1.0f;
}

namespace {

class SkyrimGame final : public gb::GameApi {
public:
    void notify(const std::string& text) override { RE::SendHUDMessage::ShowHUDMessage(text.c_str()); }

    // A witness reached the guards: add to that hold's bounty. The hold's crime faction comes from its outfit in
    // outfits.json (hold_* outfits list their crime faction first).
    void addBounty(const std::string& hold, int gold, bool violent) override {
        for (const auto& def : S().data.outfits) {
            const auto& o = def.outfit;
            if (o.key.rfind("hold_", 0) != 0 || o.holds.size() != 1 || o.holds[0] != hold || o.gameFactions.empty()) continue;
            if (auto* f = RE::TESForm::LookupByEditorID<RE::TESFaction>(o.gameFactions[0])) {
                f->ModCrimeGold(gold, violent);
                spdlog::info("bounty: +{} in {} ({})", gold, hold, o.gameFactions[0]);
            }
            return;
        }
    }

    void setDisplayName(std::uint32_t gameRef, const std::string& name) override {
        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(gameRef)) a->SetDisplayName(name.c_str(), true);
    }

    void spawnNear(const gb::SpawnRequest& req, float minDist, float maxDist) override {
        // Framework stage: spawning needs per-outfit actor bases (a resolved table, see docs/DESIGN.md).
        // Until then, only people who were met in the world (gameBase known) can be brought back.
        auto* player = RE::PlayerCharacter::GetSingleton();
        // A debtor already in the world comes himself, from behind the player.
        if (req.existingRef) {
            auto* existing = RE::TESForm::LookupByID<RE::Actor>(req.existingRef);
            if (player && existing && !existing->IsDead() && !existing->IsDisabled()) {
                existing->MoveTo(player);
                const float angle = player->GetAngleZ() + RE::NI_PI;
                auto pos = player->GetPosition();
                pos.x += std::sin(angle) * minDist * 70.0f;
                pos.y += std::cos(angle) * minDist * 70.0f;
                existing->SetPosition(pos, true);
                if (req.ally) favors::MakeAlly(existing);
                else if (req.aid) favors::JoinAid(existing, true);
                spdlog::info("spawn: {} brought in as {:08X}", req.displayName, existing->GetFormID());
                if (S().sim) S().sim->onSpawned(req.requestId, existing->GetFormID());
                return;
            }
        }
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
        if (!req.displayName.empty()) actor->SetDisplayName(req.displayName.c_str(), true);
        // His fights with the player left their mark: strength up or down, and the injuries he carries.
        if (auto* av = actor->AsActorValueOwner()) {
            auto mod = [&](RE::ActorValue v, float by) { av->SetActorValue(v, std::max(0.0f, av->GetBaseActorValue(v) + by)); };
            const float health = av->GetBaseActorValue(RE::ActorValue::kHealth);
            mod(RE::ActorValue::kHealth, health * 0.1f * static_cast<float>(req.might));
            for (auto skill : { RE::ActorValue::kOneHanded, RE::ActorValue::kTwoHanded, RE::ActorValue::kArchery, RE::ActorValue::kBlock })
                mod(skill, 5.0f * static_cast<float>(req.might));
            if (req.injuries & gb::ILimp) mod(RE::ActorValue::kSpeedMult, -20);
            if (req.injuries & gb::IMaimedHand) { mod(RE::ActorValue::kOneHanded, -10); mod(RE::ActorValue::kTwoHanded, -10); }
            if (req.injuries & gb::IOneEye) mod(RE::ActorValue::kArchery, -15);
        }
        if (req.ally) favors::MakeAlly(actor);
        else if (req.aid) favors::JoinAid(actor, true);
        spdlog::info("spawn: {} ({}, hate {}) as {:08X}", req.displayName, req.outfitKey, gb::toString(req.hate), actor->GetFormID());
        // He came for a follower: go for him. A follower who wants him dead goes for him too.
        // (Unverified in game: StartCombat on a freshly placed actor may need a frame or two to stick.)
        if (auto* target = req.targetRef ? RE::TESForm::LookupByID<RE::Actor>(req.targetRef) : nullptr; target && !target->IsDead()) actor->StartCombat(target);
        if (auto* avenger = req.avengerRef ? RE::TESForm::LookupByID<RE::Actor>(req.avengerRef) : nullptr; avenger && !avenger->IsDead()) avenger->StartCombat(actor);
        if (S().sim) S().sim->onSpawned(req.requestId, actor->GetFormID());
    }

    void log(const std::string& line) override { spdlog::info("sim: {}", line); }

    void giveGold(int amount) override {
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(0xF);  // Gold001
        if (player && gold && amount > 0) player->AddObjectToContainer(gold, nullptr, amount, nullptr);
    }
};

}  // namespace

std::unique_ptr<gb::GameApi> MakeGameApi() { return std::make_unique<SkyrimGame>(); }

}  // namespace grudge::people
