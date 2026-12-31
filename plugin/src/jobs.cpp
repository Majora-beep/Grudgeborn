// Jobs in the game: the quest gates that open job offers, offers put in front of the player (a message box while the
// member who brings it walks up), and the things that finish jobs: a mark spoken to, goods handed over in dialogue, an
// item slipped into a mark's pockets, a man brought to the right hold, a Location cleared. And paying the player.
// Everything that touches the simulation or the game runs on the main thread (the ticker); the event sinks only queue.
#include "state.h"

#include "gb/fort_watch.h"

#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace grudge::jobs {
namespace {

// What the player must do with a watched person (a mark, a recipient, an escorted man).
struct Watch {
    std::uint32_t job = 0;
    gb::JobObjective objective = gb::JobObjective::None;
    RE::TESBoundObject* item = nullptr;  // Deliver/Plant
    int count = 0;
    std::string itemKey;
    std::string destHold;                // Escort
    std::string itemName;                // Fetch: "eight bear pelts"
    bool captive = false;                // Meet: jobfield.cpp sees to it
    bool forgive = false;                // Deliver: he was never given the item
};

std::mutex g_queueMutex;
std::vector<RE::FormID> g_spoke;                                 // dialogue opened with these (queued by the sink)
std::vector<std::pair<RE::FormID, RE::FormID>> g_slipped;        // (container, item) the player put into someone's pockets
std::unordered_map<RE::FormID, Watch> g_watches;                 // main thread only
std::unordered_set<RE::FormID> g_escorting;                      // escorted men given the follow package
std::set<std::uint32_t> g_arrived;                               // escort jobs already reported done
std::map<std::string, bool> g_locCleared;                        // watched Location editor ID -> cleared when last looked
std::map<std::string, gb::FortWatch> g_forts;                    // forts the game never marks cleared, by Location editor ID
std::map<std::string, gb::RoomsWatch> g_rooms;                   // and the other places it never marks (saved: which rooms are done)
std::set<std::string> g_gatesSent;                               // "TG02:20" sent this session (the world keeps them anyway)
std::atomic_bool g_boxOpen{ false };
int g_poll = 0;

std::pair<std::string, RE::FormID> SplitForm(const std::string& s) {
    const auto bar = s.find('|');
    if (bar == std::string::npos) return { {}, 0 };
    return { s.substr(0, bar), static_cast<RE::FormID>(std::strtoul(s.c_str() + bar + 1, nullptr, 16)) };
}

template <class T>
T* LookupForm(const std::string& pluginForm) {
    auto [plugin, id] = SplitForm(pluginForm);
    auto* dh = RE::TESDataHandler::GetSingleton();
    auto* form = dh && id ? dh->LookupForm(id, plugin) : nullptr;
    return form ? form->As<T>() : nullptr;  // not LookupForm<T>: it wants the exact type, and no form is a plain TESBoundObject
}

RE::TESBoundObject* ItemFor(const std::string& key) {
    auto& items = S().data.jobs.itemForms;
    auto it = items.find(key);
    return it != items.end() ? LookupForm<RE::TESBoundObject>(it->second) : nullptr;
}

std::string ItemName(RE::TESBoundObject* item, const std::string& fallback) {
    const char* n = item ? item->GetName() : nullptr;
    return n && *n ? std::string(n) : fallback;
}

// A Location by the editor ID the sim uses: through jobs.json's plugin|FormID, or the camp's own in camps.json (Locations
// keep no editor IDs at runtime), else by editor ID if a mod restored them.
RE::BGSLocation* FindLocation(const std::string& editorId) {
    for (const auto& p : S().data.jobs.places)
        if (p.location == editorId && !p.form.empty())
            if (auto* loc = LookupForm<RE::BGSLocation>(p.form)) return loc;
    for (const auto& c : S().data.camps)
        if (c.location == editorId && !c.form.empty()) {
            std::string form = c.form;
            if (const auto colon = form.find(':'); colon != std::string::npos) form[colon] = '|';
            if (auto* loc = LookupForm<RE::BGSLocation>(form)) return loc;
        }
    return RE::TESForm::LookupByEditorID<RE::BGSLocation>(editorId);
}

void PushMet(RE::Actor* actor) { events::Push({ gb::GameEvent::Kind::Met, people::Describe(actor) }); }

// Job gates (jobs.json playerGate / playerBlock): the game's current stage of each quest.
void PollGates() {
    auto& s = S();
    for (const auto& g : s.sim->jobGates()) {
        int cur = 0;
        if (constexpr std::string_view kAt = "@location:"; g.quest.starts_with(kAt)) {  // the player stands there, or in a place inside it
            auto* pc = RE::PlayerCharacter::GetSingleton();
            const auto* place = LookupForm<RE::BGSLocation>(g.quest.substr(kAt.size()));
            for (auto* loc = pc ? pc->GetCurrentLocation() : nullptr; loc && place && !cur; loc = loc->parentLoc) cur = loc == place;
            if (!cur) continue;
        } else if (auto* q = RE::TESForm::LookupByEditorID<RE::TESQuest>(g.quest)) {
            cur = q->GetCurrentStageID();
        } else {
            continue;
        }
        if (g.stages.empty()) continue;
        const bool hit = g.exact ? std::ranges::find(g.stages, cur) != g.stages.end() : cur >= g.stages.front();
        if (!hit) continue;
        const std::string tag = std::format("{}:{}", g.quest, cur);
        if (!g_gatesSent.insert(tag).second) continue;
        gb::GameEvent ev{ gb::GameEvent::Kind::QuestStage };
        ev.quest = g.quest;
        ev.stage = cur;
        s.sim->handle(ev);
        spdlog::info("jobs: quest {} at stage {} (job gate)", g.quest, cur);
    }
}

// An escorted man walks with the player (Skyrim.esm's PlayerFollowerPackage), and catches up the way followers do if
// he falls far behind or the player went through a door.
void KeepEscort(RE::Actor* a, RE::PlayerCharacter* player) {
    static RE::TESPackage* follow = nullptr;
    static bool looked = false;
    if (!looked) {
        looked = true;
        follow = LookupForm<RE::TESPackage>(S().data.jobs.escortPackage);
        if (!follow) spdlog::warn("jobs: escort package {} not found; escorts only catch up", S().data.jobs.escortPackage);
    }
    if (follow && a->GetCurrentPackage() != follow) {
        a->PutCreatedPackage(follow, true, false, true);
        a->EvaluatePackage(true, false);
    }
    g_escorting.insert(a->GetFormID());
    auto* pc = player->GetParentCell();
    const bool elsewhere = a->GetParentCell() != pc && (a->GetWorldspace() != player->GetWorldspace() || (pc && pc->IsInteriorCell()));
    if (!a->IsInCombat() && !player->IsInCombat() && (elsewhere || a->GetPosition().GetDistance(player->GetPosition()) > 4000.0f)) a->MoveTo(player);
}

bool InPlace(RE::TESObjectREFR* r, RE::BGSLocation* loc) {
    for (auto* l = r ? r->GetCurrentLocation() : nullptr; l; l = l->parentLoc)
        if (l == loc) return true;
    return false;
}

// Who stands and who lies dead where the player is: the whole room, or the ground about him.
gb::FortWatch::Look LookRound(const std::string& holderKey, RE::BGSLocation* loc, RE::PlayerCharacter* player) {
    gb::FortWatch::Look look;
    auto* cell = player->GetParentCell();
    look.there = cell && InPlace(player, loc);
    look.fighting = player->IsInCombat();
    if (!look.there) return look;
    const gb::Outfit* holder = nullptr;
    for (const auto& d : S().data.outfits)
        if (!holderKey.empty() && d.outfit.key == holderKey) holder = &d.outfit;
    const auto count = [&](RE::TESObjectREFR* r) {
        auto* a = r ? r->As<RE::Actor>() : nullptr;
        if (!a || a == player || a->IsDisabled() || a->IsDeleted() || a->IsSummoned() || a->IsCommandedActor() || a->IsPlayerTeammate() || people::IsFollower(a) || !InPlace(a, loc))
            return RE::BSContainer::ForEachResult::kContinue;
        if (!a->HasKeywordString("ActorTypeNPC") && !a->HasKeywordString("ActorTypeUndead")) return RE::BSContainer::ForEachResult::kContinue;  // a wolf holds nothing
        if (a->IsDead()) {
            look.fallen += !(a->GetFormFlags() & RE::Actor::RecordFlags::kStartsDead);  // not the bodies the game lays out
            return RE::BSContainer::ForEachResult::kContinue;
        }
        bool his = a->IsHostileToActor(player);
        if (!his && holder)
            for (const auto& k : factions::KeysOf(a)) his = his || std::ranges::find(holder->gameFactions, k) != holder->gameFactions.end();
        ++(his ? look.standing : look.others);
        return RE::BSContainer::ForEachResult::kContinue;
    };
    if (cell->IsInteriorCell()) cell->ForEachReference(count);
    else if (auto* tes = RE::TES::GetSingleton()) tes->ForEachReferenceInRange(player, 12000.0f, count);
    return look;
}

// Skyrim marks a place cleared when its boss dies: it needs LocTypeClearable and a boss of its own.
bool GameMarks(RE::BGSLocation* loc) {
    static auto* clearable = RE::TESForm::LookupByID<RE::BGSKeyword>(0x000F5E80);  // LocTypeClearable
    if (!clearable || !loc->HasKeyword(clearable)) return false;
    return std::ranges::any_of(loc->specialRefs, [](const auto& r) { return r.type && r.type->GetFormID() == 0x000130F7; });  // LCRT Boss
}

// The rooms of a place, once looked up.
const std::vector<std::uint32_t>& RoomsOf(RE::BGSLocation* loc) {
    static std::map<RE::FormID, std::vector<std::uint32_t>> known;
    const auto [it, first] = known.try_emplace(loc->GetFormID());
    auto* dh = first ? RE::TESDataHandler::GetSingleton() : nullptr;
    if (dh)
        for (auto* c : dh->interiorCells)
            for (auto* l = c ? c->GetLocation() : nullptr; l; l = l->parentLoc)
                if (l == loc) {
                    it->second.push_back(c->GetFormID());
                    break;
                }
    return it->second;
}

// A place Skyrim never marks cleared (gb/fort_watch.h). A civil war fort: nearly all its men are out of doors, in cells
// loaded together, so it is only judged from out there; the few in Fort Kastav's and Fort Snowhawk's cellars don't hold it.
// Any other (Movarth's Lair): room by room, as the player goes through it.
bool PlaceTaken(const gb::JobWatch& w, RE::BGSLocation* loc, RE::PlayerCharacter* player) {
    static auto* fort = RE::TESForm::LookupByID<RE::BGSKeyword>(0x000130E7);  // LocTypeMilitaryFort
    if (!player || GameMarks(loc)) return false;
    auto look = LookRound(w.holder, loc, player);
    auto* cell = player->GetParentCell();
    const bool indoors = cell && cell->IsInteriorCell();
    if (fort && loc->HasKeyword(fort)) {
        look.there = look.there && !indoors;
        if (!g_forts[w.location].look(look)) return false;
    } else {
        if (!look.there) return false;
        const auto& rooms = RoomsOf(loc);
        auto& watch = g_rooms[w.location];
        const auto before = watch.done.size();
        const std::uint32_t room = indoors ? cell->GetFormID() : gb::RoomsWatch::kOutside;
        if (!watch.look(room, look, rooms)) {
            if (watch.done.size() > before) spdlog::info("jobs: {}: {:08X} is empty; {} of {} rooms done", w.location, room, watch.done.size(), rooms.size());
            return false;
        }
    }
    spdlog::info("jobs: {} is taken: {} dead, {} standing, {} others", w.location, look.fallen, look.standing, look.others);
    return true;
}

// Marks and recipients to watch, escorts to keep, Locations whose cleared flag completes a job (false -> true only).
void PollWatches(const gb::PlayerState& st) {
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto watches = s.sim->jobWatches();
    std::unordered_map<RE::FormID, Watch> now;
    std::map<std::string, bool> seen;
    for (const auto& w : watches) {
        if (w.targetRef) {
            Watch& x = now[w.targetRef];
            x.job = w.id;
            x.objective = w.objective;
            x.itemKey = w.item;
            x.item = w.item.empty() ? nullptr : ItemFor(w.item);
            x.count = w.count;
            x.destHold = w.destHold;
            x.itemName = w.itemName;
            x.captive = w.captive;
            x.forgive = w.forgive;
            if (!w.item.empty() && !x.item) spdlog::warn("jobs: item {} for job {} not found", w.item, w.id);
        }
        if (w.objective == gb::JobObjective::Escort && w.targetRef && player) {
            auto* a = RE::TESForm::LookupByID<RE::Actor>(w.targetRef);
            if (a && !a->IsDead() && a->Is3DLoaded()) {
                KeepEscort(a, player);
                if (st.hold == w.destHold && (!w.townOnly || people::InTown(a)) && a->GetPosition().GetDistance(player->GetPosition()) < 1500.0f && g_arrived.insert(w.id).second) {
                    PushMet(a);
                    spdlog::info("jobs: escort {} arrived in {}", w.id, w.destHold);
                }
            }
        }
        if (w.objective != gb::JobObjective::Clear || w.location.empty()) continue;
        auto* loc = FindLocation(w.location);
        if (!loc) {
            if (!g_locCleared.contains(w.location)) spdlog::warn("jobs: location {} not found", w.location);
            seen[w.location] = false;
            continue;
        }
        const bool cleared = loc->IsCleared();
        auto it = g_locCleared.find(w.location);
        if (it != g_locCleared.end() && !it->second && cleared) {
            gb::GameEvent ev{ gb::GameEvent::Kind::LocationCleared };
            ev.location = w.location;
            s.sim->handle(ev);
            spdlog::info("jobs: {} cleared", w.location);
        } else if (it == g_locCleared.end() && cleared) {  // the player had been there before the job was given (an older version's; now such places are passed over)
            gb::GameEvent ev{ gb::GameEvent::Kind::LocationCleared };
            ev.location = w.location;
            s.sim->handle(ev);
            spdlog::info("jobs: {} was cleared already; the job there is done", w.location);
        } else if (!cleared && PlaceTaken(w, loc, player)) {
            gb::GameEvent ev{ gb::GameEvent::Kind::LocationCleared };
            ev.location = w.location;
            s.sim->handle(ev);
        }
        seen[w.location] = cleared;
    }
    g_locCleared = std::move(seen);
    std::erase_if(g_forts, [](const auto& f) { return !g_locCleared.contains(f.first); });
    std::erase_if(g_rooms, [](const auto& f) { return !g_locCleared.contains(f.first); });
    // Escorts that ended: back to their own AI.
    for (auto it = g_escorting.begin(); it != g_escorting.end();) {
        auto w = now.find(*it);
        if (w != now.end() && w->second.objective == gb::JobObjective::Escort) {
            ++it;
            continue;
        }
        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(*it); a && !a->IsDead()) a->EvaluatePackage(true, true);
        it = g_escorting.erase(it);
    }
    g_watches = std::move(now);
}

