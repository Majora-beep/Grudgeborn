// What the player knows of the outfits (docs/DESIGN.md, "Discovering an outfit"). The Hierarchy lists an outfit once
// he has heard of it, and its whole tree then shows, those he hasn't met standing black under "Undiscovered". Not only
// a fight makes an outfit known (the user, 2026-12-17: not all factions are hostile), and none is known from the start,
// not even the famous (the user, 2026-12-19: talk with one of them or encounter them first; their famous leaders are
// still known by sight once the tree shows, world_leads.cpp):
//   - talking with one of them (any conversation: GameEvent Talked);
//   - being one of them in the game (the player in its factions, sent with his renown) or walking their quest line
//     (player_story.json "line" = outfits.json "storyLine", else its "storyWar");
//   - hearing of them: an innkeeper's rumour, the broadsheet, a letter from one of them;
//   - and, as before, crossing them (heat), a debt between them, or meeting one of their people.
// Each discovery is a line in the chronicle and a "Faction discovered" notice (notices.json "faction.found"), except
// what an older save already knew.
#include "gb/world.h"

#include <algorithm>
#include <format>
#include <map>

namespace gb {

void World::discoverOutfit(OutfitId id, std::string_view how, bool quiet) {
    Outfit* o = outfit(id);
    if (!o || o->known || !o->alive || o->power()) return;  // a Power is in the list once it stirs (factionList)
    o->known = true;
    if (quiet || how.empty()) return;
    log(EventKind::Discovered, std::format("You learned of {}: {}.", o->name, how), {}, o->id, kNoOutfit, {}, true);
}

void World::talkedTo(OutfitId id, PersonId who) {
    if (Person* p = person(who)) p->metPlayer = true;
    discoverOutfit(id, "you spoke with one of their own");
}

void World::discoverByLine(const std::string& line, bool quiet) {
    if (line.empty()) return;
    for (const auto& o : outfits_)
        if (!o.known && o.storyLine == line) discoverOutfit(o.id, "their story has become yours", quiet);
}

void World::discoverByFactions(const std::vector<std::string>& playerFactions) {
    auto in = [&](const std::string& f) { return std::ranges::find(playerFactions, f) != playerFactions.end(); };
    for (const auto& o : outfits_) {
        if (o.known || o.gameFactions.empty()) continue;
        if (std::ranges::any_of(o.gameFactions, in) && std::ranges::all_of(o.alsoFactions, in)) discoverOutfit(o.id, "you are one of them now");
    }
}

void World::discoverySweep(bool quiet) {
    std::map<OutfitId, bool> met;
    for (const auto& [id, p] : people_)
        if (p.metPlayer && p.outfit != kNoOutfit) met[p.outfit] = true;
    for (const auto& o : outfits_) {
        if (o.known || !o.alive || o.power()) continue;
        if (o.playerHeat >= 1) discoverOutfit(o.id, "they know your face now", quiet);
        else if (standing(o.id, Party::player()) > 0 || owed(Party::player(), Party::outfit(o.id)) > 0) discoverOutfit(o.id, "there is a debt between you", quiet);
        else if (met.contains(o.id)) discoverOutfit(o.id, "you have met one of them", quiet);
    }
}

// A save from when the famous were known from the start (2026-12-17 to 12-19): a famous outfit he never learned of
// (no "You learned of" line in the chronicle) is unknown again, unless he crossed them, met them or walked their quest
// line, which this finds again quietly. Being one of them comes back with his renown (discoverByFactions).
void World::forgetFameOnly() {
    for (auto& o : outfits_) {
        if (!o.known || !o.loreLeaderFamous) continue;
        const bool learned = std::ranges::any_of(chronicle_, [&](const ChronicleEntry& e) { return e.kind == EventKind::Discovered && e.player && e.a == o.id; });
        if (!learned) o.known = false;
    }
    discoverySweep(true);
    for (const StoryRule& rule : data_.story.rules)
        if (storySeen_.contains(rule.key)) discoverByLine(rule.line, true);
}

}  // namespace gb
