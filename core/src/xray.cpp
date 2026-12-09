// The X-ray: bones -> a body model (capsules round the bones, organs as spheres),
// a shot -> the path it took through that body, and the words for it.
#include "gb/xray.h"

#include "gb/calendar.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <initializer_list>

namespace gb::xray {
namespace {

constexpr Vec3 kUp{ 0, 0, 1 };

Vec3 lerp(Vec3 a, Vec3 b, float t) { return a + (b - a) * t; }

// Distance from p to segment ab, and where along it (0..1).
float segDist(Vec3 p, Vec3 a, Vec3 b, float* along = nullptr) {
    const Vec3 ab = b - a;
    const float len2 = ab.dot(ab);
    float t = len2 > 1e-6f ? std::clamp((p - a).dot(ab) / len2, 0.0f, 1.0f) : 0.0f;
    if (along) *along = t;
    return (p - (a + ab * t)).length();
}

// ---- bone names -----------------------------------------------------------------

// "NPC L UpperArm [LUar]" -> npc l upper arm l uar; "Canine_LFrontLeg1" -> canine l front leg1.
std::vector<std::string> tokens(std::string_view name) {
    std::vector<std::string> out;
    std::string cur;
    auto flush = [&] {
        if (!cur.empty()) out.push_back(std::exchange(cur, {}));
    };
    for (std::size_t i = 0; i < name.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(name[i]);
        if (!std::isalnum(c)) {
            flush();
            continue;
        }
        if (std::isupper(c) && !cur.empty()) {
            const unsigned char prev = static_cast<unsigned char>(name[i - 1]);
            const bool nextLower = i + 1 < name.size() && std::islower(static_cast<unsigned char>(name[i + 1]));
            if (std::islower(prev) || std::isdigit(prev) || (std::isupper(prev) && nextLower)) flush();
        }
        cur.push_back(static_cast<char>(std::tolower(c)));
    }
    flush();
    return out;
}

// A token is a keyword, or a keyword followed by digits ("spine1", "neck2", "leg3", "spn0").
bool is(const std::string& tok, std::string_view kw) {
    if (tok.size() < kw.size() || tok.compare(0, kw.size(), kw) != 0) return false;
    return std::all_of(tok.begin() + static_cast<std::ptrdiff_t>(kw.size()), tok.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; });
}
bool any(const std::vector<std::string>& toks, std::initializer_list<std::string_view> kws) {
    for (const auto& t : toks)
        for (auto k : kws)
            if (is(t, k)) return true;
    return false;
}
int legNumber(const std::vector<std::string>& toks) {
    for (const auto& t : toks)
        if (t.size() > 3 && t.compare(0, 3, "leg") == 0 && is(t, "leg")) return std::atoi(t.c_str() + 3);
    return 0;
}

}  // namespace

BoneClass classifyBone(std::string_view name) {
    const auto t = tokens(name);
    BoneClass c;
    if (any(t, { "l", "left" })) c.side = Side::Left;
    else if (any(t, { "r", "right" })) c.side = Side::Right;
    c.front = any(t, { "front", "fore" });
    c.hind = any(t, { "back", "hind", "rear" });
    // Not body: gear, helpers, physics bones, fingers and toes, small head bones.
    if (any(t, { "weapon", "shield", "quiver", "bow", "sword", "dagger", "axe", "mace", "skirt", "cloak", "cape", "magic", "magicnode", "anim",
                 "animobject", "camera", "camera3rd", "cam3", "root", "com", "pauldron", "twist", "finger", "thumb", "toe", "toes", "scb", "breast",
                 "butt", "belly", "clothes", "hair", "fat", "armor", "jaw", "eye", "eyes", "ear", "ears", "tongue", "lip", "brow", "nose", "mouth",
                 "teeth", "tooth", "horn", "horns", "lid", "cheek", "beard", "mane", "wing", "wings", "saddle", "rein", "reins", "track" }))
        return c;
    if (any(t, { "head", "skull", "cranium" })) c.tag = BoneTag::Head;
    else if (any(t, { "neck", "throat" })) c.tag = BoneTag::Neck;
    else if (any(t, { "spine", "chest", "ribcage", "ribs", "torso", "spn" })) c.tag = BoneTag::Spine;
    else if (any(t, { "pelvis", "pelv", "hip", "hips", "pelvic" })) c.tag = BoneTag::Pelvis;
    else if (any(t, { "tail" })) c.tag = BoneTag::Tail;
    else if (any(t, { "clavicle", "clv", "shoulder", "scapula" })) c.tag = BoneTag::Clavicle;
    else if (any(t, { "forearm", "lar" })) c.tag = BoneTag::Forearm;
    else if (any(t, { "upperarm", "uar", "humerus" }) || (any(t, { "upper" }) && any(t, { "arm" }))) c.tag = BoneTag::UpperArm;
    else if (any(t, { "hand", "hnd", "wrist", "palm" }) || (any(t, { "paw" }) && !c.hind)) c.tag = BoneTag::Hand;
    else if (any(t, { "thigh", "thg", "femur" }) || (any(t, { "upper" }) && any(t, { "leg" }))) c.tag = BoneTag::Thigh;
    else if (any(t, { "calf", "clf", "knee", "shin", "lowerleg" }) || (any(t, { "lower" }) && any(t, { "leg" }))) c.tag = BoneTag::Calf;
    else if (any(t, { "foot", "feet", "hoof", "ankle", "paw" })) c.tag = BoneTag::Foot;
    else if (any(t, { "arm" })) c.tag = BoneTag::UpperArm;
    else if (any(t, { "leg" })) {
        const int n = legNumber(t);
        c.tag = n >= 3 ? BoneTag::Foot : n == 2 ? BoneTag::Calf : BoneTag::Thigh;
    }
    return c;
}

AttackKind attackKind(WeaponClass w) {
    switch (w) {
    case WeaponClass::Arrow:
    case WeaponClass::Bolt: return AttackKind::Ranged;
    case WeaponClass::Fire:
    case WeaponClass::Frost:
    case WeaponClass::Shock:
    case WeaponClass::Spell: return AttackKind::Magic;
    default: return AttackKind::Melee;
    }
}
bool piercing(WeaponClass w) { return w == WeaponClass::Arrow || w == WeaponClass::Bolt; }

