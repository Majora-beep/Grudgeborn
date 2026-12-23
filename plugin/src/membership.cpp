// The player's memberships in the game: what the sim needs to judge him (race, level, skills, blood, an Amulet of Talos,
// the game's blood-kin, his spouse, his bounty and crime stats, the game factions he is in), the choice to ask a leader or
// officer to take him in (or to challenge the leader) after talking to him, and the game factions he is put in or taken
// out of, so the outfit's members treat him as one of them. Jobs, gifts and pay go through jobs.cpp (the leader's jobs
// are ordinary player jobs; gifts and pay are job payouts).
// Everything that touches the simulation or the game runs on the main thread (the ticker); the sinks only queue.
#include "state.h"

#include <map>
#include <set>

namespace grudge::membership {
namespace {

std::mutex g_mx;
RE::FormID g_spoke = 0;                  // the last person the player opened dialogue with (queued by the sink)
std::atomic_bool g_boxOpen{ false };
std::map<std::string, std::chrono::steady_clock::time_point> g_asked;  // membership key -> last prompt (real time)
std::map<std::string, int> g_stats;      // Game.QueryStat answers (VM thread)
int g_poll = 0;

constexpr auto kPromptGap = std::chrono::minutes(5);

RE::BSScript::Internal::VirtualMachine* VM() { return RE::BSScript::Internal::VirtualMachine::GetSingleton(); }

class StatAnswer final : public RE::BSScript::IStackCallbackFunctor {
public:
    explicit StatAnswer(std::string name) : name_(std::move(name)) {}
    void operator()(RE::BSScript::Variable result) override {
        if (!result.IsInt()) return;
        std::lock_guard lock(g_mx);
        g_stats[name_] = result.GetSInt();
    }
    void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

private:
    std::string name_;
};

void AskStats() {
    auto* vm = VM();
    if (!vm) return;
    for (const char* name : { "Murders", "Assaults", "Items Stolen", "Pockets Picked" }) {
        std::unique_ptr<RE::BSScript::IFunctionArguments> args{ RE::MakeFunctionArguments(RE::BSFixedString(name)) };
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb{ new StatAnswer(name) };
        vm->DispatchStaticCall("Game", "QueryStat", args.get(), cb);
    }
}

int Stat(const char* name) {
    std::lock_guard lock(g_mx);
    auto it = g_stats.find(name);
    return it == g_stats.end() ? 0 : it->second;
}

RE::TESFaction* Faction(const std::string& edid) { return edid.empty() ? nullptr : RE::TESForm::LookupByEditorID<RE::TESFaction>(edid); }

// The skills the table reads, by the actor value names membership.json uses.
constexpr std::pair<const char*, RE::ActorValue> kSkills[]{
    { "OneHanded", RE::ActorValue::kOneHanded }, { "TwoHanded", RE::ActorValue::kTwoHanded }, { "Archery", RE::ActorValue::kArchery },
    { "Block", RE::ActorValue::kBlock }, { "Smithing", RE::ActorValue::kSmithing }, { "HeavyArmor", RE::ActorValue::kHeavyArmor },
    { "LightArmor", RE::ActorValue::kLightArmor }, { "Pickpocket", RE::ActorValue::kPickpocket }, { "Lockpicking", RE::ActorValue::kLockpicking },
    { "Sneak", RE::ActorValue::kSneak }, { "Alchemy", RE::ActorValue::kAlchemy }, { "Speechcraft", RE::ActorValue::kSpeech },
    { "Alteration", RE::ActorValue::kAlteration }, { "Conjuration", RE::ActorValue::kConjuration }, { "Destruction", RE::ActorValue::kDestruction },
    { "Illusion", RE::ActorValue::kIllusion }, { "Restoration", RE::ActorValue::kRestoration }, { "Enchanting", RE::ActorValue::kEnchanting },
};

// RelationshipMarriageFIN (Skyrim.esm 021382): its LoveInterest alias is the one he married.
std::uint32_t SpouseRef() {
    auto* q = RE::TESForm::LookupByEditorID<RE::TESQuest>("RelationshipMarriageFIN");
    if (!q || !q->IsRunning()) return 0;
    for (auto* alias : q->aliases) {
        if (!alias || alias->aliasName != "LoveInterest") continue;
        auto* ref = static_cast<RE::BGSRefAlias*>(alias);
        if (auto* a = ref->GetActorReference()) return a->GetFormID();
    }
    return 0;
}

void SendProfile() {
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !s.sim) return;
    gb::PlayerProfile p;
    p.known = true;
    const gb::ActorInfo info = people::Describe(player);
    p.race = info.race;
    p.female = info.female;
    p.level = player->GetLevel();
    if (auto* av = player->AsActorValueOwner())
        for (auto [name, value] : kSkills) p.skills[name] = static_cast<int>(av->GetBaseActorValue(value));
    // Blood: the Vampire keyword on his race (Skyrim.esm 0A82BB), the beast form power (WerewolfChange, 092C48).
    if (auto* race = player->GetRace(); race && race->HasKeywordString("Vampire")) p.blood = gb::BloodKind::Vampire;
    static auto* beast = RE::TESForm::LookupByID<RE::SpellItem>(0x00092C48);
    if (p.blood == gb::BloodKind::None && beast && player->HasSpell(beast)) p.blood = gb::BloodKind::Werewolf;
    // An Amulet of Talos worn (ReligiousTalosMankind, Skyrim.esm 0CC846).
    for (auto& [obj, data] : player->GetInventory([](RE::TESBoundObject& o) { return o.GetFormID() == 0x000CC846; }))
        if (data.second && data.second->IsWorn()) p.talosAmulet = true;
    static auto* orcFriend = RE::TESForm::LookupByID<RE::TESFaction>(0x00024029);  // OrcFriendFaction
    p.bloodKin = orcFriend && player->IsInFaction(orcFriend);
    p.spouseRef = SpouseRef();
    for (const auto& def : s.data.outfits) {
        const auto& o = def.outfit;
        bool in = false;
        for (const auto& f : o.gameFactions)
            if (auto* fac = Faction(f); fac && player->IsInFaction(fac)) in = true;
        if (in) p.inFactions.push_back(o.key);
        if (o.key.starts_with("hold_") && !o.gameFactions.empty())
            if (auto* crime = Faction(o.gameFactions.front())) {
                const int gold = static_cast<int>(player->GetCrimeGoldValue(crime));
                if (gold > 0) {
                    p.bounties[o.key.substr(5)] = gold;
                    p.bounty += gold;
                }
            }
    }
    for (const auto& f : s.sim->membershipFactionNames())
        if (auto* fac = Faction(f); fac && player->IsInFaction(fac)) p.heldFactions.push_back(f);
    p.murders = Stat("Murders");
    p.assaults = Stat("Assaults");
    p.thefts = Stat("Items Stolen");
    p.pockets = Stat("Pockets Picked");
    s.sim->playerProfile(p);
}

// In the outfit's game factions while a member (its people treat him as one of them), out of them when thrown out.
void Reconcile() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return;
    for (const auto& mf : S().sim->memberFactions()) {
        auto* fac = Faction(mf.faction);
        if (!fac) {
            static std::set<std::string> warned;
            if (warned.insert(mf.faction).second) spdlog::warn("membership: faction {} not found (editor IDs need powerofthree's Tweaks)", mf.faction);
            continue;
        }
        const bool in = player->IsInFaction(fac);
        if (mf.member && (!in || player->GetFactionRank(fac, true) != mf.rank)) {
            player->AddToFaction(fac, static_cast<std::int8_t>(mf.rank));
            spdlog::info("membership: player put in {} (rank {})", mf.faction, mf.rank);
        } else if (!mf.member && in) {
            player->RemoveFromFaction(fac);
            spdlog::info("membership: player taken out of {}", mf.faction);
        }
    }
}

