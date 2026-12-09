# Using enRAGE's source, if its author agrees

enRAGE (RDR2, by nicklovin99) is a C# .NET Framework 4.8 script on ScriptHookRDR2DotNet. Its Nexus
permissions allow converting it to other games with credit. They also say to **ask first** before
modifying it with generative AI and before making forks. So nothing from it is used until he answers.

## Why the code is split the way it is

```
 Skyrim (plugin/)  ──GameEvent / PlayerState──▶  Simulation  ──SpawnRequest / notify──▶  GameApi (plugin/)
                                                   ▲
                                 NativeSimulation (core/, ours)   or   another backend
```

- The plugin never touches `World` directly. It only calls `gb::Simulation` (`core/include/gb/backend.h`).
- The simulation reaches the game only through `gb::GameApi`: notify, rename, spawn, log.
- Everything that crosses is plain data (ids, strings, enums), so it can cross a language boundary too.
- Tuning numbers live in `core/src/rules.h`, and systems live in their own files: grudges and
  encounters in `world.cpp`, everyday life and shake-ups in `world_sim.cpp`, wars in `world_wars.cpp`.

## Route A: port his rules into the C++ core

The usual route for a Skyrim mod. For each enRAGE system:

1. Find the matching file here (the table below).
2. Replace our rule with his: the numbers in `rules.h`, the logic in the system's file.
3. Extend `sim_test` so the behaviour is checked headless.
4. Credit him in the file header and in the README.

| enRAGE system (from its feature list) | Here |
|---|---|
| Strangers' score, breaking point, hate levels, masks | `World::recordOffense`, `updateHate`, `rules::offenseWeight/breakingPoint` |
| Temper, traits, quirks, needs, stress, goals | `Person`, `World::createPerson`, `needsAndStress` |
| Life stories in game years | `core/src/history.cpp` |
| Outfits, ranks, shake-ups, lore leaders | `Outfit`, `World::shakeup/fillSeat`, `untouchable` |
| Notoriety | `Outfit::playerHeat`, `notoriety()`, `rules::killHeat` |
| Relations, grievances, flashpoints, wars, heat, truces | `core/src/world_wars.cpp` |
| Encounters and tension | `World::pollEncounter`, `rules::tensionPerHour/crewSize` |
| Chronicle | `World::log`, `ChronicleEntry` |
| Interrogation, routines, funerals, camps, treasuries, supply wagons, newspaper, telegrams, reputation, X-ray log | not written yet: new files, same pattern |

## Route B: run his C# simulation as it is

If he'd rather it stay one codebase, add a backend that hosts the .NET runtime inside the SKSE
plugin (CLR hosting through `ICLRRuntimeHost` for .NET Framework, or `hostfxr` for modern .NET).
That backend implements `gb::Simulation` by calling into his assembly, and gives his code a `GameApi`
in place of the RDR2 natives it calls through ScriptHookRDR2DotNet. The Skyrim plugin doesn't change.
This is more work up front and depends on how cleanly his game-agnostic logic is separated from
his RDR2 calls. Decide once the source is in hand.

## Save format

Our world is one JSON blob in the SKSE co-save (`plugin/src/persistence.cpp`), and a readable copy
goes to `Documents/My Games/Skyrim Special Edition/SKSE/Grudgeborn_lastworld.json`. A different
backend saves its own blob through the same `Simulation::save/load`.
