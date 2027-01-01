#pragma once
// The player joining outfits the base game never let him join (the Thalmor, the Alik'r, the Forsworn, orc strongholds,
// bandits...), under the same strict admission NPCs face (gb/recruit.h, data/recruitment.json) read for the player,
// plus the player's own factors: reputation band, standing, enemies made, rivals, level and skills, a trial. Members
// climb a rank ladder through jobs the outfit's leader creates, and may be demoted, thrown out, or take the leader's seat.
// The table is data/membership.json; the rules core/src/world_membership.cpp, tuning core/src/rules_membership.h.
#include "gb/jobs.h"
#include "gb/recruit.h"
#include "gb/types.h"

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace gb {

// What the game tells the sim about the player (Simulation::playerProfile). Unknown (known = false) until the plugin
// reports: nothing is refused for a missing profile that the profile alone would decide.
struct PlayerProfile {
    bool known = false;
    Race race = Race::Nord;
    bool female = false;
    int level = 1;
    std::map<std::string, int> skills;   // actor value names: "OneHanded", "Destruction", "Speechcraft"...
    BloodKind blood = BloodKind::None;           // a vampire (the Vampire keyword) or a werewolf (the beast form power)
    bool talosAmulet = false;            // wears an Amulet of Talos (ReligiousTalosMankind)
    bool bloodKin = false;               // in OrcFriendFaction: the strongholds' blood-kin by the game's own quests
    std::uint32_t spouseRef = 0;         // the one he married (RelationshipMarriageFIN's LoveInterest), 0 = none
    int bounty = 0;                      // crime gold owed across every hold
    std::map<std::string, int> bounties; // by hold
    int murders = 0, assaults = 0, thefts = 0, pockets = 0;  // Skyrim's own misc stats
    std::vector<std::string> inFactions; // outfit keys whose game factions the player is in (the game's questlines)
    std::vector<std::string> heldFactions;  // of the factions the table can put him in, those he is in now (editor IDs)
};

// A good-to-bad band of the player's reputation (data "bands"): its floor; the last runs to -1000.
struct ReputationBand {
    std::string name;
    int min = -1000;
};

// One way round the race (and home) rule: a quest outcome, a spouse inside, the game's blood-kin, a blood, a Power.
struct KinPath {
    QuestGate gate;
    bool spouse = false;
    bool bloodKin = false;
    BloodKind blood = BloodKind::None;
    std::string why;
};

struct MemberRank {
    std::string title, female;           // female: when the title differs ("" = title)
    int jobs = 0;                        // the leader's jobs done
    float standing = -1000;              // least standing
    int deeds = 0;                       // the outfit's enemies killed by the player
    std::string gift;                    // a jobs.json itemForms key, given on reaching the rank
    int stipend = 0;                     // septims a week while at this rank
    std::string perk;                    // what the rank brings, for the menu
};

// An entrance test (recruitment's magic | honour | voice) read as the player's skills.
struct SkillTest {
    std::vector<std::string> skills;
    float atBar0 = 20, perBar = 50;
};

enum class Succession : std::uint8_t { None, Duel, Force, Appointment };

// One outfit (or plain bandits) the player can join, laid over its admission rule in recruitment.json.
struct MembershipDef {
    std::string key;                     // "thalmor", "bandits"
    std::string outfit;                  // outfits.json key ("" = plain bandits: no outfit)
    std::string why;
    std::vector<std::string> gameFactions;  // put the player in these (empty: the outfit's first game faction)
    std::vector<std::string> waive;      // admission fields not read for the player
    std::vector<KinPath> kin;
    std::string bandMin, bandMax, bandWhy;
    bool trueScore = false;
    float minStanding = -1000;
    int maxKills = 1000;
    std::string killsWhy;
    std::vector<std::string> rivals;
    std::string rivalWhy;
    int minLevel = 0;
    std::map<std::string, int> skills;
    std::string skillsWhy;
    std::vector<std::string> trial;      // job types for the trial
    std::string trialWhy;
    QuestGate block;                     // the game's own questline takes over from here
    std::string blockWhy;
    std::map<std::string, std::string> says;  // refusal line by reason
    std::vector<std::string> faithsFine;      // deities its admission's "faithsNot" does not hold against him (Meridia)
    std::string welcome;
    std::vector<MemberRank> ranks;
    std::map<std::string, int> jobs;     // type -> least rank
    Succession succession = Succession::Appointment;
    std::vector<std::string> safeHouses;
    bool waives(std::string_view field) const;
};

struct MembershipData {
    std::vector<ReputationBand> bands;
    std::map<std::string, SkillTest> tests;
    std::map<std::string, MembershipDef> defs;  // by membership key
    bool loaded = false;
    std::vector<QuestGate> gates() const;       // kin and block stages (the plugin polls them)
};

// Missing file = nothing joinable (loaded stays false). Throws on a bad file.
MembershipData loadMembershipData(const std::filesystem::path& folder);

// ---- the player's memberships (saved) ------------------------------------------------------------------------------

enum class MemberState : std::uint8_t { Trial, Member, Leader, Expelled, Left };
std::string_view toString(MemberState);
std::string_view toString(Succession);

struct Membership {
    std::string key;
    MemberState state = MemberState::Trial;
    int rank = 0;
    int jobsDone = 0, jobsFailed = 0, failStreak = 0;
    int deeds = 0;                       // enemies of the outfit killed since joining
    std::int64_t since = 0, rankSince = 0;
    std::int64_t lastStipend = 0;
    int giftsUpTo = 0;                   // gifts handed out for ranks up to (and including) this one
    PersonId sponsor = kNoPerson;
    PersonId chief = kNoPerson;          // plain bandits: the chief of his lair (a person of no outfit)
    std::string lair;
    JobId trialJob = 0;
    JobId challengeJob = 0;              // succession by duel or force: the leader marked for the player
    std::int64_t barredUntil = 0;        // Expelled / Left: closed until then (-1: for good)
    std::string why;                     // why he was thrown out, or left
    std::vector<std::string> alreadyIn;  // game factions he was in before he joined: never taken away from him
};

// The leader's jobs, tracked until they end (saved).
struct MemberJob {
    JobId job = 0;
    std::string key;
    bool trial = false, challenge = false;
    int rank = 0;                        // the rank it was given at
};

// The answer to asking to join.
struct JoinAnswer {
    bool joined = false;                 // a member now
    bool trial = false;                  // a trial was set (trialJob)
    bool refused = false;
    std::string reason;                  // race, faith, reputation... (MembershipDef::says keys)
    std::string text;                    // what the player is told
    JobId trialJob = 0;
};

// What talking to someone can open (Simulation::membershipPrompt): ask to join, or challenge the leader.
struct MembershipPrompt {
    std::string key, name;               // membership key, outfit name
    std::string speaker;
    bool challenge = false;              // the top rank and the leader himself: challenge (duel/force)
    std::string text;
};

struct MembershipView {
    std::string key, name, outfitKey, leader, state, rankTitle, nextTitle, nextNeeds, perks, succession;
    int rank = 0, ranks = 0, jobsDone = 0, stipend = 0;
    bool in = false, trial = false;      // one of them now; on his trial
};

// The game's factions the player should be in (rank) or out of (rank < 0), reconciled by the plugin.
struct MemberFaction {
    std::string faction;                 // editor ID
    int rank = 0;
    bool member = true;
};

// Hooks for systems on other branches. Unset, the reputation comes from the player's page (renown and infamy per place,
// rescues and charity, crimes) and Skyrim's crime stats.
struct MembershipHooks {
    std::function<int()> trueAlignment;                                    // player-reputation: -1000..1000, the truth
    std::function<int(const std::vector<std::string>& holds)> knownAlignment;  // ...what is believed on that ground
    std::function<void(const std::string& key, const Membership&)> onChange;   // joined, promoted, expelled, leads
};

}  // namespace gb
