// Reputation in the game (docs/DESIGN.md "Reputation"): deeds the game sees (crimes and who saw them, a
// vampire feeding, gold to a priest, quest outcomes through the renown poll), whether the player's face was hidden,
// and the world's answer when he speaks to someone: prices, speech checks, and what they say.
//
// How the game decides (checked in the masters and SkyrimSE.exe, docs/DESIGN.md):
//  - prices: the barter game settings fBarterMin, fBarterMax, fBarterBuyMin, fBarterSellMax (LoreRim's Economy
//    Overhaul sets all four, so they are read at runtime and scaled, never hard-coded); set when dialogue with a
//    merchant opens, before the Barter Menu lists prices, restored when the conversation ends.
//  - persuasion: vanilla persuade INFOs check the player's Speech against the globals SpeechVeryEasy..SpeechVeryHard;
//    the speaker's trust lowers (contempt raises) them for that conversation only.
//  - intimidation: GetIntimidateSuccess (condition 655) plus the Intimidation perk's entry point; neither can be
//    reached from data, so fear lends a temporary Speech bonus for the conversation (globals shifted to cancel it for
//    persuasion). Whether GetIntimidateSuccess reads Speech is not verified.
#include "state.h"

#include <chrono>

namespace grudge::alignment {
namespace {

using Clock = std::chrono::steady_clock;
constexpr RE::FormID kPlayer = 0x14;
constexpr std::array<const char*, 4> kBarter{ "fBarterMin", "fBarterMax", "fBarterBuyMin", "fBarterSellMax" };
constexpr std::array<const char*, 5> kSpeechGlobals{ "SpeechVeryEasy", "SpeechEasy", "SpeechAverage", "SpeechHard", "SpeechVeryHard" };

bool InFaction(RE::Actor* a, const char* editorID) {
    auto* f = RE::TESForm::LookupByEditorID<RE::TESFaction>(editorID);
    return a && f && a->IsInFaction(f);
}
bool MenuOpen(std::string_view name) {
    auto* ui = RE::UI::GetSingleton();
    return ui && ui->IsMenuOpen(name);
}
RE::Actor* Speaker() {
    auto* mtm = RE::MenuTopicManager::GetSingleton();
    if (!mtm) return nullptr;
    auto ref = mtm->speaker.get();
    if (!ref) ref = mtm->lastSpeaker.get();
    return ref ? ref->As<RE::Actor>() : nullptr;
}
bool On() {
    auto& s = S();
    return s.worldReady && s.sim && s.sim->alignmentOn();
}
std::string NameOf(RE::Actor* a) {
    const char* n = a ? people::Shown(a) : nullptr;
    return n && *n ? n : "Someone";
}

// The outfit a game NPC belongs to (outfits.json gameFactions; alsoFactions ignored here: a loose match is enough).
std::string OutfitKeyOf(RE::Actor* a) {
    const auto keys = factions::KeysOf(a);
    if (keys.empty()) return {};
    for (const auto& def : S().data.outfits)
        for (const auto& f : def.outfit.gameFactions)
            if (std::ranges::find(keys, f) != keys.end()) return def.outfit.key;
    return {};
}

// One conversation's changes, undone when it ends.
struct Session {
    RE::ActorHandle who;
    bool barterSet = false, globalsSet = false;
    std::array<float, 4> barter{};
    std::array<float, 5> globals{};
    float speech = 0;  // the temporary Speech modifier applied to the player
    bool barterRemarked = false;
};
Session g_session;
bool g_active = false;
std::unordered_map<RE::FormID, Clock::time_point> g_greeted;  // no greeting remark from the same man more than every few minutes

void Restore() {
    if (!g_active) return;
    if (g_session.barterSet)
        if (auto* gs = RE::GameSettingCollection::GetSingleton())
            for (std::size_t i = 0; i < kBarter.size(); ++i)
                if (auto* st = gs->GetSetting(kBarter[i])) st->data.f = g_session.barter[i];
    if (g_session.globalsSet)
        for (std::size_t i = 0; i < kSpeechGlobals.size(); ++i)
            if (auto* g = RE::TESForm::LookupByEditorID<RE::TESGlobal>(kSpeechGlobals[i])) g->value = g_session.globals[i];
    if (g_session.speech != 0)
        if (auto* p = RE::PlayerCharacter::GetSingleton())
            p->AsActorValueOwner()->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, RE::ActorValue::kSpeech, -g_session.speech);
    spdlog::info("alignment: conversation over, prices and speech checks restored");
    g_session = {};
    g_active = false;
}

void DropSpeech() {  // the barter screen opened: Speech feeds the price formula, so the bonus goes
    if (!g_active || g_session.speech == 0) return;
    if (auto* p = RE::PlayerCharacter::GetSingleton())
        p->AsActorValueOwner()->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, RE::ActorValue::kSpeech, -g_session.speech);
    g_session.speech = 0;
}