namespace {

bool blade(WeaponClass w) { return w == WeaponClass::Sword || w == WeaponClass::Dagger || w == WeaponClass::Greatsword || w == WeaponClass::Claws; }
bool chop(WeaponClass w) { return w == WeaponClass::Axe || w == WeaponClass::Battleaxe; }
bool blunt(WeaponClass w) { return w == WeaponClass::Mace || w == WeaponClass::Warhammer || w == WeaponClass::Fist || w == WeaponClass::Bash; }

bool limbTag(BoneTag t) { return t >= BoneTag::Clavicle && t <= BoneTag::Foot; }
bool armTag(BoneTag t) { return t >= BoneTag::Clavicle && t <= BoneTag::Hand; }

// ---- the body model -----------------------------------------------------------------

struct Seg {
    Vec3 a, b;
    float r = 1;
    int bone = -1;
    BoneTag tag = BoneTag::Ignore;
};
struct Ball {
    Organ organ;
    Vec3 c;
    float r;
};

struct Model {
    BodyPlan plan = BodyPlan::Other;
    Vec3 fwd{ 0, 1, 0 }, right{ 1, 0, 0 };
    float size = 128;                   // humanoid: height; quadruped: neck to pelvis
    std::vector<BoneClass> cls;
    std::vector<Seg> segs;
    std::vector<Ball> organs;
    std::vector<Seg> spine;             // the spinal column, as capsules
    bool hasAxis = false;
    Vec3 axisLow, axisHigh;             // pelvis .. neck base, for chest / belly / haunch
};

int findUp(const Skeleton& s, const std::vector<BoneClass>& cls, int from, BoneTag tag) {
    for (int i = from; i >= 0; i = s.bones[static_cast<std::size_t>(i)].parent)
        if (cls[static_cast<std::size_t>(i)].tag == tag) return i;
    return -1;
}

Model build(const Skeleton& s) {
    Model m;
    const std::size_t n = s.bones.size();
    m.cls.resize(n);
    for (std::size_t i = 0; i < n; ++i) m.cls[i] = classifyBone(s.bones[i].name);
    Vec3 f{ s.forward.x, s.forward.y, 0 };
    m.fwd = f.length() > 1e-4f ? f.unit() : Vec3{ 0, 1, 0 };
    m.right = { m.fwd.y, -m.fwd.x, 0 };

    auto pos = [&](int i) { return s.bones[static_cast<std::size_t>(i)].pos; };
    auto parentOf = [&](int i) { return s.bones[static_cast<std::size_t>(i)].parent; };

    // Walk up from the head: neck bones, the spine chain, the pelvis.
    int head = -1;
    for (std::size_t i = 0; i < n && head < 0; ++i)
        if (m.cls[i].tag == BoneTag::Head) head = static_cast<int>(i);
    int neckTop = -1, neckBase = -1, pelvis = -1;
    std::vector<int> chain;      // spine bones, top first
    std::vector<int> neckChain;  // neck bones, top first
    for (int i = head >= 0 ? parentOf(head) : -1; i >= 0; i = parentOf(i)) {
        const BoneTag t = m.cls[static_cast<std::size_t>(i)].tag;
        if (t == BoneTag::Neck) {
            if (neckTop < 0) neckTop = i;
            neckBase = i;
            neckChain.push_back(i);
        } else if (t == BoneTag::Spine) {
            chain.push_back(i);
        } else if (t == BoneTag::Pelvis) {
            pelvis = i;
            break;
        }
    }
    if (pelvis < 0)
        for (std::size_t i = 0; i < n && pelvis < 0; ++i)
            if (m.cls[i].tag == BoneTag::Pelvis) pelvis = static_cast<int>(i);
    const int spineTop = chain.empty() ? -1 : chain.front();
    const int spineLow = chain.empty() ? -1 : chain.back();
    const int low = pelvis >= 0 ? pelvis : spineLow;
    const int high = neckBase >= 0 ? neckBase : spineTop >= 0 ? spineTop : head;

    // Body plan and size.
    if (low >= 0 && high >= 0 && low != high) {
        const Vec3 v = pos(high) - pos(low);
        m.plan = std::abs(v.z) >= std::hypot(v.x, v.y) ? BodyPlan::Humanoid : BodyPlan::Quadruped;
        m.hasAxis = true;
        m.axisLow = pos(low);
        m.axisHigh = pos(high);
    }
    if (m.plan == BodyPlan::Humanoid) {
        float footZ = s.root.z;
        for (std::size_t i = 0; i < n; ++i)
            if (m.cls[i].tag == BoneTag::Foot) footZ = std::min(footZ, s.bones[i].pos.z);
        const float top = head >= 0 ? pos(head).z : pos(high).z + 0.12f * 128 * s.scale;
        m.size = (top - footZ) / 0.9f;
        if (m.size < 30 || m.size > 2000) m.size = 128 * s.scale;
    } else if (m.plan == BodyPlan::Quadruped) {
        m.size = (pos(high) - pos(low)).length();
        if (m.size < 10) m.size = 60 * s.scale;
    } else {
        float lo = 1e9f, hi = -1e9f;
        for (const auto& b : s.bones) lo = std::min(lo, b.pos.z), hi = std::max(hi, b.pos.z);
        m.size = n > 1 && hi > lo ? std::max(40.0f, (hi - lo) / 0.9f) : 100 * s.scale;
    }
    const float h = m.size;
    const bool quad = m.plan == BodyPlan::Quadruped;
    const Vec3 headDir = head >= 0 && high >= 0 ? (pos(head) - pos(neckTop >= 0 ? neckTop : high)).unit() : m.fwd;

    // Capsules round the bones.
    std::vector<std::vector<int>> kids(n);
    for (std::size_t i = 0; i < n; ++i)
        if (s.bones[i].parent >= 0 && static_cast<std::size_t>(s.bones[i].parent) < n && m.cls[i].tag != BoneTag::Ignore)
            kids[static_cast<std::size_t>(s.bones[i].parent)].push_back(static_cast<int>(i));
    auto radius = [&](BoneTag t) -> float {
        if (quad) {
            switch (t) {
            case BoneTag::Head: return 0.16f * h;
            case BoneTag::Neck: return 0.13f * h;
            case BoneTag::Spine: return 0.24f * h;
            case BoneTag::Pelvis: return 0.22f * h;
            case BoneTag::Clavicle:
            case BoneTag::UpperArm:
            case BoneTag::Thigh: return 0.07f * h;
            case BoneTag::Forearm:
            case BoneTag::Calf: return 0.05f * h;
            case BoneTag::Hand:
            case BoneTag::Foot:
            case BoneTag::Tail: return 0.04f * h;
            default: return 0.05f * h;
            }
        }
        switch (t) {
        case BoneTag::Head: return 0.065f * h;
        case BoneTag::Neck: return 0.045f * h;
        case BoneTag::Spine: return 0.11f * h;
        case BoneTag::Pelvis: return 0.10f * h;
        case BoneTag::Clavicle: return 0.04f * h;
        case BoneTag::UpperArm: return 0.035f * h;
        case BoneTag::Forearm: return 0.03f * h;
        case BoneTag::Hand: return 0.025f * h;
        case BoneTag::Thigh: return 0.055f * h;
        case BoneTag::Calf: return 0.04f * h;
        case BoneTag::Foot: return 0.03f * h;
        case BoneTag::Tail: return 0.03f * h;
        default: return 0.03f * h;
        }
    };
    auto shift = [&](BoneTag t) -> Vec3 {
        if (quad) {
            if (t == BoneTag::Spine) return kUp * (-0.18f * h);
            if (t == BoneTag::Pelvis) return kUp * (-0.15f * h);
            if (t == BoneTag::Neck) return kUp * (-0.03f * h);
            return {};
        }
        if (t == BoneTag::Spine || t == BoneTag::Pelvis) return m.fwd * (0.02f * h);
        return {};
    };
    // The child that continues this bone's chain: the spine goes on to the neck, not the collarbones.
    auto next = [&](int i) -> int {
        const BoneClass& c = m.cls[static_cast<std::size_t>(i)];
        int best = -1, bestRank = 99;
        for (int k : kids[static_cast<std::size_t>(i)]) {
            const BoneClass& kc = m.cls[static_cast<std::size_t>(k)];
            int rank = 50;
            switch (c.tag) {
            case BoneTag::Pelvis: rank = kc.tag == BoneTag::Spine ? 0 : kc.tag == BoneTag::Neck ? 1 : 50; break;
            case BoneTag::Spine: rank = kc.tag == BoneTag::Spine ? 0 : kc.tag == BoneTag::Neck ? 1 : kc.tag == BoneTag::Head ? 2 : 50; break;
            case BoneTag::Neck: rank = kc.tag == BoneTag::Neck ? 0 : kc.tag == BoneTag::Head ? 1 : 50; break;
            case BoneTag::Tail: rank = kc.tag == BoneTag::Tail ? 0 : 50; break;
            default:
                if (limbTag(c.tag)) rank = (limbTag(kc.tag) && kc.tag > c.tag && kc.side == c.side) ? static_cast<int>(kc.tag) - static_cast<int>(c.tag) : 50;
            }
            if (rank < bestRank) best = k, bestRank = rank;
        }
        return bestRank < 50 ? best : -1;
    };
    for (std::size_t i = 0; i < n; ++i) {
        const BoneTag t = m.cls[i].tag;
        if (t == BoneTag::Ignore) continue;
        const Vec3 a = s.bones[i].pos;
        Vec3 b = a;
        if (t == BoneTag::Head) {
            b = quad ? a + headDir * (0.22f * h) : a + kUp * (0.08f * h) + m.fwd * (0.01f * h);
        } else if (int k = next(static_cast<int>(i)); k >= 0) {
            b = pos(k);
        } else if (s.bones[i].parent >= 0) {  // a leaf: hands, feet, tail tip
            const Vec3 along = (a - pos(s.bones[i].parent)).unit();
            if (t == BoneTag::Foot) b = quad ? a - kUp * (0.05f * h) : a + m.fwd * (0.07f * h) - kUp * (0.02f * h);
            else b = a + along * ((quad ? 0.08f : 0.06f) * h);
        }
        const Vec3 sh = shift(t);
        m.segs.push_back({ a + sh, b + sh, radius(t), static_cast<int>(i), t });
    }

    // Organs and the spinal column.
    if (m.plan == BodyPlan::Humanoid && head >= 0 && spineTop >= 0 && low >= 0) {
        const Vec3 S2 = pos(spineTop), S0 = pos(spineLow), S1 = chain.size() >= 3 ? pos(chain[1]) : lerp(S0, S2, 0.5f);
        const Vec3 P = pos(low), N = pos(high), H = pos(head);
        const Vec3 L = m.right * -1.0f;
        m.organs = {
            { Organ::Brain, H + kUp * (0.04f * h) + m.fwd * (0.012f * h), 0.045f * h },
            { Organ::Throat, lerp(N, H, 0.35f) + m.fwd * (0.03f * h), 0.02f * h },
            { Organ::Heart, lerp(S1, S2, 0.55f) + m.fwd * (0.045f * h) + L * (0.015f * h), 0.033f * h },
            { Organ::LeftLung, lerp(S1, S2, 0.75f) + L * (0.055f * h) + m.fwd * (0.025f * h), 0.05f * h },
            { Organ::RightLung, lerp(S1, S2, 0.75f) + m.right * (0.055f * h) + m.fwd * (0.025f * h), 0.05f * h },
            { Organ::Liver, lerp(S0, S1, 0.65f) + m.right * (0.045f * h) + m.fwd * (0.035f * h), 0.042f * h },
            { Organ::Stomach, lerp(S0, S1, 0.65f) + L * (0.04f * h) + m.fwd * (0.04f * h), 0.035f * h },
            { Organ::Bowels, lerp(P, S0, 0.5f) + m.fwd * (0.045f * h), 0.06f * h },
        };
        std::vector<Vec3> col{ P - m.fwd * (0.055f * h) };
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) col.push_back(pos(*it) - m.fwd * (0.055f * h));
        for (auto it = neckChain.rbegin(); it != neckChain.rend(); ++it) col.push_back(pos(*it) - m.fwd * (0.015f * h));
        col.push_back(H - m.fwd * (0.015f * h));
        for (std::size_t i = 1; i < col.size(); ++i) m.spine.push_back({ col[i - 1], col[i], 0.02f * h, -1, BoneTag::Spine });
    } else if (quad && low >= 0 && high >= 0) {
        const Vec3 N = pos(high), P = pos(low);
        auto along = [&](float t) { return lerp(N, P, t); };
        const Vec3 L = m.right * -1.0f;
        if (head >= 0) {
            const Vec3 H = pos(head);
            m.organs.push_back({ Organ::Brain, H + headDir * (0.07f * h) + kUp * (0.03f * h), 0.06f * h });
            m.organs.push_back({ Organ::Throat, lerp(N, H, 0.5f) - kUp * (0.05f * h), 0.05f * h });
        }
        m.organs.push_back({ Organ::Heart, along(0.2f) - kUp * (0.30f * h), 0.08f * h });
        m.organs.push_back({ Organ::LeftLung, along(0.3f) - kUp * (0.14f * h) + L * (0.10f * h), 0.12f * h });
        m.organs.push_back({ Organ::RightLung, along(0.3f) - kUp * (0.14f * h) + m.right * (0.10f * h), 0.12f * h });
        m.organs.push_back({ Organ::Liver, along(0.45f) - kUp * (0.22f * h) + m.right * (0.08f * h), 0.10f * h });
        m.organs.push_back({ Organ::Stomach, along(0.55f) - kUp * (0.25f * h) + L * (0.08f * h), 0.12f * h });
        m.organs.push_back({ Organ::Bowels, along(0.72f) - kUp * (0.25f * h), 0.13f * h });
        std::vector<Vec3> col{ P + kUp * (0.02f * h) };
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) col.push_back(pos(*it) + kUp * (0.02f * h));
        for (auto it = neckChain.rbegin(); it != neckChain.rend(); ++it) col.push_back(pos(*it));
        if (head >= 0) col.push_back(pos(head));
        for (std::size_t i = 1; i < col.size(); ++i) m.spine.push_back({ col[i - 1], col[i], 0.035f * h, -1, BoneTag::Spine });
    } else if (head >= 0) {
        m.organs.push_back({ Organ::Brain, pos(head) + kUp * (0.04f * h), 0.045f * h });
    }
    return m;
}

