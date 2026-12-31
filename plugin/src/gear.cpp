// Gear progression in game (docs/DESIGN.md "Gear"): a known person's actor wears his tier, his spoils and the player's
// things he took. Made to sit well with other mods:
//   * items come from data/gear.json by plugin + local ID (gear_forms.json), so no editor-ID lookups are needed;
//   * with iModdedGear, a piece may be any obtainable item of the load order with the tier's vanilla material keyword in
//     the same slot (armour packs and Requiem-style overhauls that tag their items join in); uniforms never do;
//   * a better piece the actor already wears (an NPC overhaul's outfit) is kept, unless the man has fallen on hard times;
//   * only the actor's own default-outfit pieces that were replaced are taken away (no duplicates on the corpse); the
//     player's things and anything he picked up are never touched;
//   * named game NPCs, followers, summons and the dead are left alone.
#include "state.h"

#include <fstream>
#include <mutex>
#include <unordered_set>

namespace grudge::gear {
namespace {

struct Settings {
    bool enabled = true;
    int modded = 1;          // 0: only the listed pieces; 1: about half the pieces from the load order's own items; 2: mostly
    bool downgrade = true;   // a man robbed or poor may lose a better piece the game gave him
    bool onLoad = true;      // re-dress known people when their actor loads in (camp men met before)
    bool trophies = true;    // equip the player's things a man wears as trophies
};
Settings g_set;

RE::TESForm* LookupFormString(const std::string& s) {
    const auto colon = s.rfind(':');
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (colon == std::string::npos || !dh) return nullptr;
    const auto id = static_cast<RE::FormID>(std::strtoul(s.c_str() + colon + 1, nullptr, 16));
    return dh->LookupForm(id, s.substr(0, colon));
}

// "Skyrim.esm:012E49", an editor ID in gear_forms.json, or (last resort, needs powerofthree's Tweaks) any editor ID.
RE::TESBoundObject* Resolve(const std::string& item) {
    static std::unordered_map<std::string, RE::TESBoundObject*> cache;
    if (auto it = cache.find(item); it != cache.end()) return it->second;
    RE::TESForm* f = nullptr;
    if (item.find(':') != std::string::npos) f = LookupFormString(item);
    else if (auto it = S().data.gear.forms.find(item); it != S().data.gear.forms.end()) f = LookupFormString(it->second);
    if (!f && item.find(':') == std::string::npos) f = RE::TESForm::LookupByEditorID(item);
    auto* b = f && f->IsBoundObject() ? static_cast<RE::TESBoundObject*>(f) : nullptr;
    if (!b) spdlog::warn("gear: {} not found", item);
    return cache[item] = b;
}

// ---- the load order's own items, by material keyword and slot ---------------------------------------------------------

// Slot class: an armour's main biped slot, or 100 + a weapon's type.
int SlotOf(RE::TESBoundObject* obj) {
    if (auto* a = obj->As<RE::TESObjectARMO>()) {
        using S = RE::BGSBipedObjectForm::BipedObjectSlot;
        const auto mask = a->GetSlotMask();
        for (S s : { S::kBody, S::kHead, S::kHair, S::kHands, S::kFeet, S::kShield })
            if (mask.any(s)) return static_cast<int>(s);
        return 0;
    }
    if (auto* w = obj->As<RE::TESObjectWEAP>()) return 100 + static_cast<int>(w->GetWeaponType());
    return -1;
}

std::unordered_map<RE::FormID, int> g_rank;                         // material keyword -> rank
std::map<std::pair<RE::FormID, int>, std::vector<RE::TESBoundObject*>> g_pool;  // (keyword, slot) -> items
std::unordered_map<std::string, RE::FormID> g_keyword;              // material keyword editor ID -> form

int RankOf(RE::TESBoundObject* obj) {
    auto* kf = obj ? obj->As<RE::BGSKeywordForm>() : nullptr;
    if (!kf) return -1;
    int best = -1;
    for (auto* kw : kf->GetKeywords())
        if (kw)
            if (auto it = g_rank.find(kw->GetFormID()); it != g_rank.end()) best = std::max(best, it->second);
    return best;
}

template <class T>
bool Enchanted(T* t) { return t->formEnchanting != nullptr; }

void BuildPool() {
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh) return;
    for (const auto& [kw, rank] : S().data.gear.materialRanks) {
        auto it = S().data.gear.forms.find(kw);
        auto* f = it != S().data.gear.forms.end() ? LookupFormString(it->second) : nullptr;
        if (!f) continue;
        g_rank[f->GetFormID()] = rank;
        g_keyword[kw] = f->GetFormID();
    }
    // Obtainable: dealt out by a leveled list or made at a forge. Uniques and quest pieces are neither.
    std::unordered_set<RE::FormID> obtainable;
    for (auto* lev : dh->GetFormArray<RE::TESLevItem>())
        if (lev)
            for (const auto& e : lev->entries)
                if (e.form) obtainable.insert(e.form->GetFormID());
    for (auto* cobj : dh->GetFormArray<RE::BGSConstructibleObject>())
        if (cobj && cobj->createdItem) obtainable.insert(cobj->createdItem->GetFormID());
    auto add = [&](RE::TESBoundObject* obj, RE::BGSKeywordForm* kf) {
        if (!obtainable.contains(obj->GetFormID()) || !obj->GetName() || !*obj->GetName()) return;
        const int slot = SlotOf(obj);
        if (slot <= 0) return;
        for (auto* kw : kf->GetKeywords())
            if (kw && g_rank.contains(kw->GetFormID())) g_pool[{ kw->GetFormID(), slot }].push_back(obj);
    };
    std::size_t n = 0;
    for (auto* a : dh->GetFormArray<RE::TESObjectARMO>())
        if (a && a->GetPlayable() && !Enchanted(a) && !a->templateArmor) {
            add(a, a);
            ++n;
        }
    for (auto* w : dh->GetFormArray<RE::TESObjectWEAP>())
        if (w && w->GetPlayable() && !Enchanted(w) && !w->templateWeapon) {
            add(w, w);
            ++n;
        }
    std::size_t items = 0;
    for (auto& [k, v] : g_pool) items += v.size();
    spdlog::info("gear: {} materials, {} (keyword, slot) pools holding {} obtainable items", g_rank.size(), g_pool.size(), items);
}

// A modded stand-in for this piece: any pool item of the same slot with one of the tier's materials.
RE::TESBoundObject* StandIn(RE::TESBoundObject* piece, const gb::Loadout& l, std::size_t index) {
    if (g_set.modded <= 0 || l.uniform || l.materials.empty() || !piece) return piece;
    const std::uint32_t roll = (l.seed ^ static_cast<std::uint32_t>(index * 2654435761u)) % 100;
    if (g_set.modded == 1 && roll >= 50) return piece;
    if (g_set.modded >= 2 && roll >= 85) return piece;
    const int slot = SlotOf(piece);
    std::vector<RE::TESBoundObject*> pool;
    for (const auto& kw : l.materials)
        if (auto k = g_keyword.find(kw); k != g_keyword.end())
            if (auto p = g_pool.find({ k->second, slot }); p != g_pool.end()) pool.insert(pool.end(), p->second.begin(), p->second.end());
    if (pool.empty()) return piece;
    return pool[(l.seed / 7 + index * 40503u) % pool.size()];
}

bool IsOutfitItem(RE::Actor* a, RE::TESBoundObject* obj) {
    auto inv = a->GetInventory([obj](RE::TESBoundObject& o) { return &o == obj; });
    for (auto& [o, data] : inv)
        if (data.second && data.second->extraLists)
            for (auto* x : *data.second->extraLists)
                if (x && x->HasType<RE::ExtraOutfitItem>()) return true;
    return false;
}

std::int32_t CountOf(RE::Actor* a, RE::TESBoundObject* obj) {
    auto inv = a->GetInventory([obj](RE::TESBoundObject& o) { return &o == obj; });
    auto it = inv.find(obj);
    return it == inv.end() ? 0 : it->second.first;
}

// A weapon in his right hand that carries its own name (an heirloom, plugin/src/kit.cpp on grudgeborn-menu, or a named
// piece from another mod): never replaced.
bool NamedWeaponInHand(RE::Actor* a) {
    auto* entry = a->GetEquippedEntryData(false);
    if (!entry || !entry->extraLists) return false;
    for (auto* x : *entry->extraLists)
        if (x && x->HasType<RE::ExtraTextDisplayData>()) return true;
    return false;
}

// His fighting style is the kind of weapon he already holds: a tier's weapon of another kind gives way to one of his
// kind with the tier's materials from the load order, or he keeps his own.
RE::TESBoundObject* OfHisKind(RE::Actor* a, RE::TESBoundObject* obj, const gb::Loadout& l, std::size_t index) {
    auto* weap = obj ? obj->As<RE::TESObjectWEAP>() : nullptr;
    auto* held = a->GetEquippedObject(false);
    auto* mine = held ? held->As<RE::TESObjectWEAP>() : nullptr;
    if (!weap || !mine || mine->GetWeaponType() == weap->GetWeaponType() || mine->GetWeaponType() == RE::WEAPON_TYPE::kHandToHandMelee) return obj;
    const int slot = 100 + static_cast<int>(mine->GetWeaponType());
    std::vector<RE::TESBoundObject*> pool;
    for (const auto& kw : l.materials)
        if (auto k = g_keyword.find(kw); k != g_keyword.end())
            if (auto p = g_pool.find({ k->second, slot }); p != g_pool.end()) pool.insert(pool.end(), p->second.begin(), p->second.end());
    if (pool.empty()) return nullptr;  // nothing of his kind at this tier: he keeps what he has
    return pool[(l.seed / 11 + index * 40503u) % pool.size()];
}

void Equip(RE::Actor* a, RE::TESBoundObject* obj) {
    if (auto* em = RE::ActorEquipManager::GetSingleton()) em->EquipObject(a, obj, nullptr, 1, nullptr, false, true, false, false);
}

// Pieces he no longer wears, taken off him some seconds later: the game may still have them waiting to be put on, and putting
// on what is gone crashed it (a player's logs, 2026-12-30: a Legion cart's soldiers, their own bracers).
struct Shed {
    RE::ActorHandle who;
    RE::TESBoundObject* piece = nullptr;
    std::chrono::steady_clock::time_point since;
};
std::vector<Shed> g_shed;  // main thread only
constexpr auto kSettle = 5s;

std::mutex g_loadedMx;  // the sink only queues (g_loaded, g_stoodAt); the rest is main-thread only
std::unordered_map<RE::FormID, std::chrono::steady_clock::time_point> g_stoodAt;  // when his body last loaded in

// His body stands, and has for this long (true when he has none, and none is being built).
bool Settled(RE::Actor* a, std::chrono::steady_clock::duration time) {
    std::lock_guard lock(g_loadedMx);
    const auto it = g_stoodAt.find(a->GetFormID());
    return it == g_stoodAt.end() || std::chrono::steady_clock::now() - it->second >= time;
}

void ShedOld() {
    const auto now = std::chrono::steady_clock::now();
    std::erase_if(g_shed, [&](const Shed& s) {
        auto p = s.who.get();
        auto* a = p.get();
        if (!a || a->IsDeleted()) return true;
        if (now - s.since < kSettle || (!a->IsDisabled() && now - s.since < 60s && (!a->Is3DLoaded() || !Settled(a, kSettle)))) return false;
        auto* armo = s.piece->As<RE::TESObjectARMO>();
        const int slot = SlotOf(s.piece);
        const bool on = armo && slot > 0 && slot < 100 && a->GetWornArmor(static_cast<RE::BGSBipedObjectForm::BipedObjectSlot>(slot)) == armo;
        if (!on && IsOutfitItem(a, s.piece)) a->RemoveItem(s.piece, 1, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
        return true;
    });
}

// Wear this piece unless he already wears something better there (kept, as the game or another mod dressed him).
// replaceAny: spoils and trophies go on whatever is there.
void Wear(RE::Actor* a, RE::TESBoundObject* obj, const gb::Loadout& l, bool replaceAny, int& added, int& removed) {
    RE::TESBoundObject* worn = nullptr;
    if (auto* armo = obj->As<RE::TESObjectARMO>()) {
        const int slot = SlotOf(obj);
        if (slot > 0 && slot < 100) worn = a->GetWornArmor(static_cast<RE::BGSBipedObjectForm::BipedObjectSlot>(slot));
        (void)armo;
    } else if (obj->As<RE::TESObjectWEAP>()) {
        if (NamedWeaponInHand(a)) return;  // his heirloom stays in his hand, trophy or not
        if (auto* eq = a->GetEquippedObject(false)) worn = eq->IsBoundObject() ? static_cast<RE::TESBoundObject*>(eq) : nullptr;
    }
    if (worn == obj) return;
    if (worn && !replaceAny) {
        const int wornRank = RankOf(worn);
        const bool hardTimes = l.downgrade && g_set.downgrade;
        if (wornRank > l.rank && !hardTimes) return;  // a better piece: keep it
    }
    if (CountOf(a, obj) <= 0) {
        a->AddObjectToContainer(obj, nullptr, 1, nullptr);
        ++added;
    }
    Equip(a, obj);
    // The default-outfit piece he no longer wears goes, so his corpse holds what he wore (and nothing twice).
    if (worn && worn->As<RE::TESObjectARMO>() && IsOutfitItem(a, worn)) {
        const auto h = a->GetHandle();
        if (std::ranges::none_of(g_shed, [&](const Shed& s) { return s.who == h && s.piece == worn; })) g_shed.push_back({ h, worn, std::chrono::steady_clock::now() });
        ++removed;
    }
}

// Outfits and gear wait until his body stands. The game builds it on a loader thread, which reads what he wears; changing
// that in the same moment could crash (a player's log, 2026-12-29: four Legion men on a cart dressed as they were placed).
struct Later {
    RE::ActorHandle who;
    std::function<void(RE::Actor*)> what;
    std::chrono::steady_clock::time_point since;
    bool stood = false;  // his body was there a pass ago
};
std::vector<Later> g_later;  // main thread only, in the order asked

void DressTheBuilt() {
    if (g_later.empty()) return;
    const auto now = std::chrono::steady_clock::now();
    std::vector<Later> due, wait;
    for (auto& l : g_later) {
        auto p = l.who.get();
        auto* a = p.get();
        if (!a || a->IsDead() || a->IsDeleted()) continue;
        const auto* cell = a->GetParentCell();
        const auto waited = now - l.since;
        // Out of the loaded world nothing is being built; and nobody is waited for without end.
        const bool ready = a->IsDisabled() || (a->Is3DLoaded() ? l.stood : waited > ((cell && cell->IsAttached()) ? 60s : 3s));
        l.stood = a->Is3DLoaded();
        (ready ? due : wait).push_back(std::move(l));
    }
    g_later = std::move(wait);
    for (auto& l : due)
        if (auto a = l.who.get()) l.what(a.get());
}

std::unordered_map<RE::FormID, std::uint32_t> g_applied;  // actor -> loadout revision applied this session
std::vector<RE::FormID> g_loaded;                         // actors that loaded in, waiting for the main thread

struct LoadSink final : RE::BSTEventSink<RE::TESObjectLoadedEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESObjectLoadedEvent* e, RE::BSTEventSource<RE::TESObjectLoadedEvent>*) override {
        if (e && e->loaded && RE::TESForm::LookupByID<RE::Actor>(e->formID)) {
            const auto now = std::chrono::steady_clock::now();
            std::lock_guard lock(g_loadedMx);
            if (g_stoodAt.size() > 400) std::erase_if(g_stoodAt, [&](const auto& kv) { return now - kv.second > 60s; });
            g_stoodAt[e->formID] = now;
            if (g_set.onLoad && g_set.enabled) g_loaded.push_back(e->formID);
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

bool LeaveAlone(RE::Actor* a) {
    if (a && standins::Is(a->GetFormID())) return true;
    if (!a || a->IsDead() || a == RE::PlayerCharacter::GetSingleton() || a->IsPlayerTeammate() || a->IsSummoned() || a->IsCommandedActor()) return true;
    return people::IsNamed(a);  // named game NPCs keep the game's (and other mods') look
}

void ReadIni() {
    auto in = config::Open();
    std::string line, section;
    auto trim = [](std::string s) {
        s.erase(0, s.find_first_not_of(" \t\r"));
        s.erase(s.find_last_not_of(" \t\r") + 1);
        return s;
    };
    while (std::getline(in, line)) {
        if (auto c = line.find_first_of(";#"); c != std::string::npos) line.erase(c);
        line = trim(line);
        if (line.empty()) continue;
        if (line.front() == '[') {
            section = trim(line.substr(1, line.find(']') - 1));
            continue;
        }
        const auto eq = line.find('=');
        if (eq == std::string::npos || (section != "Gear" && section != "Levels")) continue;
        const std::string key = trim(line.substr(0, eq)), val = trim(line.substr(eq + 1));
        const bool on = val == "1" || val == "true";
        if (section == "Levels") {  // skills and levels (core world_levels.cpp): read here with the gear, which they grow beside
            if (key == "bEnabled") S().settings.levelsEnabled = on;
            else if (key == "fPace") S().settings.levelPace = std::clamp(static_cast<float>(std::atof(val.c_str())), 0.0f, 10.0f);
            continue;
        }
        if (key == "bEnabled") g_set.enabled = on;
        else if (key == "fPace") S().settings.gearPace = std::clamp(static_cast<float>(std::atof(val.c_str())), 0.0f, 10.0f);
        else if (key == "iModdedGear") g_set.modded = std::clamp(std::atoi(val.c_str()), 0, 2);
        else if (key == "bDowngrade") g_set.downgrade = on;
        else if (key == "bOnLoad") g_set.onLoad = on;
        else if (key == "bEquipTrophies") g_set.trophies = on;
    }
    S().settings.gearEnabled = g_set.enabled;
}

}  // namespace

void LoadSettings() { ReadIni(); }

void PrepareData(gb::GearData& gear) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh || !gear.loaded) return;
    // A tier whose master isn't loaded ends its line there (Falmer without Dawnguard stop at honed blades).
    for (auto it = gear.lines.begin(); it != gear.lines.end();) {
        auto& tiers = it->second.tiers;
        for (std::size_t i = 0; i < tiers.size(); ++i) {
            const auto& req = tiers[i].requiresPlugin;
            if (!req.empty() && !dh->LookupLoadedModByName(req) && !dh->LookupLoadedLightModByName(req)) {
                spdlog::info("gear: line {} stops before '{}' ({} not loaded)", it->first, tiers[i].name, req);
                tiers.resize(i);
                break;
            }
        }
        if (tiers.empty()) it = gear.lines.erase(it);
        else ++it;
    }
    // Each line's own items as runtime ids: a uniform tells its own faction's armour by these.
    for (const auto& [key, line] : gear.lines) {
        auto& forms = gear.lineForms[key];
        for (const auto& t : line.tiers) {
            std::vector<std::string> pieces = t.items;
            for (const auto& [race, ps] : t.byRace) pieces.insert(pieces.end(), ps.begin(), ps.end());
            for (const auto& piece : pieces) {
                std::size_t start = 0;
                for (auto at = piece.find('|'); ; at = piece.find('|', start)) {
                    if (auto* obj = Resolve(piece.substr(start, at == std::string::npos ? std::string::npos : at - start))) forms.push_back(obj->GetFormID());
                    if (at == std::string::npos) break;
                    start = at + 1;
                }
            }
        }
    }
}

