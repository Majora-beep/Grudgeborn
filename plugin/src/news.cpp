// Innkeepers' rumours and the broadsheet, in game.
//
// Rumours: Skyrim gathers every dialogue topic of subtype Rumors (DIAL SNAM 'RUMO') into the one
// "Heard any rumors lately?" choice an innkeeper offers. When such a line ends and the speaker is an
// innkeeper or tavern server, the innkeeper adds one of Grudgeborn's rumours, shown as their words in
// the notification area. No ESP, no dialogue edits: the vanilla line plays as always.
//
// The broadsheet: after talking to an innkeeper who told a rumour, or to a courier, a message box
// offers the issue on sale in that hold (at a courier's post only one the player has neither bought nor
// turned down: his letters menu, which opens next, has the older papers). A bought (or owned) issue is handed over as a printed sheet:
// Grudgeborn's menu opens on it alone (ui::ShowBroadsheet, menu.html gbPaper: masthead, columns and
// headlines in the menu's theme), and the Letters section keeps it to read again. Without Magelight UI
// it opens in the game's own Book Menu with the issue as its text: the engine's open-book function
// takes the text as an argument, so no book record has to change. A vanilla book with no skill or
// spell lends the menu its look.
#include "state.h"

#include <set>

namespace grudge::news {
namespace {

// Skyrim.esm forms, every one checked against the master (FormID, editor ID):
constexpr RE::FormID kJobInnkeeperFaction = 0x0005091B;  // JobInnkeeperFaction
constexpr RE::FormID kJobInnServer = 0x000DEE93;         // JobInnServer ("Server": Saadia, Ysolda's like)
constexpr RE::FormID kCouriers[]{
    0x00039F83,  // WICourierNPC: the courier who brings letters
    0x001065F0,  // WERoadCourierImperial
    0x001065EF,  // WERoadCourierNord
    0x001065EE,  // WERoadCourierWoodElf
};
constexpr RE::FormID kGold = 0x0000000F;      // Gold001
constexpr RE::FormID kHostBook = 0x000EB090;  // Book1CheapOlafAndTheDragon: teaches nothing, only lends the Book Menu its look
struct HallLocation {
    RE::FormID id;
    const char* town;  // must match the hall towns of core/src/news.cpp
};
constexpr HallLocation kHalls[]{
    { 0x0001F876, "Whiterun" },   // WhiterunHouseoftheDeadLocation
    { 0x000200A1, "Solitude" },   // SolitudeHalloftheDeadLocation
    { 0x0002008C, "Solitude" },   // SolitudeCemetaryLocation ("Solitude Hall of the Dead")
    { 0x00024016, "Markarth" },   // MarkarthHalloftheDeadLocation
    { 0x00022644, "Riften" },     // RiftenMausoleumLocation ("Riften Hall of the Dead")
    { 0x000209EF, "Windhelm" },   // WindhelmHouseOfTheDeadLocation
    { 0x000200C7, "Falkreath" },  // FalkreathHouseofArkayLocation (Falkreath's Hall of the Dead)
};

template <class T>
T* SkyrimForm(RE::FormID id) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    return dh ? dh->LookupForm<T>(id & 0x00FFFFFF, "Skyrim.esm") : nullptr;
}

bool IsInnkeeper(RE::Actor* a) {
    static auto* inn = SkyrimForm<RE::TESFaction>(kJobInnkeeperFaction);
    static auto* server = SkyrimForm<RE::TESFaction>(kJobInnServer);
    return a && ((inn && a->IsInFaction(inn)) || (server && a->IsInFaction(server)));
}

std::string HoldFor(RE::TESObjectREFR* ref) {
    std::string h = people::HoldOf(ref);
    if (h.empty()) h = people::HoldOf(RE::PlayerCharacter::GetSingleton());
    return h;
}

void SyncPlayerName() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (player && S().sim) S().sim->setPlayerName(player->GetName());
}

// Long lines are cut into notification-sized pieces at word boundaries.
void Say(const std::string& who, const std::string& text) {
    constexpr std::size_t kMax = 90;
    std::string line = who.empty() ? text : who + ": " + text;
    while (!line.empty()) {
        std::size_t cut = line.size();
        if (cut > kMax) {
            cut = line.rfind(' ', kMax);
            if (cut == std::string::npos || cut < kMax / 2) cut = kMax;
        }
        RE::SendHUDMessage::ShowHUDMessage(line.substr(0, cut).c_str(), nullptr, false);
        line.erase(0, std::min(line.size(), cut + 1));
    }
}

