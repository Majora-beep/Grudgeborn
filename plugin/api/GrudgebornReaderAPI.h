// For mods that show books and notes their own way: Grudgeborn offers them its papers and letters, and waits with its
// questions while something is being read. SKSE messages only; nothing to link. This header may be copied freely (MIT).
//
//  1. Listen to "Grudgeborn" for kShow (RegisterListener("Grudgeborn", ...) at kPostLoad). To show it yourself, copy the
//     strings and set taken = true before returning; Grudgeborn then opens nothing. Sent on the game's main thread, when
//     its own page is on its way out: wait until the game is no longer paused.
//  2. Send Grudgeborn kReading (Dispatch(kReading, &reading, sizeof(reading), "Grudgeborn")) while the player reads, at
//     least every two seconds: it asks him nothing and starts no scene of its own. It forgets after three.
#pragma once

#include <cstdint>

namespace GrudgebornReader {

constexpr std::uint32_t kShow = 'GBRS';
constexpr std::uint32_t kReading = 'GBRR';
constexpr std::uint32_t kVersion = 1;

enum class Kind : std::uint32_t { Paper, Letter };

struct Show {
    std::uint32_t version = kVersion;
    Kind kind = Kind::Paper;
    const char* text = nullptr;  // the game's book markup, UTF-8; only good during the call
    bool taken = false;
};

struct Reading {
    std::uint32_t version = kVersion;
    bool on = false;
};

}  // namespace GrudgebornReader
