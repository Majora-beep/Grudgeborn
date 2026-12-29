#pragma once
// The UI's read-only views over a World (ui_views.cpp). NativeSimulation hands them out through the Simulation seam.
#include "gb/ui.h"
#include "gb/world.h"

namespace gb::ui {

std::optional<NameCard> nameCard(const World& w, std::uint32_t gameRef);
std::optional<TitleCard> titleCard(const World& w, std::uint32_t gameRef);
std::vector<NemesisRow> nemesisList(const World& w);
std::optional<PersonPage> personPage(const World& w, PersonId id);
std::vector<FactionRow> factionList(const World& w);
std::vector<ChronicleRow> chronicleRows(const World& w, std::size_t max);
// The last lines about an outfit or a man that reached the player (the Chronicle's rule).
std::vector<StandingNews> newsOf(const World& w, OutfitId outfit, PersonId person, const std::string& name, std::size_t max);
std::vector<ChronicleRow> logRows(const World& w, std::size_t max);  // everything since arrival, everywhere, as written
std::vector<HistoryRow> historyRows(const World& w);
std::vector<LedgerRow> ledgerRows(const World& w);
std::vector<FollowerRow> followerRows(const World& w);
std::vector<TalkRow> talkRows(const World& w);
std::vector<MetRow> metRows(const World& w);  // the You tab's "People you've met"
PlayerPage playerPage(const World& w);
AlignPage alignPage(const World& w);

// What he holds against the player (or a companion), as a clause after "remembers": "you robbed him". "" = nothing.
std::string why(const World& w, const Person& p);
std::string memoryClause(const Person& p, const std::string& what);  // one memory, phrased

}  // namespace gb::ui