// Dialogue opened, item slipped: decide on the main thread what it finishes.
void HandleQueued() {
    std::vector<RE::FormID> spoke;
    std::vector<std::pair<RE::FormID, RE::FormID>> slipped;
    {
        std::lock_guard lock(g_queueMutex);
        spoke.swap(g_spoke);
        slipped.swap(g_slipped);
    }
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    for (RE::FormID ref : spoke) {
        auto* a = RE::TESForm::LookupByID<RE::Actor>(ref);
        if (!a || !player) continue;
        if (!news::IsCourier(a)) events::Push({ gb::GameEvent::Kind::Talked, people::Describe(a) });  // his outfit is known now (world_discovery.cpp)
        auto w = g_watches.find(ref);
        if (w == g_watches.end()) {
            // Someone the world knows: he may have a favour to ask.
            if (s.sim->nameFor(ref)) PushMet(a);
            continue;
        }
        switch (w->second.objective) {
        case gb::JobObjective::Meet:
            if (!w->second.captive) PushMet(a);
            break;
        case gb::JobObjective::Fetch: {
            auto* item = w->second.item;
            const int have = item ? player->GetInventoryCounts()[item] : 0;
            if (!item || have < w->second.count) {
                if (have > 0) RE::SendHUDMessage::ShowHUDMessage(std::format("You have {} of the {} asked for.", have, w->second.count).c_str());
                PushMet(a);  // it settles nothing: the simulation waits for the goods
                break;
            }
            s.sim->jobGoods(w->second.job, true);
            player->RemoveItem(item, w->second.count, RE::ITEM_REMOVE_REASON::kStoreInContainer, nullptr, a);
            RE::SendHUDMessage::ShowHUDMessage(std::format("You hand over {}.", w->second.itemName).c_str());
            PushMet(a);
            break;
        }
        case gb::JobObjective::Deliver: {
            auto* item = w->second.item;
            const int have = item ? player->GetInventoryCounts()[item] : 0;
            const std::string name = ItemName(item, w->second.itemKey);
            if (!item || (have < w->second.count && w->second.forgive)) {
                // Our own failing, never his: up to 0.1.8.1 the item was never found, and never put in his bag.
                spdlog::warn("jobs: job {} done without its {} ({})", w->second.job, w->second.itemKey, item ? "never given" : "no such item in the game");
                PushMet(a);
                break;
            }
            if (have < w->second.count) {
                RE::SendHUDMessage::ShowHUDMessage(std::format("You no longer have the {} to hand over.", name).c_str());
                break;
            }
            player->RemoveItem(item, w->second.count, RE::ITEM_REMOVE_REASON::kStoreInContainer, nullptr, a);
            RE::SendHUDMessage::ShowHUDMessage(std::format("You hand over {}{}.", w->second.count > 1 ? std::format("{} ", w->second.count) : "", name).c_str());
            PushMet(a);
            break;
        }
        default: break;  // a planting is done with the hands, an escort by arriving
        }
    }
    for (auto [container, base] : slipped) {
        auto w = g_watches.find(container);
        if (w == g_watches.end() || w->second.objective != gb::JobObjective::Plant || !w->second.item || w->second.item->GetFormID() != base) continue;
        auto* a = RE::TESForm::LookupByID<RE::Actor>(container);
        if (!a) continue;
        if (a->GetInventoryCounts()[w->second.item] < std::max(1, w->second.count)) continue;
        spdlog::info("jobs: planted {} on {:08X} (job {})", w->second.itemKey, container, w->second.job);
        PushMet(a);
    }
}

