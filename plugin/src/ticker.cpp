// Game time and the player: twice a second, on the main thread.
#include "state.h"

#include "gb/calendar.h"

#include <set>

namespace grudge::ticker {
namespace {

std::atomic_bool g_started{ false };
std::atomic_bool g_queued{ false }, g_hurried{ false };
float g_lastHours = -1;
RE::NiPoint3 g_lastPos;
std::chrono::steady_clock::time_point g_lastReal;
int g_questPoll = 0;
std::set<std::string> g_questsSent;  // this session; the world also applies each outcome only once

// Followers joining and leaving. Teammates are found among the loaded actors; once known, a follower is checked by
// reference, so one left behind far away (unloaded) still counts as with the player until dismissed.
std::set<RE::FormID> g_followers;
void ScanFollowers() {
    auto& s = S();
    std::set<RE::FormID> now;
    if (auto* lists = RE::ProcessLists::GetSingleton()) {
        for (auto& h : lists->highActorHandles)
            if (auto a = h.get(); a && people::IsFollower(a.get())) now.insert(a->GetFormID());
    }
    for (RE::FormID ref : g_followers)
        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(ref); a && people::IsFollower(a)) now.insert(ref);
    for (RE::FormID ref : now) {
        if (g_followers.contains(ref)) continue;
        gb::GameEvent ev{ gb::GameEvent::Kind::FollowerStatus };
        ev.follower = people::DescribeFollower(RE::TESForm::LookupByID<RE::Actor>(ref));
        ev.with = true;
        s.sim->handle(ev);
        spdlog::info("follower: {} joined", ev.follower.name);
    }
    for (RE::FormID ref : g_followers) {
        if (now.contains(ref)) continue;
        auto* a = RE::TESForm::LookupByID<RE::Actor>(ref);
        if (!a) continue;
        gb::GameEvent ev{ gb::GameEvent::Kind::FollowerStatus };
        ev.follower = people::DescribeFollower(a);  // where: the place he was left
        ev.with = false;
        s.sim->handle(ev);
        spdlog::info("follower: {} left, at {}", ev.follower.name, ev.follower.where);
    }
    g_followers = std::move(now);
}

// How far the main quest has come: the furthest step (world.json "mainQuest") that is running or done.
std::string g_mqSent;
void PollMainQuest() {
    auto& s = S();
    const auto& steps = s.data.mainQuest;
    for (int i = static_cast<int>(steps.size()) - 1; i >= 0; --i) {
        auto* q = RE::TESForm::LookupByEditorID<RE::TESQuest>(steps[static_cast<std::size_t>(i)].quest);
        if (!q || !(quests::Running(q) || q->IsCompleted())) continue;
        const std::string tag = std::format("{}:{}:{}", q->GetFormEditorID(), q->GetCurrentStageID(), q->IsCompleted());
        if (tag == g_mqSent) return;
        g_mqSent = tag;
        gb::GameEvent ev{ gb::GameEvent::Kind::MainQuest };
        ev.quest = steps[static_cast<std::size_t>(i)].quest;
        ev.stage = q->GetCurrentStageID();
        ev.with = q->IsCompleted();
        s.sim->handle(ev);
        return;
    }
}

// Quest outcomes the outfits care about (outfits.json "questRules"). MS08's endings just Stop() the quest without
// setting a later stage, so the current stage still names the ending when we look. Quests keep their editor IDs.
// The Powers' quest deeds work the same way: their endings sit on the stage the quest stopped at.
void PollQuests() {
    auto& s = S();
    auto watch = [&](const std::string& quest, int stage, const std::string& who, bool orLater = false) {
        const std::string tag = std::format("{}:{}", quest, stage);
        if (g_questsSent.contains(tag)) return;
        auto* q = RE::TESForm::LookupByEditorID<RE::TESQuest>(quest);
        if (!q) return;
        const int now = q->GetCurrentStageID();
        if (orLater ? now < stage : now != stage) return;
        g_questsSent.insert(tag);
        gb::GameEvent ev{ gb::GameEvent::Kind::QuestStage };
        ev.quest = quest;
        ev.stage = stage;
        s.sim->handle(ev);
        spdlog::info("quest: {} reached stage {} ({})", quest, stage, who);
    };
    for (const auto& def : s.data.outfits) {
        for (const auto& d : def.outfit.deeds)
            if (!d.quest.empty()) watch(d.quest, d.stage, def.outfit.key, d.orLater);
    }
    for (const auto& e : s.data.alliances.questEvents) watch(e.quest, e.stage, "alliances", e.orLater);  // armistices (alliances.json)
    // Outfits' quest rules go one outfit at a time: a rule may hold only under a game global (DLC1VQ08's two endings).
    for (const auto& def : s.data.outfits)
        for (const auto& r : def.outfit.questRules) {
            const std::string tag = std::format("{}:{}:{}", def.outfit.key, r.quest, r.stage);
            if (g_questsSent.contains(tag)) continue;
            auto* q = RE::TESForm::LookupByEditorID<RE::TESQuest>(r.quest);
            if (!q || q->GetCurrentStageID() != r.stage) continue;
            if (!r.global.empty()) {  // one ending of a quest shared by two sides (DLC1VQ08: DLC1PlayingVampireLine)
                auto* g = RE::TESForm::LookupByEditorID<RE::TESGlobal>(r.global);
                if (!g || g->value != r.globalValue) continue;
            }
            g_questsSent.insert(tag);
            gb::GameEvent ev{ gb::GameEvent::Kind::QuestStage };
            ev.quest = r.quest;
            ev.stage = r.stage;
            ev.outfitKey = def.outfit.key;
            s.sim->handle(ev);
            spdlog::info("quest: {} reached stage {} ({})", r.quest, r.stage, def.outfit.key);
        }
}

void Tick() {
    g_queued = false;
    const Doing doing("the tick");
    defeat::Tick();
    gear::Tick();
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cal = RE::Calendar::GetSingleton();
    auto* ui = RE::UI::GetSingleton();
    letters::Tick();
    grudge::ui::Tick();  // lines, title cards, the name card (runs while paused too: it hides the HUD view)
    if (!s.worldReady || !s.sim || !player || !cal || !ui || ui->GameIsPaused() || !player->Is3DLoaded()) return;

    removal::Tick();
    mercy::Tick();
    severed::Tick();
    masks::Tick();
    voice::Tick();
    favors::Tick();
    for (auto& ev : events::Drain()) s.sim->handle(ev);
    people::TickRescues();
    travel::Tick();
    bodies::Tick();
    scars::Tick();
    if (++g_questPoll >= 4) {  // every 2 s
        g_questPoll = 0;
        PollQuests();
        ScanFollowers();
        people::TickFollowing();
        PollMainQuest();
        story::Poll();
    }

    const float hours = cal->GetHoursPassed();
    s.sim->advanceTo(gb::fromSkyrimHours(hours));
    const float dt = g_lastHours < 0 ? 0.0f : std::max(0.0f, hours - g_lastHours);
    g_lastHours = hours;

    const auto now = std::chrono::steady_clock::now();
    const float realDt = std::chrono::duration<float>(now - g_lastReal).count();
    g_lastReal = now;
    const auto pos = player->GetPosition();
    const float speed = realDt > 0 ? pos.GetDistance(g_lastPos) / realDt : 0.0f;
    g_lastPos = pos;

    gb::PlayerState st;
    st.hold = people::HoldOf(player);
    st.inTown = people::InTown(player);
    st.hall = news::HallOf(player);  // a printed funeral under way there gathers its mourners
    st.inn = news::InnOf(player);    // a man keeping his evening there is at a table
    st.bound = travel::BoundHold();  // where his quest takes him: informants may tell a hunter
    const float hour = cal->GetHour();
    st.night = hour >= 21.0f || hour < 5.0f;
    st.speed = speed > 5000 ? 0 : speed;  // a load-door jump is not riding
    // Stay out of the game's own scenes: dialogue, combat already under way, interiors for now.
    auto* cell = player->GetParentCell();
    st.inQuestScene = ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) || player->IsInCombat() || (cell && cell->IsInteriorCell());
    st.inDialogue = ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME);
    st.inCombat = player->IsInCombat();
    st.outdoors = !(cell && cell->IsInteriorCell());
    st.undeadNear = false;
    if (st.inCombat)
        if (auto* lists = RE::ProcessLists::GetSingleton())
            for (auto& handle : lists->highActorHandles) {
                auto a = handle.get();
                if (a && !a->IsDead() && a->HasKeywordString("ActorTypeUndead") && a->IsHostileToActor(player) &&
                    a->GetPosition().GetDistance(player->GetPosition()) < 2500.0f) {
                    st.undeadNear = true;
                    break;
                }
            }
    auto* av = player->AsActorValueOwner();
    const float maxHealth = av->GetPermanentActorValue(RE::ActorValue::kHealth);
    st.health = maxHealth > 0 ? std::clamp(av->GetActorValue(RE::ActorValue::kHealth) / maxHealth, 0.0f, 1.0f) : 1.0f;
    if (dt > 0 && dt < 2.0f) s.sim->tickPlayer(st, dt);  // waits and fast travel don't spawn ambushes on arrival
    camps::Tick(st);
    jobs::Tick(st);
    jobfield::Tick();
    job_journal::Tick();
    actions::Tick(st, dt);
    witness::Tick(st);
    portraits::Tick();
    beasts::Tick();
    planned::Tick(st);
    vampires::Tick();
    nightcrimes::Tick();
    planned::Tick(st);
    raids::Tick();
    hunts::Tick(st);
    townsfolk::Tick();
    checkpoints::Tick(st);
    alife::Tick();
    roads::Tick();
    carts::Tick(st);
    minds::Tick(st);
    street::Tick();
    rites::Tick();
    tendrils::Tick();
    intel::Tick(st);
    kidnap::Tick();
    recruit::Tick();
    membership::Tick();
}

}  // namespace