// ---- the reader ---------------------------------------------------------------------------------

void OpenReader(const std::string& bookText) {
    auto* book = SkyrimForm<RE::TESObjectBOOK>(kHostBook);
    if (!book) {
        spdlog::error("news: host book {:08X} not found - can't open the reader", kHostBook);
        return;
    }
    // BookMenu::OpenMenu_Impl (CommonLib keeps it private): the engine function every book-open goes through,
    // given the text to show. ID 51053 is present in the 1.6.1170 Address Library.
    using func_t = void(const RE::BSString&, const RE::ExtraDataList*, RE::TESObjectREFR*, RE::TESObjectBOOK*, const RE::NiPoint3&, const RE::NiMatrix3&, float, bool);
    static REL::Relocation<func_t> open{ RELOCATION_ID(50122, 51053) };
    RE::BSString text(bookText.c_str());
    RE::NiMatrix3 rot{};
    rot.SetEulerAnglesXYZ(-0.05f, -0.05f, 1.50f);
    open(text, nullptr, nullptr, book, RE::NiPoint3(), rot, 1.0f, true);
}

// ---- the offer -----------------------------------------------------------------------------------

std::mutex g_mutex;
RE::ObjectRefHandle g_seller;     // the innkeeper who told a rumour: offers the broadsheet once the dialogue closes
RE::ObjectRefHandle g_partner;    // who the player is talking to
std::set<std::string> g_declined;  // "bellman:1347": not offered again this session

// The courier's bundle: every paper of the last weeks, to be bought and read however late (user: a failsafe for a missed
// one). He stays on the list until he has what he wants.
void Bundle(RE::ObjectRefHandle sellerHandle, std::string hold, int focus, bool counter = false) {
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!s.worldReady || !s.sim || !player) return;
    const auto all = s.sim->backIssues(hold);
    if (all.empty()) return ui::Tell("\"Sold out, I'm afraid. Come back when the next ones are off the press.\"", "Older papers");
    const int gold = player->GetGoldAmount();
    ui::Prompt q;
    q.title = "Older papers";
    q.sub = counter ? "A pile of them, behind the counter" : "The courier unties his bundle";
    q.facts = { { "You carry", std::format("{} septims", gold) } };
    for (const auto& b : all)
        q.rows.push_back({ .group = b.name, .text = std::format("No. {}", b.number), .sub = b.lead.empty() ? b.date : b.date + ". " + b.lead,
                           .right = b.owned ? std::string("Read it") : std::format("{} septims", b.price), .off = !b.owned && gold < b.price });
    q.focus = focus;
    q.buttons = { "Done" };
    q.cancel = 0;
    q.then = [all, sellerHandle, hold, counter](int r) {
        const int i = r - ui::Prompt::kRow;
        auto& st = S();
        auto* pc = RE::PlayerCharacter::GetSingleton();
        if (i < 0 || i >= static_cast<int>(all.size()) || !pc || !st.sim) return;
        const auto& b = all[static_cast<std::size_t>(i)];
        if (b.owned) {
            if (const auto bs = st.sim->issue(b.paper, b.number)) ui::ShowBroadsheet(bs->pageJson, bs->bookText);
            return;
        }
        auto* coin = SkyrimForm<RE::TESObjectMISC>(kGold);
        if (coin && pc->GetGoldAmount() >= b.price && st.sim->issue(b.paper, b.number)) {
            auto to = sellerHandle.get();
            pc->RemoveItem(coin, b.price, RE::ITEM_REMOVE_REASON::kRemove, nullptr, to.get());
            st.sim->broadsheetBought(b.paper, b.number);
            spdlog::info("news: bought {} No. {} out of the bundle", b.name, b.number);
            ui::Notice(std::format("{}, No. {}, is kept with your letters.", b.name, b.number), gb::Notice::Prompt);
        }
        Bundle(sellerHandle, hold, i, counter);
    };
    ui::Ask(std::move(q));
}

