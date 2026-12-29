// The player's deeds the world notices: crimes and who saw them, intimidation and bribes, coin, gifts and rounds of
// drinks, healing, rescues, cleared camps. Event sinks only gather facts; scanning for witnesses or bystanders runs
// as an SKSE task on the main thread.
#include "state.h"

#include <unordered_set>

namespace grudge::reputation {
namespace {

constexpr RE::FormID kPlayer = 0x14, kGold = 0xF;

bool InFaction(RE::Actor* a, const char* editorID) {
    auto* f = RE::TESForm::LookupByEditorID<RE::TESFaction>(editorID);
    return a && f && a->IsInFaction(f);
}
using people::Creature;
bool Bystander(RE::Actor* a) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    return a && a != player && !a->IsDead() && !Creature(a) && !people::IsFollower(a) && !a->IsCommandedActor() && !a->IsSummoned();
}
RE::Actor* Speaker() {
    auto* mtm = RE::MenuTopicManager::GetSingleton();
    if (!mtm) return nullptr;
    auto ref = mtm->speaker.get();
    if (!ref) ref = mtm->lastSpeaker.get();
    return ref ? ref->As<RE::Actor>() : nullptr;
}
bool MenuOpen(std::string_view name) {
    auto* ui = RE::UI::GetSingleton();
    return ui && ui->IsMenuOpen(name);
}
// Loaded bystanders within `radius` units of the player, nearest first.
std::vector<RE::Actor*> Around(float radius, std::size_t max) {
    std::vector<std::pair<float, RE::Actor*>> found;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!player || !lists) return {};
    const auto pos = player->GetPosition();
    for (auto& h : lists->highActorHandles) {
        auto a = h.get();
        if (!a || !Bystander(a.get())) continue;
        const float d = a->GetPosition().GetDistance(pos);
        if (d <= radius) found.emplace_back(d, a.get());
    }
    std::ranges::sort(found, {}, &std::pair<float, RE::Actor*>::first);
    std::vector<RE::Actor*> out;
    for (auto& [d, a] : found)
        if (out.size() < max) out.push_back(a);
    return out;
}
void Main(std::function<void()> fn) {
    if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask(std::move(fn));
}
bool Throttle(RE::FormID key, std::chrono::seconds gap) {
    static std::mutex m;
    static std::unordered_map<RE::FormID, std::chrono::steady_clock::time_point> last;
    std::lock_guard lock(m);
    const auto now = std::chrono::steady_clock::now();
    auto& t = last[key];
    if (now - t < gap) return false;
    t = now;
    return true;
}

// Who saw it: bystanders near the player who detect him, except the guards (they are the law already) and anyone
// fighting him. Each gets his own reaction in the sim.
void ScanWitnesses(gb::Crime crime) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return;
    const std::string place = people::PlaceOf(player), hold = people::HoldOf(player);
    int n = 0;
    for (auto* a : Around(2500.0f, 8)) {
        if (InFaction(a, "IsGuardFaction")) continue;
        if (a->IsInCombat() && a->GetActorRuntimeData().currentCombatTarget.get().get() == player) continue;
        if (a->RequestDetectionLevel(player) <= 0) continue;
        gb::GameEvent ev{ gb::GameEvent::Kind::Witnessed, people::Describe(a) };
        ev.crime = crime;
        ev.place = place;
        ev.ctx.hold = hold;
        events::Push(std::move(ev));
        ++n;
    }
    spdlog::info("crime: {} at {} ({} witnesses)", gb::toString(crime), place, n);
    alignment::Deed(std::string(gb::alignCrimeKey(crime)), n);  // reputation: once per crime, seen or not
}

int Onlookers();

// ---- his own people, the dead, and the running (docs/DESIGN.md "Reputation", 2026-12-28) ----
constexpr RE::FormID kMarried = 0x000C6472;         // Skyrim.esm PlayerMarriedFaction
constexpr RE::FormID kAdoptedFaction = 0x000183A8;  // HearthFires.esm BYOHRelationshipAdoptionChildOwnedFaction
constexpr RE::FormID kAdoption = 0x000042B4;        // HearthFires.esm BYOHRelationshipAdoption (its aliases Child1, Child2)

std::mutex g_ownMutex;
std::unordered_set<RE::FormID> g_followed;               // followers whose dying has begun: dead, they follow no one
std::unordered_map<RE::FormID, int> g_slain;             // by Location: enemies his side killed there since the game was loaded

