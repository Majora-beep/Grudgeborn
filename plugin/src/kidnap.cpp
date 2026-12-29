// Kidnappings in the game (docs/DESIGN.md "Kidnappings"; the rules are in the core: world_kidnap.cpp, gb/kidnap.h).
// The sim decides who is taken, by whom, and what they want; this file vets the followers it may take, carries the
// taking out, keeps the captive where he is held, shows it in the journal, and puts the choices to the player there.
//
//   * Who may be taken (Vet): a follower the sim watches (left behind, not with the player), not a teammate (a vanilla
//     follower told to wait is still one: never taken), his cell not loaded, far from the player, in no running story
//     quest's alias (a quest of a type other than None/Misc, or an alias marked Quest Object), in none of the quests
//     named in sNeverTakeQuests (the spouse) and not named in sNeverTake. Where he waits sets the odds: one of the
//     player's homes (LocTypePlayerHouse, or sSafehouses) is a safehouse, a town or city is guarded, anywhere else wild.
//   * Taking him (Take): moved to the captor's place (its boss chest, else its map marker), put in GB_KidnapHold's
//     Captive alias (GB_KidnappedFaction + a stay-put package), in his captors' factions (so they leave him be),
//     Aggression 0, and out of PotentialFollowerFaction (rank -1: no vanilla "follow me"; frameworks that keep their
//     own lists are not touched). All of it is undone when he is let go (Release). What was changed is kept in the
//     co-save (record KDNP), so a load mid-kidnapping restores the right values.
//   * Held: bound (IdleBoundKneesStart) each time his 3D loads; moved again when the sim moves him (placeSerial).
//   * The journal: GB_Kidnap (data/plugin/kidnap.json), as intel.cpp drives the lead quests: name and objective text
//     from KidnapView, the Place alias on the place's marker (on the captive when the player is close), the deadline in
//     GB_KidnapUntil, stage 10 open, 100/110 complete, 200/210 failed, 240 called off.
//   * At the place: a gold, item or camp demand is answered in a message box (pay, haggle, leave the item, give up the
//     camp, or not now); near the captive, a box to cut him loose (sneaking or fighting, the sim says which). Bait: the
//     sim is told while the player is there (Simulation::kidnapAt) and sends the captor; leaving is a loss.
//   * Afterwards: hurt (health damaged) if he was injured, rattled (Confidence down) for a few days.
//
// Everything runs on the main thread (the ticker's SKSE task).
#include "state.h"

#include "gb/calendar.h"
#include "plugin_forms.h"

#include <fstream>

namespace grudge::kidnap {
namespace {

constexpr int kStageOpen = 10, kObjective = 10;
constexpr float kFreeUnits = 250.0f;       // close enough to cut him loose
constexpr float kCloseUnits = 4000.0f;     // the journal marker moves onto him
constexpr RE::FormID kGold = 0xF;
constexpr RE::FormID kPotentialFollower = 0x05C84D;  // Skyrim.esm PotentialFollowerFaction
constexpr RE::FormID kIdleBound = 0x0A19E4;          // IdleBoundKneesStart
constexpr RE::FormID kIdleBoundExit = 0x0A19E2;      // IdleBoundKneesExit
constexpr RE::FormID kBossContainer = 0x0130F8;      // LCRT BossContainer

// ---- settings (Grudgeborn.ini [Kidnapping]) --------------------------------------------------------------------------

struct Ini {
    std::vector<std::string> safehouses{ "BYOHHouse1Location", "BYOHHouse2Location", "BYOHHouse3Location", "DLC2RRSeverinManorLocation" };
    std::vector<std::string> neverTake;                                  // names or FormIDs (hex)
    std::vector<std::string> neverTakeQuests{ "RelationshipMarriageFIN" };  // anyone in these quests' aliases
    float minDistance = 20000.0f;                                        // units from the player (same worldspace)
} g_ini;

std::string Trim(std::string s) {
    const auto b = s.find_first_not_of(" \t\r\n"), e = s.find_last_not_of(" \t\r\n");
    return b == std::string::npos ? std::string{} : s.substr(b, e - b + 1);
}

std::string Lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::vector<std::string> List(const std::string& v) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : v + ",") {
        if (c != ',') {
            cur += c;
            continue;
        }
        if (auto t = Trim(cur); !t.empty()) out.push_back(t);
        cur.clear();
    }
    return out;
}

// ---- forms -------------------------------------------------------------------------------------------------------------

template <class T>
T* Local(std::uint32_t id) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    return dh ? dh->LookupForm<T>(id, forms::kPlugin) : nullptr;
}

RE::TESForm* FormOf(const std::string& s) {  // "Plugin.esm:01916F" or "Plugin.esm|01916F"
    const auto sep = s.find_last_of("|:");
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (sep == std::string::npos || !dh) return nullptr;
    const auto id = static_cast<RE::FormID>(std::strtoul(s.c_str() + sep + 1, nullptr, 16));
    return id ? dh->LookupForm(id, s.substr(0, sep)) : nullptr;
}