bool inside(const Model& m, Vec3 p) {
    for (const auto& s : m.segs)
        if (segDist(p, s.a, s.b) < s.r) return true;
    return false;
}

const Seg* nearest(const Model& m, Vec3 p, float* along = nullptr) {
    const Seg* best = nullptr;
    float bestD = 1e9f, bestT = 0;
    for (const auto& s : m.segs) {
        float t = 0;
        const float d = segDist(p, s.a, s.b, &t) - s.r;
        if (d < bestD) best = &s, bestD = d, bestT = t;
    }
    if (along) *along = bestT;
    return best;
}

float reach(const Shot& shot) {
    const float d = shot.damage;
    float r = 0;
    switch (shot.weapon) {
    case WeaponClass::Arrow: r = std::min(36.0f, 12 + 0.25f * d); break;
    case WeaponClass::Bolt: r = std::min(45.0f, 18 + 0.3f * d); break;
    case WeaponClass::Dagger: r = 9; break;
    case WeaponClass::Sword: r = 11; break;
    case WeaponClass::Greatsword: r = 14; break;
    case WeaponClass::Axe: r = 8; break;
    case WeaponClass::Battleaxe: r = 12; break;
    case WeaponClass::Mace: r = 4; break;
    case WeaponClass::Warhammer: r = 6; break;
    case WeaponClass::Claws: r = 5; break;
    case WeaponClass::Fist:
    case WeaponClass::Bash: r = 1; break;
    default: r = 0;  // magic hurts the surface
    }
    if (shot.flags & HPower) r *= 1.35f;
    if (shot.flags & HCritical) r *= 1.2f;
    if ((shot.flags & HSneak) && attackKind(shot.weapon) == AttackKind::Melee) r *= 1.2f;
    if (shot.flags & HBlocked) r *= 0.3f;
    return r;
}