bool Family(RE::Actor* a) {
    static auto* married = RE::TESForm::LookupByID<RE::TESFaction>(kMarried);
    auto* dh = RE::TESDataHandler::GetSingleton();
    static auto* children = dh ? dh->LookupForm<RE::TESFaction>(kAdoptedFaction, "HearthFires.esm") : nullptr;
    return a && ((married && a->IsInFaction(married)) || (children && a->IsInFaction(children)));
}
std::string NameOf(RE::Actor* a) {
    const char* n = a ? a->GetDisplayFullName() : nullptr;
    return n && *n ? gb::utf8(n) : std::string("someone");
}
// A person, not a draugr or a beast: whose raising or soul people mind.
bool Folk(RE::Actor* a) { return a && !Creature(a) && a->HasKeywordString("ActorTypeNPC") && !a->HasKeywordString("ActorTypeUndead"); }
// Dark magic only counts when somebody watches (he pays for it in the end, but nobody can tell).
void DarkArt(const char* key, RE::FormID gap) {
    Main([key, gap] {
        const int n = Onlookers();
        if (n > 0 && Throttle(gap, 60s)) alignment::Deed(key, n);
    });
}
struct SoulSink : RE::BSTEventSink<RE::SoulsTrapped::Event> {
    RE::BSEventNotifyControl ProcessEvent(const RE::SoulsTrapped::Event* e, RE::BSTEventSource<RE::SoulsTrapped::Event>*) override {
        if (e && e->trapper && e->trapper->GetFormID() == kPlayer && Folk(e->target)) DarkArt("trapped_soul", 0x10000002u);
        return RE::BSEventNotifyControl::kContinue;
    }
};
// What clearing this place is worth: how many were in there, and how hard (2026-12-28: a crypt of thirty counted as a camp of three).
int Worth(RE::BGSLocation* loc) {
    int slain = 0;
    {
        std::lock_guard lock(g_ownMutex);
        if (auto it = g_slain.find(loc->GetFormID()); it != g_slain.end()) slain = it->second, g_slain.erase(it);
    }
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cell = player->GetParentCell();
    auto* zone = cell ? cell->extraList.GetEncounterZone() : nullptr;
    const int level = zone ? std::max<int>(zone->gameData.zoneLevel, zone->data.minLevel) : player->GetLevel();
    const int worth = std::clamp(4 + slain + level / 4, 5, 30);
    spdlog::info("reputation: {} cleared: {} slain, level {}: worth {}", loc->GetName() ? loc->GetName() : "?", slain, level, worth);
    return worth;
}

