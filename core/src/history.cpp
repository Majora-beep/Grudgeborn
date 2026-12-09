#include "gb/history.h"

#include <algorithm>
#include <format>

namespace gb {
namespace {

const char* he(const Person& p) { return p.female ? "she" : "he"; }
const char* his(const Person& p) { return p.female ? "her" : "his"; }

void add(Person& p, int year, std::string text) { p.story.push_back({ year, std::move(text) }); }
int born_or(const Person& p) { return p.birthYear; }

void nudge(float& v, float by) { v = std::clamp(v + by, -1.0f, 1.0f); }

std::string townIn(Rng& rng, const WorldData& d, const std::string& hold) {
    auto it = d.holdTowns.find(hold);
    if (it == d.holdTowns.end() || it->second.empty()) return hold;
    return rng.pick(it->second);
}

std::string birthplace(Rng& rng, const WorldData& d, Person& p) {
    switch (p.race) {
    case Race::Nord:
    case Race::Imperial:
    case Race::Breton:
    case Race::Redguard:
        if (rng.chance(p.race == Race::Nord ? 0.85f : 0.35f) && !d.holds.empty()) {
            p.homeHold = rng.pick(d.holds);
            return townIn(rng, d, p.homeHold);
        }
        p.homeHold = {};
        return p.race == Race::Imperial ? "Cyrodiil" : p.race == Race::Breton ? "High Rock" : p.race == Race::Redguard ? "Hammerfell" : "Skyrim";
    case Race::Orsimer: {
        static const std::vector<std::string> strongholds{ "Largashbur", "Dushnikh Yal", "Mor Khazgur", "Narzulbur" };
        return rng.pick(strongholds) + " stronghold";
    }
    case Race::Dunmer: return rng.chance(0.5f) ? "the Gray Quarter of Windhelm" : "Morrowind, before the Red Year's ash";
    case Race::Altmer: return "the Summerset Isles";
    case Race::Bosmer: return "Valenwood";
    case Race::Khajiit: return "Elsweyr";
    case Race::Argonian: return "Black Marsh";
    default: return "Skyrim";
    }
}

}  // namespace

void writeLifeStory(Rng& rng, const WorldData& d, Person& p, int currentYear) {
    p.story.clear();
    if (p.race == Race::Dragon) {
        static const std::vector<std::string> past{ "Ruled over a Dragon Cult temple in the Merethic Era.", "Fought for Alduin in the Dragon War.",
                                                    "Was brought down by the Tongues in the Dragon War and buried in a mound.",
                                                    "Slept under the ice for thousands of years.", "Once burned the Nordic kingdoms of old." };
        add(p, currentYear, rng.pick(past));
        add(p, currentYear, "Raised from his burial mound when Alduin returned.");
        p.trade = "dragon";
        p.faith = "Alduin";
        p.homeHold = d.holds.empty() ? std::string{} : rng.pick(d.holds);
        return;
    }
    if (p.race == Race::Riekling) {
        static const std::vector<std::string> past{ "Hatched in a riekling camp in Solstheim's ice.", "Rode a bristleback into his first raid.",
                                                    "Stole a Nord's helmet and has worn it since." };
        add(p, p.birthYear, rng.pick(past));
        p.trade = "raider";
        p.faith = "none";
        p.homeHold = "Solstheim";
        return;
    }
    if (p.race == Race::Falmer) {
        static const std::vector<std::string> past{ "Born in the dark of Blackreach and has never seen the sun.", "Hatched among the chaurus pens below a Dwemer ruin.",
                                                    "Raised on the old hatred of the Dwemer who blinded his people." };
        add(p, born_or(p), rng.pick(past));
        if (rng.chance(0.5f)) add(p, currentYear - rng.range(1, 10), "Led raids on the surface for slaves and food.");
        p.trade = "raider";
        p.faith = "Auriel, long forgotten";
        p.homeHold = d.holds.empty() ? std::string{} : rng.pick(d.holds);
        return;
    }
    const int born = p.birthYear;
    const std::string place = birthplace(rng, d, p);
    add(p, born, std::format("Born in {}.", place));

    // Boyhood
    if (rng.chance(0.25f)) {
        add(p, born + rng.range(6, 12), std::format("Lost {} father young; raised by {}.", his(p), rng.chance(0.5f) ? "an uncle" : "the Temple of Mara"));
        nudge(p.traits.warmth, -0.2f);
        p.stress += 0.05f;
    } else if (rng.chance(0.2f)) {
        add(p, born + rng.range(8, 14), std::format("Ran wild as a child and was caught stealing sweetrolls more than once."));
        nudge(p.traits.violence, 0.1f);
    }

    // The Great War (4E 171-175): anyone of fighting age.
    if (born <= 155 && rng.chance(p.race == Race::Altmer ? 0.15f : 0.45f)) {
        const bool thalmor = p.race == Race::Altmer && rng.chance(0.8f);
        add(p, 171 + rng.range(0, 3), thalmor ? std::string("Served the Aldmeri Dominion in the Great War.")
                                              : std::string("Fought for the Legion in the Great War, and saw the Red Ring."));
        nudge(p.traits.violence, 0.25f);
        if (rng.chance(0.3f)) {
            add(p, 175, std::format("Never forgave the Empire for the White-Gold Concordat."));
            if (p.race == Race::Nord) p.faith = "Talos";
        }
        if (rng.chance(0.2f)) p.quirks |= QDrunk;
    }

    // The Markarth Incident (4E 176): Reach-born Nords and Forsworn.
    if (born <= 160 && p.homeHold == "Reach" && rng.chance(0.4f)) {
        add(p, 176, std::format("Was in Markarth when Ulfric's militia drove the Forsworn out."));
    }

    // Talos ban and Thalmor justiciars.
    if (p.faith == "Talos" && rng.chance(0.35f) && currentYear - 1 > 180) {
        add(p, rng.range(180, currentYear - 1), std::format("{} brother was taken by Thalmor justiciars for worshipping Talos.", his(p)));
        nudge(p.traits.violence, 0.15f);
        p.goal = { GoalKind::Revenge, kNoPerson };
    }

    // A working life.
    struct Job { const char* text; const char* trade; Race onlyRace; bool any; };
    static const std::vector<Job> jobs{
        { "Worked the Windhelm docks.", "dockhand", Race::Count, true },
        { "Dug ore in the Quicksilver Mine at Dawnstar.", "miner", Race::Count, true },
        { "Swung a pick at Darkwater Crossing.", "miner", Race::Count, true },
        { "Labored in Cidhna Mine's silver seams, under guard.", "convict", Race::Count, true },
        { "Brewed mead for the Black-Briars in Riften.", "brewer", Race::Count, true },
        { "Farmed the tundra around Whiterun.", "farmer", Race::Count, true },
        { "Kept the books for the East Empire Company in Solitude.", "clerk", Race::Count, true },
        { "Ran with a Khajiit caravan from Elsweyr.", "caravaneer", Race::Khajiit, false },
        { "Unloaded ships at Windhelm for half the wage of a Nord.", "dockhand", Race::Argonian, false },
        { "Hunted the Pale's snowfields for pelts.", "hunter", Race::Count, true },
        { "Cut timber for the mill at Riverwood.", "woodcutter", Race::Count, true },
        { "Forged at the stronghold's fire.", "smith", Race::Orsimer, false },
        { "Hired out as a sellsword between the holds.", "sellsword", Race::Count, true },
    };
    std::vector<const Job*> fit;
    for (const auto& j : jobs)
        if (j.any || j.onlyRace == p.race) fit.push_back(&j);
    const Job* job = fit[static_cast<std::size_t>(rng.range(0, static_cast<int>(fit.size()) - 1))];
    const int workYear = std::min(currentYear - 1, born + rng.range(15, 22));
    add(p, workYear, job->text);
    p.trade = job->trade;
    if (std::string_view(job->trade) == "convict") {
        p.jailed = false;
        nudge(p.traits.warmth, -0.2f);
        nudge(p.traits.violence, 0.2f);
    }

    // Love and loss.
    if (p.age(currentYear) > 22 && rng.chance(0.45f)) {
        const int wed = std::min(currentYear - 1, born + rng.range(20, 30));
        add(p, wed, std::format("Married at the Temple of Mara."));
        p.quirks |= QFamily;
        if (rng.chance(0.3f) && wed + 1 < currentYear) {
            static const std::vector<std::string> causes{ "rockjoint", "the Ataxia", "a frostbite spider's bite", "a bad winter", "bandits on the road" };
            add(p, rng.range(wed + 1, currentYear - 1), std::format("Lost {} {} to {}.", his(p), p.female ? "husband" : "wife", rng.pick(causes)));
            p.quirks &= ~QFamily;
            p.stress += 0.15f;
            if (rng.chance(0.4f)) p.quirks |= QDrunk;
        }
    }

    // How he came to the outlaw life (if he did).
    if (p.trade == "convict" || rng.chance(0.25f)) {
        add(p, std::max(workYear + 1, currentYear - rng.range(1, 4)),
            std::format("Fell in with a hard crowd after {} wages stopped coming.", his(p)));
    }
    if (rng.chance(0.12f)) {
        p.quirks |= QSkoomaFiend;
        add(p, currentYear - rng.range(0, 2), std::format("Took up moon sugar, and {} has never put it down.", he(p)));
    }

    // Faith if none set yet.
    if (p.faith.empty()) {
        if (p.race == Race::Dunmer && rng.chance(0.4f) && !d.princes.empty()) p.faith = "Azura";
        else if (rng.chance(0.08f) && !d.princes.empty()) p.faith = rng.pick(d.princes);
        else if (rng.chance(0.15f)) p.faith = "none";
        else if (!d.divines.empty()) p.faith = rng.pick(d.divines);
        else p.faith = "Mara";
    }
    if (p.faith == "none") p.traits.piety = std::min(p.traits.piety, -0.5f);

    std::sort(p.story.begin(), p.story.end(), [](const LifeEvent& a, const LifeEvent& b) { return a.year < b.year; });
    p.stress = std::clamp(p.stress, 0.0f, 0.6f);
}

}  // namespace gb