const char* side(Side s) { return s == Side::Left ? "left " : s == Side::Right ? "right " : ""; }

// The long bone of a limb part ("left thighbone"), for broken-bone lists.
std::string boneName(BoneTag t, Side sd, bool joint, BodyPlan plan, bool front) {
    const std::string sdn = side(sd);
    if (plan == BodyPlan::Quadruped && limbTag(t)) return sdn + (front ? "foreleg" : "hind leg");
    switch (t) {
    case BoneTag::Head: return "skull";
    case BoneTag::Neck: return "neck";
    case BoneTag::Spine: return "ribs";
    case BoneTag::Pelvis: return "hip";
    case BoneTag::Clavicle: return sdn + "collarbone";
    case BoneTag::UpperArm: return sdn + "upper arm";
    case BoneTag::Forearm: return sdn + (joint ? "elbow" : "forearm");
    case BoneTag::Hand: return sdn + "hand";
    case BoneTag::Thigh: return sdn + (joint ? "kneecap" : "thighbone");
    case BoneTag::Calf: return sdn + (joint ? "kneecap" : "shinbone");
    case BoneTag::Foot: return sdn + "foot";
    case BoneTag::Tail: return "tail";
    default: return "bone";
    }
}

void addOnce(std::vector<std::string>& v, std::string s) {
    if (std::find(v.begin(), v.end(), s) == v.end()) v.push_back(std::move(s));
}

}  // namespace

BodyPlan detectPlan(const Skeleton& skel) { return build(skel).plan; }

Vec3 closestOnBody(const Skeleton& skel, Vec3 p) {
    const Model m = build(skel);
    const Seg* s = nearest(m, p);
    if (!s) return p;
    float t = 0;
    segDist(p, s->a, s->b, &t);
    const Vec3 axis = s->a + (s->b - s->a) * t;
    const Vec3 out = (p - axis).unit();
    return axis + (out.length() > 0 ? out : Vec3{ 0, 0, 1 }) * s->r;
}

Organ mostVital(const std::vector<Organ>& organs) {
    Organ best = Organ::None;
    for (Organ o : organs)
        if (o != Organ::None && (best == Organ::None || o < best)) best = o;
    return best;
}

