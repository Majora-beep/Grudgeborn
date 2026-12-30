// data/renown.json -> RenownData. The file is optional: missing fields keep gb/renown.h's defaults.
#include "gb/data.h"
#include "gb/renown.h"

#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace gb {

using nlohmann::json;

namespace {

template <class T>
void num(const json& j, const char* key, T& out) {
    if (auto it = j.find(key); it != j.end()) out = it->get<T>();
}

std::uint32_t formId(const json& j) {
    if (j.is_number()) return j.get<std::uint32_t>();
    return static_cast<std::uint32_t>(std::stoul(j.get<std::string>(), nullptr, 16));
}

}  // namespace

RenownData loadRenownData(const std::filesystem::path& file) {
    RenownData d;
    std::ifstream in(file, std::ios::binary);
    if (!in) return d;  // optional
    json j;
    try {
        j = json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
    if (auto g = j.find("gate"); g != j.end()) {
        if (auto x = g->find("dragonborn"); x != g->end()) {
            num(*x, "quest", d.gateDragonbornQuest);
            num(*x, "stage", d.gateDragonbornStage);
        }
        if (auto x = g->find("greybeards"); x != g->end()) {
            num(*x, "quest", d.gateGreybeardsQuest);
            num(*x, "stage", d.gateGreybeardsStage);
        }
        num(*g, "boast", d.boast);
        num(*g, "fame", d.preGateFame);
    }
    if (auto f = j.find("fame"); f != j.end()) {
        num(*f, "base", d.fameBase);
        num(*f, "cap", d.fameCap);
        num(*f, "renownCap", d.renownCap);
        num(*f, "statCap", d.statCap);
        num(*f, "fadePerDay", d.fadePerDay);
        num(*f, "freshDays", d.freshDays);
        num(*f, "spreadChance", d.spreadChance);
    }
    for (auto& [k, v] : j.value("stats", json::object()).items()) d.statWeights[k] = v.get<float>();
    for (const auto& q : j.value("quests", json::array())) {
        RenownQuest r;
        r.key = q.at("key").get<std::string>();
        r.quest = q.value("quest", "");
        r.plugin = q.value("plugin", "Skyrim.esm");
        r.stage = q.value("stage", 0);
        r.exact = q.value("exact", false);
        if (q.contains("deadRef")) r.deadRef = formId(q["deadRef"]);
        r.weight = q.value("weight", 0.0f);
        r.category = q.value("category", "");
        r.what = q.value("what", "");
        r.hold = q.value("hold", "");
        r.standing = q.value("standing", 0.0f);
        if (r.quest.empty() && !r.deadRef) throw std::runtime_error(file.string() + ": quest '" + r.key + "' has neither a quest nor a deadRef");
        d.quests.push_back(std::move(r));
    }
    for (const auto& e : j.value("epithets", json::array()))
        d.epithets.push_back({ e.value("fame", 0.0f), e.at("name").get<std::string>(), e.value("needs", std::vector<std::string>{}) });
    if (auto r = j.find("reactions"); r != j.end()) {
        num(*r, "fear", d.fearChance);
        num(*r, "rage", d.rageChance);
        num(*r, "worship", d.worshipChance);
        num(*r, "glory", d.gloryChance);
        num(*r, "jealous", d.jealousChance);
        num(*r, "duelDeath", d.duelDeath);
        num(*r, "rivalLeaderFame", d.rivalLeaderFame);
        num(*r, "bandAdmirers", d.bandAdmirers);
        num(*r, "playerKillFame", d.playerKillFame);
        num(*r, "admirerGrudge", d.admirerGrudge);
    }
    if (auto a = j.find("alliances"); a != j.end()) {
        ChampionAllianceRules& ar = d.alliances;
        num(*a, "chancePerDay", ar.chancePerDay);
        num(*a, "relationGain", ar.relationGain);
        num(*a, "enemyCool", ar.enemyCool);
        num(*a, "truceDays", ar.truceDays);
        num(*a, "menGain", ar.menGain);
        num(*a, "minRelation", ar.minRelation);
        for (auto& [group, keys] : a->value("groups", json::object()).items())
            for (const auto& k : keys) ar.groupOf[k.get<std::string>()] = group;
        for (auto& [k, v] : a->value("princes", json::object()).items()) ar.princeOf[k] = v.get<std::string>();
        for (const auto& p : a->value("friendlyPrinces", json::array())) ar.friendlyPrinces.emplace_back(p[0].get<std::string>(), p[1].get<std::string>());
        num(*a, "thalmor", ar.thalmor);
        num(*a, "thalmorSympathy", ar.thalmorSympathy);
    }
    return d;
}

}  // namespace gb