std::unordered_map<std::string, RE::BGSLocation*> g_locCache;
RE::BGSLocation* LocationOf(const std::string& form, const std::string& edid) {
    const std::string& key = form.empty() ? edid : form;
    if (key.empty()) return nullptr;
    if (auto it = g_locCache.find(key); it != g_locCache.end()) return it->second;
    RE::BGSLocation* loc = nullptr;
    if (!form.empty())
        if (auto* f = FormOf(form)) loc = f->As<RE::BGSLocation>();
    if (!loc && !edid.empty()) loc = RE::TESForm::LookupByEditorID<RE::BGSLocation>(edid);
    if (!loc) spdlog::warn("kidnap: location {} / {} not found", edid, form);
    g_locCache[key] = loc;
    return loc;
}

bool Within(RE::BGSLocation* inner, RE::BGSLocation* outer) {
    for (auto* l = inner; l; l = l->parentLoc)
        if (l == outer) return true;
    return false;
}

RE::TESObjectREFR* MarkerOf(RE::BGSLocation* loc) {
    for (auto* l = loc; l; l = l->parentLoc)
        if (auto ref = l->worldLocMarker.get()) return ref.get();
    return nullptr;
}

// Where in the place he is kept: by its boss chest (deep inside, where the chief sleeps), else its map marker.
RE::TESObjectREFR* HoldingSpotOf(RE::BGSLocation* loc) {
    if (!loc) return nullptr;
    if (auto* boss = RE::TESForm::LookupByID<RE::BGSLocationRefType>(kBossContainer))
        for (const auto& sr : loc->specialRefs)
            if (sr.type == boss)
                if (auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(sr.refData.refID)) return r;
    return MarkerOf(loc);
}

RE::Actor* ActorOf(std::uint32_t ref) { return ref ? RE::TESForm::LookupByID<RE::Actor>(ref) : nullptr; }

double DaysPassedAt(std::int64_t worldHour) { return static_cast<double>(worldHour - gb::fromSkyrimHours(0)) / 24.0; }

std::int64_t Now() {
    auto* cal = RE::Calendar::GetSingleton();
    return cal ? gb::fromSkyrimHours(cal->GetHoursPassed()) : 0;
}

// Rank in a faction, set in place if he is already in it (AddToFaction otherwise); -1 = out of it.
void SetRank(RE::Actor* a, RE::TESFaction* f, std::int8_t rank) {
    if (auto* changes = a->extraList.GetByType<RE::ExtraFactionChanges>())
        for (auto& fr : changes->factionChanges)
            if (fr.faction == f) {
                fr.rank = rank;
                return;
            }
    if (rank >= 0 || a->IsInFaction(f)) a->AddToFaction(f, rank);
}

std::int8_t RankIn(RE::Actor* a, RE::TESFaction* f) {
    std::int8_t rank = -2;  // -2: never in it
    a->VisitFactions([&](RE::TESFaction* fac, std::int8_t r) {
        if (fac != f) return false;
        rank = r;
        return true;
    });
    return rank;
}

// ---- the quest natives (as intel.cpp) ------------------------------------------------------------------------------

bool QuestCall(RE::TESQuest* q, const char* fn, RE::BSScript::IFunctionArguments* raw) {
    std::unique_ptr<RE::BSScript::IFunctionArguments> args{ raw };
    auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
    auto* bind = vm ? vm->GetObjectBindPolicy() : nullptr;
    if (!q || !policy || !bind) return false;
    const RE::VMHandle h = policy->GetHandleForObject(RE::TESQuest::FORMTYPE, q);
    if (h == policy->EmptyHandle()) return false;
    RE::BSTSmartPointer<RE::BSScript::Object> obj;
    if (!vm->FindBoundObject(h, "Quest", obj) || !obj) {
        if (!vm->CreateObject2("Quest", obj) || !obj) return false;
        bind->BindObject(obj, h);
    }
    RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> none;
    const bool ok = vm->DispatchMethodCall(h, "Quest", fn, args.get(), none);
    if (!ok) spdlog::warn("kidnap: Quest.{} on {:08X} not sent", fn, q->GetFormID());
    return ok;
}

void SetStage(RE::TESQuest* q, int stage) { QuestCall(q, "SetCurrentStageID", RE::MakeFunctionArguments(static_cast<std::int32_t>(stage))); }

RE::BGSRefAlias* AliasOf(RE::TESQuest* q, std::uint32_t id) {
    if (!q) return nullptr;
    for (auto* base : q->aliases)
        if (base && base->aliasID == id && base->GetVMTypeID() == RE::BGSRefAlias::VMTYPEID) return static_cast<RE::BGSRefAlias*>(base);
    return nullptr;
}

RE::BGSQuestObjective* ObjectiveOf(RE::TESQuest* q) {
    for (auto* o : q->objectives)
        if (o && o->index == kObjective) return o;
    return nullptr;
}

// ---- what was changed on the captive (co-save KDNP) -------------------------------------------------------------------