void Begin(RE::Actor* who) {
    if (!who || !On()) return;
    if (g_active && g_session.who.get().get() == who) return;
    Restore();
    const gb::Nature n = NatureOf(who);
    const gb::Reaction r = S().sim->reactionTo(n, gb::RemarkKind::Greet);
    g_active = true;
    g_session.who = who->GetHandle();
    const auto& set = S().settings;
    if (set.alignPrices && (n.merchant || n.fence) && std::abs(r.price - 1.0f) > 0.01f)
        if (auto* gs = RE::GameSettingCollection::GetSingleton()) {
            for (std::size_t i = 0; i < kBarter.size(); ++i) {
                auto* st = gs->GetSetting(kBarter[i]);
                if (!st) continue;
                g_session.barter[i] = st->data.f;
                // Buying scales by the price; the sell cap the other way.
                st->data.f = i == 3 ? st->data.f / r.price : st->data.f * r.price;
            }
            g_session.barterSet = true;
        }
    if (set.alignSpeech && (r.persuade != 0 || r.intimidate != 0)) {
        if (r.intimidate != 0)
            if (auto* p = RE::PlayerCharacter::GetSingleton()) {
                p->AsActorValueOwner()->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, RE::ActorValue::kSpeech, r.intimidate);
                g_session.speech = r.intimidate;
            }
        const float shift = r.intimidate - r.persuade;  // persuasion nets out to the trust (or contempt) alone
        for (std::size_t i = 0; i < kSpeechGlobals.size(); ++i)
            if (auto* g = RE::TESForm::LookupByEditorID<RE::TESGlobal>(kSpeechGlobals[i])) {
                g_session.globals[i] = g->value;
                g->value = std::max(0.0f, g->value + shift);
            }
        g_session.globalsSet = true;
    }
    spdlog::info("alignment: {} ({}) believes {:.0f} ({}): {} {:.2f}, price x{:.2f}, persuade {:+.0f}, intimidate {:+.0f}", NameOf(who), n.outfitKey, r.believed, r.rank,
                 gb::toString(r.attitude), r.strength, r.price, r.persuade, r.intimidate);
    // A word on greeting, now and then, from those who feel strongly.
    if (!r.remark.empty() && r.strength >= 0.2f) {
        auto& last = g_greeted[who->GetFormID()];
        if (Clock::now() - last > std::chrono::minutes(5)) {
            last = Clock::now();
            ui::Remark(NameOf(who), r.remark);
        }
    }
}

