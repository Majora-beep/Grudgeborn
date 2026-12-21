// Innkeepers' rumours and the broadsheet, in game.
//
// Rumours: Skyrim gathers every dialogue topic of subtype Rumors (DIAL SNAM 'RUMO') into the one
// "Heard any rumors lately?" choice an innkeeper offers. When such a line ends and the speaker is an
// innkeeper or tavern server, the innkeeper adds one of Grudgeborn's rumours, shown as their words in
// the notification area. No ESP, no dialogue edits: the vanilla line plays as always.
//
// The broadsheet: after talking to an innkeeper who told a rumour, or to a courier, a message box
// offers the issue on sale in that hold. A bought (or owned) issue is handed over as a printed sheet:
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

bool IsCourier(RE::Actor* a) {
    auto* base = a ? a->GetActorBase() : nullptr;
    if (!base) return false;
    for (RE::FormID id : kCouriers)
        if (auto* npc = SkyrimForm<RE::TESNPC>(id); npc && npc == base) return true;
    return false;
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

class OfferCallback final : public RE::IMessageBoxCallback {
public:
    explicit OfferCallback(std::function<void(std::uint8_t)> f) : f_(std::move(f)) {}
    void Run(std::uint8_t button) override {
        auto f = f_;
        if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask([f, button] { f(button); });
    }

private:
    std::function<void(std::uint8_t)> f_;
};

bool AskBox(const std::string& body, const std::vector<std::string>& buttons, std::function<void(std::uint8_t)> answer) {
    RE::BSString msg(body.c_str());
    RE::BSTArray<RE::BSString> labels;
    for (const auto& b : buttons) labels.push_back(RE::BSString(b.c_str()));
    RE::BSTSmartPointer<RE::IMessageBoxCallback> cb{ new OfferCallback(std::move(answer)) };
    // Unverified in game: warning type and menu depth as other SKSE plugins pass them.
    return RE::MessageBoxMenu::Create(msg, cb, 0, 10, 4, labels);
}

std::mutex g_mutex;
RE::ObjectRefHandle g_seller;     // who offers the broadsheet once the dialogue closes
std::set<std::string> g_declined;  // "bellman:1347": not offered again this session

void Offer(RE::ObjectRefHandle sellerHandle) {
    auto& s = S();
    auto seller = sellerHandle.get();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!s.worldReady || !s.sim || !seller || !player) return;
    SyncPlayerName();
    auto bs = s.sim->broadsheet(HoldFor(seller.get()));
    if (!bs) return;
    const std::string tag = std::format("{}:{}", bs->paper, bs->number);
    if (g_declined.contains(tag)) return;
    const std::string sellerName = seller->GetName();
    const bool courier = IsCourier(seller->As<RE::Actor>());
    const std::string page = bs->pageJson, text = bs->bookText;
    if (bs->owned) {
        AskBox(std::format("You already have {}, No. {}.", bs->name, bs->number), { "Read it", "Not now" }, [page, text, tag](std::uint8_t b) {
            if (b == 0) ui::ShowBroadsheet(page, text);
            else g_declined.insert(tag);
        });
        return;
    }
    if (player->GetGoldAmount() < bs->price) {
        Say("", std::format("{} has {}, but you can't spare {} septims.", sellerName, bs->name, bs->price));
        g_declined.insert(tag);
        return;
    }
    // A courier hawks the sheet off his bundle; an innkeeper has one behind the counter.
    const std::string body = courier ? std::format("\"{}! The new one, fresh off the press.\"\n\nThe courier holds out No. {}, still smelling of ink. {} septims.",
                                                   bs->name, bs->number, bs->price)
                                     : std::format("{} has {}, No. {}, for {} septims.", sellerName, bs->name, bs->number, bs->price);
    const bool shown = AskBox(body, { "Buy and read it", "Not now" }, [bs = *bs, tag, sellerHandle, courier, sellerName](std::uint8_t b) {
        auto& st = S();
        auto* pc = RE::PlayerCharacter::GetSingleton();
        if (b != 0 || !pc || !st.sim) {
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
        ui::ShowBroadsheet(bs.pageJson, bs.bookText);
    });
    if (!shown) spdlog::warn("news: the broadsheet offer box didn't open");
}

// ---- events --------------------------------------------------------------------------------------

struct TopicSink : RE::BSTEventSink<RE::TESTopicInfoEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESTopicInfoEvent* e, RE::BSTEventSource<RE::TESTopicInfoEvent>*) override {
        if (!e || !e->speakerRef || e->type != RE::TESTopicInfoEvent::TopicInfoEventType::kTopicEnd) return RE::BSEventNotifyControl::kContinue;
        auto* speaker = e->speakerRef->As<RE::Actor>();
        if (!speaker || speaker == RE::PlayerCharacter::GetSingleton()) return RE::BSEventNotifyControl::kContinue;
        auto* info = RE::TESForm::LookupByID<RE::TESTopicInfo>(e->topicInfoFormID);
        const bool rumourTopic = info && info->parentTopic && info->parentTopic->data.subtype.get() == RE::DIALOGUE_DATA::Subtype::kRumors;
        const bool inn = rumourTopic && IsInnkeeper(speaker);
        const bool courier = IsCourier(speaker);
        if (!inn && !courier) return RE::BSEventNotifyControl::kContinue;
        const RE::ObjectRefHandle handle = speaker->CreateRefHandle();
        {
            std::lock_guard lock(g_mutex);
            g_seller = handle;
        }
        if (!inn) return RE::BSEventNotifyControl::kContinue;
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
        if (!e || e->opening || e->menuName != RE::DialogueMenu::MENU_NAME) return RE::BSEventNotifyControl::kContinue;
        RE::ObjectRefHandle seller;
        {
            std::lock_guard lock(g_mutex);
            seller = std::exchange(g_seller, {});
        }
        if (seller)
            if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask([seller] { Offer(seller); });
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
    g_declined.clear();
}

std::string HallOf(RE::TESObjectREFR* ref) {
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
void OpenBook(const std::string& bookText) { OpenReader(bookText); }  // the menu and the broadsheet without Magelight UI
}  // namespace grudge::news