struct Captive {
    std::uint32_t ref = 0;
    gb::KidnapId id = 0;
    std::uint32_t serial = 0;        // placeSerial he was last moved for
    float aggression = 0;
    std::int8_t potentialRank = -2;  // PotentialFollowerFaction before (-2: not in it)
    std::vector<std::uint32_t> added;  // factions he was put in (not his before)
};
struct Rattled {
    std::uint32_t ref = 0;
    std::int64_t until = 0;
    float confidence = 0;  // taken off; given back at `until`
};
std::optional<Captive> g_captive;
std::vector<Rattled> g_rattled;

// Session state (not saved: the sim and the quests are).
struct Session {
    gb::KidnapId journalFor = 0;
    bool journalShown = false, journalEnded = false, startAsked = false;
    int waits = 0;
    int asks = 0;  // passes since stage and objective were sent, and the quest still does not show them
    bool there = false;           // the player is inside the captor's place
    bool boxOpen = false;
    bool demandAsked = false;     // the demand box was shown this visit
    bool freeAsked = false;       // the free box was shown while he stood close
    bool bound = false;           // the bound idle sent since his 3D loaded
    int poll = 0;
    bool missingWarned = false;
} g;

// ---- vetting -----------------------------------------------------------------------------------------------------------

bool NeverTake(RE::Actor* a) {
    const std::string name = Lower(a->GetName() ? a->GetName() : "");
    const std::string hex = std::format("{:08x}", a->GetFormID());
    for (const auto& n : g_ini.neverTake) {
        const std::string l = Lower(n);
        if (l == name || l == hex || (l.size() < 8 && hex.ends_with(l))) return true;
    }
    return false;
}

// In a running story quest's alias (Serana in Dawnguard, a housecarl in her quest), or one of sNeverTakeQuests.
bool QuestNeeds(RE::Actor* a) {
    auto* inst = a->extraList.GetByType<RE::ExtraAliasInstanceArray>();
    if (!inst) return false;
    RE::BSReadLockGuard lock(inst->lock);
    for (auto* d : inst->aliases) {
        if (!d || !d->quest) continue;
        const char* edid = d->quest->GetFormEditorID();
        for (const auto& q : g_ini.neverTakeQuests)
            if (edid && Lower(edid) == Lower(q)) return true;
        if (!quests::Running(d->quest)) continue;
        const auto type = d->quest->GetType();
        if (type != RE::QUEST_DATA::Type::kNone && type != RE::QUEST_DATA::Type::kMiscellaneous) return true;
        if (d->alias && d->alias->flags.all(RE::BGSBaseAlias::FLAGS::kQuestObject)) return true;
    }
    return false;
}

gb::Shelter ShelterOf(RE::Actor* a) {
    bool town = false;
    for (auto* loc = a->GetCurrentLocation(); loc; loc = loc->parentLoc) {
        if (loc->HasKeywordString("LocTypePlayerHouse")) return gb::Shelter::Safehouse;
        if (const char* e = loc->GetFormEditorID(); e && *e)
            for (const auto& s : g_ini.safehouses)
                if (Lower(e) == Lower(s)) return gb::Shelter::Safehouse;
        for (const auto& s : g_ini.safehouses)
            if (auto* l = RE::TESForm::LookupByEditorID<RE::BGSLocation>(s); l && l == loc) return gb::Shelter::Safehouse;
        if (loc->HasKeywordString("LocTypeCity") || loc->HasKeywordString("LocTypeTown")) town = true;
    }
    return town ? gb::Shelter::Town : gb::Shelter::Wilds;
}

bool FarFromPlayer(RE::Actor* a, RE::PlayerCharacter* player) {
    if (a->Is3DLoaded()) return false;
    if (auto* cell = a->GetParentCell(); cell && cell->IsAttached()) return false;
    auto* ws = a->GetWorldspace();
    if (!ws || ws != player->GetWorldspace()) return true;  // inside somewhere, or another land
    return a->GetPosition().GetDistance(player->GetPosition()) >= g_ini.minDistance;
}

std::optional<gb::KidnapCandidate> Vet(RE::Actor* a, RE::PlayerCharacter* player) {
    if (!a || a->IsDead() || a->IsDisabled() || a->IsPlayerTeammate() || people::IsFollower(a)) return std::nullopt;
    if (!FarFromPlayer(a, player) || NeverTake(a) || QuestNeeds(a)) return std::nullopt;
    gb::KidnapCandidate c;
    c.gameRef = a->GetFormID();
    c.level = a->GetLevel();
    c.hold = people::HoldOf(a);
    c.shelter = ShelterOf(a);
    return c;
}

// ---- taking and letting go -------------------------------------------------------------------------------------------

RE::TESQuest* HoldQuest() { return Local<RE::TESQuest>(forms::GB_KidnapHold); }

// The Captive alias on him (the quest started first). False while the quest is still starting.
bool Hold(RE::Actor* a) {
    auto* q = HoldQuest();
    if (!q) return false;
    if (!quests::Running(q)) {
        if (!q->IsStarting()) q->Start();
        return false;
    }
    auto* al = AliasOf(q, forms::GB_KidnapHold_Captive);
    if (!al) return false;
    if (al->GetReference() != a) al->ForceRefTo(a);
    return true;
}