Trace trace(const Skeleton& skel, const Shot& shot) {
    const Model m = build(skel);
    Trace t;
    t.plan = m.plan;
    t.depth = reach(shot);
    Vec3 d = shot.dir.unit();
    if (d.length() < 0.5f) d = m.fwd * -1.0f;  // no direction: from the front
    t.dir = d;
    if (m.segs.empty()) {
        t.entry = shot.point;
        t.where = "body";
        return t;
    }

    // Entry: the measured point if it is on the body, else where the path first meets it.
    Vec3 entry = shot.point;
    if (const Seg* s0 = nearest(m, entry); s0 && segDist(entry, s0->a, s0->b) - s0->r > 3.0f) {
        bool found = false;
        for (float k = -20; k <= 20 && !found; k += 0.5f)
            if (inside(m, shot.point + d * k)) entry = shot.point + d * k, found = true;
        if (!found) entry = closestOnBody(skel, shot.point);
    }
    t.entry = entry;

    // Which part: the bone the engine names, else the nearest capsule.
    const Seg* seg = nullptr;
    float along = 0;
    if (shot.boneHit >= 0) {
        // The engine's body may be a bone we don't model (a twist bone): walk up to one we do.
        for (int b = shot.boneHit; b >= 0 && !seg && static_cast<std::size_t>(b) < skel.bones.size(); b = skel.bones[static_cast<std::size_t>(b)].parent)
            for (const auto& s : m.segs)
                if (s.bone == b) {
                    seg = &s;
                    segDist(entry, s.a, s.b, &along);
                    break;
                }
    }
    if (!seg) seg = nearest(m, entry, &along);
    const BoneClass bc = m.cls[static_cast<std::size_t>(seg->bone)];
    t.bone = seg->bone;
    t.part = seg->tag;
    const bool quad = m.plan == BodyPlan::Quadruped;
    Side sd = bc.side;
    if (sd == Side::None && limbTag(seg->tag)) {
        const float lat = (entry - skel.root).dot(m.right);
        sd = lat < 0 ? Side::Left : Side::Right;
    }
    t.side = sd;
    const bool front = quad ? (bc.front || (!bc.hind && armTag(seg->tag))) : armTag(seg->tag);
    switch (seg->tag) {
    case BoneTag::Head: t.region = Region::Head; t.where = "head"; break;
    case BoneTag::Neck: t.region = Region::Neck; t.where = "neck"; break;
    case BoneTag::Tail: t.region = Region::Tail; t.where = "tail"; break;
    case BoneTag::Spine:
    case BoneTag::Pelvis: {
        float f = 0.5f;
        if (m.hasAxis) {
            const Vec3 ax = m.axisHigh - m.axisLow;
            f = std::clamp((entry - m.axisLow).dot(ax) / std::max(1e-3f, ax.dot(ax)), 0.0f, 1.0f);
        }
        if (quad) t.region = f >= 0.6f ? Region::Chest : f >= 0.2f ? Region::Abdomen : Region::Pelvis;
        else t.region = (seg->tag == BoneTag::Pelvis && f < 0.15f) ? Region::Pelvis : f >= 0.5f ? Region::Chest : Region::Abdomen;
        t.where = t.region == Region::Chest ? "chest" : t.region == Region::Abdomen ? "belly" : quad ? "haunch" : "hip";
        if (t.region == Region::Pelvis) {
            t.side = (entry - skel.root).dot(m.right) < 0 ? Side::Left : Side::Right;
            t.where = side(t.side) + t.where;
        }
        break;
    }
    default: {  // limbs
        t.region = front ? (sd == Side::Left ? Region::LeftArm : Region::RightArm) : (sd == Side::Left ? Region::LeftLeg : Region::RightLeg);
        t.joint = (seg->tag == BoneTag::Thigh && along > 0.85f) || ((seg->tag == BoneTag::Calf || seg->tag == BoneTag::Forearm) && along < 0.2f);
        std::string part;
        if (quad) part = front ? (seg->tag == BoneTag::Hand || seg->tag == BoneTag::Foot ? "forefoot" : "foreleg")
                               : (seg->tag == BoneTag::Hand || seg->tag == BoneTag::Foot ? "hind foot" : "hind leg");
        else switch (seg->tag) {
            case BoneTag::Clavicle: part = "shoulder"; break;
            case BoneTag::UpperArm: part = "arm"; break;
            case BoneTag::Forearm: part = t.joint ? "elbow" : "forearm"; break;
            case BoneTag::Hand: part = "hand"; break;
            case BoneTag::Thigh: part = t.joint ? "knee" : "thigh"; break;
            case BoneTag::Calf: part = t.joint ? "knee" : "shin"; break;
            default: part = "foot";
            }
        t.where = side(sd) + part;
    }
    }

    // The path: what it passes through, and whether it comes out the other side.
    if (t.depth > 0) {
        bool wasInside = false, outside = false;
        Vec3 lastExit;
        for (float k = 0; k <= t.depth; k += 0.5f) {
            const Vec3 p = entry + d * k;
            for (const auto& o : m.organs)
                if ((p - o.c).length() < o.r && std::find(t.organs.begin(), t.organs.end(), o.organ) == t.organs.end()) t.organs.push_back(o.organ);
            for (const auto& s : m.spine)
                if (segDist(p, s.a, s.b) < s.r && std::find(t.organs.begin(), t.organs.end(), Organ::Spine) == t.organs.end()) t.organs.push_back(Organ::Spine);
            const bool in = inside(m, p);
            if (in) wasInside = true, outside = false;
            else if (wasInside && !outside) outside = true, lastExit = p;
        }
        if (wasInside && outside) t.through = true, t.exit = lastExit;
    }

    // Bones.
    const auto w = shot.weapon;
    const std::string bn = boneName(seg->tag, sd, t.joint, m.plan, front);
    const bool hasOrgan = [&] {
        for (Organ o : t.organs)
            if (o != Organ::Throat) return true;
        return false;
    }();
    if (std::find(t.organs.begin(), t.organs.end(), Organ::Spine) != t.organs.end()) addOnce(t.broken, "spine");
    if (piercing(w) || blade(w) || chop(w)) {
        if (std::find(t.organs.begin(), t.organs.end(), Organ::Brain) != t.organs.end()) addOnce(t.broken, "skull");
        else if (t.region == Region::Head && chop(w) && shot.damage >= 15) addOnce(t.broken, "skull");
        if (t.region == Region::Chest && hasOrgan && (w == WeaponClass::Bolt || chop(w) || w == WeaponClass::Greatsword || shot.damage >= 25))
            addOnce(t.broken, "ribs");
        if (limbTag(seg->tag) || seg->tag == BoneTag::Pelvis) {
            // Pierced: the path passes close to the bone's axis.
            bool nearAxis = false;
            for (float k = 0; k <= std::max(t.depth, 1.0f); k += 0.5f)
                if (segDist(entry + d * k, seg->a, seg->b) < seg->r * 0.4f) nearAxis = true;
            if ((piercing(w) && nearAxis) || (chop(w) && shot.damage >= 15) || (w == WeaponClass::Greatsword && shot.damage >= 25 && nearAxis))
                addOnce(t.broken, bn);
        }
    } else if (blunt(w)) {
        float force = shot.damage * (w == WeaponClass::Warhammer ? 1.3f : w == WeaponClass::Fist ? 0.5f : w == WeaponClass::Bash ? 0.7f : 1.0f);
        if (shot.flags & HPower) force *= 1.5f;
        if (shot.flags & HBlocked) force *= 0.3f;
        float need = 20;
        switch (seg->tag) {
        case BoneTag::Head: need = 25; break;
        case BoneTag::Neck: need = 30; break;
        case BoneTag::Spine: need = 20; break;
        case BoneTag::Pelvis: need = 30; break;
        case BoneTag::Clavicle:
        case BoneTag::Hand:
        case BoneTag::Foot: need = 12; break;
        case BoneTag::UpperArm:
        case BoneTag::Forearm: need = 15; break;
        case BoneTag::Thigh: need = 25; break;
        case BoneTag::Calf: need = 18; break;
        default: break;
        }
        if (quad) need *= std::max(1.0f, m.size / 70.0f);  // big beasts have big bones
        if (force >= need) addOnce(t.broken, (seg->tag == BoneTag::Spine && t.region != Region::Chest) ? std::string("back") : bn);
    }
    return t;
}

