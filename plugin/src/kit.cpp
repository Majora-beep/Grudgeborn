// A spawned man's kit (core/src/world_kit.cpp): the weapon his style calls for and the heirloom some officers carry.
// Weapons come from the vanilla leveled lists, so they scale with the player's level and pick up whatever the load
// order's mods put in those lists; a man who already carries a weapon of the right kind keeps it (only what doesn't
// fit his style is added). An heirloom is resolved once from the vanilla enchanted lists, named, and reported back to
// the sim, which keeps the form so he carries the same blade every time.
//
// Runs before gear::Apply (gear-progression branch), which reads the right-hand weapon: kit decides the kind, gear the
// quality, and gear never replaces a weapon carrying a name (the heirloom).
//
// Every form here was checked against the masters (tools/list_records.py LVLI / SPEL / EQUP / AMMO, Skyrim.esm) and is
// looked up by its local id, never guessed: LItemWeapon<kind> 016577-0165B8 / 017024 / 017178, LItemEnchWeapon<kind>
// 04B585-04B587 / 08992E-089931 / 0AE748, EQUP RightHand 013F42 / LeftHand 013F43, AMMO IronArrow 01397D, KYWD
// WeapTypeWarhammer 06D930. Unverified in game: CalculateCurrentFormList on these lists from a spawn,
// the override name showing on the dropped weapon, the left-hand equip of a dual wielder.


#include "state.h"

#include "gb/backend.h"

#include <format>

namespace grudge::kit {
namespace {

// The lists, by kind (Skyrim.esm local ids). Plain lists: LItemWeaponSword..., enchanted: LItemEnchWeaponSword...
struct Lists {
    std::uint32_t plain, ench;
    RE::WEAPON_TYPE type;
};
Lists ListsFor(gb::Arm a) {
    switch (a) {
    case gb::Arm::Sword: return { 0x00016578, 0x0004B586, RE::WEAPON_TYPE::kOneHandSword };       // LItemWeaponSword / LItemEnchWeaponSword
    case gb::Arm::WarAxe: return { 0x00016579, 0x0004B587, RE::WEAPON_TYPE::kOneHandAxe };        // LItemWeaponWarAxe / LItemEnchWeaponWarAxe
    case gb::Arm::Mace: return { 0x00016577, 0x0004B585, RE::WEAPON_TYPE::kOneHandMace };         // LItemWeaponMace / LItemEnchWeaponMace
    case gb::Arm::Dagger: return { 0x00017178, 0x0008992F, RE::WEAPON_TYPE::kOneHandDagger };     // LItemWeaponDagger / LItemEnchWeaponDagger
    case gb::Arm::Greatsword: return { 0x0001657A, 0x00089930, RE::WEAPON_TYPE::kTwoHandSword };  // LItemWeaponGreatSword / LItemEnchWeaponGreatsword
    case gb::Arm::Battleaxe: return { 0x0001657C, 0x0008992E, RE::WEAPON_TYPE::kTwoHandAxe };     // LItemWeaponBattleAxe / LItemEnchWeaponBattleAxe
    case gb::Arm::Warhammer: return { 0x000165B8, 0x00089931, RE::WEAPON_TYPE::kTwoHandAxe };     // LItemWeaponWarhammer / LItemEnchWeaponWarhammer
    case gb::Arm::Bow: return { 0x00017024, 0x000AE748, RE::WEAPON_TYPE::kBow };                  // LItemWeaponBow / LItemEnchWeaponBow
    default: return { 0, 0, RE::WEAPON_TYPE::kHandToHandMelee };
    }
}

template <class T>
T* Skyrim(std::uint32_t local) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    return dh && local ? dh->LookupForm<T>(local, "Skyrim.esm") : nullptr;
}

// One item out of a leveled list at the player's level (sub-lists followed); nullptr if the list came up empty.
RE::TESBoundObject* Resolve(RE::TESLevItem* list) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto level = player ? player->GetLevel() : std::uint16_t{ 1 };
    for (int attempt = 0; list && attempt < 6; ++attempt) {
        RE::BSScrapArray<RE::CALCED_OBJECT> out;
        list->CalculateCurrentFormList(level, 1, out, 0, true);
        for (auto& c : out) {
            if (!c.form) continue;
            if (auto* sub = c.form->As<RE::TESLevItem>()) {  // a nested list the engine left unresolved
                if (auto* b = Resolve(sub)) return b;
                continue;
            }
            if (auto* b = c.form->As<RE::TESBoundObject>()) return b;
        }
    }
    return nullptr;
}

