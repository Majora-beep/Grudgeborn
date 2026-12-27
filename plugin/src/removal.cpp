// Taking people and things out of the game (state.h removal, gb/removal.h).
#include "state.h"

namespace grudge::removal {
namespace {
gb::Removals g_going;
}

void Take(RE::TESObjectREFR* r) {
    if (!r || r->IsDeleted() || g_going.has(r->GetFormID())) return;
    r->Disable();
    g_going.add(r->GetFormID());
}

bool Going(const RE::TESObjectREFR* r) { return r && g_going.has(r->GetFormID()); }

std::vector<RE::FormID> Waiting() { return g_going.waiting(); }

void Tick() {
    for (const auto id : g_going.pass())
        if (auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(id); r && !r->IsDeleted()) r->SetDelete(true);
}

void Reset() { g_going.clear(); }

}  // namespace grudge::removal
