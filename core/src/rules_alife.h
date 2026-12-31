#pragma once
// Tuning numbers for A-Life (world_alife.cpp, docs/DESIGN.md "A-Life"). Distances are game units (a cell is 4096,
// a metre about 70); times are game hours unless named days.
namespace gb::rules::alife {

// Moving
constexpr float kWalkUnitsPerSecond = 80.0f;    // an NPC walking (real seconds): offline squads walk as far as online
constexpr float kDefaultSecondsPerHour = 180.0f;  // timescale 20, until the game tells the sim its own
constexpr float kRoadFactor = 1.0f;             // speed on a road edge
constexpr float kGapFactor = 0.9f;              // ...a short break in a road
constexpr float kLinkFactor = 0.75f;            // ...from a site or the wilds onto a road
constexpr float kWildFactor = 0.6f;             // ...across the wilds
constexpr float kStepHours = 0.25f;             // the hourly round moves squads in steps this long (fights between)
constexpr int kPathCacheMax = 20000;            // A* gives up past this many nodes expanded

// Online and offline
constexpr float kOnlineRadius = 7500.0f;        // inside the loaded grid (uGridsToLoad 5) from anywhere in the cell
constexpr float kOfflineRadius = 9500.0f;       // ...and out again beyond this (hysteresis)
constexpr int kRefuseRetryHours = 1;            // the game could not place a squad (in view): ask again after this
constexpr float kWaypointAhead = 2500.0f;       // an online squad's leader walks to a point at least this far ahead

// Fights
constexpr float kHostileRelation = -40.0f;      // outfits this bitter fall on each other's squads (wars always do)
constexpr float kFightRange = 1800.0f;          // hostile squads this close may fight
constexpr float kAttackRatio = 0.8f;            // a squad attacks when its strength is at least this share of the other's
constexpr float kPredatorRatio = 1.2f;          // beasts only fall on what they outweigh
constexpr float kEscapeChance = 0.45f;          // travellers who are not attacked outright slip away
constexpr int kRounds = 3;
constexpr float kDamage = 0.55f;                // health dealt per round per point of strength (spread over the foe)
constexpr float kRoutShare = 0.45f;             // a side below this share of its strength at the start breaks and runs
constexpr float kMoraleLoss = 0.35f;            // morale lost by the side that broke
constexpr float kMoraleRegain = 0.08f;          // per hour at home
constexpr int kFightCooldown = 3;               // hours before the same squad fights again
constexpr int kRemainsDays = 3;                 // bodies of an offline fight lie this long
constexpr float kNamedDeathChance = 0.15f;      // one of an outfit squad's dead is a named man of its hold (wars: 0.22)
constexpr float kNamedGuardChance = 0.04f;      // ...of a hold's guards: the few the player knows by name, rarely lost
constexpr int kNamedGuardDays = 4;              // ...and at most one named guard of a hold in this many days
// Aftermath (INI bAftermath): what an off-screen event leaves for the player to find
constexpr int kBonesDays = 60;                  // a dragon brought down off-screen: its bones lie this long
constexpr int kSmokeHours = 24;                 // a dragon's kill still smoulders this long after the fight
constexpr float kScavengerChance = 0.4f;        // the fresh dead of men draw scavengers (wolves) to the spot
constexpr int kScavengerHours = 48;             // scavengers only at dead this fresh
constexpr int kScavengersMax = 3;
constexpr int kChroniclePerDay = 6;             // A-Life lines in the chronicle per day (the rest are not news)

// Goals (weights; each is multiplied by what the squad sees)
constexpr float kHold = 1.0f;
constexpr float kWatch = 0.9f;                  // bandits sitting on a road near their camp
constexpr float kWatchRange = 22000.0f;
constexpr int kWatchHoursMin = 4, kWatchHoursMax = 10;
constexpr float kTake = 0.6f;                   // bandits moving into an empty camp
constexpr float kTakeRange = 60000.0f;
constexpr float kPatrol = 1.4f;                 // guards walking to another town or fort of their hold
constexpr float kClear = 0.5f;                  // guards clearing a bandit camp near the roads
constexpr float kClearRange = 45000.0f;
constexpr float kClearOdds = 1.25f;             // ...only when they outweigh the garrison by this
constexpr float kRoam = 1.0f;                   // war bands and beasts wandering their ground
constexpr float kRoamRange = 30000.0f;          // war bands
constexpr float kLairRange = 16000.0f;          // beasts roam this far from their lair
constexpr int kRoamHoursMin = 2, kRoamHoursMax = 6;
constexpr float kHunt = 1.6f;                   // beasts going after weaker squads nearby
constexpr float kHuntRange = 14000.0f;
constexpr float kReturnHealth = 0.5f;           // below this average health a squad goes home
constexpr float kReturnMorale = 0.4f;
constexpr int kHoldHoursMin = 4, kHoldHoursMax = 14;
constexpr float kTravelMax = 160000.0f;         // travellers go to a town at most this far

// Fights that take a while (bMidFight), loot and its sale (bLooting), captured camps (bCampOwners)
constexpr double kRoundHours = 0.25;            // a round of an off-screen fight
constexpr double kRoundHoursNear = 0.75;        // ...this near the player: he can still walk into it
constexpr float kBattleNear = 25000.0f;
constexpr int kSellWorth = 120;                 // loot worth this much is taken to a fence
constexpr float kSell = 1.6f;
constexpr float kFenceMin = 5000.0f;            // outlaws sell on a road this far outside a town ...
constexpr float kFenceMax = 14000.0f;           // ...at most this far
constexpr float kSellShare = 0.5f;              // of what it is worth
constexpr int kNotablePerDay = 2;                // sales, men of fame and taken camps told a day over the fights' cap
constexpr int kSellNews = 250;                  // a sale this big gets about
constexpr int kLootPerMan = 6;                  // pieces one man will carry
constexpr float kCapture = 0.2f;                // a war band taking a bandit camp for its own
constexpr int kRespawnDays = 10;                // the game brings a cleared camp's own occupants back after this
constexpr int kGarrison = 4;                    // men left in a camp won in a war
constexpr int kFameKills = 5;                   // a man's name gets about at this many kills, and each this many more

// What the player knows of the squads (world_squadmap.cpp)
constexpr int kWasHours = 8;                    // a rumour says where they were up to this long ago
constexpr int kSeenHours = 24;                  // what he saw himself fades from the map over this
constexpr int kToldHours = 48;                  // ...what his own side or a prisoner told him
constexpr int kRumourHours = 72;                // ...what an innkeeper or a traveller said
constexpr float kRumourRadius = 14000.0f;       // how vague a rumour is
constexpr float kGuardRadius = 7000.0f;
constexpr float kTravellerRange = 45000.0f;     // travellers tell of what is this near their road
constexpr int kAskAgainHours = 12;              // the same guard has nothing new before this

// Population
constexpr int kEmptyDaysMin = 3, kEmptyDaysMax = 7;  // a cleared camp stands empty this long
constexpr float kSeedShare = 0.6f;              // a new world (or an older save) starts with this share of each cap
constexpr int kRidersMost = 3;                  // a patrol of more goes on foot
constexpr float kRideSpeed = 1.7f;              // times walking, off-screen
constexpr float kAnimalPower = 0.6f;            // a dog's worth in a fight
constexpr int kRemnantMen = 10, kRemnantCap = 14, kRemnantMoney = 400;  // what a beaten army shrinks to, for good
constexpr int kMaxSquads = 400;                 // in all, every world
constexpr float kHealPerDay = 0.15f;            // members at home heal this much a day
constexpr int kTravellerDays = 4;               // travellers are on the roads this long, then go home for good (gone)
constexpr int kTravellerStayMin = 4;            // hours they stay in a town they reached before setting out again
constexpr int kTravellerStayMax = 16;

// Raid parties (world_raids.cpp's planned raids, marched on the graph)
constexpr int kRaidLeadHours = 6;               // set out this many hours more than the road needs
constexpr int kRaidPartyMax = 10;               // men in the party (the raid's own count can be larger)
constexpr float kRaidBrokenShare = 0.5f;        // cut down to this share on the road: the raid falls through

// Marches: a war band sets out to take a camp and keep it (world_squadwar.cpp, INI bMarches)
constexpr float kMarchChance = 0.5f;            // a day, across Skyrim (times [Raids] fRate); one at a time in a world
constexpr float kMarchRange = 130000.0f;        // from the band's camp to the one it goes for
constexpr float kMarchMin = 12000.0f;
constexpr float kMarchGather = 5000.0f;         // they gather this far short of it until the hour
constexpr float kMarchNear = 14000.0f;          // further off than this when the hour is past: they never came
constexpr int kMarchSpare = 3;                  // hours to spare on the road
constexpr int kMarchMenMin = 3;
constexpr float kMarchGuard = 0.75f;            // how much of a camp's guard a march finds at its posts: it strikes before dawn
constexpr float kMarchBroken = 0.5f;            // cut down to this share on the road: they turn back
constexpr int kLandOver = 3;                    // nobody marches for more than this many camps over what he began with
constexpr float kLandFloor = 0.5f;              // ...nor takes one from whoever would be left with less than this share of his
// Land (INI bLandMatters)
constexpr float kLandRecruit = 0.08f;           // a day per camp won, up to ...
constexpr float kLandRecruitMax = 0.25f;
constexpr int kLandMenPer = 2, kLandMenMax = 6; // men over the usual most, per camp won and in all
constexpr int kLandCost = 100;                  // septims for one more man
constexpr float kLandLeave = 0.06f;             // a day per camp lost: a man goes
constexpr float kLandLeaveMax = 0.18f;
constexpr float kLandKeep = 0.4f;               // ...but never below this share of the usual most
constexpr int kLandNewsDays = 14;
// Fights draw others in (INI bReinforcements)
constexpr float kHelpRange = 9000.0f;           // friends this near hear it
constexpr float kHelpRangeNear = 20000.0f;      // ...near the player, where a fight takes longer
constexpr float kHelpChance = 0.7f;
constexpr int kHelpMost = 2;                    // squads for one side
constexpr float kHelpJoin = 2600.0f;            // this near they are in it
constexpr int kHelpRounds = 2;                  // it goes on this much longer
constexpr float kCarrionRange = 14000.0f;       // wolves and robbers this near the dead come to them
constexpr float kCarrionChance = 0.6f;
constexpr int kCarrionHoursMin = 2, kCarrionHoursMax = 5;

// Calls for help (INI bCallsForHelp, world_squadmeet.cpp)
constexpr float kCallMin = 9500.0f, kCallMax = 48000.0f;  // the fight is this far from the player
constexpr int kCallQuiet = 40;                  // hours between two calls
constexpr int kCallOdds = 45;                   // of 100 fights that could, this many send someone
constexpr double kCallHours = 3.0;              // they hold out this long once he has said he will come
constexpr double kCallWaits = 0.75;             // ...and this long while he is being asked
constexpr float kCallFavour = 10.0f, kCallNoShow = 4.0f;
constexpr int kCallGoldMin = 40, kCallGoldMax = 120;
// Rival hunters (INI bRivalHunters)
constexpr float kRivalChance = 0.22f;           // a day, while there is work of his somebody else could do
constexpr int kRivalAfter = 24;                 // hours after he took it
constexpr int kRivalLeft = 36;                  // ...and with at least this many left
constexpr int kRivalAskMin = 10, kRivalAskMax = 26;  // they ask about in town first (talk of them gets round)
constexpr float kRivalFar = 25000.0f;           // from a town at least this far off, when there is one
constexpr int kRivalWorkMin = 3, kRivalWorkMax = 7;  // hours at the spot
constexpr int kRivalWaits = 12;                 // ...for the player, when they agreed to share
constexpr float kRivalNear = 12000.0f;          // with the player this near nothing is settled off-screen
constexpr float kRivalWins = 0.65f;
constexpr float kRivalShare = 0.6f;             // of the pay: the player's, shared
constexpr float kRivalAlone = 0.4f;             // ...and when they did it without him
constexpr float kRivalPrice = 0.5f;             // the proof, bought off them
constexpr float kRivalScare = 0.3f, kRivalScarePerLevel = 0.01f, kRivalScareMax = 0.75f;
constexpr float kHail = 1100.0f;                // this near they speak to him
// Signs from afar (INI bFarSigns)
constexpr float kHeardMin = 6000.0f, kHeardMax = 20000.0f;
constexpr int kSmokeStackHours = 30;            // a burnt camp smokes this long

// Living among them (world_squadlife.cpp)
constexpr float kTagRoad = 6000.0f;             // INI bTagAlong: they must have this much road left
constexpr float kTagNear = 9000.0f;             // the player is still with them
constexpr double kTagApart = 1.5;               // hours out of their sight, and they go on without him
constexpr float kTagFavour = 3.0f;
constexpr float kEscortRoad = 20000.0f;         // travellers pay for company on a road this long
constexpr int kEscortPay = 30;
constexpr float kEscortPer = 700.0f;            // a septim more per this many units
constexpr float kWorkRange = 70000.0f;          // INI bSquadWork
constexpr int kWorkPay = 180, kWorkPayMan = 60, kWorkDays = 5;
constexpr float kLostMin = 9000.0f, kLostMax = 24000.0f;
constexpr int kLostPay = 260, kLostDays = 3;
constexpr float kLostDead = 0.4f;               // of the pay, for word that he is dead
constexpr float kGather = 1.6f;                 // INI bGathering: weight against their other business
constexpr float kGatherRange = 40000.0f;
constexpr int kGatherHoursMin = 3, kGatherHoursMax = 7;
constexpr float kGoodsPrice = 1.2f;             // what they ask for it
constexpr float kRuinDeath = 0.06f;             // one of them does not come out
constexpr float kFindChance = 0.2f;             // a day, while there is none
constexpr int kFindDays = 6;
constexpr float kFindRange = 110000.0f, kFindGo = 0.35f;
constexpr int kTraderDays = 3;                  // INI bCampTraders: after so long in new hands
constexpr float kTraderChance = 0.3f;           // a day
constexpr int kMusterMen = 5, kMusterGold = 250, kMusterDays = 4;  // INI bOwnSquad
constexpr float kMusterLost = 6.0f;
constexpr float kFollowSpeed = 1.8f;            // catching up with the player off-screen
constexpr float kFollowNear = 700.0f, kFollowRun = 1400.0f;

// Wildlife
constexpr int kHibernateFirstMonth = 11;        // Evening Star (calendar.h: 0 = Morning Star) ...
constexpr int kHibernateLastMonth = 1;          // ... through Sun's Dawn: bears keep to their dens
constexpr int kHibernateHours = 24;             // a hibernating bear wakes to look about once a day

// Dragons (only once Dragon Rising, MQ104, is done)
constexpr float kDragonRoamRange = 70000.0f;    // how far from its lair a dragon flies to a road or a town
constexpr float kDragonTownShare = 0.3f;        // of its flights, this share go over a town or settlement
constexpr float kDragonHuntRange = 40000.0f;    // squads this close are prey
constexpr float kDragonHunt = 1.2f;             // weight of hunting a squad it can see
constexpr int kDragonRestHoursMin = 12;         // at its lair between flights
constexpr int kDragonRestHoursMax = 36;

}  // namespace gb::rules::alife
