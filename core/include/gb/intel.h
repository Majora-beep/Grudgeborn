#pragma once
// Interrogation and leads (core/src/world_intel.cpp, rules in core/src/rules_intel.h).
//
// A man the player has at his mercy can be made to talk. What he gives up is a real plan the world has scheduled (a
// contract his outfit is carrying out, a supply caravan, a rival's ambush on one, a hunt another system planned), or
// something his outfit keeps (where its coin is kept, where its supplies are, where its leader beds down). It becomes a
// lead: a quest in the journal with a place and a deadline. Stop it in time and the plan fails; miss the window and the
// plan happens as the sim had it. He may lie: a false lead goes nowhere, or into an ambush his friends set.
#include "gb/types.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace gb {

using LeadId = std::uint32_t;

// What kind of scheduled thing a plan is.
//   Contract: a job his outfit is carrying out (data/jobs.json), off-screen at its due hour unless stopped.
//   Caravan: his outfit's supply run on the roads (stop it: raid it). CaravanAmbush: his outfit waits for a rival's
//   caravan (stop it: be with that caravan on the road).
//   Treasury / Supplies: the camp where the outfit keeps its coin or its stores (until they are moved).
//   Leader: where the leader beds down for the next few nights.
//   External: an event another system scheduled (vampire hunts, the action layer's planned events), via PlanSource.
enum class PlanKind : std::uint8_t { Contract, Caravan, CaravanAmbush, Treasury, Supplies, Leader, External, Count };
std::string_view toString(PlanKind);

// One scheduled thing, as an informant can tell it: who, what, where, when.
struct Plan {
    PlanKind kind = PlanKind::Contract;
    std::uint32_t source = 0;           // contract id, caravan id, camp index, person id, or the source's own id
    std::string provider;               // External: the PlanSource name
    OutfitId outfit = kNoOutfit;        // whose plan it is
    OutfitId against = kNoOutfit;       // whose people or goods it falls on (kNoOutfit: none, or a person alone)
    PersonId target = kNoPerson;        // the person it falls on
    std::vector<PersonId> party;        // the named people carrying it out (agents, guards, the leader and his guard)
    int unnamed = 0;                    // ...and men without names
    std::string verb;                   // "kill Hrolfdir of the Stormcloaks", "move supplies to Bleakwind Basin"
    std::string place;                  // "Bleakwind Basin", "the road to Bleakwind Basin", "Rorikstead"
    std::string hold;
    std::string location;               // Location editor ID, if the place is one ("" = a road or a town)
    std::string form;                   // the Location as "Plugin.esm|FormID" or "Plugin.esm:FormID" ("" = unknown)
    bool road = false;                  // on the roads of `hold`: no single spot (a caravan)
    std::int64_t from = 0, until = 0;   // the window: the plan can be stopped between these hours
};

// Another system's scheduled events (vampire-hunger's night hunts, the action layer's planned events). Register with
// World::addPlanSource; unset functions are skipped.
struct PlanSource {
    std::string name;
    // Its upcoming events for an outfit, from the world's point of view now. Plan::provider and Plan::source are its own.
    std::function<std::vector<Plan>(OutfitId outfit)> upcoming;
    // How one of its events stands: 0 still to come, 1 it happened, 2 it fell through (no lead outcome for the player).
    std::function<int(std::uint32_t id)> state;
    std::function<void(std::uint32_t id)> foil;     // the player stopped it in time
    std::function<void(std::uint32_t id)> moved;    // its outfit learned the plan was given away: it moves or delays it
};

// How the player presses him.
//   Spare: tell him he lives if he talks. Threaten: words and a blade at his throat. Hurt: blows (the player's renown
//   for cruelty grows). Kin: threaten his family (works only on a man with living kin; the worst kind of cruelty).
enum class Pressure : std::uint8_t { Spare, Threaten, Hurt, Kin, Count };
std::string_view toString(Pressure);

