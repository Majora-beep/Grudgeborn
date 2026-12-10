#pragma once
// Reputation (the player's and his followers', one model), crime witnesses, good deeds, and the player's own page.
#include "gb/types.h"

#include <map>

namespace gb {

// How a place sees someone. Renown: the good kind of famous. Infamy: the bad kind. Fear: they keep their heads down.
struct Standing {
    float renown = 0, infamy = 0, fear = 0;
    float net() const { return renown - infamy; }
    bool empty() const { return renown == 0 && infamy == 0 && fear == 0; }
};
std::string_view describe(const Standing& s);  // "unknown", "liked", "a hero", "distrusted", "hated", "feared"...

// Crimes someone can see the player commit (Skyrim's own crime kinds).
enum class Crime : std::uint8_t { Assault, Murder, Theft, Pickpocket, Trespass, HorseTheft, Count };
std::string_view toString(Crime c);
std::string_view alignCrimeKey(Crime c);  // its deed in data/alignment.json ("murder", "theft"...)

// What a witness does about it.
enum class WitnessReaction : std::uint8_t { Report, Fear, Quiet };
std::string_view toString(WitnessReaction r);

// A witness: a Grudgeborn person, or a named game NPC (who never gets a Person; temper comes from his reference).
struct Witness {
    PersonId person = kNoPerson;
    std::uint32_t gameRef = 0;
    std::string name;
    Temper temper = Temper::Drifter;
};

// A witness on his way to the guards. Intimidation or a bribe before `due` stops him.
struct PendingReport {
    Witness witness;
    Crime crime = Crime::Assault;
    std::string place, hold;
    std::int64_t due = 0;
    bool silenced = false;
    // A kill seen (world_witness.cpp): he walks to the victim's outfit instead of the guards. 0 = a crime report.
    std::uint32_t killCase = 0;
    bool comrade = false;    // one of the victim's own (tells as soon as the fight is over)
    bool sawFace = true;
};

// Good deeds the world notices.
enum class Deed : std::uint8_t { Rescue, Charity, Healed, CampCleared, Mercy, Count };
std::string_view toString(Deed d);

// The player's own page (the menu's You tab).
struct PlayerRecord {
    std::map<std::string, Standing> places;  // town (or hold, outside towns) -> standing
    int mainQuestIndex = -1;                 // furthest main quest step reached (WorldData::mainQuest), -1 = not begun
    int mainQuestStage = 0;
    bool mainQuestDone = false;              // that step completed
    int crimesSeen = 0, reported = 0, silenced = 0;
    int rescues = 0, charity = 0, heals = 0, campsCleared = 0, kindnesses = 0;
    std::vector<std::string> visited;        // holds the player has been to, in order of first visit (the menu's Chronicle)
};

}  // namespace gb
