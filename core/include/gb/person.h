#pragma once
#include "gb/types.h"

#include <map>

namespace gb {

struct Person {
    PersonId id = kNoPerson;

    // identity
    std::string first, last, epithet;   // epithet: "the Bold", "Ash-Born"
    Race race = Race::Nord;
    bool female = false;
    int birthYear = 170;                // 4E
    std::string homeHold;
    std::string trade;
    std::string faith;                  // a Divine, a Daedric prince, or "none"

    // character
    Temper temper = Temper::Drifter;
    Traits traits;
    std::uint32_t quirks = 0;
    Needs needs;
    float stress = 0;                   // 0..1; past ~0.85 he can snap
    Goal goal;
    std::vector<Memory> memories;
    std::vector<LifeEvent> story;
    std::vector<Bond> bonds;

    // place in the world
    OutfitId outfit = kNoOutfit;
    Tier tier = Tier::None;
    bool alive = true;
    bool crippled = false;
    bool jailed = false;
    bool quit = false;                  // left the life
    std::int64_t deathHour = -1;
    std::uint32_t scars = 0;            // times he survived being shot down by the player

    // toward the player
    bool metPlayer = false;             // knows the player's face and name
    float grudge = 0;                   // the quiet score
    Hate hate = Hate::None;
    bool nemesis = false;
    int encounters = 0;
    float regard = 0;                   // a good opinion of the player, 0..100 (kindness to someone with no grudge)
    // toward the player's followers (empty in old saves): follower id -> grudge
    std::map<FollowerId, FollowerGrudge> followerGrudges;

    // link to the game; 0 = not placed in the world yet
    std::uint32_t gameRef = 0;          // reference FormID (temporary refs change between loads)
    std::uint32_t gameBase = 0;         // actor base FormID used to spawn him again
    std::string lastSeenHold;

    std::string fullName() const;
    std::string displayName() const;    // with epithet if any
    int age(int year) const { return year - birthYear; }
    bool active() const { return alive && !jailed && !quit; }
    bool civilized() const { return race != Race::Dragon && race != Race::Falmer && race != Race::Riekling; }  // taverns, temples, card games, marriage
    bool hasQuirk(Quirk q) const { return (quirks & q) != 0; }
    bool kinOf(PersonId other) const;
    bool friendOf(PersonId other) const;
};

}  // namespace gb