struct MenuSink : RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* e, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
        if (!e) return RE::BSEventNotifyControl::kContinue;
        const std::string_view name = e->menuName.c_str();
        const bool opening = e->opening;
        if (name == RE::DialogueMenu::MENU_NAME) {
            if (auto* t = SKSE::GetTaskInterface()) {
                if (opening) t->AddTask([] { Begin(Speaker()); });
                else t->AddTask([] { if (!MenuOpen(RE::BarterMenu::MENU_NAME)) Restore(); });
            }
        } else if (name == RE::BarterMenu::MENU_NAME) {
            if (auto* t = SKSE::GetTaskInterface()) {
                if (opening)
                    t->AddTask([] {
                        DropSpeech();
                        auto* who = Speaker();
                        if (!who || !On() || g_session.barterRemarked) return;
                        g_session.barterRemarked = true;
                        const gb::Reaction r = S().sim->reactionTo(NatureOf(who), gb::RemarkKind::Barter);
                        if (!r.remark.empty() && r.strength >= 0.15f) ui::Remark(NameOf(who), r.remark);
                    });
                else t->AddTask([] { if (!MenuOpen(RE::DialogueMenu::MENU_NAME)) Restore(); });
            }
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

}  // namespace

gb::Nature NatureOf(RE::Actor* a) {
    gb::Nature n;
    if (!a) return n;
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (auto ours = s.sim ? s.sim->natureOfRef(a->GetFormID()) : std::nullopt) n = *ours;
    else {
        // A game NPC: his AI data. Morality 0 any crime .. 3 no crime; Confidence 0 cowardly .. 4 foolhardy.
        auto* av = a->AsActorValueOwner();
        const int morality = std::clamp(static_cast<int>(av ? av->GetActorValue(RE::ActorValue::kMorality) : 3.0f), 0, 3);
        const int confidence = std::clamp(static_cast<int>(av ? av->GetActorValue(RE::ActorValue::kConfidence) : 2.0f), 0, 4);
        static constexpr std::array<float, 4> kMoral{ -0.8f, -0.35f, 0.15f, 0.6f };
        n.moral = kMoral[static_cast<std::size_t>(morality)];
        n.courage = static_cast<float>(confidence) / 4.0f;
        n.proud = confidence >= 3;
        n.outfitKey = OutfitKeyOf(a);
        if (!n.outfitKey.empty())
            if (auto it = s.data.align.leaning.find(n.outfitKey); it != s.data.align.leaning.end()) n.moral = std::clamp(0.6f * n.moral + 0.4f * it->second, -1.0f, 1.0f);
    }
    n.ref = a->GetFormID();
    n.guard = InFaction(a, "IsGuardFaction");
    n.merchant = InFaction(a, "JobMerchantFaction") || InFaction(a, "JobBlacksmithFaction") || InFaction(a, "JobApothecaryFaction") ||
                 InFaction(a, "JobInnkeeperFaction") || InFaction(a, "JobStreetVendorFaction");
    n.fence = InFaction(a, "JobFenceFaction");
    n.child = a->IsChild();
    n.hold = people::HoldOf(a);
    if (n.hold.empty()) n.hold = people::HoldOf(player);
    return n;
}

// Face hidden: a closed helmet or a mask. Vanilla puts both on the Head slot (30): closed helms 30/31/42/43, Dragon
// Priest masks 30/42; open hoods and helmets leave 30 free (31/42). LoreRim's OCF keywords mark masked hoods (the
// Shrouded Cowl, Linwe's, the Thieves Guild hood) that use the open-hood slots, and some get slot 44 (mouth).
bool FaceHidden(RE::Actor* a) {
    if (!a) return false;
    using Slot = RE::BGSBipedObjectForm::BipedObjectSlot;
    for (const Slot slot : { Slot::kHead, Slot::kHair, Slot::kModMouth, Slot::kCirclet }) {
        auto* armo = a->GetWornArmor(slot);
        if (!armo) continue;
        if (armo->HasKeywordString("OCF_HeadTypeMask") || armo->HasKeywordString("OCF_HeadTypeMask_Full") || armo->HasKeywordString("OCF_HeadTypeHoodMasked")) return true;
        if (armo->GetSlotMask().any(Slot::kHead, Slot::kModMouth)) return true;
    }
    return false;
}

