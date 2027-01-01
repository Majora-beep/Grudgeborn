// Where somebody can be put down: on the floor and on this side of the walls. Men placed "35 m behind the player" stood in
// the hillside outdoors, and indoors beyond the walls, where they fell out of the world. Rays as in intro.cpp / rites.cpp.
// Main thread only.
#include "state.h"

#include <algorithm>
#include <cmath>

namespace grudge::ground {
namespace {

std::optional<RE::NiPoint3> Ray(const RE::NiPoint3& from, const RE::NiPoint3& to) {
    auto* pc = RE::PlayerCharacter::GetSingleton();
    auto* cell = pc ? pc->GetParentCell() : nullptr;
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    if (!world || from.GetDistance(to) < 1.0f) return std::nullopt;
    RE::CFilter filter;
    pc->GetCollisionFilterInfo(filter);  // his own group: his body is not in the way
    filter.filter = (filter.filter & ~0x7Fu) | static_cast<std::uint32_t>(RE::COL_LAYER::kLOS);
    RE::bhkPickData pick;
    const float k = RE::bhkWorld::GetWorldScale();
    pick.rayInput.from = from * k;
    pick.rayInput.to = to * k;
    pick.rayInput.filterInfo = filter;
    RE::BSReadLockGuard lock(world->worldLock);
    world->PickObject(pick);
    if (!pick.rayOutput.HasHit()) return std::nullopt;
    return from + (to - from) * pick.rayOutput.hitFraction;
}

}  // namespace

bool Indoors(RE::TESObjectREFR* r) {
    auto* cell = r ? r->GetParentCell() : nullptr;
    return cell && cell->IsInteriorCell();
}

RE::FormID Space(RE::TESObjectREFR* r) { return Indoors(r) ? r->GetParentCell()->GetFormID() : 0; }

RE::NiPoint3 Under(const RE::NiPoint3& at) {
    RE::NiPoint3 p = at;
    float land = at.z;
    auto* tes = RE::TES::GetSingleton();
    const bool known = tes && tes->GetLandHeight({ at.x, at.y, at.z + 2000.0f }, land) && std::abs(land - at.z) < 2500.0f;
    if (known) p.z = std::max(land, at.z);  // a hill: on top of it; a bridge or a paved yard: the ray finds it above the land
    const float down = known ? std::min(land, at.z) : at.z - 800.0f;
    if (const auto hit = Ray({ p.x, p.y, p.z + 130.0f }, { p.x, p.y, down - 60.0f })) return { hit->x, hit->y, hit->z + 4.0f };
    if (known) p.z = land + 4.0f;
    return p;
}

std::optional<RE::NiPoint3> Inside(RE::TESObjectREFR* from, float heading, float reach) {
    if (!from) return std::nullopt;
    const auto at = from->GetPosition();
    const RE::NiPoint3 chest{ at.x, at.y, at.z + 80.0f };
    const RE::NiPoint3 to{ at.x + std::sin(heading) * (reach + 50.0f), at.y + std::cos(heading) * (reach + 50.0f), chest.z };
    const auto wall = Ray(chest, to);
    const float free = (wall ? chest.GetDistance(*wall) : reach + 50.0f) - 50.0f;
    if (free < 110.0f) return std::nullopt;  // no room that way
    const RE::NiPoint3 p{ at.x + std::sin(heading) * free, at.y + std::cos(heading) * free, chest.z };
    const auto floor = Ray(p, { p.x, p.y, at.z - 250.0f });
    if (!floor) return std::nullopt;
    return RE::NiPoint3{ floor->x, floor->y, floor->z + 4.0f };
}

std::optional<Gate> GateNear(RE::TESObjectREFR* from, float reach) {
    auto* tes = RE::TES::GetSingleton();
    if (!tes || !from) return std::nullopt;
    std::optional<Gate> best;
    float least = reach;
    tes->ForEachReferenceInRange(from, reach, [&](RE::TESObjectREFR* r) {
        constexpr auto next = RE::BSContainer::ForEachResult::kContinue;
        if (!r || r->IsDisabled() || r->IsDeleted() || !r->GetBaseObject() || r->GetBaseObject()->GetFormType() != RE::FormType::Door) return next;
        const auto* there = r->extraList.GetByType<RE::ExtraTeleport>();
        auto other = there && there->teleportData ? there->teleportData->linkedDoor.get() : RE::TESObjectREFRPtr{};
        const auto* back = other ? other->extraList.GetByType<RE::ExtraTeleport>() : nullptr;
        if (!back || !back->teleportData) return next;
        const float d = from->GetPosition().GetDistance(r->GetPosition());
        if (d >= least) return next;
        least = d;
        best = Gate{ r->GetHandle(), back->teleportData->position };  // where the door puts whoever comes in by it
        return next;
    });
    return best;
}

}  // namespace grudge::ground
