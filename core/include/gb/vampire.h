#pragma once
// Vampire hunger (world_vampires.cpp): thirst, night hunts, feeding, Sanguinare Vampiris, turnings, and how the holds
// answer. Data in data/vampires.json, tuning in core/src/rules_vampires.h, the game side in plugin/src/vampires.cpp.
#include "gb/types.h"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace gb {

// A person's blood (Person::blood). Saved in the "vampires" block, only for people who have any of it.
struct Blood {
    // a vampire's own
    bool vampire = false;               // turned (members of a coven outfit are vampires by being there)
    float thirst = 0;                   // 0 sated .. 1 starving
    std::int64_t lastFed = 0;
    int fed = 0, drained = 0, turned = 0;  // his tally: quiet feeds, kills, people he gave the blood
    PersonId sire = kNoPerson;          // who turned him
    std::int64_t turnedAt = 0;
    // fed on
    int fedOn = 0;                      // times a vampire fed on him
    std::int64_t weakUntil = 0;         // woke weak and pale
    std::int64_t infectedAt = 0;        // Sanguinare Vampiris since this hour (0 = clean): turns after rules::vamp::kTurnHours
    OutfitId infectedBy = kNoOutfit;    // the coven he would join
    PersonId infector = kNoPerson;
    bool embraced = false;              // given the blood on purpose: the coven keeps him close, so a cure rarely reaches him
    int cured = 0;
    // a hunter's
    PersonId hunting = kNoPerson;       // the vampire he swore to destroy (kin drained, or kin turned)
    bool any() const {
        return vampire || thirst > 0 || fed || drained || turned || sire || fedOn || infectedAt || cured || hunting;
    }
};

enum class FeedPlace : std::uint8_t { Road, Inn, Farm, Home, Camp, Count };  // travellers, drunks, farmsteads, sleepers at home, a camp asleep
enum class FeedOutcome : std::uint8_t {
    Quiet,        // the victim wakes weak
    Infected,     // ...and carries Sanguinare Vampiris
    Embraced,     // given the blood on purpose: turns unless cured
    Drained,      // killed: found pale and bled white
    Interrupted,  // guards, a dog, a light in the window: no blood tonight
    Count
};
std::string_view toString(FeedPlace);
std::string_view toString(FeedOutcome);

// One night's feeding. The last rules::vamp::kKeepFeedings are saved: news, the plugin's bodies, the menu.
struct Feeding {
    std::uint32_t id = 0;
    std::int64_t hour = 0;
    PersonId vampire = kNoPerson;
    OutfitId coven = kNoOutfit;
    PersonId victim = kNoPerson;        // a named person, or none (unnamed townsfolk: `who`)
    FollowerId follower = kNoFollower;  // one of the player's followers (only with VampireRules::followers)
    std::string who;                    // "a farmhand", or the victim's name
    Race race = Race::Nord;             // the victim, for a body the plugin lays out
    bool female = false;
    std::string hold, town, where;      // where: "on the road outside Rorikstead"
    FeedPlace place = FeedPlace::Road;
    FeedOutcome outcome = FeedOutcome::Quiet;
    bool invisible = false;             // slipped into a home unseen
    bool inGame = false;                // happened in front of the player (a scene)
    bool bodyPlaced = false;            // drained: the plugin laid the body out
    std::uint32_t plan = 0;             // the planned event (gb/planned.h, kind "night_hunt") it came from (0 = none)
};

// A place a vampire hunts: verified Location editor IDs from the masters (data/vampires.json "places").
struct HuntPlace {
    std::string name, hold, town;       // town: the nearest town (for text), "" = none
    std::string location, form;         // "WhiterunBanneredMareLocation", "Skyrim.esm:01F86D"
};

// What folk can learn of a coven's habits (the menu, rumours): "the Volkihar feed in the Pale's outlying farms".
struct VampirePattern {
    OutfitId coven = kNoOutfit;
    std::string hold;
    FeedPlace place = FeedPlace::Road;
    int count = 0;                      // feedings there remembered
    std::string prey;                   // their usual prey there ("travellers", "drunks leaving the inn")
    std::string text;                   // "The Vampires hunt the roads of Falkreath, most often travellers."
};