struct StatsSink : RE::BSTEventSink<RE::TESTrackedStatsEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESTrackedStatsEvent* e, RE::BSTEventSource<RE::TESTrackedStatsEvent>*) override {
        if (!e || e->stat.empty()) return RE::BSEventNotifyControl::kContinue;
        const std::string_view stat = e->stat.c_str();
        // Skyrim's own crime statistics (vanilla stat names; unverified across every version).
        static const std::pair<std::string_view, gb::Crime> crimes[]{ { "Murders", gb::Crime::Murder }, { "Assaults", gb::Crime::Assault },
                                                                      { "Items Stolen", gb::Crime::Theft }, { "Pockets Picked", gb::Crime::Pickpocket },
                                                                      { "Trespasses", gb::Crime::Trespass }, { "Horses Stolen", gb::Crime::HorseTheft } };
        for (auto& [name, crime] : crimes)
            if (stat == name) {
                const gb::Crime c = crime;
                Main([c] { ScanWitnesses(c); });
                return RE::BSEventNotifyControl::kContinue;
            }
        if (stat == "Necks Bitten") {
            // A vampire feeding: who saw it (guards too: they are people), for reputation.
            Main([] {
                alignment::Deed("feed", Onlookers());
            });
            return RE::BSEventNotifyControl::kContinue;
        }
        if (stat == "Intimidations" || stat == "Bribes") {
            const bool bribe = stat == "Bribes";
            Main([bribe] {
                auto* who = Speaker();
                if (!who || !Bystander(who)) return;
                if (!bribe) alignment::Threat(who);  // reputation: "I know who you are..."
                gb::GameEvent ev{ bribe ? gb::GameEvent::Kind::Bribed : gb::GameEvent::Kind::Intimidated, people::Describe(who) };
                ev.place = people::PlaceOf(who);
                events::Push(std::move(ev));
            });
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

// Coin to a beggar (charity), a round at the inn (a drink for everyone near), gifts.
struct ContainerSink : RE::BSTEventSink<RE::TESContainerChangedEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* e, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override {
        if (!e || e->oldContainer != kPlayer || MenuOpen(RE::BarterMenu::MENU_NAME) || MenuOpen(RE::ContainerMenu::MENU_NAME)) return RE::BSEventNotifyControl::kContinue;
        const bool gold = e->baseObj == kGold;
        const RE::FormID to = e->newContainer;
        const int count = e->itemCount;
        Main([gold, to, count] {
            if (gold && to == 0 && MenuOpen(RE::DialogueMenu::MENU_NAME)) {
                auto* who = Speaker();
                if (!who || !Bystander(who)) return;
                if (InFaction(who, "JobPriestFaction") && count >= 25 && Throttle(who->GetFormID() ^ 0x20000000u, 60s)) {
                    alignment::TempleGift(count);  // reputation: atonement at the temple
                } else if (InFaction(who, "FavorJobsBeggarsFaction") || InFaction(who, "DLC2RRBeggarFaction")) {
                    gb::GameEvent ev{ gb::GameEvent::Kind::GoodDeed, people::Describe(who) };
                    ev.deed = gb::Deed::Charity;
                    ev.place = people::PlaceOf(who);
                    events::Push(std::move(ev));
                } else if ((InFaction(who, "JobInnkeeperFaction") || InFaction(who, "JobInnServer")) && count <= 30 && Throttle(who->GetFormID(), 60s)) {
                    // A small payment at the inn: a round. Everyone close by gets one (heuristic: a room costs about the same).
                    for (auto* a : Around(500.0f, 4)) {
                        if (a == who || InFaction(a, "IsGuardFaction")) continue;
                        gb::GameEvent ev{ gb::GameEvent::Kind::Kindness, people::Describe(a) };
                        ev.offense = gb::Offense::Drink;
                        ev.place = people::PlaceOf(a);
                        events::Push(std::move(ev));
                    }
                }
                return;
            }
            if (!to) return;
            auto* a = RE::TESForm::LookupByID<RE::Actor>(to);
            if (!a || !Bystander(a) || !(MenuOpen(RE::DialogueMenu::MENU_NAME) || MenuOpen(RE::GiftMenu::MENU_NAME)) || !Throttle(to, 10s)) return;
            gb::GameEvent ev{ gb::GameEvent::Kind::Kindness, people::Describe(a) };
            ev.offense = gold ? gb::Offense::Coin : gb::Offense::Gift;
            ev.place = people::PlaceOf(a);
            events::Push(std::move(ev));
        });
        return RE::BSEventNotifyControl::kContinue;
    }
};

// The player healed someone who was hurt.
struct MagicSink : RE::BSTEventSink<RE::TESMagicEffectApplyEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESMagicEffectApplyEvent* e, RE::BSTEventSource<RE::TESMagicEffectApplyEvent>*) override {
        if (!e || !e->caster || !e->target || e->caster->GetFormID() != kPlayer) return RE::BSEventNotifyControl::kContinue;
        auto* target = e->target->As<RE::Actor>();
        auto* mgef = RE::TESForm::LookupByID<RE::EffectSetting>(e->magicEffect);
        if (target && mgef && mgef->GetArchetype() == RE::EffectSetting::Archetype::kReanimate && Folk(target)) DarkArt("raised_dead", 0x10000001u);
        if (!target || !mgef || !Bystander(target) || mgef->IsDetrimental() || mgef->IsHostile() || mgef->data.primaryAV != RE::ActorValue::kHealth) return RE::BSEventNotifyControl::kContinue;
        const auto arch = mgef->GetArchetype();
        if (arch != RE::EffectSetting::Archetype::kValueModifier && arch != RE::EffectSetting::Archetype::kPeakValueModifier) return RE::BSEventNotifyControl::kContinue;
        // An aura or a perk that heals whoever is near reaches the player's enemies too: they owe him nothing for it.
        const bool downed = mercy::Lying(target);
        if (!downed && people::Foe(target)) return RE::BSEventNotifyControl::kContinue;
        if (people::HealthFraction(target) > 0.9f || !Throttle(target->GetFormID() ^ 0x40000000u, 60s)) return RE::BSEventNotifyControl::kContinue;
        gb::GameEvent ev{ gb::GameEvent::Kind::GoodDeed, people::Describe(target) };
        ev.deed = gb::Deed::Healed;
        ev.downed = downed;
        ev.place = people::PlaceOf(target);
        events::Push(std::move(ev));
        return RE::BSEventNotifyControl::kContinue;
    }
};