void ShowText(const std::string& text) {
    auto* box = RE::UIMessageDataFactory::Create<RE::MessageBoxData>();
    if (!box) {
        RE::SendHUDMessage::ShowHUDMessage(text.c_str());
        return;
    }
    box->bodyText = RE::BSString(text.c_str());
    box->buttonText.push_back(RE::BSString("Ok"));
    box->warningType = 25;
    box->menuDepth = 4;
    RE::MessageBoxMenu::QueueMessage(box);
}

class PromptAnswer final : public RE::IMessageBoxCallback {
public:
    PromptAnswer(std::string key, RE::FormID ref, bool challenge) : key_(std::move(key)), ref_(ref), challenge_(challenge) {}
    void Run(std::uint8_t button) override {
        g_boxOpen = false;
        if (button != 0) return;
        auto key = key_;
        auto ref = ref_;
        auto challenge = challenge_;
        if (auto* tasks = SKSE::GetTaskInterface())
            tasks->AddTask([key, ref, challenge] {
                auto& s = S();
                if (!s.sim || !s.worldReady) return;
                SendProfile();
                if (challenge) {
                    const bool ok = s.sim->challengeLeader(key);
                    ShowText(ok ? "The challenge is made. One of you will not walk away." : "There is no challenge to be made now.");
                    return;
                }
                const gb::JoinAnswer a = s.sim->askToJoin(key, ref);
                if (!a.text.empty()) ShowText(a.text);
                spdlog::info("membership: {} -> {}", key, a.joined ? "joined" : a.trial ? "trial" : "refused: " + a.reason);
            });
    }

private:
    std::string key_;
    RE::FormID ref_;
    bool challenge_;
};