void ResetClock() {
    gear::Reset();
    severed::Reset();
    masks::Reset();
    alife::Reset();
    roads::Reset();
    g_lastHours = -1;
    witness::Reset();
    g_questsSent.clear();
    g_followers.clear();
    g_mqSent.clear();
    jobs::Reset();
    job_journal::Reset();
    actions::Reset();
    planned::Reset();
    vampires::Reset();
    nightcrimes::Reset();
    planned::Reset();
    raids::Reset();
    hunts::Reset();
    townsfolk::Reset();
    minds::Reset();
    street::Reset();
    rites::Reset();
    tendrils::Reset();
    checkpoints::Reset();
    intel::Reset();
    kidnap::Reset();
    recruit::Reset();
    membership::Reset();
    story::Reset();
    g_lastReal = std::chrono::steady_clock::now();
    if (auto* p = RE::PlayerCharacter::GetSingleton()) g_lastPos = p->GetPosition();
}

void Start() {
    if (g_started.exchange(true)) return;
    std::thread([] {
        int waited = 0;  // passes our tick has been waiting for the game to run it: a loading screen, or the game hangs
        for (int pass = 0;; ++pass) {
            std::this_thread::sleep_for(50ms);
            if (!g_queued) {
                if (waited >= 100) spdlog::info("ticker: the game went on after {:.0f} s", waited * 0.05);
                waited = 0;
            } else if (++waited == 100) {
                spdlog::warn("ticker: the game has stood still for 5 s (a loading screen, or it hangs); we were at: {}", g_doing.load());
            }
            if (pass % 10 != 0) {  // between two ticks: only a defeat being told
                if (!defeat::Hurry() || g_hurried.exchange(true)) continue;
                if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask([] {
                    g_hurried = false;
                    defeat::TellOn();
                });
                else g_hurried = false;
                continue;
            }
            if (g_queued.exchange(true)) continue;
            if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask(Tick);
            else g_queued = false;
        }
    }).detach();
    spdlog::info("ticker: started");
}

}  // namespace grudge::ticker