void Install() {
    BuildPool();
    if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
        static LoadSink sink;
        events->AddEventSink<RE::TESObjectLoadedEvent>(&sink);
    }
    spdlog::info("gear: enabled {} modded {} downgrade {} onLoad {} trophies {} pace {}", g_set.enabled, g_set.modded, g_set.downgrade, g_set.onLoad, g_set.trophies,
                 S().settings.gearPace);
}

namespace {
void DressNow(RE::Actor* a, const gb::Loadout& l) {
    if (!g_set.enabled || l.tier < 0 || LeaveAlone(a)) return;
    if (auto it = g_applied.find(a->GetFormID()); it != g_applied.end() && it->second == l.revision) return;
    int added = 0, removed = 0;
    std::unordered_set<RE::FormID> own;  // his faction's armour (uniforms wear nothing else)
    if (l.uniform)
        for (const auto& u : l.uniformItems)
            if (auto* obj = Resolve(u)) own.insert(obj->GetFormID());
    for (std::size_t i = 0; i < l.items.size(); ++i) {
        RE::TESBoundObject* obj = StandIn(Resolve(l.items[i]), l, i);
        if (!obj || (l.weaponsOnly && obj->As<RE::TESObjectARMO>())) continue;
        if (obj->As<RE::TESObjectWEAP>() && !(obj = OfHisKind(a, obj, l, i))) continue;
        Wear(a, obj, l, false, added, removed);
    }
    for (const auto& s : l.spoils)  // a rival's piece over his own (never for uniforms: the core gives them none)
        if (auto* obj = Resolve(s); obj && !l.uniform && !l.weaponsOnly) Wear(a, obj, l, true, added, removed);
    if (g_set.trophies)
        for (auto form : l.trophies)
            if (auto* obj = RE::TESForm::LookupByID<RE::TESBoundObject>(form); obj && CountOf(a, obj) > 0) {
                if (obj->As<RE::TESObjectARMO>() && (l.weaponsOnly || (l.uniform && !own.contains(form)))) continue;
                Wear(a, obj, l, true, added, removed);
            }
    g_applied[a->GetFormID()] = l.revision;
    spdlog::info("gear: {:08X} dressed in {} ({} tier {}): {} added, {} outfit pieces replaced", a->GetFormID(), l.tierName, l.line, l.tier, added, removed);
}
}  // namespace

