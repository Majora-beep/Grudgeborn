// Grudgeborn's link to Magelight UI (HTML/CSS pages for SKSE; third_party/MagelightUI_API.h, API v4). ui.cpp registers
// the mod "Grudgeborn" and makes the pages; liveview.cpp puts its figures on them as texture images. Everything here is
// null / 0 when Magelight is not installed, is older than kMinHost, or is switched off ([UI] bUseMagelightUI=0).
#pragma once

#include "third_party/MagelightUI_API.h"

#include <string>

namespace grudge::magelight {
// CreateViewEx, RequestUIMode, PostGameTask, SetViewPrepaint, CancelUIModeRequest (1.1.0); 1.6.0 is the oldest host tested with.
inline constexpr std::uint32_t kMinHost = MAGELIGHT_API::PackVersion(1, 6, 0);

const MAGELIGHT_API::MagelightApi4* Api();  // null: no Magelight (the game's notifications and Book Menu instead)
MAGELIGHT_API::ModId Mod();                 // Grudgeborn's registration; 0 when Api() is null
std::string LastError();                    // the host's message for our last failing call ("" if none)
}  // namespace grudge::magelight
