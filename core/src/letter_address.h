#pragma once
// How letters address the player (world_letters.cpp, World::post): always by his name, never as "the Dragonborn".
// A letter can quote any line of the world (a story, a rumour, a chronicle event, a scar), and a letter that calls him
// the Dragonborn makes no sense before he has drunk a dragon's soul, and reads like a form letter after. So every
// letter the world sends him passes through byName() on its way to the courier.
//
// "the Dragonborn" (any case of "the", possessive kept: "the Dragonborn's") and a bare "Dragonborn" used as a greeting
// (at the start of a line: "Dragonborn," "Dragonborn.") become the name. Lore about other Dragonborn is left alone:
// "the first Dragonborn", "a Dragonborn Emperor", "calling a Dragonborn", and compounds ("Dragonborn-Breaker").
#include <cctype>
#include <string>
#include <string_view>

namespace gb::letters {

inline std::string byName(std::string text, std::string_view name) {
    if (name.empty()) return text;
    constexpr std::string_view kWord = "Dragonborn";
    const auto letter = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '-'; };
    std::size_t at = 0;
    while ((at = text.find(kWord, at)) != std::string::npos) {
        const std::size_t end = at + kWord.size();
        if (end < text.size() && letter(text[end])) { at = end; continue; }      // "Dragonborn-Breaker", "Dragonborns"
        std::size_t from = at;
        if (at >= 4 && (text.compare(at - 4, 4, "the ") == 0 || text.compare(at - 4, 4, "The ") == 0)
            && (at == 4 || !letter(text[at - 5])))
            from = at - 4;                                                       // "the Dragonborn"
        else if (!(at == 0 || text[at - 1] == '\n') || end >= text.size() || std::string_view(",.!:;").find(text[end]) == std::string_view::npos) {
            at = end;                                                            // lore: "a Dragonborn Emperor"
            continue;
        }                                                                        // else a greeting: "Dragonborn,"
        text.replace(from, end - from, name);
        at = from + name.size();
    }
    return text;
}

}  // namespace gb::letters