bool IsKind(RE::TESBoundObject* obj, gb::Arm arm) {
    auto* w = obj ? obj->As<RE::TESObjectWEAP>() : nullptr;
    if (!w) return false;
    if (arm == gb::Arm::Warhammer) return w->GetWeaponType() == RE::WEAPON_TYPE::kTwoHandAxe && w->HasKeywordString("WeapTypeWarhammer");
    if (arm == gb::Arm::Battleaxe) return w->GetWeaponType() == RE::WEAPON_TYPE::kTwoHandAxe && !w->HasKeywordString("WeapTypeWarhammer");
    return w->GetWeaponType() == ListsFor(arm).type;
}

// A weapon of that kind he already carries, if any.
RE::TESBoundObject* Carried(RE::Actor* a, gb::Arm arm) {
    for (auto& [obj, data] : a->GetInventory())
        if (data.first > 0 && IsKind(obj, arm)) return obj;
    return nullptr;
}

std::string EffectWord(RE::TESObjectWEAP* w) {
    auto* ench = w ? w->formEnchanting : nullptr;
    if (!ench || ench->effects.empty() || !ench->effects.front() || !ench->effects.front()->baseEffect) return "is enchanted";
    auto* e = ench->effects.front()->baseEffect;
    using AV = RE::ActorValue;
    using A = RE::EffectArchetypes::ArchetypeID;
    switch (e->data.resistVariable) {
    case AV::kResistFire: return "burns";
    case AV::kResistFrost: return "freezes";
    case AV::kResistShock: return "crackles with lightning";
    default: break;
    }
    switch (e->GetArchetype()) {
    case A::kAbsorb: return "drinks the life of those it cuts";
    case A::kDemoralize: return "fills men with terror";
    case A::kParalysis: return "paralyzes";
    case A::kTurnUndead: return "turns the dead";
    case A::kSoulTrap: return "traps souls";
    case A::kBanish: return "banishes daedra";
    case A::kCalm: return "calms those it strikes";
    default: break;
    }
    if (e->data.primaryAV == AV::kMagicka) return "drains magicka";
    if (e->data.primaryAV == AV::kStamina) return "saps stamina";
    return "is enchanted";
}

void Give(RE::Actor* a, RE::TESBoundObject* obj, int count, const char* name = nullptr) {
    RE::ExtraDataList* extra = nullptr;
    if (name && *name) {
        extra = new RE::ExtraDataList();
        extra->SetOverrideName(name);
    }
    a->AddObjectToContainer(obj, extra, count, nullptr);
}

// The extra data of the named copy he carries (his heirloom), so the engine equips that one and not a plain copy of
// the same base: gear.cpp (gear-progression) leaves a right-hand weapon with a name alone.
RE::ExtraDataList* NamedCopy(RE::Actor* a, RE::TESBoundObject* obj) {
    auto inv = a->GetInventory([obj](RE::TESBoundObject& o) { return &o == obj; });
    for (auto& [o, data] : inv)
        if (data.second && data.second->extraLists)
            for (auto* x : *data.second->extraLists)
                if (x && x->HasType(RE::ExtraDataType::kTextDisplayData)) return x;
    return nullptr;
}

// Equipped now (not queued), so whatever runs next in spawnNear (gear::Apply reads his right hand) sees it.
void EquipWeapon(RE::Actor* a, RE::TESBoundObject* obj, bool leftToo, bool named) {
    auto* eq = RE::ActorEquipManager::GetSingleton();
    if (!eq || !obj) return;
    RE::ExtraDataList* extra = named ? NamedCopy(a, obj) : nullptr;
    eq->EquipObject(a, obj, extra, 1, Skyrim<RE::BGSEquipSlot>(0x013F42), false, true, false, true);  // RightHand
    if (leftToo) eq->EquipObject(a, obj, nullptr, 1, Skyrim<RE::BGSEquipSlot>(0x013F43), false, true, false, true);  // LeftHand
}

}  // namespace