void Offer(RE::ObjectRefHandle sellerHandle) {
    auto& s = S();
    auto seller = sellerHandle.get();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!s.worldReady || !s.sim || !seller || !player) return;
    SyncPlayerName();
    auto bs = s.sim->broadsheet(HoldFor(seller.get()));
    if (!bs) return;
    const std::string tag = std::format("{}:{}", bs->paper, bs->number);
    const std::string sellerName = seller->GetName();
    const bool courier = IsCourier(seller->As<RE::Actor>());
    // A courier on the road always has his bundle to show; everyone else speaks up only for one that is news to him.
    // With no couriers in the inns, the innkeeper has the older ones too.
    const bool counter = !courier && !letters::Posts(), bundle = courier || counter;
    if ((bs->owned || g_declined.contains(tag)) && (!bundle || letters::IsPost(seller.get()))) return;
    const std::string hold = HoldFor(seller.get());
    const std::string page = bs->pageJson, text = bs->bookText;
    if (bs->owned) {
        ui::Ask({ .title = std::format("{}, No. {}", bs->name, bs->number), .text = "You already have this one.",
                  .buttons = { "Read it", "Older papers", "Not now" }, .cancel = 2,
                  .then = [page, text, sellerHandle, hold, counter](int b) {
                      if (b == 0) ui::ShowBroadsheet(page, text);
                      else if (b == 1) Bundle(sellerHandle, hold, 0, counter);
                  } });
        return;
    }
    if (player->GetGoldAmount() < bs->price) {
        Say("", std::format("{} has {}, but you can't spare {} septims.", sellerName, bs->name, bs->price));
        g_declined.insert(tag);
        return;
    }
    // A courier hawks the sheet off his bundle; an innkeeper has one behind the counter.
    ui::Prompt q;
    q.title = std::format("{}, No. {}", bs->name, bs->number);
    q.sub = courier ? std::string("The courier has a new one") : std::format("{} has a copy", sellerName);
    q.text = courier ? std::format("\"{}! The new one, fresh off the press.\"\n\nIt still smells of ink.", bs->name) : std::string("There is one left behind the counter.");
    q.facts = { { "Price", std::format("{} septims", bs->price) }, { "You carry", std::format("{} septims", player->GetGoldAmount()) } };
    q.buttons = { "Buy", "Buy and read", "Not now" };  // a copy bought is kept under Letters
    if (bundle) q.buttons.insert(q.buttons.begin() + 2, "Older papers");
    q.cancel = bundle ? 3 : 2;
    q.then = [bs = *bs, tag, sellerHandle, courier, bundle, counter, sellerName, hold](int b) {
        if (bundle && b == 2) return Bundle(sellerHandle, hold, 0, counter);
        auto& st = S();
        auto* pc = RE::PlayerCharacter::GetSingleton();
        if ((b != 0 && b != 1) || !pc || !st.sim) {
            g_declined.insert(tag);
            return;
        }
        auto* gold = SkyrimForm<RE::TESObjectMISC>(kGold);
        if (!gold || pc->GetGoldAmount() < bs.price) return;
        auto to = sellerHandle.get();
        pc->RemoveItem(gold, bs.price, RE::ITEM_REMOVE_REASON::kRemove, nullptr, to.get());
        st.sim->broadsheetBought(bs.paper, bs.number);
        spdlog::info("news: bought {} No. {}\n{}", bs.name, bs.number, bs.plainText);
        ui::Notice(std::format("{} hands you {}, No. {}. It is kept with your letters.", courier ? std::string("The courier") : sellerName, bs.name, bs.number),
                   gb::Notice::Prompt);
        if (b == 1) ui::ShowBroadsheet(bs.pageJson, bs.bookText);
    };
    ui::Ask(std::move(q));
}

// ---- events --------------------------------------------------------------------------------------

struct TopicSink : RE::BSTEventSink<RE::TESTopicInfoEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESTopicInfoEvent* e, RE::BSTEventSource<RE::TESTopicInfoEvent>*) override {
        if (!e || !e->speakerRef || e->type != RE::TESTopicInfoEvent::TopicInfoEventType::kTopicEnd) return RE::BSEventNotifyControl::kContinue;
        auto* speaker = e->speakerRef->As<RE::Actor>();
        if (!speaker || speaker == RE::PlayerCharacter::GetSingleton()) return RE::BSEventNotifyControl::kContinue;
        auto* info = RE::TESForm::LookupByID<RE::TESTopicInfo>(e->topicInfoFormID);
        const bool rumourTopic = info && info->parentTopic && info->parentTopic->data.subtype.get() == RE::DIALOGUE_DATA::Subtype::kRumors;
        // Couriers are not looked for here: the one standing in an inn talks to himself, and his lines end too.
        if (!rumourTopic || !IsInnkeeper(speaker)) return RE::BSEventNotifyControl::kContinue;
        const RE::ObjectRefHandle handle = speaker->CreateRefHandle();
        {
            std::lock_guard lock(g_mutex);
            g_seller = handle;
        }
        if (auto* tasks = SKSE::GetTaskInterface())
            tasks->AddTask([handle] {
                auto& s = S();
                auto who = handle.get();
                if (!s.worldReady || !s.sim || !who) return;
                SyncPlayerName();
                if (auto r = s.sim->rumour(HoldFor(who.get()))) Say(who->GetName(), *r);
            });
        return RE::BSEventNotifyControl::kContinue;
    }
};

