#pragma once
// Shared plugin state. Everything touching the simulation runs on Skyrim's main
// thread (SKSE tasks); event sinks only queue GameEvents.
#include "gb/backend.h"
#include "gb/world.h"

namespace grudge {

struct State {
    gb::WorldData data;
    gb::WorldSettings settings;
    std::unique_ptr<gb::GameApi> game;
    std::unique_ptr<gb::Simulation> sim;
    bool dataOk = false;
    bool worldReady = false;      // a world exists for the current save
    bool loadedFromSave = false;  // the co-save carried one
};
State& S();

// factions.cpp: Skyrim faction FormID -> the faction key outfits.json uses.
namespace factions {
void Resolve(const gb::WorldData& data);
std::vector<std::string> KeysOf(RE::Actor* a);
}

// people.cpp: turning Skyrim actors into ActorInfo, and the GameApi.
namespace kit {
void Equip(RE::Actor* a, const gb::SpawnRequest& req);  // kit.cpp: his style's weapon (or spells) and his heirloom
}

namespace people {
gb::ActorInfo Describe(RE::Actor* a);
// Followers: player teammates and CurrentFollowerFaction members (Lydia, Serana, Hearthfire housecarls...), not summons.
bool IsFollower(RE::Actor* a);
gb::FollowerInfo DescribeFollower(RE::Actor* a);
float HealthFraction(RE::Actor* a);
std::string PlaceOf(RE::TESObjectREFR* ref);  // the town he is in, or the hold outside towns
std::string HoldOf(RE::TESObjectREFR* ref);
bool InTown(RE::TESObjectREFR* ref);
std::unique_ptr<gb::GameApi> MakeGameApi();
void TickRescues();
}

// events.cpp: Skyrim events -> queued GameEvents.
namespace events {
struct Loot {
    RE::FormID item;
    std::int32_t count;
    std::chrono::steady_clock::time_point at;
};
RE::ObjectRefHandle LastLock();       // what the player last started picking
RE::ObjectRefHandle LastContainer();  // what he last opened
std::vector<Loot> RecentLoot();       // what he took from it in the last two minutes
void Install();
void Push(gb::GameEvent ev);
std::vector<gb::GameEvent> Drain();
}

// mercy.cpp: a beaten man drops to his knees instead of dying; the player decides.
namespace mercy {
void Install();
void Tick();
bool OnHit(RE::Actor* target, RE::Actor* cause, const RE::TESHitEvent& e);  // true: the hit was part of a mercy choice
}

// favors.cpp: rescues, inns, arrests, near death; allies brought in by a debt.
namespace favors {
void Install();
void Tick();
void OnDeath(RE::Actor* dying, RE::Actor* killer);
void MakeAlly(RE::Actor* a);
void JoinAid(RE::Actor* a, bool sentBySim);  // a patrolman fights the player's attackers (never a follower)
void NoteHit(RE::Actor* target);  // the player hit him: no safe haven for a while
}

// reputation_events.cpp: crimes and witnesses, intimidation, kindness, healing, rescues, cleared camps.
namespace reputation {
void Install();
void CheckRescue(RE::Actor* dying, RE::Actor* killer);
}

// letters.cpp: the letters menu, couriers who find the player, a courier post in every inn.
namespace letters {
void Install();
void Reset();
void Tick();               // main thread, from the ticker (also while a dialogue is open)
void GiveGold(int amount); // GameApi::courierGold
void Open();               // the letters menu, as the L key opens it (the Grudgeborn menu's "Write a letter")
}

// persistence.cpp: the world rides in the SKSE co-save.
namespace persistence {
void Register();
}

// news.cpp: innkeepers' rumours (vanilla Rumors topics), the broadsheet offer and reader, Halls of the Dead.
namespace news {
void Install();
void ResetSession();
std::string HallOf(RE::TESObjectREFR* ref);  // town of the Hall of the Dead ref stands in, "" if none
int InnOf(RE::TESObjectREFR* ref);           // the inn (gb/inns.h kInns) ref stands in, -1 if none
void OpenBook(const std::string& bookText);   // the game's Book Menu with this text (the reader the broadsheet uses)
}

// xray.cpp: every hit by the player or a follower, measured and traced (gb/xray.h); vital arrows drop animals.
namespace xray {
void LoadSettings();                    // Grudgeborn.ini [XRay]; before the simulation is made (log cap)
void Install();                         // the hit sink
void OnWorldReady();                    // rewrite Grudgeborn_XRay.log from this save's log
void AppendLog(const std::string& text);
}

// camps.cpp: cleared flags, strongboxes, supply caches, wary outlaw camps, supply caravans on the road.
namespace camps {
constexpr std::uint32_t kRecord = 'CAMP';  // co-save record: wary men's own aggression
void Install();
void Tick(const gb::PlayerState& st);
RE::TESBoundObject* SpawnBaseFor(const std::string& outfitKey);  // a leveled list from forms.json, or null
void MakeOutlaw(RE::Actor* a, const std::string& outfitKey);     // outfit factions in, crime faction out
// A camp a questline seals (Blackreach before Elder Knowledge, Castle Volkihar before Bloodline...): false until the
// quest is done. Anything that takes the player to a camp (defeat, capture) must ask this first.
bool CampOpen(const gb::CampView& v);
bool QuestDone(const std::string& questForm, int stage);  // "Skyrim.esm:02D516": completed or at/after that stage
void Save(SKSE::SerializationInterface* s);
bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t length);  // true: was ours
void Revert();
}