void ShowPrompt(const gb::MembershipPrompt& p, RE::FormID ref) {
    auto* box = RE::UIMessageDataFactory::Create<RE::MessageBoxData>();
    if (!box) return;
    box->bodyText = RE::BSString(p.text.c_str());
    box->buttonText.push_back(RE::BSString(p.challenge ? (p.text.starts_with("Challenge") ? "Challenge" : "Take it") : "Ask to join"));
    box->buttonText.push_back(RE::BSString("Not now"));
    box->callback = RE::make_smart<PromptAnswer>(p.key, ref, p.challenge);
    box->warningType = 25;
    box->menuDepth = 4;
    g_boxOpen = true;
    RE::MessageBoxMenu::QueueMessage(box);
}

struct DialogueSink : RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* e, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
        if (!e || !e->opening || e->menuName != RE::DialogueMenu::MENU_NAME) return RE::BSEventNotifyControl::kContinue;
        auto* topics = RE::MenuTopicManager::GetSingleton();
        auto speaker = topics ? topics->speaker.get() : RE::NiPointer<RE::TESObjectREFR>{};
        if (auto* actor = speaker ? speaker->As<RE::Actor>() : nullptr) {
            std::lock_guard lock(g_mx);
            g_spoke = actor->GetFormID();
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

}  // namespace

void Install() {
    static DialogueSink dialogue;
    if (auto* ui = RE::UI::GetSingleton()) ui->AddEventSink<RE::MenuOpenCloseEvent>(&dialogue);
    spdlog::info("membership: {} joinable outfits{}", S().data.membership.defs.size(), S().settings.membershipEnabled ? "" : " (off in Grudgeborn.ini)");
}

void Reset() {
    g_boxOpen = false;
    g_asked.clear();
    g_poll = 0;
    std::lock_guard lock(g_mx);
    g_spoke = 0;
    g_stats.clear();
}

void Tick() {
    auto& s = S();
    if (!s.settings.membershipEnabled || !s.sim || !s.worldReady || !s.data.membership.loaded) return;
    if (g_poll % 120 == 0) AskStats();  // every minute: the crime stats come back later on the VM's thread
    if (++g_poll % 10 == 0) {           // every 5 s
        SendProfile();
        Reconcile();
    }
    auto* ui = RE::UI::GetSingleton();
    if (!ui || g_boxOpen || ui->GameIsPaused() || ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) || ui->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME)) return;
    RE::FormID ref = 0;
    {
        std::lock_guard lock(g_mx);
        ref = std::exchange(g_spoke, 0);
    }
    if (!ref) return;
    auto* spoke = RE::TESForm::LookupByID<RE::Actor>(ref);
    if (!spoke) return;
    const auto* base = spoke->GetActorBase();
    const char* name = base && base->IsUnique() && !people::ModAdded(spoke) ? spoke->GetDisplayFullName() : nullptr;
    auto prompt = s.sim->membershipPrompt(ref, name ? std::string(name) : std::string{});
    if (!prompt) return;
    const auto now = std::chrono::steady_clock::now();
    if (auto it = g_asked.find(prompt->key); it != g_asked.end() && now - it->second < kPromptGap) return;
    g_asked[prompt->key] = now;
    SendProfile();  // judged on what he is right now
    ShowPrompt(*prompt, ref);
}

}  // namespace grudge::membership
