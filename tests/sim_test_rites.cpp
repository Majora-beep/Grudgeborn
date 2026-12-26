// sim_test: the funerals in the Halls of the Dead (world_rites.cpp). Called from sim_test.cpp's main with its check().
#include "gb/calendar.h"
#include "gb/news.h"
#include "gb/world.h"

#include <algorithm>
#include <format>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace gb {

void ritesChecks(const WorldData& data, std::int64_t start, void (*check)(bool, const std::string&)) {
    std::cout << "\n-- funerals in the halls --\n";
    for (const char* k : { "rites.open", "rites.open.friend", "rites.prayer", "rites.words", "rites.kin", "rites.kin.parent", "rites.kin.child", "rites.kin.spouse", "rites.kin.sibling", "rites.alone",
                           "rites.killer", "rites.close", "rites.close.friend" })
        check(data.minds.lines.contains(k) && !data.minds.lines.at(k).empty(), std::format("rites: there are words for {}", k));
    for (const char* k : { "pray", "mourn", "salute", "point" }) check(data.minds.gestures.contains(k), std::format("rites: the gesture {} exists", k));

    // A printed funeral, from the paper to the coffin.
    World w(8080, data);
    w.genesis(start);
    FuneralNotice notice;
    std::vector<PersonId> came;
    for (int d = 0; d < 60 && came.size() < 2; ++d) {
        w.advanceTo(w.now() + 24);
        for (const char* hold : { "Whiterun", "Eastmarch", "Haafingar" }) (void)currentIssue(w, hold);
        for (const auto& is : w.news().issues)
            for (const auto& f : is.funerals) {
                const Person* p = w.person(f.dead);
                if (f.hallTown.empty() || f.hallTown == kSkyforgeTown || f.hour <= w.now() || !p || p->alive) continue;
                std::vector<PersonId> can;
                for (const PersonId id : f.mourners)
                    if (const Person* m = w.person(id); m && m->active() && m->hate < Hate::Murderous) can.push_back(id);
                if (can.size() > came.size()) came = can, notice = f;
            }
    }
    check(came.size() >= 2, std::format("rites: a printed funeral has mourners ({})", came.size()));
    if (came.empty()) return;
    check(w.ritesAt(notice.hallTown).empty(), "rites: none before their hour");
    w.advanceTo(notice.hour + 1);
    std::erase_if(came, [&](PersonId id) { const Person* m = w.person(id); return !m || !m->active() || m->hate >= Hate::Murderous; });
    check(std::ranges::none_of(w.ritesAt(notice.hallTown), [&](const RiteView& v) { return v.dead == notice.dead; }), "rites: not until the player walks in");
    while (attendFuneral(w, notice.hallTown)) {}
    std::uint32_t ref = 0xFF000900;
    for (const PersonId id : came) w.person(id)->gameRef = ref++;
    const auto rites = w.ritesAt(notice.hallTown);
    const auto it = std::ranges::find(rites, notice.dead, &RiteView::dead);
    check(it != rites.end(), "rites: they begin once he is there");
    check(w.ritesAt(kSkyforgeTown).empty() && w.ritesAt("").empty(), "rites: the Skyforge has its own");
    std::set<PersonId> seen;
    for (const auto& v : rites) check(seen.insert(v.dead).second, "rites: one ceremony for each of the dead");
    if (it != rites.end()) {
        check(it->mourners.size() == came.size() && it->name == notice.name && it->byPlayer == notice.killedByPlayer, std::format("rites: who came is known ({} of {})", it->mourners.size(), came.size()));
        for (const auto& m : it->mourners) check(m.ref && (!m.kin || !m.bond.empty()) && (m.tie.empty() || m.kin), "rites: kin have a word for what they were");
        // Whoever means murder is left out of it.
        Person* angry = w.person(came.front());
        const auto was = angry->hate;
        angry->hate = Hate::Murderous;
        for (const auto& v : w.ritesAt(notice.hallTown)) check(std::ranges::none_of(v.mourners, [&](const RiteMourner& m) { return m.who == came.front(); }), "rites: a murderous mourner is not asked to speak");
        angry->hate = was;
    }

    // What is said, for every size of gathering.
    const auto run = [&](PersonId dead, int men, int kin, bool priest, bool byPlayer) {
        RiteView v{ .dead = dead, .name = "Hrolf Stone-Arm", .first = "Hrolf", .byPlayer = byPlayer };
        const char* ties[]{ "child", "spouse", "sibling", "parent" };
        std::vector<PersonId> there;
        for (int i = 0; i < men; ++i) {
            RiteMourner m{ .who = static_cast<PersonId>(900 + i), .ref = static_cast<std::uint32_t>(0xFF000A00 + i) };
            if (i < kin) m.kin = true, m.bond = "kin", m.tie = ties[i % 4];
            there.push_back(m.who);
            v.mourners.push_back(m);
        }
        return w.riteSteps(v, there, priest);
    };
    bool clean = true, once = true, timed = true, fair = true, blamed = true, again = true;
    float longest = 0, usual = 0;
    std::set<std::string> openings;
    for (PersonId dead = 1; dead <= 40; ++dead)
        for (int men = 0; men <= 8; ++men)
            for (int kin = 0; kin <= men; ++kin)
                for (const bool priest : { true, false })
                    for (const bool byPlayer : { true, false }) {
                        const auto steps = run(dead, men, kin, priest, byPlayer);
                        if (!men && !priest) {
                            clean = clean && steps.empty();
                            continue;
                        }
                        std::set<std::string> lines;
                        std::map<PersonId, int> turns;
                        float seconds = 0;
                        int accused = 0;
                        for (const auto& s : steps) {
                            seconds += s.seconds;
                            clean = clean && s.line.find_first_of("{}") == std::string::npos && (s.all || !s.line.empty()) && s.seconds > 0;
                            once = once && (s.line.empty() || lines.insert(s.line).second);
                            if (!s.all) ++turns[s.who];
                            accused += s.toPlayer;
                            clean = clean && (priest || s.all || s.who != kNoPerson);
                        }
                        blamed = blamed && accused == (byPlayer && men ? 1 : 0);
                        timed = timed && seconds <= 130;
                        longest = std::max(longest, seconds);
                        if (men == 5 && priest) usual = std::max(usual, seconds);
                        for (int i = 0; i < men; ++i) fair = fair && turns[static_cast<PersonId>(900 + i)] >= 1 && turns[static_cast<PersonId>(900 + i)] <= 4;
                        const auto twice = run(dead, men, kin, priest, byPlayer);
                        again = again && twice.size() == steps.size() && std::ranges::equal(steps, twice, {}, &RiteStep::line, &RiteStep::line);
                        if (priest && men == 5 && !kin) openings.insert(steps.front().line);
                    }
    check(clean, "rites: every step has its words, with nothing left to fill in");
    check(once, "rites: nobody says what has been said");
    check(fair, "rites: everyone who came gets to speak");
    check(blamed, "rites: the killer hears it from one of them, and only the killer");
    check(again, "rites: the same rites read the same");
    check(timed && usual >= 75, std::format("rites: about a minute and a half ({:.0f} s with five, {:.0f} s at most)", usual, longest));
    check(openings.size() >= 4, std::format("rites: not every funeral opens alike ({})", openings.size()));

    for (const auto& s : run(7, 3, 2, true, true)) std::cout << std::format("  {:>8} {}{}\n", s.all ? "all" : s.who == kNoPerson ? "priest" : std::to_string(s.who), s.toPlayer ? "(to you) " : "", s.line.empty() ? "..." : s.line);

    // Switched off, the mourners just stand there, as before.
    WorldSettings off;
    off.street.funerals = false;
    const auto o = World::fromJson(w.toJson(), data, off);
    check(o && o->ritesAt(notice.hallTown).empty(), "rites: off is off");
}

}  // namespace gb