void Pay() {
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    for (const auto& p : s.sim->collectJobPayouts()) {
        if (p.gold > 0)
            if (auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(0x0000000F)) player->AddObjectToContainer(gold, nullptr, p.gold, nullptr);
        std::string text = p.text;
        if (!p.item.empty()) {
            if (auto* item = ItemFor(p.item)) {
                player->AddObjectToContainer(item, nullptr, std::max(1, p.count), nullptr);
                if (p.gold > 0) text += std::format(" And: {}.", ItemName(item, p.item));
            } else {
                spdlog::warn("jobs: item {} not found", p.item);
            }
        }
        ui::Notice(gb::NoticeMsg{ .key = "job.done", .text = text, .level = gb::Notice::Prompt });  // the reward, in hand
        spdlog::info("jobs: gave {} gold{} for job {}", p.gold, p.item.empty() ? "" : std::format(" and {} x{}", p.item, p.count), p.id);
    }
}

void ShowOffer(const gb::JobView& v) {
    const auto up = [](std::string t) {
        if (!t.empty()) t[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(t[0])));
        return t;
    };
    ui::Prompt q;
    q.title = up(v.typeName);
    q.sub = v.personal          ? std::format("{} asks a favour of you", v.giver.empty() ? std::string("Someone") : v.giver)
          : v.giver.empty() ? std::format("A runner from {} has work for you", v.employer)
                              : std::format("{} of {} has work for you", v.giver, v.employer);
    q.text = up(v.text) + ".";
    q.person = v.giverPerson;
    q.name = v.giver;
    if (v.carryCount > 0) q.facts.emplace_back("You carry", v.carryName);
    q.facts.emplace_back("Pay", std::format("{} septims{}", v.reward, v.item.empty() ? "" : ", and something extra"));
    if (!v.hold.empty()) q.facts.emplace_back("Where", v.hold);
    if (!v.difficultyWord.empty()) q.facts.emplace_back("Danger", up(v.difficultyWord));
    q.facts.emplace_back("Time", v.timeText);
    if (!v.targetOutfit.empty() && v.targetOutfit != v.employer) q.facts.emplace_back("Against", v.targetOutfit);
    if (!v.why.empty()) q.note = up(v.why) + ".";
    if (!v.payNote.empty()) q.note += (q.note.empty() ? "" : " ") + v.payNote;
    q.buttons = { v.personal ? "Agree" : "Take the job", v.personal ? "Refuse" : "Turn it down" };
    q.then = [id = v.id](int button) {
        g_boxOpen = false;
        if (auto& s = S(); s.sim && s.worldReady) {
            s.sim->answerJob(id, button == 0);
            spdlog::info("jobs: offer {} {}", id, button == 0 ? "accepted" : "refused");
        }
    };
    g_boxOpen = true;
    ui::Ask(std::move(q));
}