void WhenBuilt(RE::Actor* a, std::function<void(RE::Actor*)> what) {
    if (!a) return;
    const auto h = a->GetHandle();
    const bool queued = std::ranges::any_of(g_later, [&](const Later& l) { return l.who == h; });  // each in its turn
    if (!queued && (a->IsDisabled() || (a->Is3DLoaded() && Settled(a, 1s)))) return what(a);  // just loaded in: a pass later
    g_later.push_back({ h, std::move(what), std::chrono::steady_clock::now(), a->Is3DLoaded() });
}

// Actor::SetDefaultOutfit, but by the outfit he was made in: his base is shared with others of his race and sex, and may
// have been given another by the time he is dressed.
void Wear(RE::Actor* a, RE::BGSOutfit* outfit) {
    auto* npc = a ? a->GetActorBase() : nullptr;
    if (!npc || !outfit) return;
    WhenBuilt(a, [outfit, made = npc->defaultOutfit](RE::Actor* x) {
        auto* base = x->GetActorBase();
        if (!base || (made == outfit && base->defaultOutfit == outfit)) return;
        if (made && made != outfit) x->RemoveOutfitItems(made);
        base->SetDefaultOutfit(outfit);
        x->InitInventoryIfRequired();
        if (!x->IsDisabled()) x->AddWornOutfit(outfit, true);
    });
}