void PlaceAt(RE::Actor* a, const gb::KidnapView& v) {
    auto* loc = LocationOf(v.form, v.location);
    if (auto* spot = HoldingSpotOf(loc)) {
        a->MoveTo(spot);
        spdlog::info("kidnap: {} moved to {} ({:08X})", v.followerName, v.place, spot->GetFormID());
    } else {
        spdlog::warn("kidnap: no spot at {} for {}", v.place, v.followerName);
    }
}

bool Take(const gb::KidnapOrder& o) {
    auto* a = ActorOf(o.followerRef);
    auto* loc = LocationOf(o.form, o.location);
    auto* spot = HoldingSpotOf(loc);
    if (!a || a->IsDead() || !spot || !HoldQuest()) {
        spdlog::warn("kidnap: cannot take {} to {} (actor {}, spot {}, plugin {})", o.followerName, o.place, a != nullptr, spot != nullptr, HoldQuest() != nullptr);
        return false;
    }
    Captive c{ .ref = o.followerRef, .id = o.id, .serial = 1 };
    c.aggression = a->AsActorValueOwner()->GetBaseActorValue(RE::ActorValue::kAggression);
    if (auto* pf = RE::TESForm::LookupByID<RE::TESFaction>(kPotentialFollower)) {
        c.potentialRank = RankIn(a, pf);
        if (c.potentialRank >= 0) SetRank(a, pf, -1);
    }
    for (const auto& key : o.captorFactions) {
        auto* f = RE::TESForm::LookupByEditorID<RE::TESFaction>(key);
        if (!f || a->IsInFaction(f)) continue;
        a->AddToFaction(f, 0);
        c.added.push_back(f->GetFormID());
    }
    a->AsActorValueOwner()->SetBaseActorValue(RE::ActorValue::kAggression, 0);
    a->StopCombat();
    a->MoveTo(spot);
    Hold(a);  // the quest may still be starting: Upkeep fills the alias on the next pass
    g_captive = c;
    g.bound = false;
    spdlog::info("kidnap {}: {} taken to {} ({})", o.id, o.followerName, o.place, gb::toString(o.kind));
    return true;
}

void Unbind(RE::Actor* a) {
    if (!a || !a->Is3DLoaded()) return;
    auto* proc = a->GetActorRuntimeData().currentProcess;
    if (auto* idle = RE::TESForm::LookupByID<RE::TESIdleForm>(kIdleBoundExit); idle && proc) proc->PlayIdle(a, idle, nullptr);
}

// Everything Take changed, put back. The alias is emptied by stopping the hold quest.
void Release(const gb::KidnapView* v) {
    if (!g_captive) return;
    auto* a = ActorOf(g_captive->ref);
    if (a) {
        a->AsActorValueOwner()->SetBaseActorValue(RE::ActorValue::kAggression, g_captive->aggression);
        if (auto* pf = RE::TESForm::LookupByID<RE::TESFaction>(kPotentialFollower); pf && g_captive->potentialRank >= 0) SetRank(a, pf, g_captive->potentialRank);
        for (auto id : g_captive->added)
            if (auto* f = RE::TESForm::LookupByID<RE::TESFaction>(id)) SetRank(a, f, -1);
        Unbind(a);
        if (v && !a->IsDead()) {
            const bool free = v->state == gb::KidnapState::Freed || v->state == gb::KidnapState::Released || v->state == gb::KidnapState::Escaped;
            if (free && v->injured) {  // hurt: a quarter of his health left, mending as health does
                auto* av = a->AsActorValueOwner();
                const float max = av->GetPermanentActorValue(RE::ActorValue::kHealth);
                av->DamageActorValue(RE::ActorValue::kHealth, max * 0.75f);
            }
            if (free && v->rattledDays > 0) {
                Rattled r{ .ref = a->GetFormID(), .until = Now() + v->rattledDays * 24, .confidence = 1.0f };
                auto* av = a->AsActorValueOwner();
                const float conf = av->GetBaseActorValue(RE::ActorValue::kConfidence);
                r.confidence = std::min(conf, 1.0f);
                av->SetBaseActorValue(RE::ActorValue::kConfidence, conf - r.confidence);
                std::erase_if(g_rattled, [&](const Rattled& x) { return x.ref == r.ref; });
                if (r.confidence > 0) g_rattled.push_back(r);
            }
            if (v->state == gb::KidnapState::Killed) {
                // Hardcore. A protected or essential follower is made mortal first, or the kill would only knock him down.
                if (auto* base = a->GetActorBase()) base->actorData.actorBaseFlags.reset(RE::ACTOR_BASE_DATA::Flag::kEssential, RE::ACTOR_BASE_DATA::Flag::kProtected);
                a->GetActorRuntimeData().boolFlags.reset(RE::Actor::BOOL_FLAGS::kEssential);
                a->KillImmediate();
            }
        }
    }
    if (auto* q = HoldQuest(); q && q->IsEnabled()) q->Stop();
    spdlog::info("kidnap: {:08X} let go ({})", g_captive->ref, v ? gb::toString(v->state) : "no view");
    g_captive.reset();
    g.bound = false;
    g.freeAsked = false;
}

