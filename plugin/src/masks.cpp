// Masks and hoods hide who the player is (INI [Masks]). A mask or a masked hood hides him always; an open hood from
// farther off, or in the dark; a closed helmet only if the player asks for it, or hardly anyone in heavy armour would ever
// make a nemesis. Who has seen the face go under the mask, or the mask come off, isn't fooled. What a man makes of a masked
// stranger is the core's (World::maskedWrong).
#include "state.h"

#include <algorithm>
#include <cctype>
#include <unordered_set>

namespace grudge::masks {
namespace {

enum class Cover { None, Helmet, Hood, Mask };

constexpr float kHoodNear = 700.0f;       // ~10 m: closer than this an open hood hides nothing
constexpr float kHoodNearDark = 280.0f;   // ~4 m, at night
constexpr float kSeesChange = 2500.0f;    // ~35 m: he sees a mask come off, or go on

std::unordered_set<RE::FormID> g_know;    // saw the face and the mask together (main thread writes, a sink reads)
std::mutex g_mutex;
bool g_covered = false, g_first = true;
int g_pass = 0;

RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }

// By the file of its model: that is the same in every language, and names what the thing is (Armor\DBArmor\DBArmorHood,
// DLC02\Armor\AcolyteMasks). Checked over the game's own head pieces, 2026-12-30.
Cover CoverOf(const RE::TESObjectARMO* armo) {
    if (!armo) return Cover::None;
    if (armo->HasKeywordString("OCF_HeadTypeMask") || armo->HasKeywordString("OCF_HeadTypeMask_Full") || armo->HasKeywordString("OCF_HeadTypeHoodMasked")) return Cover::Mask;
    using Slot = RE::BGSBipedObjectForm::BipedObjectSlot;
    const bool face = armo->GetSlotMask().any(Slot::kHead, Slot::kModMouth);
    Cover best = face ? Cover::Helmet : Cover::None;
    for (const auto* addon : armo->armorAddons) {
        const char* model = addon ? addon->bipedModels[0].GetModel() : nullptr;
        if (!model) continue;
        std::string m = model;
        std::ranges::transform(m, m.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const auto has = [&](std::string_view w) { return m.find(w) != std::string::npos; };
        if (has("maskless")) best = std::max(best, Cover::Hood);
        else if (has("mask") || has("cowl") || has("dragonpriesthelm") || (has("hood") && (face || has("dbarmorhood")))) return Cover::Mask;
        else if (has("hood")) best = std::max(best, Cover::Hood);
    }
    return best;
}

Cover Worn(RE::Actor* a) {
    using Slot = RE::BGSBipedObjectForm::BipedObjectSlot;
    Cover best = Cover::None;
    for (const Slot slot : { Slot::kHead, Slot::kHair, Slot::kModMouth, Slot::kCirclet }) best = std::max(best, CoverOf(a->GetWornArmor(slot)));
    return best;
}

bool Dark() {
    auto* cell = Player()->GetParentCell();
    if (cell && cell->IsInteriorCell()) return false;
    const auto* cal = RE::Calendar::GetSingleton();
    const float hour = cal ? cal->GetHour() : 12.0f;
    return hour >= 21.0f || hour < 5.0f;
}

}  // namespace

bool HidesFrom(RE::Actor* seer) {
    const int mode = S().settings.masks;
    auto* player = Player();
    if (mode <= 0 || !seer || !player) return false;
    const Cover c = Worn(player);
    if (c == Cover::None || (c == Cover::Helmet && mode < 2)) return false;
    {
        std::lock_guard lock(g_mutex);
        if (g_know.contains(seer->GetFormID())) return false;
    }
    if (c != Cover::Hood) return true;
    return seer->GetPosition().GetDistance(player->GetPosition()) > (Dark() ? kHoodNearDark : kHoodNear);
}

// Twice a second: the mask went on, or came off, and somebody was looking.
void Tick() {
    const int mode = S().settings.masks;
    auto* player = Player();
    if (mode <= 0 || !player || !S().sim || ++g_pass % 2) return;
    const Cover c = Worn(player);
    const bool covered = c == Cover::Mask || (c == Cover::Helmet && mode >= 2);
    const bool changed = covered != g_covered && !g_first;
    g_covered = covered;
    g_first = false;
    if (!changed) return;
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return;
    int saw = 0;
    for (auto& h : lists->highActorHandles) {
        auto p = h.get();
        RE::Actor* a = p.get();
        if (!a || a == player || a->IsDead() || people::Creature(a) || a->GetPosition().GetDistance(player->GetPosition()) > kSeesChange) continue;
        bool dummy = false;
        if (a->RequestDetectionLevel(player) <= 0 || !a->HasLineOfSight(player, dummy)) continue;
        {
            std::lock_guard lock(g_mutex);
            if (g_know.size() > 200) g_know.clear();
            g_know.insert(a->GetFormID());
        }
        if (!covered) S().sim->maskOff(a->GetFormID());  // so that's who it was
        ++saw;
    }
    if (saw) spdlog::info("masks: his face goes {}, and {} saw it", covered ? "under a mask" : "bare", saw);
}

void Reset() {
    std::lock_guard lock(g_mutex);
    g_know.clear();
    g_first = true;
}

}  // namespace grudge::masks