void Deed(const std::string& key, int witnesses, const std::string& what) {
    if (!On()) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    gb::AlignContext ctx;
    ctx.hold = people::HoldOf(player);
    ctx.place = people::PlaceOf(player);
    ctx.witnesses = witnesses;
    ctx.faceHidden = witnesses > 0 && FaceHidden(player);
    ctx.what = what;
    const std::uint32_t id = S().sim->alignmentDeed(key, ctx);
    spdlog::info("alignment: deed {} at {} ({} witnesses{}) -> #{}", key, ctx.place, witnesses, ctx.faceHidden ? ", face hidden" : "", id);
}

void TempleGift(int gold) {
    if (!On() || gold < 25) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    gb::AlignContext ctx;
    ctx.hold = people::HoldOf(player);
    ctx.place = people::PlaceOf(player);
    ctx.witnesses = 1;
    ctx.scale = std::clamp(static_cast<float>(gold) / 100.0f, 0.25f, 3.0f);
    S().sim->alignmentDeed("temple_gift", ctx);
}

void Threat(RE::Actor* who) {
    if (!who || !On()) return;
    const gb::Reaction r = S().sim->reactionTo(NatureOf(who), gb::RemarkKind::Threat);
    if (!r.remark.empty()) ui::Remark(NameOf(who), r.remark);
}

void Install() {
    if (auto* ui = RE::UI::GetSingleton()) {
        static MenuSink sink;
        ui->AddEventSink<RE::MenuOpenCloseEvent>(&sink);
    }
    spdlog::info("alignment: dialogue sink installed (prices {}, speech {}, remarks {})", S().settings.alignPrices, S().settings.alignSpeech, S().settings.alignRemarks);
}

void Reset() {
    Restore();
    g_greeted.clear();
}

bool StageDone(RE::TESQuest* quest, int stage) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!quest || !player) return false;
    RE::TESConditionItem item;
    item.data.functionData.function = RE::FUNCTION_DATA::FunctionID::kGetStageDone;
    item.data.functionData.params[0] = quest;
    item.data.functionData.params[1] = reinterpret_cast<void*>(static_cast<std::uintptr_t>(stage));
    item.data.flags.opCode = RE::CONDITION_ITEM_DATA::OpCode::kEqualTo;
    item.data.comparisonValue.f = 1.0f;
    item.data.object = RE::CONDITIONITEMOBJECT::kSelf;
    RE::ConditionCheckParams params(player, player);
    return item(params);
}

bool Misread(const gb::AlignQuest& q) {
    if (!q.recheck || q.quest.empty()) return false;
    auto* quest = RE::TESForm::LookupByEditorID<RE::TESQuest>(q.quest);
    return quest && quest->GetCurrentStageID() >= q.stage && !StageDone(quest, q.stage);
}

// A quest outcome (data/alignment.json "quests"): the stage itself ran (exact, GetStageDone), or the quest reached it
// (current stage), or with stage 0 the quest is completed; and the global, if one is named, has its value.
bool QuestOutcome(const gb::AlignQuest& q) {
    if (q.quest.empty()) return false;  // the world tells by his story
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh || !(dh->LookupLoadedModByName(q.plugin) || dh->LookupLoadedLightModByName(q.plugin))) return false;
    auto* quest = RE::TESForm::LookupByEditorID<RE::TESQuest>(q.quest);
    if (!quest) return false;
    bool done = false;
    if (q.stage <= 0) done = quest->IsCompleted() && !quest->data.flags.any(RE::QuestFlag::kFailed);
    else if (q.exact) {
        done = StageDone(quest, q.stage);
    } else {
        done = quest->GetCurrentStageID() >= q.stage;
    }
    if (done && !q.global.empty()) {
        auto* g = RE::TESForm::LookupByEditorID<RE::TESGlobal>(q.global);
        done = g && static_cast<int>(std::lround(g->value)) == q.globalValue;
    }
    return done;
}

}  // namespace grudge::alignment