// ---- words ------------------------------------------------------------------------------

namespace {

std::string noun(WeaponClass w) {
    switch (w) {
    case WeaponClass::Arrow: return "arrow";
    case WeaponClass::Bolt: return "bolt";
    case WeaponClass::Sword: return "sword";
    case WeaponClass::Dagger: return "dagger";
    case WeaponClass::Axe: return "war axe";
    case WeaponClass::Mace: return "mace";
    case WeaponClass::Greatsword: return "greatsword";
    case WeaponClass::Battleaxe: return "battleaxe";
    case WeaponClass::Warhammer: return "warhammer";
    case WeaponClass::Fist: return "fist";
    case WeaponClass::Bash: return "shield";
    case WeaponClass::Claws: return "claws";
    case WeaponClass::Fire: return "fire";
    case WeaponClass::Frost: return "frost";
    case WeaponClass::Shock: return "lightning";
    case WeaponClass::Spell: return "spell";
    default: return "blow";
    }
}
std::string a(const std::string& s) {
    if (s.empty()) return s;
    return (std::string_view("aeiou").find(s[0]) != std::string_view::npos ? "an " : "a ") + s;
}

std::string organWord(Organ o, const std::vector<Organ>& all) {
    const bool both = std::find(all.begin(), all.end(), Organ::LeftLung) != all.end() && std::find(all.begin(), all.end(), Organ::RightLung) != all.end();
    switch (o) {
    case Organ::Brain: return "skull";
    case Organ::Heart: return "heart";
    case Organ::Spine: return "spine";
    case Organ::Throat: return "throat";
    case Organ::LeftLung: return both ? "both lungs" : "left lung";
    case Organ::RightLung: return both ? "both lungs" : "right lung";
    case Organ::Liver: return "liver";
    case Organ::Stomach: return "belly";
    case Organ::Bowels: return "guts";
    default: return "body";
    }
}

// "the heart", but "both lungs".
std::string the(const std::string& w) { return w.starts_with("both ") ? w : "the " + w; }

bool has(const std::vector<std::string>& v, std::string_view s) { return std::find(v.begin(), v.end(), s) != v.end(); }
bool lung(Organ o) { return o == Organ::LeftLung || o == Organ::RightLung; }
bool gut(Organ o) { return o == Organ::Stomach || o == Organ::Bowels; }

}  // namespace