void TendRattled() {
    const auto now = Now();
    std::erase_if(g_rattled, [&](const Rattled& r) {
        if (now < r.until) return false;
        if (auto* a = ActorOf(r.ref)) {
            auto* av = a->AsActorValueOwner();
            av->SetBaseActorValue(RE::ActorValue::kConfidence, av->GetBaseActorValue(RE::ActorValue::kConfidence) + r.confidence);
        }
        return true;
    });
}

// ---- the journal -------------------------------------------------------------------------------------------------------

int StageOf(gb::KidnapState s) {
    switch (s) {
    case gb::KidnapState::Freed: return 100;
    case gb::KidnapState::Released: case gb::KidnapState::Escaped: return 110;
    case gb::KidnapState::Killed: return 200;
    case gb::KidnapState::Void: return 240;
    default: return kStageOpen;
    }
}

void Journal(const gb::KidnapView& v, RE::PlayerCharacter* player) {
    auto* q = Local<RE::TESQuest>(forms::GB_Kidnap);
    if (!q) return;
    if (g.journalFor != v.id) {  // a new kidnapping (or the first look since a load)
        const bool first = g.journalFor == 0;
        g.journalFor = v.id;
        g.waits = 0;
        g.asks = 0;
        if (first && (!v.active || quests::Running(q))) {  // just loaded: the save already holds the quest as it was
            g.journalShown = quests::Step(q, ObjectiveOf(q), kStageOpen) == gb::JournalStep::Shown || q->IsCompleted();
            g.startAsked = quests::Running(q);
            g.journalEnded = !v.active;
        } else {  // a new one: clear the last one out of the journal first
            q->Stop();
            q->Reset();
            g.journalShown = g.journalEnded = g.startAsked = false;
        }
    }
    if (!v.letterRead) return;  // nothing in the journal before the letter
    const std::string name = v.title.empty() ? std::string("Taken") : v.title;
    const std::string text = !v.active && !v.outcome.empty() ? v.objective + " " + v.outcome : v.objective;
    if (q->fullName != name.c_str()) q->fullName = name.c_str();
    if (auto* o = ObjectiveOf(q); o && o->displayText != text.c_str()) o->displayText = text.c_str();
    if (auto* gl = Local<RE::TESGlobal>(forms::GB_KidnapUntil)) gl->value = v.deadline ? static_cast<float>(DaysPassedAt(v.deadline)) : 0.0f;
    if (v.active) {
        if (!quests::Running(q)) {
            if (!g.startAsked || ++g.waits > 20) {
                g.startAsked = true;
                g.waits = 0;
                q->Start();
            }
            return;
        }
        if (auto* al = AliasOf(q, forms::GB_Kidnap_Place)) {
            RE::TESObjectREFR* want = MarkerOf(LocationOf(v.form, v.location));
            if (auto* a = ActorOf(v.followerRef); a && a->Is3DLoaded() && a->GetPosition().GetDistance(player->GetPosition()) < kCloseUnits) want = a;
            if (want && al->GetReference() != want) al->ForceRefTo(want);
        }
        if (!g.journalShown) {  // sent until the quest itself says it shows
            const auto* first = ObjectiveOf(q);
            if (quests::Step(q, first, kStageOpen) != gb::JournalStep::Shown) {
                if (q->currentStage < kStageOpen) SetStage(q, kStageOpen);
                QuestCall(q, "SetObjectiveDisplayed", RE::MakeFunctionArguments(static_cast<std::int32_t>(kObjective), true, false));
                if (++g.asks == quests::kAskAgain) spdlog::warn("kidnap: {} still not in the journal: {}", name, quests::Told(q, first));
                return;
            }
            g.journalShown = true;
            spdlog::info("kidnap: {} in the journal ({})", name, quests::Told(q, first));
        }
        return;
    }
    if (g.journalEnded) return;
    g.journalEnded = true;
    if (!g.journalShown) return;
    if (!quests::Running(q)) q->Start();
    const bool good = v.state == gb::KidnapState::Freed || v.state == gb::KidnapState::Released || v.state == gb::KidnapState::Escaped;
    if (v.state != gb::KidnapState::Void)
        QuestCall(q, good ? "SetObjectiveCompleted" : "SetObjectiveFailed", RE::MakeFunctionArguments(static_cast<std::int32_t>(kObjective), true));
    SetStage(q, StageOf(v.state));
    QuestCall(q, "Stop", RE::MakeFunctionArguments());
}

// ---- the player's choices --------------------------------------------------------------------------------------------

void Show(const std::string& body, const std::vector<std::string>& buttons, std::function<void(int)> fn) {
    g.boxOpen = true;
    ui::Prompt q;
    q.title = "Taken";
    q.text = body;
    q.buttons = buttons;
    q.cancel = static_cast<int>(buttons.size()) - 1;  // "Not now"
    q.then = [fn = std::move(fn)](int b) {
        g.boxOpen = false;
        fn(b);
    };
    ui::Ask(std::move(q));
}