struct MenuSink : RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* e, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
        if (!e || e->menuName != RE::DialogueMenu::MENU_NAME) return RE::BSEventNotifyControl::kContinue;
        if (e->opening) {
            auto* topics = RE::MenuTopicManager::GetSingleton();
            std::lock_guard lock(g_mutex);
            g_seller = {};  // a rumour whose end came after the last conversation closed
            g_partner = topics ? topics->speaker : RE::ObjectRefHandle{};
            return RE::BSEventNotifyControl::kContinue;
        }
        RE::ObjectRefHandle seller, partner, keeper;
        {
            std::lock_guard lock(g_mutex);
            seller = std::exchange(g_seller, {});
            partner = std::exchange(g_partner, {});
        }
        if (auto who = partner.get(); who && IsCourier(who->As<RE::Actor>())) {
            if (!seller) seller = partner;
        } else if (who && !letters::Posts() && IsInnkeeper(who->As<RE::Actor>())) {
            keeper = partner;
        }
        if (seller || keeper)
            if (auto* tasks = SKSE::GetTaskInterface())
                tasks->AddTask([seller, keeper] {
                    auto who = keeper.get();
                    if (who && letters::AtCounter(who->As<RE::Actor>())) return;  // the mail first; the paper when he asks again
                    if (seller) Offer(seller);
                });
        return RE::BSEventNotifyControl::kContinue;
    }
};

}  // namespace

void Install() {
    static TopicSink topic;
    static MenuSink menu;
    if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) events->AddEventSink<RE::TESTopicInfoEvent>(&topic);
    if (auto* ui = RE::UI::GetSingleton()) ui->AddEventSink<RE::MenuOpenCloseEvent>(&menu);
    spdlog::info("news: rumour and broadsheet hooks installed (host book {}, innkeeper faction {})", SkyrimForm<RE::TESObjectBOOK>(kHostBook) ? "found" : "MISSING",
                 SkyrimForm<RE::TESFaction>(kJobInnkeeperFaction) ? "found" : "MISSING");
}

void ResetSession() {
    std::lock_guard lock(g_mutex);
    g_seller = {};
    g_partner = {};
    g_declined.clear();
}

bool IsCourier(RE::Actor* a) {
    auto* base = a ? a->GetActorBase() : nullptr;
    if (!base) return false;
    for (RE::FormID id : kCouriers)
        if (auto* npc = SkyrimForm<RE::TESNPC>(id); npc && npc == base) return true;
    return false;
}

std::string HallOf(RE::TESObjectREFR* ref) {
    // The Skyforge at night: the Companions burn their dead there (street.cpp builds the pyre).
    if (auto* ws = ref ? ref->GetWorldspace() : nullptr; ws && ws->GetFormID() == 0x01A26F && ref->GetPosition().GetDistance({ 29293.0f, -1999.0f, -2106.0f }) < 1300.0f)
        return gb::kSkyforgeTown;
    auto* loc = ref ? ref->GetCurrentLocation() : nullptr;
    for (int depth = 0; loc && depth < 4; ++depth, loc = loc->parentLoc)
        for (const auto& h : kHalls)
            if (loc->GetFormID() == h.id) return h.town;  // Skyrim.esm always loads at index 00
    return {};
}

// The inn the player stands in (gb/inns.h), -1 if none: his location or one of its parents is an inn's Location
// (each looked up in its own plugin, so Dragonborn's Retching Netch works at any load order index).
int InnOf(RE::TESObjectREFR* ref) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    auto* loc = ref ? ref->GetCurrentLocation() : nullptr;
    for (int depth = 0; dh && loc && depth < 3; ++depth, loc = loc->parentLoc)
        for (std::size_t i = 0; i < gb::kInns.size(); ++i)
            if (auto* f = dh->LookupForm(gb::kInns[i].local, gb::kInns[i].plugin); f && f == loc) return static_cast<int>(i);
    return -1;
}

}  // namespace grudge::news

namespace grudge::news {
void OlderPapers() { Bundle({}, HoldFor(RE::PlayerCharacter::GetSingleton()), 0); }  // from the courier's post in an inn (letters.cpp)
void OpenBook(const std::string& bookText) { OpenReader(bookText); }  // the menu and the broadsheet without Magelight UI
}  // namespace grudge::news