Description describe(const Trace& t, const Shot& shot, const Outcome& out) {
    Description d;
    const auto w = shot.weapon;
    const std::string nn = noun(w);
    const Organ v = mostVital(t.organs);
    d.vital = v;
    const std::string ow = organWord(v, t.organs);
    const std::string brokenBone = t.broken.empty() ? std::string{} : t.broken.front();
    const bool spine = v == Organ::Spine;

    // The wound.
    if (piercing(w)) {
        if (v == Organ::None) d.wound = std::format("{} {} the {}", nn, t.through ? "clean through" : "in", t.where);
        else if (spine) d.wound = "spine severed by " + a(nn);
        else if (v == Organ::Brain || v == Organ::Heart || v == Organ::Throat || lung(v) || t.through) d.wound = std::format("{} through {}", nn, the(ow));
        else d.wound = std::format("{} in {}", nn, the(ow));
    } else if (blade(w)) {
        if (spine) d.wound = "spine severed by " + a(nn);
        else if (v == Organ::Brain) d.wound = std::format("{} through the skull", nn);
        else if (v == Organ::Throat) d.wound = "throat cut";
        else if (v == Organ::Heart) d.wound = w == WeaponClass::Dagger ? "stabbed in the heart" : "run through the heart";
        else if (v != Organ::None) d.wound = std::format("stabbed {} {}", lung(v) ? "through" : "in", the(ow));
        else d.wound = std::format("{} {} by {}", t.where, t.region == Region::Head ? "cut open" : "slashed", a(nn));
    } else if (chop(w)) {
        if (spine) d.wound = "spine severed by " + a(nn);
        else if (has(t.broken, "skull")) d.wound = "skull split by " + a(nn);
        else if (t.region == Region::Neck || v == Organ::Throat) d.wound = "neck hacked open by " + a(nn);
        else if (v == Organ::Heart) d.wound = std::format("{} buried in the heart", nn);
        else if (v != Organ::None) d.wound = std::format("{} buried in {}", nn, the(ow));
        else d.wound = std::format("{} hacked {}by {}", t.where, brokenBone.empty() ? "" : "to the bone ", a(nn));
    } else if (blunt(w)) {
        const bool fist = w == WeaponClass::Fist || w == WeaponClass::Bash;
        const std::string by = w == WeaponClass::Fist ? "a fist" : w == WeaponClass::Bash ? "a shield bash" : a(nn);
        if (has(t.broken, "spine") || has(t.broken, "back")) d.wound = "back broken by " + by;
        else if (has(t.broken, "skull")) d.wound = "skull cracked by " + by;
        else if (has(t.broken, "ribs")) d.wound = "ribs caved in by " + by;
        else if (has(t.broken, "neck")) d.wound = "neck broken by " + by;
        else if (!brokenBone.empty()) d.wound = std::format("{} broken by {}", brokenBone, by);
        else if (t.region == Region::Head) d.wound = fist ? "punched in the face" : "head bludgeoned by " + by;
        else if (t.region == Region::Neck) d.wound = "throat crushed by " + by;
        else d.wound = std::format("{} bruised by {}", t.where, by);
    } else if (w == WeaponClass::Fire) {
        d.wound = t.region == Region::Head ? "face burned by fire" : std::format("{} burned by fire", t.where);
    } else if (w == WeaponClass::Frost) {
        d.wound = std::format("{} bitten by frost", t.region == Region::Head ? std::string("face") : t.where);
    } else if (w == WeaponClass::Shock) {
        d.wound = std::format("{} scorched by lightning", t.where);
    } else {
        d.wound = std::format("{} struck by {}", t.where, a(nn));
    }
    if (shot.flags & HBlocked) d.wound += " (blocked)";

    // How bad.
    Severity sev = Severity::Light;
    if (v == Organ::Brain || v == Organ::Heart || spine) sev = Severity::Grievous;
    else if (v == Organ::Throat || lung(v) || v == Organ::Liver) sev = Severity::Mortal;
    else if (gut(v)) sev = Severity::Grievous;
    else if (has(t.broken, "skull") || has(t.broken, "neck")) sev = Severity::Grievous;
    else if (!t.broken.empty()) sev = Severity::Serious;
    else if (piercing(w) || chop(w)) sev = Severity::Serious;
    if (shot.flags & HBlocked) sev = std::min(sev, Severity::Graze);
    const float frac = out.healthMax > 0 ? shot.damage / out.healthMax : 0;
    if (frac >= 0.35f && sev < Severity::Grievous) sev = static_cast<Severity>(static_cast<int>(sev) + 1);
    if (frac < 0.03f && sev == Severity::Light) sev = Severity::Graze;
    if (out.killed) sev = Severity::Fatal;
    d.severity = sev;

    // The verdict.
    const bool clean = v == Organ::Brain || v == Organ::Heart || spine;
    if (out.animal) {
        if (clean && (out.killed || out.dropped)) {
            d.hunt = HuntVerdict::Clean;
            d.verdict = std::format("Clean kill - {}, it dropped where it stood.", spine ? std::string("spine severed") : "through " + the(ow));
        } else if (out.killed && lung(v)) {
            d.hunt = HuntVerdict::Good;
            d.verdict = std::format("Good shot - through {}, it didn't go far.", ow == "both lungs" ? ow : std::string("the lungs"));
        } else if (out.killed && v == Organ::Liver) {
            d.hunt = HuntVerdict::Fair;
            d.verdict = "Liver shot - it went down, but slowly.";
        } else if (gut(v)) {
            d.hunt = HuntVerdict::Poor;
            d.verdict = out.killed ? "Gut shot - a slow death and tainted meat. Aim behind the shoulder."
                                   : "Gut shot - it ran off to die slow somewhere. Aim behind the shoulder.";
        } else if (out.killed) {
            d.hunt = HuntVerdict::Lucky;
            d.verdict = std::format("Down, but a poor shot - the {}. Luck, not skill.", t.where);
        } else {
            d.hunt = HuntVerdict::Wounded;
            d.verdict = std::format("Wounded and ran - {}{}.", clean || lung(v) || v == Organ::Liver ? "hit in " : "", the(v != Organ::None ? ow : t.where));
        }
    } else if (out.dropped) {
        d.verdict = std::format("dropped on the spot - {}", d.wound);
    } else if (out.killed) {
        d.verdict = clean ? (spine ? std::string("clean kill, spine severed") : "clean kill through " + the(ow)) : "killed - " + d.wound;
    } else {
        switch (sev) {
        case Severity::Mortal: d.verdict = "mortal wound - bleeds out without a healer"; break;
        case Severity::Grievous: d.verdict = "grievous wound"; break;
        case Severity::Serious: d.verdict = "serious wound - it will scar"; break;
        case Severity::Light: d.verdict = "light wound"; break;
        default: d.verdict = "a graze"; break;
        }
    }

    // A survivor's story line ({by}, {his} are filled in when it becomes a scar).
    if (spine) d.story = "had {his} spine broken by {by}";
    else if (piercing(w)) d.story = std::format("took {} {} {} from {{by}}", a(nn), v != Organ::None && (t.through || v <= Organ::Throat || lung(v)) ? "through" : "in",
                                               the(v != Organ::None ? ow : t.where));
    else if (blade(w)) d.story = v == Organ::Throat ? "had {his} throat cut by {by} and lived"
                                 : v != Organ::None ? std::format("was stabbed in {} by {{by}}", the(ow))
                                                    : std::format("was cut across the {} by {{by}}", t.where);
    else if (chop(w)) d.story = has(t.broken, "skull") ? "had {his} skull split by {by} and lived" : std::format("was hacked across the {} by {{by}}", t.where);
    else if (blunt(w)) d.story = has(t.broken, "skull")  ? "had {his} skull cracked by {by}"
                                 : has(t.broken, "ribs") ? "had {his} ribs caved in by {by}"
                                 : !brokenBone.empty()   ? std::format("had {{his}} {} broken by {{by}}", brokenBone)
                                                         : std::string("was beaten bloody by {by}");
    else if (w == WeaponClass::Fire) d.story = std::format("was burned across the {} by {{by}}", t.region == Region::Head ? std::string("face") : t.where);
    else if (w == WeaponClass::Frost) d.story = "was frostbitten by {by}";
    else if (w == WeaponClass::Shock) d.story = "was struck by {by}'s lightning";
    else d.story = "was wounded by {by}";
    return d;
}

bool vitalShot(const Trace& t, const Shot& shot) {
    if (!piercing(shot.weapon) || (shot.flags & HBlocked)) return false;
    const Organ v = mostVital(t.organs);
    return v == Organ::Brain || v == Organ::Heart || v == Organ::Spine;
}