int ItemCount(RE::PlayerCharacter* player, RE::TESBoundObject* item) {
    if (!item) return 0;
    auto counts = player->GetInventoryCounts();
    auto it = counts.find(item);
    return it == counts.end() ? 0 : it->second;
}

gb::KidnapFacts FactsFor(const gb::KidnapView& v, RE::PlayerCharacter* player) {
    gb::KidnapFacts f;
    f.speech = static_cast<int>(player->AsActorValueOwner()->GetActorValue(RE::ActorValue::kSpeech));
    f.gold = player->GetGoldAmount();
    if (!v.itemForm.empty())
        if (auto* item = FormOf(v.itemForm); item && item->IsBoundObject()) f.hasItem = ItemCount(player, static_cast<RE::TESBoundObject*>(item)) >= std::max(1, v.itemCount);
    f.fighting = player->IsInCombat();
    f.sneaking = player->IsSneaking() && !f.fighting;
    return f;
}

void Answer(const gb::KidnapView& v, gb::KidnapAct act) {
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!s.sim || !player) return;
    const auto r = s.sim->kidnapAct(v.id, act, FactsFor(v, player));
    if (r.goldTaken > 0)
        if (auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(kGold)) player->RemoveItem(gold, r.goldTaken, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
    if (r.itemTaken)
        if (auto* item = FormOf(v.itemForm); item && item->IsBoundObject())
            player->RemoveItem(static_cast<RE::TESBoundObject*>(item), std::max(1, v.itemCount), RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
    if (!r.text.empty()) ui::Notice("kidnap", r.text);
}

void AskDemand(const gb::KidnapView& v) {
    std::vector<std::string> buttons;
    std::vector<gb::KidnapAct> acts;
    switch (v.demand) {
    case gb::DemandKind::Gold:
        buttons.push_back(std::format("Leave {} septims", v.gold));
        acts.push_back(gb::KidnapAct::Pay);
        if (!v.haggled) {
            buttons.push_back("Haggle");
            acts.push_back(gb::KidnapAct::Haggle);
        }
        break;
    case gb::DemandKind::Item:
        buttons.push_back(std::format("Leave {}", v.itemName));
        acts.push_back(gb::KidnapAct::GiveItem);
        break;
    case gb::DemandKind::Camp:
        buttons.push_back(std::format("Give up {}", v.yieldCamp));
        acts.push_back(gb::KidnapAct::YieldCamp);
        break;
    default: return;
    }
    buttons.push_back("Not now");
    const std::string body = std::format("{} holds {} here.\n\nThey want {}{}.", v.captor, v.followerName, v.demandText,
                                         v.deadlineText.empty() ? "" : ", " + v.deadlineText);
    Show(body, buttons, [v, acts](int b) {
        if (b >= 0 && static_cast<std::size_t>(b) < acts.size()) Answer(v, acts[static_cast<std::size_t>(b)]);
    });
}

void AskFree(const gb::KidnapView& v, RE::PlayerCharacter* player) {
    const auto facts = FactsFor(v, player);
    const std::string how = facts.sneaking ? "Nobody has seen you yet." : facts.fighting ? "The fight is still on round you." : "Their guards may see you.";
    Show(std::format("{} is bound here.\n\n{}", v.followerName, how), { std::format("Cut {} loose", v.followerName), "Not now" }, [v](int b) {
        if (b == 0) Answer(v, gb::KidnapAct::Free);
    });
}

bool CompanyNear(RE::PlayerCharacter* player) {
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return false;
    for (auto& h : lists->highActorHandles)
        if (auto a = h.get(); a && !a->IsDead() && a->IsPlayerTeammate() && a->GetPosition().GetDistance(player->GetPosition()) < 3000.0f) return true;
    return false;
}

// The player inside the captor's place: the demand, the captive, the meeting.
void AtPlace(const gb::KidnapView& v, RE::PlayerCharacter* player) {
    auto& s = S();
    auto* ui = RE::UI::GetSingleton();
    auto* loc = LocationOf(v.form, v.location);
    const bool there = loc && Within(player->GetCurrentLocation(), loc);
    if (there != g.there) {
        g.there = there;
        g.demandAsked = false;
        if (!there && v.kind == gb::KidnapKind::Bait && v.meeting) s.sim->kidnapAt(v.id, false, false);  // walked away
    }
    if (!there) return;
    if (v.kind == gb::KidnapKind::Bait) s.sim->kidnapAt(v.id, true, CompanyNear(player));
    if (g.boxOpen || !ui || ui->GameIsPaused() || ui::Asking() || ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME)) return;
    auto* a = ActorOf(v.followerRef);
    const bool close = a && a->Is3DLoaded() && !a->IsDead() && a->GetPosition().GetDistance(player->GetPosition()) < kFreeUnits;
    if (!close) g.freeAsked = false;
    if (close && !g.freeAsked) {
        g.freeAsked = true;
        AskFree(v, player);
        return;
    }
    if (!g.demandAsked && v.letterRead && v.demand != gb::DemandKind::Meet && !player->IsInCombat()) {
        g.demandAsked = true;
        AskDemand(v);
    }
}