// Dialogue opened with someone: queued, decided in HandleQueued.
struct DialogueSink : RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* e, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
        if (!e || !e->opening || e->menuName != RE::DialogueMenu::MENU_NAME) return RE::BSEventNotifyControl::kContinue;
        auto* topics = RE::MenuTopicManager::GetSingleton();
        auto speaker = topics ? topics->speaker.get() : RE::NiPointer<RE::TESObjectREFR>{};
        auto* actor = speaker ? speaker->As<RE::Actor>() : nullptr;
        if (!actor) return RE::BSEventNotifyControl::kContinue;
        std::lock_guard lock(g_queueMutex);
        if (g_spoke.size() < 32) g_spoke.push_back(actor->GetFormID());
        return RE::BSEventNotifyControl::kContinue;
    }
};

// The player moved an item into someone else's inventory: reverse pickpocketing, the way evidence is planted.
struct ContainerSink : RE::BSTEventSink<RE::TESContainerChangedEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* e, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override {
        if (!e || e->oldContainer != 0x14 || !e->newContainer || e->newContainer == 0x14) return RE::BSEventNotifyControl::kContinue;
        std::lock_guard lock(g_queueMutex);
        if (g_slipped.size() < 32) g_slipped.push_back({ e->newContainer, e->baseObj });
        return RE::BSEventNotifyControl::kContinue;
    }
};

}  // namespace

