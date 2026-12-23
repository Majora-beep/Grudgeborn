#pragma once
// The player's followers as the world sees them: what they did, what it earned them, and who they hate.
// Followers are the game's own NPCs (Lydia, Serana...): Grudgeborn never renames their actor. The earned title
// ("Lydia Dragonbane") appears only in Grudgeborn's own text and chronicle.
#include "gb/reputation.h"
#include "gb/types.h"

#include <map>

namespace gb {

struct Follower {
    FollowerId id = kNoFollower;
    std::uint32_t gameRef = 0;          // followers are persistent refs: the ref is stable
    std::uint32_t gameBase = 0;
    std::string name;                   // the game's name for him
    bool female = false;
    std::string title;                  // earned epithet ("Dragonbane"); "" = none yet
    bool withPlayer = false;
    std::string home;                   // where he waits when dismissed (hold, or a town)
    std::int64_t lastSeen = 0;
    std::int64_t leftAt = 0, backAt = 0;  // the last time the player left him, and took him along again (0: still away)

    // deeds
    int kills = 0, namedKills = 0, lawfulKills = 0, outlawKills = 0, dragonKills = 0, nemesisKills = 0;
    int downs = 0;                      // times he was beaten down and got up again
    int mercies = 0, robberies = 0;
    int scars = 0;
    std::int64_t woundedUntil = 0;      // laid up after an ambush at home

    // reputation: renown (the good kind of famous) and infamy, overall and per hold; heat per outfit key
    float renown = 0, infamy = 0;
    std::map<std::string, Standing> places;   // per town / hold (the same model as the player's)
    std::map<std::string, float> outfitHeat;  // outfit key -> 0..100
    int fameLogged = 0;                 // fame steps already in the chronicle

    // his own grudges: who hurt him
    std::map<PersonId, float> hatred;
    PersonId nemesis = kNoPerson;

    std::vector<LifeEvent> deeds;       // short history, like a Person's story
    int daysWithPlayer = 0;             // for the player's page: who travelled with him, and how long
    // kidnappings (world_kidnap.cpp)
    int kidnapped = 0;                  // times taken
    int bond = 0;                       // how close to the player: each rescue brings them closer
    std::int64_t rattledUntil = 0;      // shaken after being held: lower nerve until this hour

    std::string displayName() const { return title.empty() ? name : name + " " + title; }
};

// What stands for a follower where the menu's figures and pictures take a PersonId (Simulation::gameRefOf, portraits):
// his id with the top bit set. PersonIds never get that high.
inline constexpr std::uint32_t kFollowerFigure = 0x80000000u;

// Who is to blame for a deed: the player, a follower, or both (the player joined in).
struct Blame {
    bool player = true;
    FollowerId follower = kNoFollower;
    bool byFollowerOnly() const { return follower != kNoFollower && !player; }
};

}  // namespace gb