namespace {
void Arm(RE::Actor* a, const gb::SpawnRequest& req) {
    if (req.style == gb::Style::Mage) {
        // A mage's spells (SPEL, Skyrim.esm): Firebolt, Ice Spike, Lightning Bolt; a conjurer raises the dead and calls flame.
        std::vector<std::uint32_t> spells;
        switch (req.arm) {
        case gb::Arm::Fire: spells = { 0x012FD0 }; break;                // Firebolt
        case gb::Arm::Frost: spells = { 0x02B96C }; break;               // IceSpike
        case gb::Arm::Shock: spells = { 0x02DD29 }; break;               // LightningBolt
        case gb::Arm::Conjure: spells = { 0x07E8E1, 0x0204C3 }; break;   // RaiseZombie, ConjureFlameAtronach
        default: break;
        }
        for (auto id : spells)
            if (auto* s = Skyrim<RE::SpellItem>(id)) a->AddSpell(s);
        return;
    }
    const Lists l = ListsFor(req.arm);
    const bool dual = req.style == gb::Style::DualWield;
    RE::TESBoundObject* weapon = nullptr;
    // His heirloom, if he has one: the form he always carries, or one resolved from the enchanted list now.
    if (!req.heirloomName.empty()) {
        RE::TESBoundObject* h = req.heirloomForm ? RE::TESForm::LookupByID<RE::TESBoundObject>(req.heirloomForm) : nullptr;
        bool fresh = false;
        if (!h || !IsKind(h, req.arm)) {
            h = Resolve(Skyrim<RE::TESLevItem>(l.ench));
            fresh = h != nullptr;
        }
        if (h) {
            if (!NamedCopy(a, h)) Give(a, h, 1, req.heirloomName.c_str());  // his own body may carry it already
            weapon = h;
            if (fresh && S().sim) S().sim->heirloomResolved(req.person, h->GetFormID(), EffectWord(h->As<RE::TESObjectWEAP>()));
            spdlog::info("kit: {} carries {} ({:08X})", req.displayName, req.heirloomName, h->GetFormID());
        }
    }
    // Otherwise a weapon of his style: his own if he has one of that kind, else one from the leveled list.
    if (!weapon) weapon = Carried(a, req.arm);
    if (!weapon) {
        weapon = Resolve(Skyrim<RE::TESLevItem>(l.plain));
        if (weapon) Give(a, weapon, dual ? 2 : 1);
    } else if (dual && req.heirloomName.empty()) {
        int have = 0;
        for (auto& [obj, data] : a->GetInventory([weapon](RE::TESBoundObject& o) { return &o == weapon; })) have += data.first;
        if (have < 2) Give(a, weapon, 1);  // a second of the same for the off hand (once: his body is kept)
    }
    if (!weapon) {
        spdlog::warn("kit: no weapon for {} (style {})", req.displayName, static_cast<int>(req.style));
        return;
    }
    // An archer needs arrows: twenty iron ones if he carries none (AMMO IronArrow, 0001397D).
    if (req.style == gb::Style::Archer) {
        bool arrows = false;
        for (auto& [obj, data] : a->GetInventory()) arrows |= data.first > 0 && obj->Is(RE::FormType::Ammo);
        if (!arrows)
            if (auto* ammo = Skyrim<RE::TESAmmo>(0x01397D)) Give(a, ammo, 20);
    }
    EquipWeapon(a, weapon, dual && req.heirloomName.empty(), !req.heirloomName.empty());
}
}  // namespace

void Equip(RE::Actor* a, const gb::SpawnRequest& req) {
    if (!a || req.style == gb::Style::Unset) return;
    gear::WhenBuilt(a, [req](RE::Actor* x) { Arm(x, req); });
}

}  // namespace grudge::kit
