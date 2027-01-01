// Letters in game: writing and reading through button menus, couriers that find the player in town, and a courier
// post in every inn. All of the letter logic lives in the core (world_letters.cpp); this file is only the Skyrim side.
//
//   * The letters key (default L, settings.json "lettersKey") opens the letters menu anywhere: reading always,
//     writing where a courier can be hired (an inn or a town).
//   * Every inn has a courier standing near the innkeeper while the player is inside (placed on entry, removed on
//     leaving). Talking to him opens the menu with "Collect mail": the post never makes the player wait.
//   * Out in a town or inn, a courier finds the player with any letters that have arrived. Gold coming back with them
//     goes into the game's own courier container (WICourierScript.addItemToContainer), so the vanilla courier walks
//     up and hands it over; at a courier post it is handed over on the spot.
//
// Menus are questions (ui::Ask) so this layer stays thin: a later Letters tab in a
// proper Grudgeborn menu can call the same Simulation methods.
#include "state.h"

#include "gb/game_settings.h"

#include <nlohmann/json.hpp>

#include <fstream>
#include <functional>
#include <iterator>

namespace grudge::letters {
namespace {

struct Settings {
    std::uint32_t key = 0x26;         // DIK_L
    bool posts = true;                // a courier in every inn (Grudgeborn.ini [Letters]); without them the innkeeper has the mail
    bool postsJson = true;            // ...and the older way to say so: settings.json "courierPosts"
    float findEveryHours = 2;         // the roaming courier looks for the player at most this often (game hours)
} g_cfg;

constexpr RE::FormID kGold = 0xF;
constexpr RE::FormID kPostCourierBase = 0x1065EF;  // Skyrim.esm WERoadCourierNord: a plain courier, no quest attached
constexpr RE::FormID kInnkeeperFaction = 0x5091B;  // Skyrim.esm JobInnkeeperFaction
constexpr RE::FormID kCourierQuest = 0x39F82;      // Skyrim.esm WICourier
constexpr std::size_t kPerPage = 5;

RE::ObjectRefHandle g_post;           // the courier standing in this inn
RE::TESObjectCELL* g_postCell = nullptr;
bool g_openFromPost = false;          // he was spoken to: open the menu once his dialogue is closed
bool g_giveDirect = false;            // gold goes straight into the player's purse (at a post) instead of via WICourier
float g_lastFind = -100;              // game hours
bool g_named = false;

// ---- message boxes -----------------------------------------------------------------------------

void Show(const std::string& body, const std::vector<std::string>& buttons, std::function<void(int)> fn) {
    ui::Prompt q;
    q.title = "Letters";
    q.text = body == "Letters" ? std::string("What will it be?") : body;
    q.buttons = buttons;
    q.cancel = static_cast<int>(buttons.size()) - 1;  // always the way back or out
    q.then = std::move(fn);
    ui::Ask(std::move(q));
}

void Note(const char* text) { ui::Notice(text, gb::Notice::Prompt); }  // answers to what the player just did in the menus

std::string Clip(const std::string& s, std::size_t n) { return s.size() <= n ? s : s.substr(0, n - 3) + "..."; }

// ---- where the player is -----------------------------------------------------------------------

bool HasLocKeyword(RE::TESObjectREFR* ref, std::string_view kw) {
    for (auto* loc = ref ? ref->GetCurrentLocation() : nullptr; loc; loc = loc->parentLoc)
        if (loc->HasKeywordString(kw)) return true;
    return false;
}
bool AtInn(RE::TESObjectREFR* ref) { return HasLocKeyword(ref, "LocTypeInn"); }
bool CanSendHere(bool atPost) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    return atPost || AtInn(player) || people::InTown(player);
}

// ---- the menus -----------------------------------------------------------------------------------

void OpenMain(bool atPost);

void ShowLetter(const gb::LetterView& v, std::function<void()> back) {
    auto& s = S();
    if (!v.fromPlayer && !v.read) s.sim->markLetterRead(v.id);
    std::string text;
    if (v.fromPlayer)
        text = std::format("{} to {}\nSent {}{}\n{}\n\n{}", v.kind, v.correspondent, v.sentOn, v.gold > 0 ? std::format(" with {} septims", v.gold) : "", v.status, v.body);
    else
        text = std::format("{}\n\n{}", v.subject, v.body);
    if (ui::OfferToReader(text, true)) return;
    Show(text, { "Back", "Close" }, [back](int b) {
        if (b == 0) back();
    });
}

void ReadList(std::size_t page, bool atPost) {
    auto& s = S();
    const auto all = s.sim->letters();
    if (all.empty()) {
        Show("You have no letters yet.", { "Back" }, [atPost](int) { OpenMain(atPost); });
        return;
    }
    const std::size_t first = page * kPerPage;
    std::vector<std::string> buttons;
    std::vector<std::size_t> idx;
    for (std::size_t i = first; i < all.size() && i < first + kPerPage; ++i) {
        const auto& v = all[i];
        const std::string mark = !v.fromPlayer && !v.read ? "* " : "";
        buttons.push_back(Clip(mark + (v.fromPlayer ? std::format("To {}: {}", v.correspondent, v.status) : v.subject), 44));
        idx.push_back(i);
    }
    const bool more = first + kPerPage < all.size();
    if (more) buttons.push_back("Older letters");
    buttons.push_back("Back");
    Show(std::format("Letters ({} to {} of {})", first + 1, first + idx.size(), all.size()), buttons, [=](int b) {
        if (b < static_cast<int>(idx.size())) {
            ShowLetter(all[idx[static_cast<std::size_t>(b)]], [=] { ReadList(page, atPost); });
        } else if (more && b == static_cast<int>(idx.size())) {
            ReadList(page + 1, atPost);
        } else if (page > 0) {
            ReadList(page - 1, atPost);
        } else {
            OpenMain(atPost);
        }
    });
}

struct Draft {
    std::string kind;     // "peace", "threat", "payoff", "note"
    std::string label;    // "Peace offer"
    std::uint32_t person = 0;
    std::string name;
    int gold = 0;
};

void Send(const Draft& d, bool atPost) {
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(kGold);
    if (d.gold > 0) {
        if (!gold || player->GetGoldAmount() < d.gold) {
            Note("You don't have that much gold.");
            return;
        }
        player->RemoveItem(gold, d.gold, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
    }
    std::string why;
    if (!s.sim->sendLetter(d.kind, d.person, d.gold, people::HoldOf(player), &why)) {
        if (d.gold > 0 && gold) player->AddObjectToContainer(gold, nullptr, d.gold, nullptr);
        Note(std::format("The courier won't take it: {}.", why).c_str());
        return;
    }
    Note(std::format("Your {} to {} is on its way.", d.label, d.name).c_str());
    spdlog::info("letters: sent {} to {} ({} septims)", d.kind, d.name, d.gold);
    (void)atPost;
}

void Confirm(const Draft& d, bool atPost) {
    auto& s = S();
    const std::string eta = s.sim->courierEstimate(d.person, people::HoldOf(RE::PlayerCharacter::GetSingleton()));
    Show(std::format("Send a {} to {}{}?\n\nThe courier says {}.", d.label, d.name, d.gold > 0 ? std::format(" with {} septims", d.gold) : "", eta.empty() ? "it will take a while" : eta),
         { "Send", "Cancel" }, [=](int b) {
             if (b == 0) Send(d, atPost);
             else OpenMain(atPost);
         });
}

void PickGold(const Draft& d, bool atPost) {
    if (d.kind == "threat") {
        Confirm(d, atPost);
        return;
    }
    const int purse = RE::PlayerCharacter::GetSingleton()->GetGoldAmount();
    static constexpr std::array<int, 6> choices{ 0, 50, 100, 250, 500, 1000 };
    std::vector<int> amounts;
    for (int g : choices)
        if ((g > 0 || d.kind != "payoff") && g <= purse) amounts.push_back(g);
    if (amounts.empty()) {
        Show("You don't have the gold for that.", { "Back" }, [atPost](int) { OpenMain(atPost); });
        return;
    }
    std::vector<std::string> buttons;
    for (int g : amounts) buttons.push_back(g == 0 ? std::string("No gold") : std::format("{} septims", g));
    buttons.push_back("Cancel");
    Show(std::format("How much gold goes with your {} to {}?\n(You carry {}.)", d.label, d.name, purse), buttons, [=](int b) {
        if (b >= static_cast<int>(amounts.size())) {
            OpenMain(atPost);
            return;
        }
        Draft next = d;
        next.gold = amounts[static_cast<std::size_t>(b)];
        Confirm(next, atPost);
    });
}

void PickRecipient(const Draft& d, std::size_t page, bool atPost) {
    auto& s = S();
    const auto people = s.sim->correspondents();
    if (people.empty()) {
        Show("You don't know anyone well enough to write to yet.", { "Back" }, [atPost](int) { OpenMain(atPost); });
        return;
    }
    const std::size_t first = page * kPerPage;
    std::vector<std::string> buttons;
    std::vector<std::size_t> idx;
    for (std::size_t i = first; i < people.size() && i < first + kPerPage; ++i) {
        buttons.push_back(Clip(std::format("{} ({})", people[i].name, people[i].standing), 44));
        idx.push_back(i);
    }
    const bool more = first + kPerPage < people.size();
    if (more) buttons.push_back("More people");
    buttons.push_back("Back");
    Show(std::format("Who is your {} for?", d.label), buttons, [=](int b) {
        if (b < static_cast<int>(idx.size())) {
            Draft next = d;
            next.person = people[idx[static_cast<std::size_t>(b)]].person;
            next.name = people[idx[static_cast<std::size_t>(b)]].name;
            PickGold(next, atPost);
        } else if (more && b == static_cast<int>(idx.size())) {
            PickRecipient(d, page + 1, atPost);
        } else if (page > 0) {
            PickRecipient(d, page - 1, atPost);
        } else {
            OpenMain(atPost);
        }
    });
}

void WriteMenu(bool atPost) {
    Show("What kind of letter?", { "A peace offer", "A threat", "A pay-off", "A letter", "Back" }, [atPost](int b) {
        static const std::array<std::pair<const char*, const char*>, 4> kinds{ { { "peace", "peace offer" }, { "threat", "threat" }, { "payoff", "pay-off" }, { "note", "letter" } } };
        if (b < 0 || b >= 4) {
            OpenMain(atPost);
            return;
        }
        PickRecipient({ kinds[static_cast<std::size_t>(b)].first, kinds[static_cast<std::size_t>(b)].second }, 0, atPost);
    });
}

void Collect(bool atPost, const std::string& from = "The courier") {
    auto& s = S();
    g_giveDirect = true;  // he's standing right here
    const auto mail = s.sim->collectMail();
    g_giveDirect = false;
    if (mail.empty()) {
        OpenMain(atPost);
        return;
    }
    int gold = 0;
    for (const auto& v : mail) gold += v.gold;
    Show(std::format("{} hands you {} letter{}{}.", from, mail.size(), mail.size() == 1 ? "" : "s", gold > 0 ? std::format(" and {} septims", gold) : ""),
         { "Read them", "Close" }, [atPost](int b) {
             if (b == 0) ReadList(0, atPost);
         });
}

// The broadsheets the player bought and still has (newest first): each opens as its printed sheet.
void ReadPapers(bool atPost) {
    const auto kept = S().sim->broadsheetsOwned();
    if (kept.empty()) {
        OpenMain(atPost);
        return;
    }
    const std::size_t shown = std::min(kept.size(), kPerPage);
    std::vector<std::string> buttons;
    for (std::size_t i = 0; i < shown; ++i) buttons.push_back(Clip(std::format("{}, No. {}", kept[i].name, kept[i].number), 44));
    buttons.push_back("Back");
    Show("Broadsheets", buttons, [kept, shown, atPost](int b) {
        if (b >= 0 && static_cast<std::size_t>(b) < shown) ui::ShowBroadsheet(kept[static_cast<std::size_t>(b)].pageJson, kept[static_cast<std::size_t>(b)].bookText);
        else OpenMain(atPost);
    });
}

void OpenMain(bool atPost) {
    auto& s = S();
    if (!s.worldReady || !s.sim) return;
    const auto all = s.sim->letters();
    const int unread = static_cast<int>(std::ranges::count_if(all, [](const gb::LetterView& v) { return !v.fromPlayer && !v.read; }));
    const int waiting = s.sim->mailWaiting();
    const bool canSend = CanSendHere(atPost);
    std::string body = atPost ? "The courier looks up. \"Letters to send, or to collect?\"" : "Letters";
    if (unread > 0) body += std::format("\n{} unread.", unread);
    if (atPost && waiting > 0) body += std::format("\n{} letter{} waiting for you here.", waiting, waiting == 1 ? "" : "s");
    if (!canSend) body += "\n(Find an inn or a town to send letters.)";

    std::vector<std::string> buttons{ "Read letters" };
    std::vector<int> act{ 0 };
    if (canSend) {
        buttons.push_back("Write a letter");
        act.push_back(1);
    }
    if (atPost && waiting > 0) {
        buttons.push_back(std::format("Collect mail ({})", waiting));
        act.push_back(2);
    }
    if (!s.sim->broadsheetsOwned().empty()) {
        buttons.push_back("Broadsheets");
        act.push_back(4);
    }
    if (atPost) {
        buttons.push_back("Older papers");  // to buy, one missed or not
        act.push_back(5);
    }
    buttons.push_back("Close");
    act.push_back(3);
    Show(body, buttons, [act, atPost](int b) {
        switch (b >= 0 && b < static_cast<int>(act.size()) ? act[static_cast<std::size_t>(b)] : 3) {
        case 0: ReadList(0, atPost); break;
        case 1: WriteMenu(atPost); break;
        case 2: Collect(atPost); break;
        case 4: ReadPapers(atPost); break;
        case 5: news::OlderPapers(); break;
        default: break;
        }
    });
}

// ---- the courier post in each inn ----------------------------------------------------------------

void RemovePost() {
    if (auto ref = g_post.get()) {
        removal::Take(ref);
    }
    g_post.reset();
}

RE::TESNPC* PostBase() { return RE::TESDataHandler::GetSingleton()->LookupForm<RE::TESNPC>(kPostCourierBase, "Skyrim.esm"); }

void UpdatePost(RE::PlayerCharacter* player) {
    auto* cell = player->GetParentCell();
    if (cell == g_postCell) return;
    RemovePost();
    g_postCell = cell;
    if (!cell || !cell->IsInteriorCell() || !AtInn(player)) return;
    auto* base = PostBase();
    if (!base) return;
    // One left over from a save made in this inn: use it.
    RE::Actor* innkeeper = nullptr;
    static auto* innFaction = [] {
        auto* f = RE::TESForm::LookupByID<RE::TESFaction>(kInnkeeperFaction);
        return f ? f : RE::TESForm::LookupByEditorID<RE::TESFaction>("JobInnkeeperFaction");
    }();
    cell->ForEachReference([&](RE::TESObjectREFR* r) {
        if (r->GetBaseObject() == base && !r->IsDisabled() && !r->IsDeleted() && (g_cfg.posts || r->GetFormID() >= 0xFF000000)) g_post = r->GetHandle();
        if (auto* a = r->As<RE::Actor>(); a && !innkeeper && innFaction && a->IsInFaction(innFaction)) innkeeper = a;
        return RE::BSContainer::ForEachResult::kContinue;
    });
    if (!g_cfg.posts) return RemovePost();  // switched off: nor the one the save still has here
    if (g_post.get() || !innkeeper) return;
    // A fixed spot: beside where the innkeeper was placed in the inn, whatever he is doing now.
    RE::NiPoint3 pos{}, rot{};
    RE::TESForm* where = nullptr;
    if (!innkeeper->GetEditorLocation2(pos, rot, where, cell) || where != cell) {
        pos = innkeeper->GetPosition();
        rot.z = innkeeper->GetAngleZ();
    }
    auto placed = innkeeper->PlaceObjectAtMe(base, false);
    if (!placed) return;
    pos.x += std::cos(rot.z) * 110.0f;
    pos.y -= std::sin(rot.z) * 110.0f;
    placed->SetPosition(pos);
    if (auto* a = placed->As<RE::Actor>()) othernames::Give(a, "Courier");
    g_post = placed->GetHandle();
    spdlog::info("letters: courier post in {} ({:08X})", cell->GetFullName() ? cell->GetFullName() : "an inn", placed->GetFormID());
}

class ActivateSink final : public RE::BSTEventSink<RE::TESActivateEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::TESActivateEvent* e, RE::BSTEventSource<RE::TESActivateEvent>*) override {
        if (e && e->objectActivated && e->actionRef && e->actionRef->IsPlayerRef()) {
            auto post = g_post.get();
            if (post && e->objectActivated.get() == post.get()) g_openFromPost = true;
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

class InputSink final : public RE::BSTEventSink<RE::InputEvent*> {
public:
    RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* events, RE::BSTEventSource<RE::InputEvent*>*) override {
        for (auto* e = events ? *events : nullptr; e; e = e->next) {
            if (e->GetEventType() != RE::INPUT_EVENT_TYPE::kButton || e->GetDevice() != RE::INPUT_DEVICE::kKeyboard) continue;
            auto* b = static_cast<RE::ButtonEvent*>(e);
            if (b->GetIDCode() != g_cfg.key || !b->IsDown()) continue;
            auto* ui = RE::UI::GetSingleton();
            if (!ui || ui->GameIsPaused() || ui->IsMenuOpen(RE::Console::MENU_NAME) || ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME)) continue;
            if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask([] { OpenMain(false); });
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

}  // namespace

void Install() {
    try {
        std::ifstream f("Data/SKSE/Plugins/Grudgeborn/settings.json");
        if (f) {
            const auto j = nlohmann::json::parse(f, nullptr, true, true);
            g_cfg.key = j.value("lettersKey", g_cfg.key);
            g_cfg.postsJson = j.value("courierPosts", g_cfg.postsJson);
            g_cfg.findEveryHours = j.value("courierFindsYouEveryHours", g_cfg.findEveryHours);
        }
    } catch (const std::exception& e) {
        spdlog::warn("letters: settings.json: {}", e.what());
    }
    LoadSettings();
    static InputSink input;
    static ActivateSink activate;
    if (auto* dev = RE::BSInputDeviceManager::GetSingleton()) dev->AddEventSink(&input);
    if (auto* src = RE::ScriptEventSourceHolder::GetSingleton()) src->AddEventSink<RE::TESActivateEvent>(&activate);
    spdlog::info("letters: key {:#x}, courier posts {}", g_cfg.key, g_cfg.posts ? "on" : "off");
}

void LoadSettings() {
    auto in = config::Open();
    const std::string text{ std::istreambuf_iterator<char>(in), {} };
    const auto v = gb::iniGet(text, "Letters", "bCourierPosts");
    const bool posts = g_cfg.postsJson && !(v && gb::sameValue(*v, "0"));
    if (posts != g_cfg.posts) g_postCell = nullptr;  // look at this inn again
    g_cfg.posts = posts;
}

void Reset() {
    g_post.reset();
    g_postCell = nullptr;
    g_openFromPost = false;
    g_lastFind = -100;
    g_named = false;
}

void Tick() {
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* ui = RE::UI::GetSingleton();
    if (!s.worldReady || !s.sim || !player || !ui) return;
    if (!g_named) {
        if (const char* n = player->GetName(); n && *n) s.sim->setPlayerName(n);
        g_named = true;
    }
    UpdatePost(player);

    // Spoken to the courier post: close his greeting, then the letters menu.
    if (g_openFromPost) {
        if (ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME)) {
            if (auto* q = RE::UIMessageQueue::GetSingleton()) q->AddMessage(RE::DialogueMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide, nullptr);
            return;
        }
        g_openFromPost = false;
        OpenMain(true);
        return;
    }

    // A courier finds the player in a town or an inn with whatever has arrived.
    auto* cal = RE::Calendar::GetSingleton();
    const float hours = cal ? cal->GetHoursPassed() : 0.0f;
    if (hours - g_lastFind < g_cfg.findEveryHours || s.sim->mailWaiting() == 0) return;
    if (ui->GameIsPaused() || player->IsInCombat() || ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) || ui::Asking()) return;
    if (!g_cfg.posts && AtInn(player) && !s.sim->urgentMail()) return;  // here the innkeeper has it
    if (!people::InTown(player) && !AtInn(player) && !s.sim->urgentMail()) return;  // a captor's letter finds him anywhere
    g_lastFind = hours;
    const auto mail = s.sim->collectMail();  // gold goes to the vanilla courier (GiveGold)
    if (mail.empty()) return;
    std::string from;
    for (std::size_t i = 0; i < mail.size() && i < 3; ++i) from += (i ? ", " : "") + mail[i].correspondent;
    if (mail.size() > 3) from += ", ...";
    Note(std::format("A courier found you: {} letter{} ({}).", mail.size(), mail.size() == 1 ? "" : "s", from).c_str());
    spdlog::info("letters: courier delivered {} letter(s)", mail.size());
}

void GiveGold(int amount) {
    if (amount <= 0) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(kGold);
    if (!player || !gold) return;
    if (!g_giveDirect) {
        // The game's own courier brings it: WICourierScript.addItemToContainer(gold, amount) on the WICourier quest.
        auto* quest = RE::TESForm::LookupByID<RE::TESQuest>(kCourierQuest);
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (quest && vm) {
            const auto handle = vm->GetObjectHandlePolicy()->GetHandleForObject(RE::TESQuest::FORMTYPE, quest);
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> none;
            auto* args = RE::MakeFunctionArguments(static_cast<RE::TESForm*>(gold), static_cast<std::int32_t>(amount));
            if (vm->DispatchMethodCall(handle, "WICourierScript", "addItemToContainer", args, none)) {
                spdlog::info("letters: {} septims sent with the courier", amount);
                return;
            }
        }
        spdlog::warn("letters: courier quest unavailable; gold given directly");
    }
    player->AddObjectToContainer(gold, nullptr, amount, nullptr);
    Note(std::format("{} septims returned.", amount).c_str());
}

}  // namespace grudge::letters

namespace grudge::letters {
bool Posts() { return g_cfg.posts; }
// Spoken to the innkeeper, with no courier standing in the inn: whatever came for the player. False: nothing did.
bool AtCounter(RE::Actor* innkeeper) {
    auto& s = S();
    if (g_cfg.posts || !innkeeper || !s.worldReady || !s.sim || s.sim->mailWaiting() == 0) return false;
    const int n = s.sim->mailWaiting();
    ui::Prompt q;
    q.title = "Letters";
    q.name = people::Shown(innkeeper);
    q.text = n == 1 ? "\"A courier left a letter here for you.\"" : "\"A courier left some letters here for you.\"";
    q.buttons = { "Take them", "Not now" };
    if (n == 1) q.buttons[0] = "Take it";
    q.cancel = 1;
    q.then = [name = q.name](int b) {
        if (b == 0) Collect(false, name);
    };
    ui::Ask(std::move(q));
    return true;
}
void Open() { OpenMain(false); }  // the menu's Letters tab: "Write a letter"
bool IsPost(const RE::TESObjectREFR* ref) {
    const auto post = g_post.get();
    return ref && post.get() == ref;
}
}  // namespace grudge::letters