bool sneakHeadshot(const Trace& t, const Shot& shot) {
    return piercing(shot.weapon) && (shot.flags & HSneak) && !(shot.flags & HBlocked) &&
           std::find(t.organs.begin(), t.organs.end(), Organ::Brain) != t.organs.end();
}

// ---- the log ------------------------------------------------------------------------------

Entry makeEntry(const Skeleton& skel, const Shot& shot, const Trace& t, const Description& d) {
    Entry e;
    Vec3 f{ skel.forward.x, skel.forward.y, 0 };
    const Vec3 fwd = f.length() > 1e-4f ? f.unit() : Vec3{ 0, 1, 0 };
    const Vec3 right{ fwd.y, -fwd.x, 0 };
    auto local = [&](Vec3 p) {
        const Vec3 r = p - skel.root;
        return Vec3{ r.dot(right), r.dot(fwd), r.z };
    };
    auto clamp16 = [](float v) { return static_cast<std::int16_t>(std::clamp(std::lround(v), -32000l, 32000l)); };
    e.weapon = shot.weapon;
    e.flags = shot.flags;
    e.damage = shot.damage;
    e.plan = t.plan;
    e.region = t.region;
    e.where = t.where;
    e.organs = t.organs;
    e.broken = t.broken;
    e.entry = local(t.entry);
    e.exit = t.through ? local(t.exit) : Vec3{};
    e.dir = { t.dir.dot(right), t.dir.dot(fwd), t.dir.z };
    e.through = t.through;
    e.bone = t.bone;
    e.desc = d;
    e.pose.reserve(skel.bones.size());
    for (const auto& b : skel.bones) {
        const Vec3 p = local(b.pos);
        e.pose.push_back({ b.name, static_cast<std::int16_t>(b.parent), clamp16(p.x), clamp16(p.y), clamp16(p.z) });
    }
    return e;
}

const Entry& Log::add(Entry e) {
    e.id = nextId++;
    entries.push_back(std::move(e));
    while (entries.size() > std::max<std::size_t>(cap, 1)) entries.pop_front();
    return entries.back();
}

std::string format(const Entry& e) {
    std::string flags;
    auto flag = [&](std::uint8_t f, const char* name) {
        if (e.flags & f) flags += std::string(", ") + name;
    };
    flag(HPower, "power attack");
    flag(HSneak, "sneak attack");
    flag(HCritical, "critical");
    flag(HBash, "bash");
    flag(HBlocked, "blocked");
    const char* kind = attackKind(e.weapon) == AttackKind::Ranged ? "ranged" : attackKind(e.weapon) == AttackKind::Magic ? "magic" : "melee";
    std::string organs;
    for (Organ o : e.organs) organs += (organs.empty() ? "" : ", ") + std::string(toString(o));
    std::string broken;
    for (const auto& b : e.broken) broken += (broken.empty() ? "" : ", ") + b;
    std::string out = std::format("#{} [{}] {}{} - {}\n", e.id, formatDate(e.hour), e.target, e.kind.empty() ? "" : " (" + e.kind + ")", e.desc.wound);
    out += std::format("  by {}: {} ({}{}), {:.0f} damage, health {:.0f} -> {:.0f} of {:.0f}{}{}\n", e.attacker, e.weaponName.empty() ? std::string(toString(e.weapon)) : e.weaponName,
                       kind, flags, e.damage, e.healthBefore, e.healthAfter, e.healthMax, e.killed ? ", killed" : "", e.dropped ? " (dropped by the X-ray)" : "");
    out += std::format("  {} hit, {} | entry ({:.0f}, {:.0f}, {:.0f}){} | organs: {} | broken: {} | point from {}\n", toString(e.region), e.where, e.entry.x, e.entry.y,
                       e.entry.z, e.through ? std::format(" exit ({:.0f}, {:.0f}, {:.0f})", e.exit.x, e.exit.y, e.exit.z) : std::string(" no exit"),
                       organs.empty() ? "-" : organs, broken.empty() ? "-" : broken, e.source.empty() ? "?" : e.source);
    out += std::format("  verdict: {} [{}{}]\n", e.desc.verdict, toString(e.desc.severity), e.animal ? std::format(", {}", toString(e.desc.hunt)) : std::string{});
    return out;
}

std::string format(const Log& log, std::size_t lastN) {
    std::string out;
    const std::size_t from = lastN && log.entries.size() > lastN ? log.entries.size() - lastN : 0;
    for (std::size_t i = from; i < log.entries.size(); ++i) out += format(log.entries[i]);
    return out;
}

std::string_view toString(Region r) {
    static constexpr std::array<std::string_view, static_cast<std::size_t>(Region::Count)> k{ "head", "neck", "chest", "abdomen", "pelvis",
                                                                                            "left arm", "right arm", "left leg", "right leg", "tail" };
    return static_cast<std::size_t>(r) < k.size() ? k[static_cast<std::size_t>(r)] : "?";
}
std::string_view toString(Organ o) {
    static constexpr std::array<std::string_view, static_cast<std::size_t>(Organ::Count)> k{ "none", "brain", "heart", "spine", "throat", "left lung",
                                                                                           "right lung", "liver", "stomach", "bowels" };
    return static_cast<std::size_t>(o) < k.size() ? k[static_cast<std::size_t>(o)] : "?";
}
std::string_view toString(WeaponClass w) {
    static constexpr std::array<std::string_view, static_cast<std::size_t>(WeaponClass::Count)> k{
        "arrow", "bolt", "sword", "dagger", "war axe", "mace", "greatsword", "battleaxe", "warhammer", "fist", "bash", "claws", "fire", "frost", "shock", "spell", "other"
    };
    return static_cast<std::size_t>(w) < k.size() ? k[static_cast<std::size_t>(w)] : "?";
}
std::string_view toString(Severity s) {
    static constexpr std::array<std::string_view, 6> k{ "graze", "light", "serious", "grievous", "mortal", "fatal" };
    return static_cast<std::size_t>(s) < k.size() ? k[static_cast<std::size_t>(s)] : "?";
}
std::string_view toString(HuntVerdict h) {
    static constexpr std::array<std::string_view, 7> k{ "none", "clean", "good", "fair", "poor", "lucky", "wounded" };
    return static_cast<std::size_t>(h) < k.size() ? k[static_cast<std::size_t>(h)] : "?";
}

}  // namespace gb::xray