// A dungeon or camp cleared while the player is in it.
struct ClearedSink : RE::BSTEventSink<RE::LocationCleared::Event> {
    RE::BSEventNotifyControl ProcessEvent(const RE::LocationCleared::Event*, RE::BSTEventSource<RE::LocationCleared::Event>*) override {
        Main([] {
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* loc = player ? player->GetCurrentLocation() : nullptr;
            if (!loc || alife::SettledByAlife(loc)) return;  // the guards cleared it off-screen, not he
            gb::GameEvent ev{ gb::GameEvent::Kind::GoodDeed };
            ev.deed = gb::Deed::CampCleared;
            ev.campName = loc->GetName() ? loc->GetName() : "";
            ev.worth = Worth(loc);
            ev.place = people::HoldOf(player);
            events::Push(std::move(ev));
        });
        return RE::BSEventNotifyControl::kContinue;
    }
};

// Who watched the player do something: loaded people near him who detect him and aren't fighting him.
int Onlookers() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return 0;
    int n = 0;
    for (auto* a : Around(2500.0f, 8))
        if (a->RequestDetectionLevel(player) > 0 && !(a->IsInCombat() && a->GetActorRuntimeData().currentCombatTarget.get().get() == player)) ++n;
    return n;
}

// ---- what people know of him: the arms, spells and Shouts others watch him use (gb/alignment.h PublicSight) ----

void Sight(gb::PublicSight s) {
    auto& st = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !st.sim || !st.worldReady || !st.sim->alignmentOn()) return;
    s.witnesses = Onlookers();
    if (s.witnesses <= 0) return;
    s.masked = alignment::FaceHidden(player);
    if (auto* body = player->GetWornArmor(RE::BGSBipedObjectForm::BipedObjectSlot::kBody)) s.armour = body->IsHeavyArmor() ? "HeavyArmor" : body->IsLightArmor() ? "LightArmor" : "";
    spdlog::debug("known: {} watched {} \"{}\" ({}){}", s.witnesses, s.voice ? "a Shout" : s.kind, s.name, s.skill, s.masked ? ", face hidden" : "");
    st.sim->playerSeenFighting(s);
}

// One sight each few seconds for a weapon or a spell: a fight, not every blow.
constexpr auto kSightGap = 8s;

struct ArmsSink : RE::BSTEventSink<RE::TESHitEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent* e, RE::BSTEventSource<RE::TESHitEvent>*) override {
        if (!e || !e->target || !e->cause || e->cause->GetFormID() != kPlayer || e->flags.any(RE::TESHitEvent::Flag::kBashAttack)) return RE::BSEventNotifyControl::kContinue;
        auto* target = e->target->As<RE::Actor>();
        auto* weapon = e->source ? RE::TESForm::LookupByID<RE::TESObjectWEAP>(e->source) : nullptr;
        if (!target || !weapon || !Throttle(e->source ^ 0x08000000u, kSightGap)) return RE::BSEventNotifyControl::kContinue;
        const RE::FormID source = e->source;
        Main([source] {
            auto* w = RE::TESForm::LookupByID<RE::TESObjectWEAP>(source);
            if (!w) return;
            gb::PublicSight s;
            if (const char* n = w->GetName()) s.name = n;
            switch (w->GetWeaponType()) {
            case RE::WeaponTypes::kOneHandSword: s.kind = "sword", s.skill = "OneHanded"; break;
            case RE::WeaponTypes::kOneHandDagger: s.kind = "dagger", s.skill = "OneHanded"; break;
            case RE::WeaponTypes::kOneHandAxe: s.kind = "axe", s.skill = "OneHanded"; break;
            case RE::WeaponTypes::kOneHandMace: s.kind = "mace", s.skill = "OneHanded"; break;
            case RE::WeaponTypes::kTwoHandSword: s.kind = "greatsword", s.skill = "TwoHanded"; break;
            case RE::WeaponTypes::kTwoHandAxe: s.kind = w->HasKeywordString("WeapTypeWarhammer") ? "warhammer" : "battleaxe", s.skill = "TwoHanded"; break;
            case RE::WeaponTypes::kBow: s.kind = "bow", s.skill = "Archery"; break;
            case RE::WeaponTypes::kCrossbow: s.kind = "crossbow", s.skill = "Archery"; break;
            case RE::WeaponTypes::kStaff: s.kind = "staff"; break;
            case RE::WeaponTypes::kHandToHandMelee: s.kind = "fists", s.name.clear(); break;
            default: return;
            }
            Sight(std::move(s));
        });
        return RE::BSEventNotifyControl::kContinue;
    }
};