// How a hold takes it. Fear rises with every feeding folk notice and fades by the day.
struct HoldDread {
    float fear = 0;                     // 0..1
    std::int64_t barredUntil = 0;       // guards doubled, doors barred: no home intrusions, hunts in town riskier
    std::int64_t huntersUntil = 0;      // hunters called (the Vigilants, the Dawnguard) are on the ground
    OutfitId hunters = kNoOutfit;
    OutfitId coven = kNoOutfit;         // who fed here last
    int feedings = 0, drained = 0, turned = 0;
};

// An unnamed victim carrying the blood: turns on `due` unless cured first.
struct Turning {
    std::string hold, town, who;
    OutfitId coven = kNoOutfit;
    PersonId sire = kNoPerson;
    std::int64_t due = 0;
    bool embraced = false;
};

// INI [Vampires].
struct VampireRules {
    bool enabled = true;
    bool nightHunts = true;             // planned hunts play live when the player is at the place in the window
    bool homeIntrusion = true;          // ...and slip into homes under invisibility (off-screen too)
    float turningRate = 1;              // scales embraces and infection
    float huntRate = 1;                 // scales how often a thirsty vampire hunts
    bool followers = false;             // the player's dismissed followers can be fed on (never killed or turned off-screen)
};

// data/vampires.json.
struct VampireData {
    bool loaded = false;
    std::vector<std::string> covens;               // outfit keys whose members are vampires
    std::map<std::string, float> thirstPerDay;     // per coven key (Volkihar keep blood-cattle: slower)
    std::map<std::string, float> lairFeed;         // per coven key: share of hungry nights met at home (thralls, cattle)
    std::vector<std::string> hunters;              // outfit keys called when a hold grows afraid
    std::string patron;                            // the Power vampires belong to (Molag Bal's outfit key)
    std::map<std::string, float> watch;            // hold -> guard presence 0..1
    std::map<std::string, std::string> inns;       // town -> its inn ("the Bannered Mare")
    std::map<std::string, std::vector<std::string>> farms;  // hold -> farmsteads ("Pelagia Farm")
    std::vector<HuntPlace> farmPlaces, homePlaces;  // farmsteads and named houses with their Locations (planned hunts)
    std::map<std::string, std::string> locationForms;  // Location editor ID -> "Skyrim.esm:018E3F" (the plugin matches by form)
    std::map<std::string, std::vector<std::string>> temples;  // hold -> towns with a temple that cures disease
    std::vector<std::string> unnamed[static_cast<int>(FeedPlace::Count)];  // victim descriptions by place
    // in game (plugin): "Plugin.esm:localID", every one checked against the masters
    std::map<std::string, std::string> vampireRaces;    // gb race name ("Nord") -> vampire race
    std::map<std::string, std::vector<std::string>> corpses;  // gb race name -> [male, female] corpse actor base
    std::map<std::string, std::string> covenFactions;   // coven key -> faction a turned member joins
    std::string vampireFaction;                         // VampireFaction: every turned NPC
    std::string invisibility, disease, drain, cure;     // spells (cure: the potion, for the menu text only)
    std::vector<std::string> feedIdles, bedIdles;       // standing feed, feeding on a sleeper in bed (left, right)
    std::vector<std::string> homeKeywords;              // Location keywords of a home (LocTypeHouse, LocTypeDwelling)
};
VampireData loadVampireData(const std::filesystem::path& folder);

// ---- for the menu -----------------------------------------------------------------------------------

// For the menu: what a person's blood says about him.
struct BloodView {
    bool vampire = false, turned = false, infected = false, weak = false;
    std::string coven, sire, hunting;   // names ("" = none)
    int fed = 0, drained = 0, turnedOthers = 0, fedOn = 0, cured = 0;
    float thirst = 0;
    std::vector<std::string> facts;     // "fed on twice", "turned by Movarth in 4E 202", "hunts his brother Hroki"
};

}  // namespace gb
