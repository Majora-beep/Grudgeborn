cmake_minimum_required(VERSION 3.26)
project(Grudgeborn VERSION 0.2.5.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(nlohmann_json CONFIG REQUIRED)

# ---------------------------------------------------------------------------
# core: the living-world simulation. Knows nothing about Skyrim or SKSE, so it
# builds and runs headless (tests/sim_test.cpp) and could host other games.
# ---------------------------------------------------------------------------
add_library(gb_core STATIC
    core/src/rng.cpp
    core/src/calendar.cpp
    core/src/names.cpp
    core/src/history.cpp
    core/src/world.cpp
    core/src/world_sim.cpp
    core/src/world_wars.cpp
    core/src/world_alliances.cpp
    core/src/alliance_load.cpp
    core/src/serialize.cpp
    core/src/data_load.cpp
    core/src/native_sim.cpp
    core/src/world_quests.cpp
    core/src/world_mercy.cpp
    core/src/world_leads.cpp
    core/src/world_kit.cpp
    core/src/notices.cpp
    core/src/world_favors.cpp
    core/src/world_followers.cpp
    core/src/world_reputation.cpp
    core/src/world_powers.cpp
    core/src/world_letters.cpp
    core/src/news.cpp
    core/src/book_text.cpp
    core/src/xray.cpp
    core/src/world_xray.cpp
    core/src/world_taunts.cpp
    core/src/voice.cpp
    core/src/sketch.cpp
    core/src/world_titles.cpp
    core/src/world_chain.cpp
    core/src/world_comeback.cpp
    core/src/world_threats.cpp
    core/src/world_shame.cpp
    core/src/world_traits.cpp
    core/src/world_camps.cpp
    core/src/world_carts.cpp
    core/src/world_minds.cpp
    core/src/world_lives.cpp
    core/src/world_feuds.cpp
    core/src/world_street.cpp
    core/src/world_rites.cpp
    core/src/world_standoffs.cpp
    core/src/world_collect.cpp
    core/src/world_travel.cpp
    core/src/world_wipeout.cpp
    core/src/world_lore.cpp
    core/src/ui.cpp
    core/src/game_settings.cpp
    core/src/ui_views.cpp
    core/src/world_defeat.cpp
    core/src/defeat_data.cpp
    core/src/world_title.cpp
    core/src/renown_data.cpp
    core/src/gear_data.cpp
    core/src/world_gear.cpp
    core/src/world_levels.cpp
    core/src/jobs_load.cpp
    core/src/checkpoint_load.cpp
    core/src/world_checkpoints.cpp
    core/src/alignment_load.cpp
    core/src/world_alignment.cpp
    core/src/world_jobs.cpp
    core/src/world_notices.cpp
    core/src/world_plans.cpp
    core/src/night_load.cpp
    core/src/world_intel.cpp
    core/src/world_planned.cpp
    core/src/world_witness.cpp
    core/src/world_public.cpp
    core/src/world_nightcrimes.cpp
    core/src/vampire_load.cpp
    core/src/world_vampires.cpp
    core/src/text.cpp
    core/src/politics_load.cpp
    core/src/world_politics.cpp
    core/src/raids_load.cpp
    core/src/world_raids.cpp
    core/src/world_battles.cpp
    core/src/alife_load.cpp
    core/src/world_alife.cpp
    core/src/world_surges.cpp
    core/src/world_squadmen.cpp
    core/src/world_squadmap.cpp
    core/src/world_squadwar.cpp
    core/src/world_squadmeet.cpp
    core/src/world_squadlife.cpp
    core/src/hunts_load.cpp
    core/src/world_hunts.cpp
    core/src/townsfolk_load.cpp
    core/src/world_townsfolk.cpp
    core/src/recruit_load.cpp
    core/src/world_recruit.cpp
    core/src/membership_load.cpp
    core/src/world_membership.cpp
    core/src/story_load.cpp
    core/src/world_story.cpp
    core/src/world_discovery.cpp
    core/src/kidnap_load.cpp
    core/src/world_kidnap.cpp
)
target_include_directories(gb_core PUBLIC core/include)
target_link_libraries(gb_core PUBLIC nlohmann_json::nlohmann_json)
if (MSVC)
    target_compile_options(gb_core PRIVATE /W4 /permissive- /utf-8)
endif ()

add_executable(sim_test tests/sim_test.cpp tests/sim_test_politics.cpp tests/sim_test_rites.cpp)
target_link_libraries(sim_test PRIVATE gb_core)
target_include_directories(sim_test PRIVATE core/src)  # rules.h: the tests check the mercy tables directly
if (MSVC)
    target_compile_options(sim_test PRIVATE /utf-8 /bigobj)  # sim_test.cpp outgrew the default section limit
    # One main() holds every test section's locals: past the default 1 MB stack once all branches are merged.
    target_link_options(sim_test PRIVATE /STACK:33554432)
endif ()

# ---------------------------------------------------------------------------
# Grudgeborn.esp: generated from data/plugin/*.json by tools/build_plugin.py into build/plugin/ (an ESPFE). Needs
# Python 3; without it the DLL still builds (plugin/src/plugin_forms.h is checked in) and the .esp is simply not made.
# ---------------------------------------------------------------------------
find_package(Python3 COMPONENTS Interpreter)
if (Python3_Interpreter_FOUND)
    file(GLOB GB_PLUGIN_SPECS CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/data/plugin/*.json)
    set(GB_ESP ${CMAKE_BINARY_DIR}/plugin/Grudgeborn.esp)
    add_custom_command(OUTPUT ${GB_ESP} BYPRODUCTS ${CMAKE_BINARY_DIR}/plugin/Seq/Grudgeborn.seq
        COMMAND Python3::Interpreter -I ${CMAKE_SOURCE_DIR}/tools/build_plugin.py --out ${GB_ESP} --check
        DEPENDS ${GB_PLUGIN_SPECS} ${CMAKE_SOURCE_DIR}/tools/build_plugin.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        COMMENT "Writing Grudgeborn.esp from data/plugin")
    add_custom_target(GrudgebornEsp ALL DEPENDS ${GB_ESP})
else ()
    message(STATUS "Python 3 not found: Grudgeborn.esp will not be generated (tools/build_plugin.py)")
endif ()

# ---------------------------------------------------------------------------
# plugin: the SKSE side (Skyrim AE 1.6.1170, LoreRim). GB_SKYRIM_SE=ON makes the separate 1.5.97 test build: one DLL
# with both runtimes' addresses, picked at load.
# ---------------------------------------------------------------------------
option(GB_BUILD_PLUGIN "Build the SKSE plugin (needs CommonLibSSE-NG)" ON)
option(GB_SKYRIM_SE "Also support Skyrim SE 1.5.97 (test build)" OFF)
if (GB_BUILD_PLUGIN)
    set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(ENABLE_SKYRIM_SE ${GB_SKYRIM_SE} CACHE BOOL "" FORCE)
    set(ENABLE_SKYRIM_AE ON CACHE BOOL "" FORCE)
    set(ENABLE_SKYRIM_VR OFF CACHE BOOL "" FORCE)
    add_subdirectory(lib/commonlibsse-ng CommonLibSSE EXCLUDE_FROM_ALL)
    include(lib/commonlibsse-ng/cmake/CommonLibSSE.cmake)

    add_commonlibsse_plugin(Grudgeborn
        NAME "Grudgeborn"
        AUTHOR "Grudgeborn"
        SOURCES
            plugin/src/main.cpp
            plugin/src/factions.cpp
            plugin/src/people.cpp
            plugin/src/bodies.cpp
            plugin/src/scars.cpp
            plugin/src/kit.cpp
            plugin/src/secondwind.cpp
            plugin/src/events.cpp
            plugin/src/persistence.cpp
            plugin/src/ticker.cpp
            plugin/src/mercy.cpp
            plugin/src/severed.cpp
            plugin/src/othernames.cpp
    plugin/src/favors.cpp
    plugin/src/roads.cpp
            plugin/src/reputation_events.cpp
            plugin/src/letters.cpp
            plugin/src/news.cpp
            plugin/src/xray.cpp
            plugin/src/camps.cpp
            plugin/src/carts.cpp
            plugin/src/minds.cpp
            plugin/src/street.cpp
            plugin/src/rites.cpp
            plugin/src/tendrils.cpp
            plugin/src/ui.cpp
            plugin/src/intro.cpp
            plugin/src/skyshot.cpp
            plugin/src/voice.cpp
    plugin/src/traits.cpp
            plugin/src/defeat.cpp
            plugin/src/gear.cpp
            plugin/src/jobs.cpp
            plugin/src/jobfield.cpp
            plugin/src/beasts.cpp
            plugin/src/job_journal.cpp
            plugin/src/actions.cpp
            plugin/src/witness.cpp
            plugin/src/travel.cpp
            plugin/src/phantasm.cpp
            plugin/src/portraits.cpp
            plugin/src/standins.cpp
            plugin/src/liveview.cpp
            plugin/src/facepaint.cpp
            plugin/src/masks.cpp
            plugin/src/nightcrimes.cpp
            plugin/src/vampires.cpp
            plugin/src/planned.cpp
            plugin/src/planned.cpp
            plugin/src/politics.cpp
            plugin/src/ground.cpp
            plugin/src/raids.cpp
            plugin/src/alife.cpp
            plugin/src/hunts.cpp
            plugin/src/removal.cpp
            plugin/src/config.cpp
            plugin/src/townsfolk.cpp
            plugin/src/checkpoints.cpp
            plugin/src/intel.cpp
            plugin/src/kidnap.cpp
            plugin/src/alignment.cpp
            plugin/src/recruit.cpp
            plugin/src/membership.cpp
            plugin/src/story.cpp
    )
    target_link_libraries(Grudgeborn PRIVATE gb_core)
    target_compile_definitions(Grudgeborn PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    target_precompile_headers(Grudgeborn PRIVATE plugin/src/PCH.h)
    if (MSVC)
        target_compile_options(Grudgeborn PRIVATE /utf-8 $<$<CONFIG:Release>:/Zi>)
        target_link_options(Grudgeborn PRIVATE $<$<CONFIG:Release>:/DEBUG:FULL /OPT:REF /OPT:ICF>)
    endif ()

    # Patches for other mods: plugins of their own, packed apart (tools/package_crimson.ps1).
    add_commonlibsse_plugin(GrudgebornCrimsonBooks
        NAME "GrudgebornCrimsonBooks"
        AUTHOR "Grudgeborn"
        SOURCES patches/crimson-books/main.cpp
    )
    target_compile_definitions(GrudgebornCrimsonBooks PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    target_precompile_headers(GrudgebornCrimsonBooks PRIVATE plugin/src/PCH.h)
    if (MSVC)
        target_compile_options(GrudgebornCrimsonBooks PRIVATE /utf-8)
    endif ()
endif ()