RE::TESBoundObject* ItemOf(const std::string& key) { return ItemFor(key); }

void Install() {
    static DialogueSink dialogue;
    static ContainerSink container;
    if (auto* ui = RE::UI::GetSingleton()) ui->AddEventSink<RE::MenuOpenCloseEvent>(&dialogue);
    if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) events->AddEventSink<RE::TESContainerChangedEvent>(&container);
    spdlog::info("jobs: sinks installed; {} job types, {} favours, {} quest gates", S().data.jobs.types.size(), S().data.jobs.personal.size(),
                 S().data.jobs.gates().size());
}

void Reset() {
    g_gatesSent.clear();
    g_locCleared.clear();
    g_forts.clear();
    g_arrived.clear();
    g_escorting.clear();
    g_watches.clear();
    g_boxOpen = false;
    std::lock_guard lock(g_queueMutex);
    g_spoke.clear();
    g_slipped.clear();
}

// The base of an outfit in its last stand, which the game never marks: nobody left standing about the player, and at
// least three of them dead.
bool LastStandTaken(RE::BGSLocation* loc, const std::string& holderKey) {
    static gb::FortWatch watch;
    static RE::BGSLocation* at = nullptr;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !loc || GameMarks(loc)) return false;
    if (at != loc) watch = {};
    at = loc;
    const auto look = LookRound(holderKey, loc, player);
    if (look.fallen < gb::FortWatch::kFallen) {
        watch = {};
        return false;
    }
    return watch.look(look);
}