// The captive while held: in the alias, moved when the sim moved him, bound when his 3D is there.
void Upkeep(const gb::KidnapView& v) {
    auto* a = ActorOf(v.followerRef);
    if (!a || !g_captive || g_captive->id != v.id) return;
    if (a->IsDead()) {
        S().sim->kidnapFollowerDied(v.id);
        return;
    }
    Hold(a);
    if (v.placeSerial != g_captive->serial) {
        g_captive->serial = v.placeSerial;
        PlaceAt(a, v);
        g.bound = false;
    }
    if (!a->Is3DLoaded()) {
        g.bound = false;
        return;
    }
    if (!g.bound) {
        auto* proc = a->GetActorRuntimeData().currentProcess;
        if (auto* idle = RE::TESForm::LookupByID<RE::TESIdleForm>(kIdleBound); idle && proc) g.bound = proc->PlayIdle(a, idle, nullptr);
    }
}

}  // namespace

void LoadSettings(gb::KidnapRules& r) {
    auto in = config::Open();
    std::string line, section;
    while (std::getline(in, line)) {
        if (auto c = line.find(';'); c != std::string::npos) line.erase(c);
        line = Trim(line);
        if (line.empty()) continue;
        if (line.front() == '[') {
            section = Trim(line.substr(1, line.find(']') - 1));
            continue;
        }
        const auto eq = line.find('=');
        if (section != "Kidnapping" || eq == std::string::npos) continue;
        const std::string k = Trim(line.substr(0, eq)), v = Trim(line.substr(eq + 1));
        const bool on = v == "1" || v == "true";
        const float f = static_cast<float>(std::atof(v.c_str()));
        const int i = std::atoi(v.c_str());
        if (k == "bEnabled") r.enabled = on;
        else if (k == "bRansom") r.ransom = on;
        else if (k == "bBait") r.bait = on;
        else if (k == "bUltimatum") r.ultimatum = on;
        else if (k == "fDailyChance") r.dailyChance = std::clamp(f, 0.0f, 1.0f);
        else if (k == "iMinDaysPlayed") r.minDaysPlayed = std::max(0, i);
        else if (k == "iCooldownMin") r.cooldownMin = std::max(0, i);
        else if (k == "iCooldownMax") r.cooldownMax = std::max(0, i);
        else if (k == "fRansomScale") r.ransomScale = std::clamp(f, 0.1f, 10.0f);
        else if (k == "iDeadlineDays") r.deadlineDays = std::clamp(i, 1, 60);
        else if (k == "iGraceDays") r.graceDays = std::clamp(i, 1, 60);
        else if (k == "bInjure") r.injure = on;
        else if (k == "bMove") r.move = on;
        else if (k == "bHardcore") r.hardcore = on;
        else if (k == "fDoubleCross") r.doubleCross = std::clamp(f, 0.0f, 1.0f);
        else if (k == "iRattledDays") r.rattledDays = std::clamp(i, 0, 60);
        else if (k == "bComeAlone") r.comeAlone = on;
        else if (k == "bDeeds") r.deeds = on;
        else if (k == "fDeedDoubleCross") r.deedDoubleCross = std::clamp(f, 0.0f, 1.0f);
        else if (k == "fSafehouseMult") r.safehouseMult = std::clamp(f, 0.0f, 5.0f);
        else if (k == "fTownMult") r.townMult = std::clamp(f, 0.0f, 5.0f);
        else if (k == "fWildsMult") r.wildsMult = std::clamp(f, 0.0f, 5.0f);
        else if (k == "sSafehouses") g_ini.safehouses = List(v);
        else if (k == "sNeverTake") g_ini.neverTake = List(v);
        else if (k == "sNeverTakeQuests") g_ini.neverTakeQuests = List(v);
        else if (k == "fMinDistance") g_ini.minDistance = std::max(0.0f, f);
    }
    if (r.cooldownMax < r.cooldownMin) r.cooldownMax = r.cooldownMin;
    spdlog::info("kidnap: {} (ransom {}, bait {}, ultimatum {}, chance {:.3f}/day, cooldown {}-{} d, hardcore {}, safehouse x{:.2f}, town x{:.2f})",
                 r.enabled ? "on" : "off", r.ransom, r.bait, r.ultimatum, r.dailyChance, r.cooldownMin, r.cooldownMax, r.hardcore,
                 r.safehouseMult, r.townMult);
}

void Reset() {
    g = Session{};
    g_locCache.clear();
}

bool Needed(RE::Actor* a) { return a && (NeverTake(a) || QuestNeeds(a)); }

