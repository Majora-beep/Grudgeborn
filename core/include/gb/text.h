// Text from outside: other mods' plugins may carry names in Windows' old one-byte encoding ("Andr\xE9"), which JSON can't
// hold. One such name in the world threw out of the save (nlohmann type_error 316) and left it without its co-save
// (Nexus, 2026-12-27).
#pragma once
#include <nlohmann/json_fwd.hpp>

#include <string>
#include <string_view>

namespace gb {

bool validUtf8(std::string_view s);
// As it is when it's good UTF-8; else what isn't is read as Windows-1252 ("Andr\xE9" -> "André").
std::string utf8(std::string_view s);
// j as text, whatever its strings hold: bad ones, keys too, are put right by utf8 first. Never throws for its text.
std::string dumpText(const nlohmann::json& j);

}  // namespace gb
