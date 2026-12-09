#pragma once
// X-ray log and wounds <-> JSON (world_xray.cpp). Field names are stable.
#include "gb/xray.h"

#include <nlohmann/json.hpp>

namespace gb::xray {
nlohmann::json woundsToJson(const std::vector<Wound>& wounds);
std::vector<Wound> woundsFromJson(const nlohmann::json& j);
// The pose's bone names go in one table for the whole log ("names"), each entry's pose as flat
// [name, parent, x, y, z, ...] integers.
nlohmann::json logToJson(const Log& log);
void logFromJson(const nlohmann::json& j, Log& log);  // keeps log.cap, trims to it
}  // namespace gb::xray