void Apply(RE::Actor* a, const gb::Loadout& l) {
    if (!g_set.enabled || l.tier < 0 || LeaveAlone(a)) return;
    WhenBuilt(a, [l](RE::Actor* x) { DressNow(x, l); });
}

std::vector<RE::FormID> Pieces(const gb::Loadout& l) {
    std::vector<RE::FormID> out;
    if (!g_set.enabled || l.tier < 0) return out;
    for (std::size_t i = 0; i < l.items.size(); ++i)
        if (auto* obj = StandIn(Resolve(l.items[i]), l, i); obj && !(l.weaponsOnly && obj->As<RE::TESObjectARMO>())) out.push_back(obj->GetFormID());
    return out;
}

void EquipTrophies(std::uint32_t gameRef, const std::vector<gb::HeldItem>& items) {
    auto* a = RE::TESForm::LookupByID<RE::Actor>(gameRef);
    if (!g_set.enabled || !g_set.trophies || !a || a->IsDead()) return;
    for (const auto& h : items)
        if (h.worn)
            if (auto* obj = RE::TESForm::LookupByID<RE::TESBoundObject>(h.form); obj && CountOf(a, obj) > 0) {
                if (obj->As<RE::TESObjectWEAP>() && NamedWeaponInHand(a)) continue;  // not over his heirloom
                Equip(a, obj);
                spdlog::info("gear: {:08X} wears the player's {} as a trophy", gameRef, h.name);
            }
}