// ui.cpp: Grudgeborn's own UI (docs/DESIGN.md "The UI"): notices, the name card, the nemesis title card, the menu.
// PrismaUI views when PrismaUI is installed; the game's notifications and Book Menu otherwise.
namespace intro {
void LoadSettings();                              // Grudgeborn.ini [Intro]
void Install();                                   // hooks the free camera's update (only while a shot runs does it act)
// His title card is due (in sight, leading an encounter): the camera shot out of combat, the small card and a shout when
// the player is already fighting. False = not handled (switched off): show the plain card.
bool Begin(RE::Actor* nemesis, const gb::ui::TitleCard& card);
void Tick();                                      // main thread, twice a second: the shot's watchdog, lines in the fight
void Reset();
}  // namespace intro

namespace traits {
void LoadSettings();                              // Grudgeborn.ini [Traits]
void Install();                                   // the hit sink (fears)
void Apply(RE::Actor* a, const std::vector<std::string>& traits);  // at spawn: World::combatTraits keys
void Tick();                                      // main thread: frightened men get their nerve back
void Reset();
}  // namespace traits

namespace ui {
void LoadSettings();                              // Grudgeborn.ini [UI], then GrudgebornUI.json (what the player changed)
void Install();                                   // kDataLoaded: views, hotkey, crosshair and menu sinks
void Reset();                                     // new world / loaded save
void Tick();                                      // main thread, from the ticker (also while paused)
// Every line Grudgeborn shows goes through here: a category key from data/notices.json (gb/notices.h), the text, and
// the man it is about. The level-only form is for lines without a category ("general", or "system" for prompts).
void Notice(gb::NoticeMsg m);
void Notice(const std::string& key, const std::string& text, std::uint32_t person = 0);
void Notice(const std::string& text, gb::Notice level);
void NoticeDone(const std::string& key);  // a prompt was answered: take it off the screen
void WatchTitle(RE::Actor* nemesis);              // he leads an encounter: his title card when he comes into view
// The meeting (intro.cpp paints through these). Cinematic: big and centred, with the bars; Compact: small at the top,
// for a nemesis joining a fight already under way.
enum class TitleStyle { Cinematic, Compact };
void ShowTitleCard(const gb::ui::TitleCard& card, TitleStyle style);
void Bars(bool on);                               // the black bars of a camera shot
void Say(const std::string& who, const std::string& text, bool cinematic);  // a spoken line, as a subtitle
bool MenuOpen();
// Faces for the menu (Nemeses rows, the life-story page): a data: URL for <img src>, and whether the player has seen
// him. Set by whatever takes portraits (mod-197470-compat's portraits::ImageUrl / portraits::Seen); unset, the menu
// shows black silhouettes.
using PortraitUrlFn = std::string (*)(std::uint32_t person, bool known);
using PortraitSeenFn = bool (*)(std::uint32_t person);
void SetPortraitSource(PortraitUrlFn url, PortraitSeenFn seen);
// Figures for the character lineup and the person page (mod-197470-compat: Phantasm's live views drawn under the page,
// and its stored full-figure stills for people too far to draw). Unset, the lineup shows names only: Grudgeborn draws
// no stand-in figures of its own. Wiring when compat is merged (main.cpp, kDataLoaded, after ui::Install):
//   ui::SetFigureSource({ .show = liveview::Show,
//       .open = [](std::string_view s, std::uint32_t p, std::uint32_t w, std::uint32_t h, bool faceOn, bool known) {
//           return liveview::OpenPerson(s, p, w, h, { .faceOn = faceOn, .known = known }); },
//       .stage = liveview::SetStage, .close = liveview::Close, .orbit = phantasm::Orbit, .zoom = phantasm::Zoom,
//       .still = [](std::uint32_t p, bool known) -> std::optional<ui::FigureStill> {
//           auto f = portraits::FigureFor(p, known);
//           if (!f) return std::nullopt;
//           return ui::FigureStill{ f->url, f->width, f->height, f->standingPx, f->silhouette }; } });
//   liveview::SetStatusSink(ui::FigureStatus);
struct FigureStill {
    std::string url;  // data: URL
    std::uint32_t width = 0, height = 0;
    float standingPx = 0;  // how tall he stands in the picture
    bool silhouette = false;  // his blacked-out figure: the player hasn't seen him
};
struct FigureSource {
    void (*show)(bool on) = nullptr;  // the menu opened / closed
    bool (*open)(std::string_view slot, std::uint32_t person, std::uint32_t wDevicePx, std::uint32_t hDevicePx, bool faceOn, bool known) = nullptr;
    void (*stage)(std::string_view slot, float pageW, float pageH, float x, float y, float w, float h, float radius, std::string_view fillHex) = nullptr;
    void (*close)(std::string_view slot) = nullptr;
    void (*orbit)(std::string_view slot, float yawDegrees, float pitchPixels) = nullptr;
    void (*zoom)(std::string_view slot, float wheel, float u, float v) = nullptr;
    std::optional<FigureStill> (*still)(std::uint32_t person, bool known) = nullptr;
};
void SetFigureSource(const FigureSource& src);
void FigureStatus(const std::string& slot, const std::string& state);  // the live views' status sink
}

