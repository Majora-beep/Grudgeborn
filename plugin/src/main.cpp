// Grudgeborn SKSE plugin entry: logging, data, messages.
//
// Grudgeborn - Copyright (C) 2026 _Majora (Majora-beep). https://github.com/Majora-beep/Grudgeborn
// This program is free software: you can redistribute it and/or modify it under the terms of the GNU General Public
// License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later
// version. It is distributed WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR
// A PARTICULAR PURPOSE. See LICENSE.txt.
#include "state.h"

#include "gb/calendar.h"

#include <fstream>
#include <utility>

namespace grudge {

State& S() {
    static State s;
    return s;
}

namespace {

void SetupLog() {
    auto dir = SKSE::log::log_directory();
    if (!dir) return;
    *dir /= "Grudgeborn.log";
    auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(dir->string(), true);
    auto log = std::make_shared<spdlog::logger>("global", std::move(sink));
    log->set_level(spdlog::level::info);
    log->flush_on(spdlog::level::info);
    log->set_pattern("[%Y-%m-%d %H:%M:%S.%e] %v");
    spdlog::set_default_logger(std::move(log));
}

bool g_askOnOldSave = true;  // [Saves] bAskOnOldSave: a save from before Grudgeborn asks before a world is built into it

// Data/SKSE/Plugins/Grudgeborn/Grudgeborn.ini: a few switches over the defaults in rules.h. Missing file or keys: defaults.
void LoadIni(gb::WorldSettings& st) {
    auto in = config::Open();
    auto trim = [](std::string v) {
        constexpr const char* kSpace = " \t\r";
        const auto a = v.find_first_not_of(kSpace);
        const auto b = v.find_last_not_of(kSpace);
        return a == std::string::npos ? std::string{} : v.substr(a, b - a + 1);
    };
    std::string line, section;
    int squadsCrowd = 12, actorsCrowd = 60;  // [ALife] with Crowd Engine loaded
    while (std::getline(in, line)) {
        line = trim(line.substr(0, line.find_first_of(";#")));
        if (line.empty()) continue;
        if (line.front() == '[') {
            section = trim(line.substr(1, line.find(']') - 1));
            continue;
        }
        const auto eq = line.find('=');
        if (eq != std::string::npos && section == "Saves") {
            if (trim(line.substr(0, eq)) == "bAskOnOldSave") g_askOnOldSave = trim(line.substr(eq + 1)) != "0";
            continue;
        }
        if (eq == std::string::npos || (section != "Downed" && section != "Aid" && section != "Alliances" && section != "Vampires" && section != "Politics" && section != "Hunts" && section != "Townsfolk" && section != "Checkpoints" && section != "Interrogation" && section != "Alignment" && section != "Recruitment" && section != "Membership" && section != "Story" && section != "ALife")) continue;
        const std::string key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
        try {
            if (section == "Alliances") {
                if (key == "Enabled") st.alliancesEnabled = std::stoi(value) != 0;
                else if (key == "ChanceScale") st.allianceChanceScale = std::max(0.0f, std::stof(value));
                else if (key == "MaxAllies") st.allianceMaxAllies = std::max(0, std::stoi(value));
                else if (key == "HeatShare") st.allianceHeatScale = std::max(0.0f, std::stof(value));
                else if (key == "JointCrews") st.allianceJointCrews = std::stoi(value) != 0;
                else if (key == "WarAid") st.allianceWarAid = std::stoi(value) != 0;
                continue;
            }
            if (section == "ALife") {  // A-Life: squads on the road graph (docs/DESIGN.md, "A-Life")
                auto& a = st.alife;
                const bool on = std::stoi(value) != 0;
                if (key == "bEnabled") a.enabled = on;
                else if (key == "bOnline") a.online = on;
                else if (key == "bBandits") a.bandits = on;
                else if (key == "bPatrols") a.patrols = on;
                else if (key == "bWarBands") a.warBands = on;
                else if (key == "bTravellers") a.travellers = on;
                else if (key == "bWildlife") a.wildlife = on;
                else if (key == "bDragons") a.dragons = on;
                else if (key == "bRaidParties") a.raidParties = on;
                else if (key == "bRemains") a.remains = on;
                else if (key == "bNamedDeaths") a.namedDeaths = on;
                else if (key == "bAftermath") a.aftermath = on;
                else if (key == "bLastingMembers") a.members = on;
                else if (key == "bLooting") a.looting = on;
                else if (key == "bMidFight") a.midFight = on;
                else if (key == "bCampOwners") a.campOwners = on;
                else if (key == "bSquadMap") a.map = on;
                else if (key == "bMarches") a.marches = on;
                else if (key == "bLandMatters") a.landMatters = on;
                else if (key == "bFactionSafeguards") a.safeguards = on;
                else if (key == "bQuestSurges") a.surges = on;
                else if (key == "bPatrolAnimals") a.animals = on;
                else if (key == "bRiders") a.riders = on;
                else if (key == "bWarRemnants") a.remnants = on;
                else if (key == "bReinforcements") a.reinforce = on;
                else if (key == "bCallsForHelp") a.helpCalls = on;
                else if (key == "bRivalHunters") a.rivals = on;
                else if (key == "bFarSigns") a.farSigns = on;
                else if (key == "bTagAlong") a.tagAlong = on;
                else if (key == "bSquadWork") a.squadWork = on;
                else if (key == "bGathering") a.gathering = on;
                else if (key == "bCampTraders") a.campTraders = on;
                else if (key == "bOwnSquad") a.ownSquad = on;
                else if (key == "iMaxSquads") a.maxSquads = std::clamp(std::stoi(value), 0, 16);
                else if (key == "iMaxActors") a.maxActors = std::clamp(std::stoi(value), 0, 80);
                else if (key == "iMaxSquadsCrowd") squadsCrowd = std::clamp(std::stoi(value), 0, 16);
                else if (key == "iMaxActorsCrowd") actorsCrowd = std::clamp(std::stoi(value), 0, 80);
                else if (key == "fSpawnScale") a.spawnScale = std::clamp(std::stof(value), 0.0f, 5.0f);
                else if (key == "fOnlineRadius") a.onlineRadius = std::clamp(std::stof(value), 0.0f, 12000.0f);
                continue;
            }
            if (section == "Politics") {  // faction politics (docs/DESIGN.md, "Faction politics")
                if (key == "Enabled") st.politics.enabled = std::stoi(value) != 0;
                else if (key == "Live") st.politics.live = std::stoi(value) != 0;
                else if (key == "Rate") st.politics.rate = std::clamp(std::stof(value), 0.0f, 10.0f);
                else if (key.size() > 1 && key[0] == 'b') st.politics.off[key.substr(1)] = std::stoi(value) == 0;
                continue;
            }
            if (section == "Hunts") {  // planned hunts and raids (docs/DESIGN.md, "Hunts and beasts"): one switch each
                auto& h = st.hunts;
                const bool on = key != "Rate" && std::stoi(value) != 0;
                if (key == "Enabled") h.enabled = on;
                else if (key == "GreatHunts") h.greatHunts = on;
                else if (key == "PlayerPrey") h.playerPrey = on;
                else if (key == "Omens") h.omens = on;
                else if (key == "SilverHand") h.silverHand = on;
                else if (key == "CompanionContracts") h.companionContracts = on;
                else if (key == "CircleHunts") h.circleHunts = on;
                else if (key == "Briarhearts") h.briarhearts = on;
                else if (key == "ForswornRaids") h.forswornRaids = on;
                else if (key == "Rate") h.rate = std::max(0.0f, std::stof(value));
                continue;
            }
            if (section == "Townsfolk") {  // more people in the towns (docs/DESIGN.md, "Townsfolk")
                if (key == "Enabled") st.townsfolk.enabled = std::stoi(value) != 0;
                else if (key == "Feuds") st.townsfolk.feuds = std::stoi(value) != 0;
                else if (key == "Density") st.townsfolk.density = gb::densityNamed(value);  // light / normal / busy
                continue;
            }
            if (section == "Checkpoints") {  // the rest of [Checkpoints] is read by checkpoints.cpp
                if (key == "bEnabled") st.checkpointsEnabled = value == "1" || value == "true";
                else if (key == "fStrictness") st.checkpointStrictness = std::clamp(std::stof(value), 0.0f, 2.0f);
                continue;
            }
            if (section == "Interrogation") {
                auto& in = st.intel;
                if (key == "bEnabled") in.enabled = std::stoi(value) != 0;
                else if (key == "fTalkScale") in.talkScale = std::max(0.0f, std::stof(value));
                else if (key == "fLieRate") in.lieScale = std::max(0.0f, std::stof(value));
                else if (key == "fLearnScale") in.learnScale = std::max(0.0f, std::stof(value));
                else if (key == "fFactDays") in.factDays = std::clamp(std::stof(value), 0.5f, 30.0f);
                else if (key == "fWindowScale") in.windowScale = std::clamp(std::stof(value), 0.25f, 4.0f);
                else if (key == "iQuestSlots") in.slots = std::clamp(std::stoi(value), 1, 8);  // GB_Lead00..07 in Grudgeborn.esp
                continue;
            }
            if (section == "Alignment") {
                const bool on = std::stoi(value) != 0;
                if (key == "bEnabled") st.alignment = on;
                else if (key == "bPrices") st.alignPrices = on;
                else if (key == "bSpeech") st.alignSpeech = on;
                else if (key == "bRemarks") st.alignRemarks = on;
                else if (key == "bStance") st.alignStance = on;
                else if (key == "bAreaNotice") st.alignAreaNotice = on;
                continue;
            }
            if (section == "Recruitment") {
                if (key == "bEnabled") st.recruitEnabled = std::stoi(value) != 0;
                else if (key == "fScale") st.recruitScale = std::stof(value);
                else if (key == "iCommonersPerHold") st.commonersPerHold = std::stoi(value);
                continue;
            }
            if (section == "Masks") {
                if (key == "Mode") st.masks = std::clamp(std::stoi(value), 0, 2);
                continue;
            }
            if (section == "Membership") {
                if (key == "bEnabled") st.membershipEnabled = std::stoi(value) != 0;
                else if (key == "bTrials") st.memberTrials = std::stoi(value) != 0;
                else if (key == "bSuccession") st.memberSuccession = std::stoi(value) != 0;
                else if (key == "fJobRate") st.memberJobRate = std::stof(value);
                continue;
            }
            if (section == "Aid") {
                if (key == "Enabled") st.aidEnabled = std::stoi(value) != 0;
                else if (key == "Range") st.aidRangeMetres = std::stof(value);
                else if (key == "PatrolChance") st.patrolChance = std::stof(value);
                continue;
            }
            if (section == "Vampires") {
                auto& v = st.vampires;
                if (key == "Enabled") v.enabled = std::stoi(value) != 0;
                else if (key == "NightHunts") v.nightHunts = std::stoi(value) != 0;
                else if (key == "HomeIntrusion") v.homeIntrusion = std::stoi(value) != 0;
                else if (key == "TurningRate") v.turningRate = std::max(0.0f, std::stof(value));
                else if (key == "HuntRate") v.huntRate = std::max(0.0f, std::stof(value));
                else if (key == "Followers") v.followers = std::stoi(value) != 0;
                continue;
            }
            if (section == "Story") {
                if (key == "Enabled") st.playerStory = std::stoi(value) != 0;
                else if (key == "Deeds") st.storyDeeds = std::stoi(value) != 0;
                else if (key == "DeedsMax") st.storyDeedsMax = std::max(1, std::stoi(value));
                continue;
            }
            if (key == "DownedMode") st.downedMode = std::stoi(value);
            else if (key == "YieldChanceScale") st.yieldChanceScale = std::stof(value);
            else if (key == "NemesisChance") st.downedNemesisChance = std::clamp(std::stof(value) / 100.0f, 0.0f, 1.0f);
            else if (key == "GrudgeChance") st.downedGrudgeChance = std::clamp(std::stof(value) / 100.0f, 0.0f, 1.0f);
            else if (key == "MaxHostiles") st.downedMaxHostiles = std::stoi(value);
            else if (key == "CooldownMinutes") st.downedCooldownMinutes = std::stof(value);
            else if (key == "DemandSurrender") st.demandSurrender = std::stoi(value) != 0;
            else if (key == "SurrenderHealth") st.surrenderHealth = std::clamp(std::stof(value) / 100.0f, 0.0f, 1.0f);
            else if (key == "SurrenderScale") st.surrenderScale = std::max(0.0f, std::stof(value));
        } catch (const std::exception&) {
            spdlog::warn("ini: bad value for {}: {}", key, value);
        }
    }
    if (GetModuleHandleW(L"CrowdEngine.dll")) {  // it lifts the engine's limits on crowds (docs/CROWD_ENGINE_COMPAT.md)
        st.alife.maxSquads = std::max(st.alife.maxSquads, squadsCrowd);
        st.alife.maxActors = std::max(st.alife.maxActors, actorsCrowd);
    }
    spdlog::info("ini: A-Life {} (in the game {}), at most {} squads and {} actors; lasting men {}, looting {}, half-fought fights {}, camp owners {}, map {}", st.alife.enabled,
                 st.alife.online, st.alife.maxSquads, st.alife.maxActors, st.alife.members, st.alife.looting, st.alife.midFight, st.alife.campOwners, st.alife.map);
    spdlog::info("ini: DownedMode {}, YieldChanceScale {}, MaxHostiles {}, CooldownMinutes {}", st.downedMode, st.yieldChanceScale, st.downedMaxHostiles,
                 st.downedCooldownMinutes);
    spdlog::info("ini: a nemesis goes down {:.0f}% of the time, an old grudge {:.0f}%", st.downedNemesisChance * 100, st.downedGrudgeChance * 100);
    spdlog::info("ini: DemandSurrender {}, at {:.0f}% health, scale {}", st.demandSurrender, st.surrenderHealth * 100, st.surrenderScale);
    spdlog::info("ini: Aid {}, Range {}, PatrolChance {}", st.aidEnabled, st.aidRangeMetres, st.patrolChance);
    spdlog::info("ini: Alliances {}, ChanceScale {}, MaxAllies {}, HeatShare {}, JointCrews {}, WarAid {}", st.alliancesEnabled, st.allianceChanceScale,
                 st.allianceMaxAllies, st.allianceHeatScale, st.allianceJointCrews, st.allianceWarAid);
    spdlog::info("ini: Vampires {}, NightHunts {}, HomeIntrusion {}, TurningRate {}, HuntRate {}, Followers {}", st.vampires.enabled, st.vampires.nightHunts,
                 st.vampires.homeIntrusion, st.vampires.turningRate, st.vampires.huntRate, st.vampires.followers);
    spdlog::info("ini: Politics {}, Live {}, Rate {}, {} behaviours off", st.politics.enabled, st.politics.live, st.politics.rate,
                 std::ranges::count_if(st.politics.off, [](const auto& kv) { return kv.second; }));
    spdlog::info("ini: Hunts {} (great {}, prey {}, omens {}, silver hand {}, contracts {}, circle {}, briarhearts {}, raids {}), Rate {}", st.hunts.enabled,
                 st.hunts.greatHunts, st.hunts.playerPrey, st.hunts.omens, st.hunts.silverHand, st.hunts.companionContracts, st.hunts.circleHunts,
                 st.hunts.briarhearts, st.hunts.forswornRaids, st.hunts.rate);
    spdlog::info("ini: Townsfolk {} ({})", st.townsfolk.enabled, gb::toString(st.townsfolk.density));
    spdlog::info("ini: Interrogation {}, TalkScale {}, LieRate {}, FactDays {}, WindowScale {}, QuestSlots {}", st.intel.enabled, st.intel.talkScale,
                 st.intel.lieScale, st.intel.factDays, st.intel.windowScale, st.intel.slots);
    spdlog::info("ini: Alignment {}, prices {}, speech {}, remarks {}, stance {}, area notice {}", st.alignment, st.alignPrices, st.alignSpeech,
                 st.alignRemarks, st.alignStance, st.alignAreaNotice);
    spdlog::info("ini: Recruitment {}, Scale {}, CommonersPerHold {}", st.recruitEnabled, st.recruitScale, st.commonersPerHold);
    spdlog::info("ini: Membership {}, Trials {}, Succession {}, JobRate {}", st.membershipEnabled, st.memberTrials, st.memberSuccession, st.memberJobRate);
    spdlog::info("ini: Story {}, Deeds {}, DeedsMax {}", st.playerStory, st.storyDeeds, st.storyDeedsMax);
}

std::int64_t NowHour() {
    auto* cal = RE::Calendar::GetSingleton();
    return gb::fromSkyrimHours(cal ? cal->GetHoursPassed() : 0.0f);
}

// Outfits from DLC or Creation Club content that isn't loaded are dropped (with their camps) before any world exists.
void DropMissingContent() {
    auto& s = S();
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh) return;
    std::vector<std::string> dropped;
    std::erase_if(s.data.outfits, [&](const gb::OutfitDef& def) {
        const auto& req = def.outfit.requiresPlugin;
        if (req.empty() || dh->LookupLoadedModByName(req) || dh->LookupLoadedLightModByName(req)) return false;
        dropped.push_back(def.outfit.key + " (needs " + req + ")");
        return true;
    });
    for (std::size_t i = 0; i < s.data.camps.size();) {
        const bool orphan = !s.data.campHolders[i].empty() &&
                            std::ranges::none_of(s.data.outfits, [&](const gb::OutfitDef& d) { return d.outfit.key == s.data.campHolders[i]; });
        if (orphan) {
            s.data.camps.erase(s.data.camps.begin() + static_cast<std::ptrdiff_t>(i));
            s.data.campHolders.erase(s.data.campHolders.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
    for (const auto& d : dropped) spdlog::info("data: dropped {}", d);
    gear::PrepareData(s.data.gear);  // lines cut at missing masters; each line's runtime forms
    spdlog::info("data: {} outfits in play", s.data.outfits.size());
    beasts::AddFromLoadOrder(s.data.jobs);
    for (const auto& d : s.data.outfits)  // whose camps we can people for a job
        if (camps::SpawnBaseFor(d.outfit.key)) s.data.jobs.spawnable.insert(d.outfit.key);
    s.sim = gb::makeNativeSimulation(*s.game, s.data, s.settings);  // no world exists yet: rebuild on the trimmed data
}

void StartNewWorld(const char* why) {
    auto& s = S();
    if (!s.dataOk) return;
    const auto seed = static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    s.sim->newWorld(seed, NowHour());
    s.worldReady = true;
    ticker::ResetClock();
    travel::Reset();
    letters::Reset();
    news::ResetSession();
    xray::OnWorldReady();
    ui::Reset();
    spdlog::info("world: new ({}) - {}", why, s.sim->summary());
}

// A save from before Grudgeborn was installed (its co-save has no Grudgeborn record at all): ask before a world is built
// into it (user, 2026-12-13: "you should get menu which either let's you go back to main menu to start a new or attempt
// to adapt those session with grudgeborn info"). Adapt = what such a load always did: a new world now, and the
// catch-ups that read the save (player story deeds already done, crime stats, membership...) run as on any old save.
// Main menu = the Journal's "Quit to main menu"; no world is built and nothing is written to this save.
// A save made with Grudgeborn but without a world (data failed then) is not asked about: a world starts as before.
// [Saves] bAskOnOldSave=0 = never ask, always adapt.
// A load that failed is not asked about either: Alternate Perspective's new game first tries to load its bundled
// "Cleanest Save" (APStartCell), which fails on LoreRim (PostLoadGame success=false), and the real NewGame follows
// seconds later (2026-12-15 log: the box came up for a new game). A new game also closes a box still on screen.
std::uint32_t g_loads = 0;  // a newer load makes an old prompt's answer moot
bool g_asking = false;      // the old-save box is on screen

class OldSaveAnswer final : public RE::IMessageBoxCallback {
public:
    explicit OldSaveAnswer(std::uint32_t load) : load_(load) {}
    void Run(std::uint8_t button) override {
        const auto load = load_;
        // after the box has closed, on the main thread
        if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask([load, button] { Answer(load, button); });
    }

private:
    static void Answer(std::uint32_t load, std::uint8_t button) {
        auto& s = S();
        g_asking = false;
        if (load != g_loads || s.worldReady) return;
        if (button == 1) {
            spdlog::info("old save: back to the main menu (no world built)");
            if (auto* main = RE::Main::GetSingleton()) main->resetGame = true;
            return;
        }
        StartNewWorld("old save adapted");
    }
    std::uint32_t load_;
};

void AskAboutOldSave() {
    const auto load = g_loads;
    spdlog::info("old save: made before Grudgeborn was installed - asking");
    RE::BSString body(
        "Grudgeborn\n\n"
        "This save was made before Grudgeborn was installed.\n\n"
        "Adapt it: Grudgeborn builds its living world - factions, leaders, feuds and rivals - around this playthrough "
        "and reads what you have already done from the save where it can.\n\n"
        "Or go back to the main menu and start a new game for the whole story from the beginning.");
    RE::BSTArray<RE::BSString> buttons;
    buttons.push_back(RE::BSString("Adapt this save"));
    buttons.push_back(RE::BSString("Main menu"));
    RE::BSTSmartPointer<RE::IMessageBoxCallback> cb(new OldSaveAnswer(load));
    RE::MessageBoxMenu::Create(body, cb, 0, 25, 4, buttons);
    g_asking = true;
}

void OnMessage(SKSE::MessagingInterface::Message* msg) {
    auto& s = S();
    switch (msg->type) {
    case SKSE::MessagingInterface::kPostLoad:
        ui::ListenToReaders();
        break;
    case SKSE::MessagingInterface::kDataLoaded:
        if (s.dataOk) {
            DropMissingContent();
            factions::Resolve(s.data);
            events::Install();
            reputation::Install();
            letters::Install();
            news::Install();
            xray::Install();
            camps::Install();
            ui::Install();
            // Faces and figures for the menu: Phantasm portraits, live views and stored stills (mod-197470-compat).
            ui::SetPortraitSource(portraits::ImageUrl, portraits::Seen);
            ui::SetSketchSource(portraits::Sketches);
            ui::SetBeastSource(beasts::Sketch);
            ui::SetFigureSource({ .show = liveview::Show,
                .open = [](std::string_view sl, std::uint32_t p, std::uint32_t w, std::uint32_t h, bool faceOn, bool known) {
                    return liveview::OpenPerson(sl, p, w, h, { .faceOn = faceOn, .known = known, .glow = sl == "you" }); },
                .stage = liveview::SetStage, .close = liveview::Close, .orbit = liveview::Orbit, .zoom = liveview::Zoom,
                .still = [](std::uint32_t p, bool known) -> std::optional<ui::FigureStill> {
                    auto f = portraits::FigureFor(p, known);
                    if (!f) return std::nullopt;
                    return ui::FigureStill{ f->url, f->width, f->height, f->standingPx, f->silhouette, f->top, f->bottom, f->left, f->right, f->turns }; },
                .coming = liveview::Coming, .turns = portraits::Turns });
            liveview::SetStatusSink(ui::FigureStatus);
            liveview::Prepare();
            facepaint::Prepare();
            defeat::Install();
            gear::Install();
            jobs::Install();
            jobfield::Install();
            alignment::Install();
            actions::Install();
            witness::Install();
            planned::Install();
            raids::Install();
            checkpoints::Install();
            membership::Install();
            ticker::Start();
        }
        othernames::Connect();  // optional: NPCs Names Distributor
        severed::Connect();   // optional: Next-Gen Decapitations, Dismembering Framework
        scars::Connect();     // optional: Procedural Combat Scars' API; logs and does nothing without it
        phantasm::Connect();  // optional; logs and does nothing when Phantasm.dll is absent
        liveview::Register();
        break;
    case SKSE::MessagingInterface::kSaveGame:  // bodies that only the menu needs are never written
        liveview::LetGo();
        break;
    case SKSE::MessagingInterface::kPreLoadGame:  // before the save's own timescale and controls come in
        skyshot::End();
        intro::End();
        break;
    case SKSE::MessagingInterface::kNewGame:
        ++g_loads;  // an old-save box still up has nothing left to ask: close it (its answer is moot now)
        if (std::exchange(g_asking, false)) {
            spdlog::info("old save: a new game started - the box is closed");
            if (auto* q = RE::UIMessageQueue::GetSingleton()) q->AddMessage(RE::MessageBoxMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide, nullptr);
        }
        phantasm::OnGameLoad();
        liveview::Reset();
        alignment::Reset();
        StartNewWorld("new game");
        defeat::OnGameLoaded();
        break;
    case SKSE::MessagingInterface::kPostLoadGame:
        // The co-save's load callback has run by now.
        phantasm::OnGameLoad();
        liveview::Reset();
        alignment::Reset();
        ++g_loads;
        if (msg->data == nullptr) {  // the load failed: nothing was loaded (data is the success flag)
            spdlog::info("world: a load failed - no world, no question (a new game may follow)");
            break;
        }
        if (!s.loadedFromSave && s.dataOk && g_askOnOldSave && !s.savedWithUs) AskAboutOldSave();
        else if (!s.loadedFromSave) StartNewWorld("save without a Grudgeborn world");
        else {
            s.worldReady = true;
            ticker::ResetClock();
            letters::Reset();
            news::ResetSession();
            xray::OnWorldReady();
            ui::Reset();
            spdlog::info("world: loaded - {}", s.sim->summary());
        }
        defeat::OnGameLoaded();
        break;
    default: break;
    }
}

}  // namespace

void ApplySettings() {
    auto& s = S();
    LoadIni(s.settings);
    gear::LoadSettings();
    nightcrimes::LoadSettings(s.settings.night);
    raids::LoadSettings(s.settings.raids);
    kidnap::LoadSettings(s.settings.kidnap);
    minds::LoadSettings(s.settings.minds);
    street::LoadSettings(s.settings.street);
    intro::LoadSettings();
    voice::LoadSettings();
    traits::LoadSettings();
    secondwind::LoadSettings();
    checkpoints::LoadSettings();
    letters::LoadSettings();
    defeat::LoadConfig(s.data.defeat);
    defeat::ModeChanged();
    if (s.sim) s.sim->applySettings(s.settings, s.data.defeat);
}

}  // namespace grudge

SKSEPluginLoad(const SKSE::LoadInterface* skse) {
    SKSE::Init(skse);
    grudge::SetupLog();
    auto& s = grudge::S();
    spdlog::info("Grudgeborn {} loaded, runtime {}", SKSE::PluginDeclaration::GetSingleton()->GetVersion().string("."), skse->RuntimeVersion().string());

    // Data next to the DLL: Data/SKSE/Plugins/Grudgeborn/*.json
    try {
        s.data = gb::loadWorldData("Data/SKSE/Plugins/Grudgeborn");
        s.dataOk = true;
        grudge::defeat::LoadConfig(s.data.defeat);
        spdlog::info("data: {} outfits, {} camps", s.data.outfits.size(), s.data.camps.size());
    } catch (const std::exception& e) {
        spdlog::error("data: {} - Grudgeborn stays off", e.what());
    }
    grudge::LoadIni(s.settings);
    grudge::xray::LoadSettings();
    grudge::ui::LoadSettings();
    grudge::gear::LoadSettings();
    grudge::phantasm::LoadSettings();
    grudge::nightcrimes::LoadSettings(s.settings.night);
    grudge::raids::LoadSettings(s.settings.raids);
    grudge::kidnap::LoadSettings(s.settings.kidnap);
    grudge::minds::LoadSettings(s.settings.minds);
    grudge::street::LoadSettings(s.settings.street);
    s.game = grudge::people::MakeGameApi();
    s.sim = gb::makeNativeSimulation(*s.game, s.data, s.settings);
    spdlog::info("simulation backend: {}", s.sim->backendName());

    SKSE::GetMessagingInterface()->RegisterListener(grudge::OnMessage);
    grudge::persistence::Register();
    return true;
}