void Save(SKSE::SerializationInterface* s) {
    std::vector<std::pair<std::string, std::vector<RE::FormID>>> all;
    for (const auto& [place, w] : g_rooms) {
        std::vector<RE::FormID> ids(w.done.begin(), w.done.end());
        if (w.outside) ids.push_back(0xFFFFFFFF);  // its men were seen outside
        if (!ids.empty()) all.push_back({ place, std::move(ids) });
    }
    if (all.empty() || !s->OpenRecord(kRecord, 1)) return;
    const auto put = [s](std::uint32_t v) { s->WriteRecordData(&v, sizeof(v)); };
    put(static_cast<std::uint32_t>(all.size()));
    for (const auto& [place, ids] : all) {
        put(static_cast<std::uint32_t>(place.size()));
        s->WriteRecordData(place.data(), static_cast<std::uint32_t>(place.size()));
        put(static_cast<std::uint32_t>(ids.size()));
        for (RE::FormID id : ids) put(id);
    }
}

bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t) {
    if (type != kRecord) return false;
    g_rooms.clear();
    if (version != 1) return true;
    const auto get = [s] {
        std::uint32_t v = 0;
        return s->ReadRecordData(&v, sizeof(v)) == sizeof(v) ? v : 0u;
    };
    const std::uint32_t n = get();
    for (std::uint32_t i = 0; i < n && i < 64; ++i) {
        const std::uint32_t len = get();
        if (!len || len > 256) return true;
        std::string place(len, '\0');
        s->ReadRecordData(place.data(), len);
        const std::uint32_t rooms = get();
        for (std::uint32_t k = 0; k < rooms && k < 256; ++k) {
            const std::uint32_t id = get();
            RE::FormID now = 0;
            if (id == 0xFFFFFFFF) g_rooms[place].outside = true;
            else if (id == gb::RoomsWatch::kOutside) g_rooms[place].done.insert(id);
            else if (s->ResolveFormID(id, now)) g_rooms[place].done.insert(now);
        }
    }
    return true;
}

void Revert() { g_rooms.clear(); }

void Tick(const gb::PlayerState& st) {
    auto& s = S();
    if (!s.sim || !s.data.jobs.loaded) return;
    if (++g_poll >= 4) {  // every 2 s
        g_poll = 0;
        PollGates();
        PollWatches(st);
    }
    HandleQueued();
    Pay();
    auto* ui = RE::UI::GetSingleton();
    auto* player = RE::PlayerCharacter::GetSingleton();
    // A queued box the game dropped (a load, another menu) would block offers for good: give up on it after 30 s.
    static int unshown = 0;
    if (g_boxOpen && ui && !ui::Asking() && !ui->GameIsPaused()) {
        if (++unshown > 60) {
            g_boxOpen = false;
            spdlog::warn("jobs: offer box never showed; offers resume");
        }
    } else {
        unshown = 0;
    }
    if (g_boxOpen || st.inQuestScene || !ui || !player || ui->GameIsPaused() || ui::Asking() ||
        ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) || player->IsInCombat())
        return;
    if (auto offer = s.sim->pollJobOffer(st)) ShowOffer(*offer);
}

}  // namespace grudge::jobs
