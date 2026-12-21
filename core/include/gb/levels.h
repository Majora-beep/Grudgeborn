#pragma once
// NPC skills and levels (docs/DESIGN.md "Levels"). Everyone the world knows carries the player's eighteen skills. What
// he does in the world (fights, duels, battles, jobs he carries out for others, hunts and raids, a fight with the
// player, drill with his outfit) is practice for the skills of what he carries: his weapon, a shield, the armour he
// wears, his spells, the tools of a thief's job. A skill rises when its practice is full, every rise is experience
// toward his level the way the player's are, and each level adds to his health, magicka or stamina by how he fights.
// The game adds what he has gained since the world began on top of the actor it makes for him.
// Plain data, no Skyrim types.
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "gb/types.h"

namespace gb {

// The player's skills, in the game's own order (ActorValue 6..23: the plugin maps index i to ActorValue 6 + i).
// Saved by index: never reorder.
enum class Skill : std::uint8_t {
    OneHanded, TwoHanded, Archery, Block, Smithing, HeavyArmor, LightArmor, Pickpocket, Lockpicking, Sneak, Alchemy,
    Speech, Alteration, Conjuration, Destruction, Illusion, Restoration, Enchanting, Count
};
inline constexpr std::size_t kSkillCount = static_cast<std::size_t>(Skill::Count);
const char* skillName(Skill s);  // "One-Handed"

// What he wears on his body, as far as anyone knows (the game reports it when it dresses him).
enum class ArmorWeight : std::uint8_t { Unknown, Clothes, Light, Heavy };

struct PersonSkills {
    int level = 0;                                   // 0 = not seeded yet (World::levelSeed)
    int startLevel = 0;                              // his level when the world began (or when he came into it)
    float levelXp = 0;                               // experience toward the next level (each skill rise adds its new value)
    std::array<std::uint8_t, kSkillCount> skill{};   // 15..100
    std::array<std::uint8_t, kSkillCount> start{};   // the same when the world began: the game adds skill - start
    std::array<float, kSkillCount> practice{};       // toward each skill's next rise
    int health = 0, magicka = 0, stamina = 0;        // what his level-ups added
    std::int64_t lastUp = 0;                         // hour of his last level-up
    int shown = 0;                                   // the level the chronicle last spoke of
    // What the game saw on him the last time it dressed him (unknown = from his kit and his outfit's gear).
    ArmorWeight armor = ArmorWeight::Unknown;
    std::int8_t shield = -1;                         // -1 unknown, 0 no, 1 a shield on his arm
    std::int8_t weapon = -1;                         // the skill of the weapon in his hand (-1 unknown)
    std::uint32_t schools = 0;                       // bit per Skill: the schools of the spells he carries
    bool based = false;                              // start level and skills are his actor's own (World::actorStatsSeen)
    bool seeded() const { return level > 0; }
    int gained() const { return level - startLevel; }
};

// What the game saw on a man it dressed (Simulation::equipmentSeen).
struct EquipSeen {
    ArmorWeight armor = ArmorWeight::Unknown;
    int shield = -1;                                 // -1 unknown, 0 no, 1 yes
    int weapon = -1;                                 // Skill of the weapon in his right hand, -1 none or unknown
    std::vector<int> schools;                        // Skill of each school of the spells he carries (Destruction...)
};

// His actor's own level and skills, as the game made it, before anything of ours was added (Simulation::actorStatsSeen).
// skills all 0: the game had not worked them out yet; only the level counts.
struct ActorStats {
    int level = 0;
    std::array<int, kSkillCount> skills{};
    // The body the game made for him: a leveled list rolls its own race and sex, which then are his (the sheet, his
    // blood, his kin's words follow the body). bodyKnown false: a beast form or an unknown race, left alone.
    bool bodyKnown = false;
    Race race = Race::Nord;
    bool female = false;
};

// What the game adds to the actor it makes for him (SpawnRequest::growth): his gains since the world began.
struct Growth {
    int level = 0;                                   // his level now (for the log)
    std::array<int, kSkillCount> skills{};           // skill - start, per skill (never below 0)
    int health = 0, magicka = 0, stamina = 0;
    bool any() const;
};

// For the menu: his level and the skills he is known for.
struct LevelView {
    int level = 0, gained = 0;                       // gained: levels since the world began (since the player came)
    float progress = 0;                              // 0..1 toward the next level
    std::vector<std::pair<std::string, int>> skills; // his best skills, best first ("One-Handed", 54)
    std::string trains;                              // "One-Handed, Block, Heavy Armor": what his kit trains
};

}  // namespace gb