struct SpellSink : RE::BSTEventSink<RE::TESSpellCastEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESSpellCastEvent* e, RE::BSTEventSource<RE::TESSpellCastEvent>*) override {
        if (!e || !e->object || e->object->GetFormID() != kPlayer) return RE::BSEventNotifyControl::kContinue;
        const RE::FormID id = e->spell;
        auto* spell = RE::TESForm::LookupByID<RE::SpellItem>(id);
        if (!spell) return RE::BSEventNotifyControl::kContinue;
        const auto type = spell->GetSpellType();
        const bool voice = type == RE::MagicSystem::SpellType::kVoicePower;
        if ((!voice && type != RE::MagicSystem::SpellType::kSpell) || !Throttle(id ^ 0x08000000u, kSightGap)) return RE::BSEventNotifyControl::kContinue;
        Main([id, voice] {
            auto* m = RE::TESForm::LookupByID<RE::SpellItem>(id);
            if (!m) return;
            gb::PublicSight s;
            s.voice = voice;
            if (!voice) {
                switch (m->GetAssociatedSkill()) {
                case RE::ActorValue::kDestruction: {
                    s.skill = "Destruction";
                    const auto* fx = m->GetAVEffect();
                    const auto resist = fx ? fx->data.resistVariable : RE::ActorValue::kNone;
                    s.kind = resist == RE::ActorValue::kResistFire ? "fire" : resist == RE::ActorValue::kResistFrost ? "frost" : resist == RE::ActorValue::kResistShock ? "shock" : "spells";
                    break;
                }
                case RE::ActorValue::kConjuration: s.skill = "Conjuration"; break;
                case RE::ActorValue::kRestoration: s.skill = "Restoration"; break;
                case RE::ActorValue::kAlteration: s.skill = "Alteration"; break;
                case RE::ActorValue::kIllusion: s.skill = "Illusion"; break;
                default: return;
                }
            }
            Sight(std::move(s));
        });
        return RE::BSEventNotifyControl::kContinue;
    }
};

}  // namespace

// Called from the death sink: the one who died was fighting a bystander, and the player's side killed him.
void CheckRescue(RE::Actor* dying, RE::Actor* killer) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!dying || !killer || !player || (killer != player && !people::IsFollower(killer))) return;
    auto saved = dying->GetActorRuntimeData().currentCombatTarget.get();
    RE::Actor* s = saved.get();
    if (!s || !Bystander(s) || people::Foe(s)) return;
    gb::GameEvent ev{ gb::GameEvent::Kind::GoodDeed, people::Describe(s) };
    ev.deed = gb::Deed::Rescue;
    ev.place = people::PlaceOf(s);
    events::Push(std::move(ev));
}

void DeedSoon(std::string key, std::string what) {
    Main([key = std::move(key), what = std::move(what)] { alignment::Deed(key, Onlookers(), what); });
}

void OnDying(RE::Actor* dying, RE::Actor* killer) {
    if (!dying) return;
    if (people::IsFollower(dying) && !Creature(dying)) {
        std::lock_guard lock(g_ownMutex);
        g_followed.insert(dying->GetFormID());
    }
    auto* fight = dying->GetActorRuntimeData().combatController;
    if (killer && killer->GetFormID() == kPlayer && Folk(dying) && fight && fight->state && fight->IsFleeing() && !mercy::Lying(dying)) DeedSoon("killed_fleeing");
}

