#pragma once
// NewsDesk <-> JSON, for serialize.cpp. Kept out of news.h so the public header needs no JSON library.
#include "gb/news.h"

#include <nlohmann/json.hpp>

namespace gb {
nlohmann::json newsToJson(const NewsDesk& desk);
void newsFromJson(const nlohmann::json& j, NewsDesk& desk);
}  // namespace gb