struct InterrogationContext {
    Pressure how = Pressure::Threaten;
    int followers = 0;                  // the player's followers standing there
    int strikes = 0;                    // blows he took while down (MercyReport::strikes)
    bool witnessed = false;             // his own people saw (they will tell his outfit he talked)
    std::string hold;                   // where it happens
    std::string place;                  // town or hold (standing), "" = hold
};

// Talked: a true lead (or a fact). Lied: a false lead (he wants the player somewhere, or nowhere). Refused: not yet;
// he can be pressed again. Spat: he will not talk, whatever is done to him. Nothing: he talked, but knows nothing
// worth a lead (a soldier with no part in any plan).
enum class TalkOutcome : std::uint8_t { Talked, Lied, Refused, Spat, Nothing, Count };
std::string_view toString(TalkOutcome);

struct InterrogationResult {
    TalkOutcome outcome = TalkOutcome::Refused;
    std::string line;                   // what he says
    std::string text;                   // what happened, for the notice and the chronicle
    LeadId lead = 0;                    // the lead it made (Talked or Lied), 0 = none
    float chance = 0;                   // the chance he talked, as rolled (logs, tests)
    float lieChance = 0;
    bool again = false;                 // he can be pressed again
};

enum class LeadState : std::uint8_t {
    Active,
    Foiled,     // stopped in time: the plan failed
    Missed,     // the window passed: the plan happened (or ran its course)
    Empty,      // a false lead that went nowhere (or the ambush the player never walked into)
    Ambushed,   // a false lead: his friends were waiting there
    Moved,      // his outfit learned he talked and changed its plans
    Void,       // the plan came to nothing on its own before the window (the target died, the men on it were killed)
    Count
};
std::string_view toString(LeadState);

// A lead in the player's journal. Saved.
struct Lead {
    LeadId id = 0;
    Plan plan;
    PersonId informant = kNoPerson;
    bool real = true;                   // false: he lied
    bool ambush = false;                // a false lead with men waiting
    LeadState state = LeadState::Active;
    std::int64_t learned = 0, ended = 0;
    bool reached = false;               // the player got there inside the window
    std::vector<PersonId> fought;       // the men put in front of him there (an intercept or an ambush)
    std::vector<PersonId> down;         // ...of whom these are dead or beaten
    int slot = -1;                      // the journal quest it shows in (0..slots-1), -1 = none
    std::string title, objective;       // quest name and objective text
    std::string outcome;                // how it ended, for the journal ("" while active)
};

// What the game shows and watches for one lead.
struct LeadView {
    LeadId id = 0;
    int slot = -1;
    LeadState state = LeadState::Active;
    PlanKind kind = PlanKind::Contract;
    std::string title, objective, outcome;
    std::string place, hold, location, form;
    bool road = false;
    std::int64_t from = 0, until = 0;   // world hours
    std::string deadline;               // "before dawn on Morndas, 3rd of Frostfall"
    std::uint32_t targetRef = 0;        // a person to mark instead of the place (0 = mark the place)
};

// INI [Interrogation].
struct IntelRules {
    bool enabled = true;
    float talkScale = 1.0f;             // multiplies the chance a man talks
    float lieScale = 1.0f;              // multiplies the chance he lies
    float factDays = 3.0f;              // a fact lead (treasury, supplies, the leader's bed) holds this many days
    float windowScale = 1.0f;           // widens (or narrows) every plan's window around its hour
    int slots = 8;                      // journal quests in the plugin's pool
};

// A man made to talk, until his outfit learns of it (or never does). Saved.
struct Informant {
    PersonId who = kNoPerson;
    OutfitId outfit = kNoOutfit;
    LeadId lead = 0;
    std::int64_t at = 0;
    bool witnessed = false;
    int checks = 0;
    bool done = false;
};

// Hooks into other branches' systems (the menu's facts). Unset: nothing.
struct IntelHooks {
    // A fact the player learned about someone from an informant ("treasury", "supplies", "haunt", "plan").
    std::function<void(PersonId informant, PersonId about, const std::string& fact)> learned;
};

}  // namespace gb
