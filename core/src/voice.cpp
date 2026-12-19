// The voice layer (gb/voice.h, docs/DESIGN.md "Voices"): data/voices.json and the choice of a recording.
#include "gb/voice.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <format>
#include <fstream>
#include <stdexcept>

namespace gb {
namespace {

using json = nlohmann::json;

bool sameType(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::ranges::equal(a, b, [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

bool recordedFor(const VoiceLine& l, std::string_view voiceType) {
    return !voiceType.empty() && std::ranges::any_of(l.types, [&](const std::string& t) { return sameType(t, voiceType); });
}

// Pattern from `p`, text from `t`: literal runs must match in order; a {placeholder} eats one or more characters.
bool matchFrom(std::string_view p, std::string_view t) {
    while (!p.empty()) {
        if (p.front() == '{') {
            const auto close = p.find('}');
            if (close == std::string_view::npos) return p == t;
            const std::string_view rest = p.substr(close + 1);
            for (std::size_t n = 1; n <= t.size(); ++n)
                if (matchFrom(rest, t.substr(n))) return true;
            return false;
        }
        if (t.empty() || p.front() != t.front()) return false;
        p.remove_prefix(1);
        t.remove_prefix(1);
    }
    return t.empty();
}

std::size_t literalLength(std::string_view p) {
    std::size_t n = 0;
    bool in = false;
    for (char c : p) {
        if (c == '{') in = true;
        else if (c == '}') in = false;
        else if (!in) ++n;
    }
    return n;
}

json readJson(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return nullptr;
    try {
        return json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
}

std::uint64_t mix(std::uint64_t h) {
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdULL;
    h ^= h >> 33;
    h *= 0xc4ceb9fe1a85ec53ULL;
    return h ^ (h >> 33);
}

}  // namespace

bool voiceTextMatches(std::string_view pattern, std::string_view text) { return matchFrom(pattern, text); }

bool VoiceMemory::ready(std::uint32_t ref, double now) const {
    const auto it = speakerAt.find(ref);
    return it == speakerAt.end() || now - it->second >= speakerCooldown;
}

void VoiceMemory::said(std::uint32_t ref, std::uint16_t line, double now) {
    speakerAt[ref] = now;
    lineAt[line] = now;
}

const VoiceLine* VoiceBook::byId(std::uint16_t id) const {
    const auto it = std::ranges::find(lines, id, &VoiceLine::id);
    return it == lines.end() ? nullptr : &*it;
}

void VoiceBook::index() {
    exact_.clear();
    patterns_.clear();
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const std::string& w = lines[i].written();
        if (w.find('{') == std::string::npos) exact_.emplace(w, i);
        else patterns_.push_back(i);
    }
    // The most literal pattern first: "Remember me, {player}? You gave me a limp!" before anything looser.
    std::ranges::stable_sort(patterns_, std::greater{}, [&](std::size_t i) { return literalLength(lines[i].written()); });
}

const VoiceLine* VoiceBook::forText(std::string_view text, std::string_view voiceType) const {
    if (text.empty() || voiceType.empty()) return nullptr;
    if (const auto it = exact_.find(std::string(text)); it != exact_.end())
        return recordedFor(lines[it->second], voiceType) ? &lines[it->second] : nullptr;
    for (std::size_t i : patterns_)
        if (voiceTextMatches(lines[i].written(), text)) return recordedFor(lines[i], voiceType) ? &lines[i] : nullptr;
    return nullptr;
}

const VoiceLine* VoiceBook::pick(std::string_view category, const VoiceSpeaker& who, const VoiceMemory& mem, double now,
                                 std::uint64_t seed) const {
    if (!mem.ready(who.ref, now)) return nullptr;
    const auto has = [&](const std::string& tag) { return std::ranges::find(who.tags, tag) != who.tags.end(); };
    std::vector<const VoiceLine*> fit;
    for (const VoiceLine& l : lines) {
        if (l.category != category || !recordedFor(l, who.voiceType)) continue;
        if (!std::ranges::all_of(l.when, [&](const std::string& c) { return c.starts_with('!') ? !has(c.substr(1)) : has(c); })) continue;
        fit.push_back(&l);
    }
    if (fit.empty()) return nullptr;
    const auto when = [&](const VoiceLine* l) {
        const auto it = mem.lineAt.find(l->id);
        return it == mem.lineAt.end() ? -1e300 : it->second;
    };
    // Lines not said lately, at random; if every one was, the one said longest ago.
    std::vector<const VoiceLine*> fresh;
    for (const VoiceLine* l : fit)
        if (now - when(l) >= mem.lineRepeat) fresh.push_back(l);
    if (fresh.empty()) return *std::ranges::min_element(fit, {}, when);
    return fresh[mix(seed ^ (std::uint64_t{ who.ref } << 16)) % fresh.size()];
}

void VoiceBook::setClips(const std::unordered_map<std::uint16_t, std::vector<std::string>>& clips) {
    for (VoiceLine& l : lines) {
        l.types = l.planned;
        if (l.vanilla) continue;
        const auto it = clips.find(l.id);
        if (it == clips.end()) {
            l.types.clear();
            continue;
        }
        std::erase_if(l.types, [&](const std::string& t) {
            return std::ranges::none_of(it->second, [&](const std::string& c) { return sameType(c, t); });
        });
    }
}

VoiceBook loadVoiceBook(const std::filesystem::path& catalogue, const std::filesystem::path& clips) {
    VoiceBook b;
    const json root = readJson(catalogue);
    if (root.is_null()) return b;
    for (const auto& [name, form] : root.value("voiceTypes", json::object()).items()) b.voiceTypes[name] = form.get<std::string>();
    for (const json& j : root.at("lines")) {
        VoiceLine l;
        l.id = j.at("id").get<std::uint16_t>();
        l.category = j.value("cat", "");
        l.say = j.at("say").get<std::string>();
        l.match = j.value("match", "");
        l.when = j.value("when", std::vector<std::string>{});
        l.planned = j.value("types", std::vector<std::string>{});
        l.vanilla = j.contains("vanilla");
        if (l.id == 0 || l.say.empty()) throw std::runtime_error(std::format("{}: a line without id or text", catalogue.string()));
        if (b.byId(l.id)) throw std::runtime_error(std::format("{}: line id {} twice", catalogue.string(), l.id));
        b.lines.push_back(std::move(l));
    }
    std::unordered_map<std::uint16_t, std::vector<std::string>> have;
    if (const json c = readJson(clips); !c.is_null())
        for (const auto& [id, types] : c.value("lines", json::object()).items())
            have[static_cast<std::uint16_t>(std::stoi(id))] = types.get<std::vector<std::string>>();
    b.setClips(have);
    b.index();
    return b;
}

}  // namespace gb