void Tick() {
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!s.worldReady || !s.sim || !player || ++g.poll < 4) return;  // every 2 s
    g.poll = 0;
    if (!HoldQuest() || !Local<RE::TESQuest>(forms::GB_Kidnap)) {
        if (!g.missingWarned) spdlog::warn("kidnap: Grudgeborn.esp (GB_KidnapHold, GB_Kidnap) not loaded: nobody is taken");
        g.missingWarned = true;
        return;
    }
    TendRattled();

    const auto view = s.sim->kidnapView();
    if (view) {
        Journal(*view, player);
        if (view->active) {
            if (!g_captive || g_captive->id != view->id) {
                // Loaded into a kidnapping the co-save knows nothing of (or the record was lost): hold him as he is.
                if (g_captive) Release(nullptr);
                if (auto* a = ActorOf(view->followerRef)) {
                    g_captive = Captive{ .ref = view->followerRef, .id = view->id, .serial = view->placeSerial };
                    g_captive->aggression = a->AsActorValueOwner()->GetBaseActorValue(RE::ActorValue::kAggression);
                }
            }
            Upkeep(*view);
            AtPlace(*view, player);
            return;
        }
        if (g_captive && g_captive->id == view->id) Release(&*view);
    }

    if (!s.settings.kidnap.enabled) return;
    auto* ui = RE::UI::GetSingleton();
    gb::KidnapContext ctx;
    ctx.busy = player->IsInCombat() || !ui || ui->GameIsPaused() || ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME);
    for (std::uint32_t ref : s.sim->kidnapWatch())
        if (auto c = Vet(ActorOf(ref), player)) ctx.candidates.push_back(*c);
    if (ctx.candidates.empty()) return;
    for (const auto& c : s.sim->camps())
        if (camps::CampOpen(c)) ctx.openCamps.push_back(c.index);
    ctx.playerGold = player->GetGoldAmount();
    ctx.playerLevel = player->GetLevel();
    if (auto* cal = RE::Calendar::GetSingleton()) ctx.daysPlayed = cal->GetDaysPassed();
    ctx.playerHold = people::HoldOf(player);
    const auto order = s.sim->pollKidnap(ctx);
    if (!order) return;
    s.sim->kidnapPlaced(order->id, Take(*order));
}

// ---- co-save -----------------------------------------------------------------------------------------------------------

void Save(SKSE::SerializationInterface* s) {
    if (!g_captive && g_rattled.empty()) return;
    if (!s->OpenRecord(kRecord, 1)) return;
    const std::uint8_t has = g_captive ? 1 : 0;
    s->WriteRecordData(&has, sizeof(has));
    if (g_captive) {
        const auto& c = *g_captive;
        s->WriteRecordData(&c.ref, sizeof(c.ref));
        s->WriteRecordData(&c.id, sizeof(c.id));
        s->WriteRecordData(&c.serial, sizeof(c.serial));
        s->WriteRecordData(&c.aggression, sizeof(c.aggression));
        s->WriteRecordData(&c.potentialRank, sizeof(c.potentialRank));
        const auto n = static_cast<std::uint32_t>(c.added.size());
        s->WriteRecordData(&n, sizeof(n));
        for (auto f : c.added) s->WriteRecordData(&f, sizeof(f));
    }
    const auto r = static_cast<std::uint32_t>(g_rattled.size());
    s->WriteRecordData(&r, sizeof(r));
    for (const auto& x : g_rattled) {
        s->WriteRecordData(&x.ref, sizeof(x.ref));
        s->WriteRecordData(&x.until, sizeof(x.until));
        s->WriteRecordData(&x.confidence, sizeof(x.confidence));
    }
}

bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t) {
    if (type != kRecord) return false;
    if (version != 1) return true;
    auto readRef = [&](std::uint32_t& ref) {
        std::uint32_t old = ref;
        if (!s->ReadRecordData(&old, sizeof(old))) return false;
        std::uint32_t now = 0;
        ref = s->ResolveFormID(old, now) ? now : 0;
        return true;
    };
    std::uint8_t has = 0;
    if (!s->ReadRecordData(&has, sizeof(has))) return true;
    if (has) {
        Captive c;
        if (!readRef(c.ref)) return true;
        s->ReadRecordData(&c.id, sizeof(c.id));
        s->ReadRecordData(&c.serial, sizeof(c.serial));
        s->ReadRecordData(&c.aggression, sizeof(c.aggression));
        s->ReadRecordData(&c.potentialRank, sizeof(c.potentialRank));
        std::uint32_t n = 0;
        s->ReadRecordData(&n, sizeof(n));
        for (std::uint32_t i = 0; i < n && i < 64; ++i) {
            std::uint32_t f = 0;
            if (readRef(f) && f) c.added.push_back(f);
        }
        if (c.ref) g_captive = c;
    }
    std::uint32_t r = 0;
    s->ReadRecordData(&r, sizeof(r));
    for (std::uint32_t i = 0; i < r && i < 64; ++i) {
        Rattled x;
        if (!readRef(x.ref)) break;
        s->ReadRecordData(&x.until, sizeof(x.until));
        s->ReadRecordData(&x.confidence, sizeof(x.confidence));
        if (x.ref) g_rattled.push_back(x);
    }
    return true;
}

void Revert() {
    g_captive.reset();
    g_rattled.clear();
    Reset();
}

}  // namespace grudge::kidnap
