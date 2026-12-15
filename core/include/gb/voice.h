#pragma once
// The voice layer (docs/DESIGN.md "Voices"): which written line a speaker can say aloud in his own Skyrim voice type.
//
// One catalogue (data/voices.json, written by tools/voice_lines.py) holds every voiced line, whatever made the
// recording: Grudgeborn's own lines recorded per voice type (VoiceStudio clones), or vanilla Skyrim lines borrowed
// through shared-response INFOs. Each line is one INFO of Grudgeborn.esp's topic GB_VoiceLine, picked by its id.
//  - forText: the sim already chose and filled a written line (a taunt, a beaten man's plea): the recording that
//    answers it ({player}, {kin}... in a line's "match" stand for any text), if his voice type has one.
//  - pick: a moment with no written line of its own asks by category ("mercy.thanks"): a line of that category his
//    voice type recorded and his tags allow, not said lately.
// No line, no recording for his voice type, or he spoke a moment ago: the caller shows the text instead.
// Headless (no game types): the plugin maps the actor's voice type to the catalogue's name and speaks the INFO.

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gb {

struct VoiceLine {
    std::uint16_t id = 0;              // GB_VoicePick value; INFO GB_VL<id>
    std::string category;              // "taunt.intro", "downed.plea", "mercy.thanks"...
    std::string say;                   // what the recording says (and the game's subtitle)
    std::string match;                 // the written line it answers, if not `say` ({placeholder} = any text)
    std::vector<std::string> when;     // tags the speaker must have ("!tag" = must not), as taunts.json; category picks
    std::vector<std::string> types;    // voice types with a recording (editor IDs: "MaleNord")
    std::vector<std::string> planned;  // voice types meant to record it (data/voices.json); types = planned ∩ clips
    bool vanilla = false;              // borrows a vanilla INFO's recording (always there: no clip list needed)
    const std::string& written() const { return match.empty() ? say : match; }
};

// Who speaks, as the voice layer sees him.
struct VoiceSpeaker {
    std::uint32_t ref = 0;             // the game's reference (cooldowns)
    std::string voiceType;             // editor ID of his voice type ("" = unknown: nothing is voiced)
    std::vector<std::string> tags;     // for category picks: temper, race, sex... (World::tauntTags)
};

// What was said lately (runtime only; saves need nothing).
struct VoiceMemory {
    double speakerCooldown = 6;        // seconds before the same speaker is voiced again
    double lineRepeat = 600;           // seconds before the same line is chosen again while another fits
    std::unordered_map<std::uint32_t, double> speakerAt;
    std::unordered_map<std::uint16_t, double> lineAt;

    bool ready(std::uint32_t ref, double now) const;
    void said(std::uint32_t ref, std::uint16_t line, double now);
};

class VoiceBook {
public:
    std::vector<VoiceLine> lines;
    std::unordered_map<std::string, std::string> voiceTypes;  // "MaleNord" -> "Skyrim.esm:013AD2"

    bool empty() const { return lines.empty(); }
    const VoiceLine* byId(std::uint16_t id) const;

    // The recording that answers this written text, for this voice type; nullptr = show the text.
    const VoiceLine* forText(std::string_view text, std::string_view voiceType) const;

    // A line of this category the speaker can say: recorded for his voice type, his tags fit, the least lately said
    // (never one said within mem.lineRepeat while another fits). nullptr = none (or he spoke too recently).
    const VoiceLine* pick(std::string_view category, const VoiceSpeaker& who, const VoiceMemory& mem, double now,
                          std::uint64_t seed) const;

    // Recordings that exist: line id -> voice types (voice_clips.json). Our own lines get the planned voice types listed
    // here (again from the plan on every call); borrowed vanilla lines keep theirs. Lines not listed: no recording.
    void setClips(const std::unordered_map<std::uint16_t, std::vector<std::string>>& clips);

private:
    std::unordered_map<std::string, std::size_t> exact_;  // written text without placeholders -> line index
    std::vector<std::size_t> patterns_;                    // lines whose written text has placeholders
    friend VoiceBook loadVoiceBook(const std::filesystem::path&, const std::filesystem::path&);
    void index();
};

// {placeholder}s match one or more characters; everything else literally.
bool voiceTextMatches(std::string_view pattern, std::string_view text);

// data/voices.json (the catalogue) and, if present, voice_clips.json (which recordings exist; written next to the
// clips by tools/voice_lines.py build). No catalogue: an empty book. No clip list: only borrowed vanilla lines speak.
VoiceBook loadVoiceBook(const std::filesystem::path& catalogue, const std::filesystem::path& clips);

}  // namespace gb