void OnDeath(RE::Actor* dying, RE::Actor* killer, bool byPlayer) {
    const auto id = dying->GetFormID();
    const bool his = killer && killer->GetFormID() == kPlayer;
    bool followed = false;
    {
        std::lock_guard lock(g_ownMutex);
        followed = g_followed.erase(id) > 0;
        if (!followed && byPlayer && !dying->IsSummoned())
            if (auto* loc = RE::PlayerCharacter::GetSingleton()->GetCurrentLocation()) ++g_slain[loc->GetFormID()];
    }
    const std::string name = NameOf(dying);
    if (his && Family(dying)) return DeedSoon("killed_family", std::format("killed {}, your own family", name));
    if (!followed) return;
    if (!his) {  // folk ask after one who set out with him and never came back
        Main([name] { alignment::Deed("lost_follower", 1, std::format("led {} to their death", name)); });
        return;
    }
    // Boethiah's sacrifice has its own price (alignment.json boethiah_sacrifice).
    auto* da02 = RE::TESForm::LookupByEditorID<RE::TESQuest>("DA02");
    if (da02 && da02->IsRunning() && da02->GetCurrentStageID() >= 10 && da02->GetCurrentStageID() < 20) return;
    DeedSoon("killed_follower", std::format("killed {}, who followed you", name));
}

void OnHit(RE::Actor* target, const RE::TESHitEvent& e) {
    if (target->IsDead() || !Family(target)) return;
    if (const auto* m = RE::TESForm::LookupByID<RE::MagicItem>(e.source)) {  // a healing spell is a "hit" too
        const auto* fx = m->GetCostliestEffectItem();
        if (!fx || !fx->baseEffect || !(fx->baseEffect->IsHostile() || fx->baseEffect->IsDetrimental())) return;
    }
    if (Throttle(target->GetFormID() ^ 0x10000000u, 60s)) DeedSoon("hurt_family", std::format("raised a hand against {}, your own family", NameOf(target)));
}

bool QuestDragon(RE::Actor* a) {
    // Skyrim.esm: Paarthurnax, Odahviing, Alduin in his five records, the Watchtower's Mirmulnir. Dawnguard.esm: Durnehviir.
    static constexpr std::array<RE::FormID, 8> kNamed{ 0x3C57C, 0x45920, 0x8E4F1, 0x32B94, 0x4E9BC, 0x4424A, 0x4377F, 0x32D9D };
    const auto* base = a ? a->GetActorBase() : nullptr;
    if (!base) return false;
    const auto id = base->GetFormID();
    if (std::ranges::find(kNamed, id) != kNamed.end() || id == 0x1CA05) return true;
    auto* dh = RE::TESDataHandler::GetSingleton();
    for (RE::FormID d : { 0x030D8u, 0x1C71Au })
        if (auto* f = dh ? dh->LookupForm<RE::TESNPC>(d, "Dawnguard.esm") : nullptr; f == base) return true;
    // Kynesgrove's is counted by its quest (alignment.json main_kynesgrove).
    auto* q = RE::TESForm::LookupByEditorID<RE::TESQuest>("MQ106");
    return q && q->IsRunning() && q->GetCurrentStageID() < 200 && people::HoldOf(a) == "Eastmarch";
}

int Adopted() {
    auto* dh = RE::TESDataHandler::GetSingleton();
    auto* q = dh ? dh->LookupForm<RE::TESQuest>(kAdoption, "HearthFires.esm") : nullptr;
    if (!q) return -1;
    int n = 0;
    for (auto* base : q->aliases)
        if (base && base->GetVMTypeID() == RE::BGSRefAlias::VMTYPEID && (base->aliasName == "Child1" || base->aliasName == "Child2"))
            n += static_cast<RE::BGSRefAlias*>(base)->GetReference() != nullptr;
    return n;
}

void Install() {
    auto* holder = RE::ScriptEventSourceHolder::GetSingleton();
    if (!holder) return;
    static StatsSink stats;
    static ContainerSink container;
    static MagicSink magic;
    static ClearedSink cleared;
    static ArmsSink arms;
    static SpellSink spells;
    holder->AddEventSink<RE::TESHitEvent>(&arms);
    holder->AddEventSink<RE::TESSpellCastEvent>(&spells);
    holder->AddEventSink<RE::TESTrackedStatsEvent>(&stats);
    holder->AddEventSink<RE::TESContainerChangedEvent>(&container);
    holder->AddEventSink<RE::TESMagicEffectApplyEvent>(&magic);
    if (auto* src = RE::LocationCleared::GetEventSource()) src->AddEventSink(&cleared);
    static SoulSink souls;
    if (auto* src = RE::SoulsTrapped::GetEventSource()) src->AddEventSink(&souls);
    spdlog::info("reputation: crime, kindness, healing and cleared-location, arms and spell sinks installed");
}

}  // namespace grudge::reputation
