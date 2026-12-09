#pragma once
// The X-ray: where a blow or a shot landed on a body, what it went through, and
// what that means: a named wound, a verdict (a hunter's, for animals), a line in
// a survivor's story, and an entry in the save's X-ray log with the skeleton's
// pose at the moment of the hit, so a menu can later draw a turnable skeleton
// with the shot path.
//
// Pure geometry and words: nothing here knows Skyrim. The plugin hands in bone
// names and world positions read off the actor's 3D, and the hit point and
// direction it measured; sim_test hands in made-up skeletons.
//
// Units are the game's (1 unit ~ 1.4 cm), z is up. Proportions of the organ
// model are tuned by hand against Skyrim's skeletons (see docs/DESIGN.md).
#include "gb/types.h"

#include <cmath>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

namespace gb::xray {

struct Vec3 {
    float x = 0, y = 0, z = 0;
    Vec3 operator+(Vec3 o) const { return { x + o.x, y + o.y, z + o.z }; }
    Vec3 operator-(Vec3 o) const { return { x - o.x, y - o.y, z - o.z }; }
    Vec3 operator*(float s) const { return { x * s, y * s, z * s }; }
    float dot(Vec3 o) const { return x * o.x + y * o.y + z * o.z; }
    float length() const { return std::sqrt(dot(*this)); }
    Vec3 unit() const {
        const float l = length();
        return l > 1e-6f ? *this * (1.0f / l) : Vec3{};
    }
};

// ---- bodies --------------------------------------------------------------------

enum class BodyPlan : std::uint8_t { Humanoid, Quadruped, Other };

// What a skeleton node is, read off its name ("NPC L UpperArm [LUar]", "Canine_LFrontLeg1", "HorseHead").
enum class BoneTag : std::uint8_t { Ignore, Head, Neck, Spine, Pelvis, Clavicle, UpperArm, Forearm, Hand, Thigh, Calf, Foot, Tail };
enum class Side : std::uint8_t { None, Left, Right };
struct BoneClass {
    BoneTag tag = BoneTag::Ignore;
    Side side = Side::None;
    bool front = false, hind = false;   // quadruped legs, when the name says so
};
BoneClass classifyBone(std::string_view name);

struct Bone {
    std::string name;
    int parent = -1;   // index of the nearest body bone above it, -1 for the top
    Vec3 pos;          // world position at the moment of the hit
};

struct Skeleton {
    std::vector<Bone> bones;
    Vec3 root;                      // the actor's position (feet)
    Vec3 forward{ 0, 1, 0 };        // the way the actor faces (horizontal)
    float scale = 1.0f;             // the actor's scale, for skeletons too sparse to measure
};

enum class Region : std::uint8_t { Head, Neck, Chest, Abdomen, Pelvis, LeftArm, RightArm, LeftLeg, RightLeg, Tail, Count };
// Organs the model knows, most vital first after None.
enum class Organ : std::uint8_t { None, Brain, Heart, Spine, Throat, LeftLung, RightLung, Liver, Stomach, Bowels, Count };

// ---- the hit ---------------------------------------------------------------------

enum class WeaponClass : std::uint8_t {
    Arrow, Bolt, Sword, Dagger, Axe, Mace, Greatsword, Battleaxe, Warhammer, Fist, Bash, Claws, Fire, Frost, Shock, Spell, Other, Count
};
enum class AttackKind : std::uint8_t { Melee, Ranged, Magic };
AttackKind attackKind(WeaponClass w);
bool piercing(WeaponClass w);   // arrows and bolts

enum HitFlag : std::uint8_t { HPower = 1 << 0, HSneak = 1 << 1, HCritical = 1 << 2, HBlocked = 1 << 3, HBash = 1 << 4 };

struct Shot {
    WeaponClass weapon = WeaponClass::Other;
    std::uint8_t flags = 0;
    float damage = 0;
    Vec3 point;         // world position of the impact
    Vec3 dir;           // travel direction of the arrow / blow (need not be unit length)
    int boneHit = -1;   // the bone the engine says was struck (an arrow's Havok body), -1 = unknown
};

struct Trace {
    BodyPlan plan = BodyPlan::Humanoid;
    Region region = Region::Chest;
    Side side = Side::None;
    int bone = -1;                     // nearest body bone (index into the skeleton)
    BoneTag part = BoneTag::Spine;     // which part of the region (thigh vs knee vs shin...)
    bool joint = false;                // at the knee / elbow
    std::string where;                 // "left knee", "chest", "left hind leg"
    std::vector<Organ> organs;         // what the path went through, in order
    std::vector<std::string> broken;   // bones broken or pierced: "skull", "ribs", "left thighbone"
    Vec3 entry, exit, dir;             // world space; exit only when `through`
    bool through = false;
    float depth = 0;                   // how deep the blow could reach (units)
};

// Where the shot went in, what it passed through and whether it came out.
Trace trace(const Skeleton& skel, const Shot& shot);
// Body plan read from the bones (a horizontal spine is a quadruped).
BodyPlan detectPlan(const Skeleton& skel);
// The point on the body surface closest to p (melee without an engine hit point: the attacker's blade).
Vec3 closestOnBody(const Skeleton& skel, Vec3 p);
Organ mostVital(const std::vector<Organ>& organs);

// ---- what it means ---------------------------------------------------------------

enum class Severity : std::uint8_t { Graze, Light, Serious, Grievous, Mortal, Fatal };
// A hunter's verdict on a shot at an animal.
enum class HuntVerdict : std::uint8_t { None, Clean, Good, Fair, Poor, Lucky, Wounded };

struct Outcome {
    bool animal = false;
    bool killed = false;
    bool dropped = false;   // the X-ray came true: a vital shot dropped it
    float healthMax = 100;
};

struct Description {
    std::string wound;     // "arrow through the left lung", "skull cracked by a warhammer"
    std::string verdict;   // "clean kill through the heart"; animals: "Gut shot - ..."
    std::string story;     // survivor's line, with {by} and {his}: "took an arrow in the left knee from {by}"
    Severity severity = Severity::Light;
    HuntVerdict hunt = HuntVerdict::None;
    Organ vital = Organ::None;
};
Description describe(const Trace& t, const Shot& shot, const Outcome& out);

// The X-ray comes true: an arrow or bolt in the brain, heart or spine drops an animal where it stands.
bool vitalShot(const Trace& t, const Shot& shot);
// The people version (off by default in the plugin): a sneak arrow or bolt through the skull.
bool sneakHeadshot(const Trace& t, const Shot& shot);

// ---- the log -----------------------------------------------------------------------

// A bone of the stored pose, in the actor's own frame at the moment of the hit:
// x = right, y = forward, z = up from the feet, whole units.
struct PoseBone {
    std::string name;
    std::int16_t parent = -1;
    std::int16_t x = 0, y = 0, z = 0;
};

// One wound kept on a person (Person::wounds).
struct Wound {
    std::int64_t hour = 0;
    Region region = Region::Chest;
    Organ organ = Organ::None;
    Severity severity = Severity::Light;
    std::string text;       // the wound
    std::string story;      // the story line template ({by}, {his})
    std::string by;         // "the Dragonborn", a follower
    bool scarred = false;   // he lived: it is a scar now and a line in his story
};

struct Entry {
    std::uint32_t id = 0;
    std::int64_t hour = 0;
    // who
    bool animal = false;
    PersonId person = kNoPerson;      // set by the sim for its own people
    std::uint32_t gameRef = 0;
    std::string target;               // the name shown ("Gunnar Ash-Born", "Elk")
    std::string kind;                 // race or species
    std::string attacker = "the Dragonborn";
    bool byPlayer = true;
    std::string hold;
    // the hit
    std::string weaponName;           // "Hunting Bow, Iron Arrow"
    WeaponClass weapon = WeaponClass::Other;
    std::uint8_t flags = 0;
    float damage = 0, healthBefore = 0, healthAfter = 0, healthMax = 0;
    bool killed = false, dropped = false;
    std::string source;               // how the point was found: impact, hitdata, weapon, guess
    // what the X-ray saw (positions in the actor's frame, like the pose)
    BodyPlan plan = BodyPlan::Humanoid;
    Region region = Region::Chest;
    std::string where;
    std::vector<Organ> organs;
    std::vector<std::string> broken;
    Vec3 entry, exit, dir;
    bool through = false;
    int bone = -1;                    // index into pose
    Description desc;
    std::vector<PoseBone> pose;
};

// Builds a log entry from a measured hit: localizes positions to the actor's frame and stores the pose.
Entry makeEntry(const Skeleton& skel, const Shot& shot, const Trace& t, const Description& d);

struct Log {
    std::deque<Entry> entries;   // oldest first
    std::uint32_t nextId = 1;
    std::size_t cap = 200;
    const Entry& add(Entry e);   // numbers it and trims the oldest past the cap
};

// Readable text: one entry (several lines), or the whole log (newest last).
std::string format(const Entry& e);
std::string format(const Log& log, std::size_t lastN = 0);

std::string_view toString(Region);
std::string_view toString(Organ);
std::string_view toString(WeaponClass);
std::string_view toString(Severity);
std::string_view toString(HuntVerdict);

}  // namespace gb::xray
