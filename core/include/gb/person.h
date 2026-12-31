#pragma once
#include "gb/defeat.h"
#include "gb/gear.h"
#include "gb/levels.h"
#include "gb/recruit.h"
#include "gb/townsfolk.h"
#include "gb/types.h"
#include "gb/vampire.h"
#include "gb/xray.h"

#include <atomic>
#include <map>

namespace gb {

// A reference FormID that counts its changes, so that World can keep the people by it (World::personOfRef).
class GameRef {
public:
    GameRef() = default;
    GameRef(const GameRef&) = default;  // a copy of a person moves nobody; one put into the world changes how many there are
    GameRef& operator=(const GameRef& o) { return *this = o.ref_; }
    GameRef& operator=(std::uint32_t ref) {
        if (ref != ref_) changes_.fetch_add(1, std::memory_order_relaxed);
        ref_ = ref;
        return *this;
    }
    operator std::uint32_t() const { return ref_; }
    static std::uint64_t changes() { return changes_.load(std::memory_order_relaxed); }

private:
    std::uint32_t ref_ = 0;
    static inline std::atomic<std::uint64_t> changes_{ 1 };
};

struct Person {
    PersonId id = kNoPerson;

    // identity
    std::string first, last, epithet;   // epithet: "the Bold", "Ash-Born"
    // One of the game's own officers (Outfit::loreRanks): real name, locked like the lore leader, dies only in the game.
    bool lore = false;
    std::string loreRole;               // what he is in the game ("Ulfric's housecarl and general")
    Race race = Race::Nord;
    bool female = false;
    int birthYear = 170;                // 4E
    std::string homeHold;
    std::string trade;
    std::string faith;                  // a Divine, a Daedric prince, or "none"
    OutfitId patron = kNoOutfit;        // the Power (kind power) that favours him most, if any (world_powers.cpp)
    float patronFavour = 0;             // -100..100
    std::int64_t lastInvoked = -100000; // last time he called on his patron against the player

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
    PersonId under = kNoPerson;         // the officer he answers to (world_chain.cpp); none for a leader or the outfitless
    PersonId guardOf = kNoPerson;       // he is this man's bodyguard: goes where his master goes
    bool alive = true;
    bool crippled = false;
    bool jailed = false;
    bool quit = false;                  // left the life
    bool captive = false;               // dragged below by the Falmer (World::hiveCaptives)
    std::int64_t deathHour = -1;
    std::uint32_t scars = 0;            // times he survived being shot down by the player
    std::vector<xray::Wound> wounds;    // what the X-ray saw land on him; scarred once he lived through it

    // toward the player
    bool metPlayer = false;             // knows the player's face and name
    // what the player knows of him without meeting him (world_leads.cpp): one bit per Fact
    std::uint32_t intel = 0;
    std::vector<std::string> leads;     // how the player came to know of him, oldest first (at most 6)
    // his kit and habits (world_kit.cpp)
    Style style = Style::Unset;
    Fear fear = Fear::Unset;
    Arm arm = Arm::None;
    Heirloom heirloom;
    Routine routine;
    bool knows(Fact f) const { return (intel >> static_cast<int>(f)) & 1u; }
    float grudge = 0;                   // the quiet score
    Hate hate = Hate::None;
    bool nemesis = false;
    std::int64_t fightAt = -1;          // hour of the last blow in a fight with the player he is still in (-1: none)
    float fightGrudge = 0;              // the grudge this fight gave him
    float beatenFrom = -1;              // beaten, no enemy till then: the grudge he bore before that fight (-1: none). Kept until he has mended
    bool beatenHealed = false;          // ...and the player healed him
    int encounters = 0;
    int defeats = 0;                    // times the player beat him and he lived to remember it
    int mercies = 0;                    // times the player spared him
    Debt debt = Debt::None;             // owes the player his life
    std::int64_t debtUntil = 0;         // Resented debt: honour binds him until this hour
    std::int64_t restUntil = 0;         // licking his wounds: won't come for the player before this hour
    std::uint32_t injuries = 0;         // Injury flags: marks for life from being beaten and spared
    int might = 0;                      // strength steps from his fights with the player (-3 weaker .. +5 stronger)
    Resolve resolve = Resolve::Hunts;   // what he does about the player (abandoned hope: gave up, devoted, schemes)
    std::int64_t schemeAt = 0;          // Schemer: next time he pays someone to come for the player
    std::int64_t turnedOn = 0;          // last time he turned on the player while his patrol helped him (a breach)
    std::int64_t framedAt = 0;          // last time he weighed paying a guard to accuse the player (cowards)
    float shame = 0;                    // face lost to the player (world_shame.cpp)
    bool mad = false;                   // his mind broke: erratic, frenzied in a fight
    std::int64_t threatenedAt = -1;     // the hour he took the player's death threat (world_threats.cpp); -1 = none
    bool threatMet = false;             // he has come for the player over it since: no longer due
    int returns = 0;                    // times he came back from being left for dead (world_comeback.cpp)
    std::string returnedAs;             // how he came back the last time: "scarred", "briarheart", "bargain", "turned"
    bool presumedDead = false;          // the player "killed" him; he crawled away and will turn up again (restUntil)
    bool headless = false;              // his head was cut off: nothing raises him (world_comeback.cpp)
    float regard = 0;                   // a good opinion of the player, 0..100 (kindness to someone with no grudge)
    // toward the player's followers (empty in old saves): follower id -> grudge
    std::map<FollowerId, FollowerGrudge> followerGrudges;

    // link to the game; 0 = not placed in the world yet
    GameRef gameRef;                    // reference FormID, 0 = none (temporary refs change between loads)
    std::uint32_t gameBase = 0;         // actor base FormID used to spawn him again
    std::string lastSeenHold;
    // his own horse (world_travel.cpp): editor ID of a vanilla saddled horse, "" = on foot. horseRank: the rank (Tier
    // as int) it was decided at, -1 = not yet; decided again only when he rises (a horse is never taken away).
    std::string horse;
    int horseRank = -1;

    // what a masked stranger did to him (the player, World::maskedWrong): his until he learns who it was
    float maskGrudge = 0;
    std::int64_t maskedAt = -1;
    bool maskTold = false;              // the player has heard that he is looking for him

    // the player's defeats (world_defeat.cpp)
    int beatPlayer = 0;                 // times he left the player beaten
    std::vector<HeldItem> held;         // what he took from the player; the player can take it back

    // gear progression (world_gear.cpp): his own steps above or below his outfit's standard, spoils of rivals
    PersonGear gear;
    PersonSkills skills;                // the player's eighteen skills and a level (world_levels.cpp; saved in "levels")
    Blood blood;                        // thirst, feedings, Sanguinare Vampiris (world_vampires.cpp; saved in "vampires")
    // recruitment (world_recruit.cpp): the blood he carries, his poverty, where he came from
    Calling calling;
    Townlife townlife;                  // townsfolk (world_townsfolk.cpp): the town he lives in or is passing through

    std::string fullName() const;
    std::string displayName() const;    // with epithet if any
    int age(int year) const { return year - birthYear; }
    bool active() const { return alive && !jailed && !quit && !captive; }
    bool civilized() const { return race != Race::Dragon && race != Race::Falmer && race != Race::Riekling; }  // taverns, temples, card games, marriage
    bool hasQuirk(Quirk q) const { return (quirks & q) != 0; }
    bool kinOf(PersonId other) const;
    bool friendOf(PersonId other) const;
};

}  // namespace gb