void Tick() {
    if (S().sim && S().worldReady) {
        ShedOld();
        DressTheBuilt();
    }
    std::vector<RE::FormID> ids;
    {
        std::lock_guard lock(g_loadedMx);
        if (g_loaded.empty() || !S().sim || !S().worldReady) return;
        ids.swap(g_loaded);
    }
    for (auto id : ids) {
        auto* a = RE::TESForm::LookupByID<RE::Actor>(id);
        if (!a || LeaveAlone(a)) continue;
        g_applied.erase(id);  // his outfit may have been put back on when his 3D loaded: dress him again
        // The game's own NPC (not one we placed, so nothing of ours was ever added): his real level and skills.
        if (id < 0xFF000000) people::ReportStats(a);
        if (auto l = S().sim->loadoutFor(id)) {
            Apply(a, *l);
            // A frame later, once he is dressed: what he carries trains his skills (world_levels.cpp).
            if (auto* tasks = SKSE::GetTaskInterface())
                tasks->AddTask([h = a->GetHandle()] { if (auto p = h.get()) people::ReportEquipment(p.get()); });
        }
    }
}

void Reset() {
    g_later.clear();
    g_shed.clear();
    g_applied.clear();
    std::lock_guard lock(g_loadedMx);
    g_stoodAt.clear();
    g_loaded.clear();
}

}  // namespace grudge::gear