// defeat.cpp: the player's defeat (gb/defeat.h): catching the death, staging the outcome, a captive in progress.
namespace defeat {
void LoadConfig(gb::DefeatData& data);  // Grudgeborn.ini [Defeat], before the simulation is made
void Install();                         // kDataLoaded: other death mods, sinks
void OnGameLoaded();                    // new game / save loaded
void Tick();                            // every ticker pass
void GiveItems(std::uint32_t gameRef, const std::vector<gb::HeldItem>& items);
}

// gear.cpp: what a known person wears (gb/gear.h): tiers, spoils, trophies; the load order's own items by material.
namespace gear {
void LoadSettings();                    // Grudgeborn.ini [Gear], before the simulation is made
void PrepareData(gb::GearData& gear);   // kDataLoaded, before the world: cut lines at missing masters, runtime form ids
void Install();                         // kDataLoaded: the material pools, the actor-loaded sink
void Apply(RE::Actor* a, const gb::Loadout& l);
void EquipTrophies(std::uint32_t gameRef, const std::vector<gb::HeldItem>& items);  // after they were put in his pack
void Tick();                            // actors that loaded in: dress the ones we know
void Reset();                           // new game / load
}

// ticker.cpp: game time and the player, a few times a second on the main thread.
namespace ticker {
void Start();
void ResetClock();
}

// jobs.cpp: job gates, offers in a message box, marks and cleared Locations, paying the player.
namespace jobs {
void Install();
void Reset();
void Tick(const gb::PlayerState& st);
}

}  // namespace grudge
