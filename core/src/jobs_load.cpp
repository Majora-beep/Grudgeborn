// data/jobs.json -> JobsData.
#include "gb/jobs.h"

#include <algorithm>
#include <format>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace gb {

using nlohmann::json;

namespace {

std::optional<OutfitKind> kindNamed(const std::string& s) {
    static constexpr std::pair<std::string_view, OutfitKind> table[]{
        { "army", OutfitKind::Army }, { "gang", OutfitKind::Gang }, { "clan", OutfitKind::Clan }, { "cult", OutfitKind::Cult },
        { "order", OutfitKind::Order }, { "covert", OutfitKind::Covert }, { "guild", OutfitKind::Guild }, { "brood", OutfitKind::Brood },
        { "horde", OutfitKind::Horde }, { "family", OutfitKind::Family },
    };
    for (auto [n, k] : table)
        if (n == s) return k;
    return std::nullopt;
}

QuestGate gateFrom(const json& j) {
    QuestGate g;
    if (!j.is_object()) return g;
    g.quest = j.value("quest", "");
    g.stages = j.value("stages", std::vector<int>{});
    g.exact = j.value("exact", false);
    return g;
}

OutfitJobs outfitJobsFrom(const json& j, const std::string& who, const std::map<std::string, JobType>& types) {
    OutfitJobs o;
    auto table = [&](const char* field, std::map<std::string, std::string>& out) {
        for (auto& [type, why] : j.value(field, json::object()).items()) {
            if (!types.contains(type)) throw std::runtime_error(std::format("jobs.json: {}: unknown job type '{}' in {}", who, type, field));
            out[type] = why.get<std::string>();
        }
    };
    table("offers", o.offers);
    table("takes", o.takes);
    table("fromPeople", o.fromPeople);
    o.neverWith = j.value("neverWith", std::vector<std::string>{});
    if (j.contains("lawful")) o.lawful = j["lawful"].get<bool>();
    if (j.contains("outlaw")) o.outlaw = j["outlaw"].get<bool>();
    o.hiresOutlaws = j.value("hiresOutlaws", "never") == "secretly" ? HiresOutlaws::Secretly : HiresOutlaws::Never;
    o.isolated = j.value("isolated", false);
    o.spies = j.value("spies", false);
    o.seat = j.value("seat", "");
    if (auto po = j.find("playerOffers"); po != j.end()) {
        if (po->is_array()) {
            for (const auto& t : *po) {
                const std::string type = t.get<std::string>();
                if (!o.offers.contains(type)) throw std::runtime_error(std::format("jobs.json: {}: player offer '{}' is not in its offers", who, type));
                o.playerOffers[type] = o.offers.at(type);
            }
        } else {
            for (auto& [type, why] : po->items()) o.playerOffers[type] = why.get<std::string>();
        }
    }
    for (const auto& [t, why] : o.playerOffers) {
        if (!types.contains(t)) throw std::runtime_error(std::format("jobs.json: {}: unknown player offer '{}'", who, t));
        if (types.at(t).objective == JobObjective::None) throw std::runtime_error(std::format("jobs.json: {}: '{}' has no player objective", who, t));
    }
    if (j.contains("playerGate")) o.playerGate = gateFrom(j["playerGate"]);
    if (j.contains("playerBlock")) o.playerBlock = gateFrom(j["playerBlock"]);
    o.items = j.value("items", std::vector<std::string>{});
    for (const auto& [type, why] : o.fromPeople)
        if (!o.takes.contains(type)) throw std::runtime_error(std::format("jobs.json: {}: takes '{}' from people but not at all", who, type));
    return o;
}

}  // namespace

std::vector<QuestGate> JobsData::gates() const {
    std::vector<QuestGate> out;
    auto add = [&](const OutfitJobs& o) {
        if (!o.playerGate.empty()) out.push_back(o.playerGate);
        if (!o.playerBlock.empty()) out.push_back(o.playerBlock);
    };
    for (const auto& [k, o] : byOutfit) add(o);
    for (const auto& [k, o] : byKind) add(o);
    return out;
}

JobsData loadJobsData(const std::filesystem::path& folder) {
    JobsData d;
    const auto file = folder / "jobs.json";
    std::ifstream in(file, std::ios::binary);
    if (!in) return d;
    json root;
    try {
        root = json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
    for (auto& [key, tj] : root.at("types").items()) {
        JobType t;
        t.key = key;
        t.name = tj.value("name", key);
        t.brief = tj.value("brief", "");
        const std::string target = tj.value("target", "none");
        if (target == "person") t.target = JobTarget::Person;
        else if (target == "outfit") t.target = JobTarget::Outfit;
        else if (target == "camp") t.target = JobTarget::Camp;
        else if (target == "place") t.target = JobTarget::Place;
        else if (target == "treasury") t.target = JobTarget::Treasury;
        else if (target == "caravan") t.target = JobTarget::Caravan;
        else if (target == "none") t.target = JobTarget::None;
        else throw std::runtime_error(std::format("jobs.json: {}: unknown target '{}'", key, target));
        t.targets = tj.value("targets", std::vector<std::string>{});
        static constexpr std::pair<std::string_view, JobEffect> effects[]{
            { "kill", JobEffect::Kill }, { "arrest", JobEffect::Arrest }, { "steal", JobEffect::Steal }, { "weaken", JobEffect::Weaken },
            { "clear", JobEffect::Clear }, { "profit", JobEffect::Profit }, { "intel", JobEffect::Intel }, { "recover", JobEffect::Recover },
            { "tribute", JobEffect::Tribute },
        };
        const std::string effect = tj.value("effect", "profit");
        bool found = false;
        for (auto [n, e] : effects)
            if (n == effect) { t.effect = e; found = true; }
        if (!found) throw std::runtime_error(std::format("jobs.json: {}: unknown effect '{}'", key, effect));
        const std::string obj = tj.value("objective", "none");
        if (obj == "kill") t.objective = JobObjective::Kill;
        else if (obj == "clear") t.objective = JobObjective::Clear;
        else if (obj == "meet") t.objective = JobObjective::Meet;
        else if (obj == "deliver") t.objective = JobObjective::Deliver;
        else if (obj == "escort") t.objective = JobObjective::Escort;
        else if (obj == "plant") t.objective = JobObjective::Plant;
        else if (obj == "hunt") t.objective = JobObjective::Hunt;
        else if (obj == "fetch") t.objective = JobObjective::Fetch;
        else if (obj == "raid") t.objective = JobObjective::Raid;
        else if (obj == "none") t.objective = JobObjective::None;
        else throw std::runtime_error(std::format("jobs.json: {}: unknown objective '{}'", key, obj));
        static constexpr std::pair<std::string_view, JobPlan> plans[]{
            { "", JobPlan::None }, { "assassinate", JobPlan::Assassinate }, { "hunt", JobPlan::Hunt }, { "defend", JobPlan::Defend },
            { "assault", JobPlan::Assault }, { "rescue", JobPlan::Rescue }, { "extract", JobPlan::Extract }, { "bodyguard", JobPlan::Bodyguard },
            { "fetch", JobPlan::Fetch }, { "parts", JobPlan::Parts }, { "parcel", JobPlan::Parcel },
        };
        const std::string plan = tj.value("plan", "");
        found = false;
        for (auto [n, p] : plans)
            if (n == plan) { t.plan = p; found = true; }
        if (!found) throw std::runtime_error(std::format("jobs.json: {}: unknown plan '{}'", key, plan));
        if (t.plan == JobPlan::None && t.objective == JobObjective::Kill && t.target != JobTarget::Person) throw std::runtime_error(std::format("jobs.json: {}: a kill objective needs a person", key));
        if (t.plan == JobPlan::None && t.objective == JobObjective::Meet && t.target != JobTarget::Person) throw std::runtime_error(std::format("jobs.json: {}: a meet objective needs a person", key));
        if (t.plan == JobPlan::None && (t.objective == JobObjective::Deliver || t.objective == JobObjective::Plant) && t.target != JobTarget::Person)
            throw std::runtime_error(std::format("jobs.json: {}: a deliver or plant objective needs a person", key));
        if (t.plan == JobPlan::None && t.objective == JobObjective::Escort && t.target != JobTarget::Person && t.target != JobTarget::None)
            throw std::runtime_error(std::format("jobs.json: {}: an escort objective needs a person (or none: the one who asks)", key));
        t.first = tj.value("first", "");
        if ((t.objective == JobObjective::Hunt || t.objective == JobObjective::Fetch || t.objective == JobObjective::Raid) && t.plan == JobPlan::None)
            throw std::runtime_error(std::format("jobs.json: {}: objective '{}' needs a plan", key, obj));
        t.carry = tj.value("carry", "");
        t.carryName = tj.value("carryName", t.carry);
        t.carryCount = tj.value("carryCount", 1);
        t.dest = tj.value("dest", "");
        t.bringBack = tj.value("bringBack", "");
        t.bringBackName = tj.value("bringBackName", t.bringBack);
        if ((t.objective == JobObjective::Deliver || t.objective == JobObjective::Plant) && t.carry.empty() && t.plan == JobPlan::None)
            throw std::runtime_error(std::format("jobs.json: {}: deliver and plant jobs need something to carry", key));
        if (t.objective == JobObjective::Escort && t.dest != "seat" && t.dest != "home" && t.plan == JobPlan::None)
            throw std::runtime_error(std::format("jobs.json: {}: an escort needs dest seat or home", key));
        if (t.objective == JobObjective::Clear && t.target != JobTarget::Camp && t.target != JobTarget::Place)
            throw std::runtime_error(std::format("jobs.json: {}: a clear objective needs a camp or place", key));
        t.outlaw = tj.value("outlaw", false);
        t.suits = std::clamp(tj.value("suits", t.outlaw ? -0.5f : 0.0f), -1.0f, 1.0f);
        t.againstPlayer = key == "contract_player";
        t.days = tj.value("days", 3);
        if (tj.contains("pay")) {
            t.payMin = tj["pay"].at(0).get<int>();
            t.payMax = tj["pay"].at(1).get<int>();
        }
        t.difficulty = tj.value("difficulty", 0.4f);
        d.types[key] = std::move(t);
    }
    for (auto& [key, oj] : root.value("outfits", json::object()).items()) d.byOutfit[key] = outfitJobsFrom(oj, key, d.types);
    for (auto& [key, kj] : root.value("kinds", json::object()).items()) {
        auto kind = kindNamed(key);
        if (!kind) throw std::runtime_error(std::format("jobs.json: unknown kind '{}'", key));
        d.byKind[*kind] = outfitJobsFrom(kj, key, d.types);
    }
    for (const auto& p : root.value("noDeals", json::array())) d.noDeals.push_back({ p.at(0).get<std::string>(), p.at(1).get<std::string>() });
    for (const auto& p : root.value("rivals", json::array())) d.rivals.push_back({ p.at(0).get<std::string>(), p.at(1).get<std::string>() });
    for (const auto& pj : root.value("places", json::array()))
        d.places.push_back({ pj.at("name").get<std::string>(), pj.value("hold", ""), pj.value("location", ""), pj.value("kind", ""), pj.value("form", ""), pj.value("creature", "") });
    d.itemForms = root.value("itemForms", std::map<std::string, std::string>{});
    for (const auto& cj : root.value("creatures", json::array())) {
        CreatureKind c;
        c.key = cj.at("key").get<std::string>();
        c.name = cj.value("name", c.key);
        c.plural = cj.value("plural", c.name + "s");
        c.form = cj.at("form").get<std::string>();
        c.level = cj.value("level", 10);
        if (cj.contains("pack")) {
            c.packMin = std::max(1, cj["pack"].at(0).get<int>());
            c.packMax = std::max(c.packMin, cj["pack"].at(1).get<int>());
        }
        c.climes = cj.value("climes", std::vector<std::string>{});
        c.lair = cj.value("lair", "");
        c.wilds = cj.value("wilds", true);
        d.creatures.push_back(std::move(c));
    }
    d.climes = root.value("climes", std::map<std::string, std::string>{});
    auto wares = [&](const char* name, std::vector<JobWare>& out) {
        const json all = root.value("wares", json::object());
        for (const auto& wj : all.value(name, json::array())) {
            JobWare w;
            w.item = wj.at("item").get<std::string>();
            if (!d.itemForms.contains(w.item)) throw std::runtime_error(std::format("jobs.json: wares: '{}' has no itemForms entry", w.item));
            w.one = wj.at("one").get<std::string>();
            w.many = wj.value("many", w.one + "s");
            if (wj.contains("count")) {
                w.min = std::max(1, wj["count"].at(0).get<int>());
                w.max = std::max(w.min, wj["count"].at(1).get<int>());
            }
            w.worth = wj.value("worth", 0);
            w.hard = std::clamp(wj.value("hard", 0.2f), 0.0f, 1.0f);
            w.who = wj.value("who", std::vector<std::string>{});
            w.why = wj.value("why", "");
            out.push_back(std::move(w));
        }
    };
    wares("supplies", d.supplies);
    wares("parts", d.parts);
    wares("parcels", d.parcels);
    auto check = [&](const OutfitJobs& o, const std::string& who) {
        for (const auto& item : o.items)
            if (!d.itemForms.contains(item)) throw std::runtime_error(std::format("jobs.json: {}: item '{}' has no itemForms entry", who, item));
    };
    for (const auto& [k, o] : d.byOutfit) check(o, k);
    for (const auto& [k, o] : d.byKind) check(o, std::string(toString(k)));
    for (const auto& [k, t] : d.types) {
        if (!t.carry.empty() && !d.itemForms.contains(t.carry)) throw std::runtime_error(std::format("jobs.json: {}: carry '{}' has no itemForms entry", k, t.carry));
        if (!t.bringBack.empty() && !d.itemForms.contains(t.bringBack))
            throw std::runtime_error(std::format("jobs.json: {}: bringBack '{}' has no itemForms entry", k, t.bringBack));
    }
    static constexpr std::pair<std::string_view, Temper> tempers[]{
        { "hothead", Temper::Hothead }, { "proud", Temper::Proud }, { "cold", Temper::Cold }, { "coward", Temper::Coward },
        { "greedy", Temper::Greedy }, { "loyal", Temper::Loyal }, { "drifter", Temper::Drifter },
    };
    static constexpr std::string_view needs[]{ "kin_away", "travel", "rival", "robbed" };
    for (auto& [name, pj] : root.value("personal", json::object()).items()) {
        PersonalJob p;
        p.type = pj.at("type").get<std::string>();
        p.need = pj.at("need").get<std::string>();
        p.reason = pj.value("reason", "");
        const JobType* t = d.type(p.type);
        if (!t || t->objective == JobObjective::None) throw std::runtime_error(std::format("jobs.json: personal {}: '{}' is not a player job", name, p.type));
        if (std::ranges::find(needs, p.need) == std::end(needs)) throw std::runtime_error(std::format("jobs.json: personal {}: unknown need '{}'", name, p.need));
        for (const auto& s : pj.value("tempers", std::vector<std::string>{})) {
            auto it = std::ranges::find_if(tempers, [&](const auto& e) { return e.first == s; });
            if (it == std::end(tempers)) throw std::runtime_error(std::format("jobs.json: personal {}: unknown temper '{}'", name, s));
            p.tempers.push_back(it->second);
        }
        d.personal[name] = std::move(p);
    }
    d.escortPackage = root.value("escortPackage", "");
    if (const auto pay = root.find("pay"); pay != root.end()) {
        d.payFame = std::clamp(pay->value("fame", d.payFame), 0.0f, 3.0f);
        d.payLiked = std::clamp(pay->value("liked", d.payLiked), 0.0f, 3.0f);
        d.payLoathed = std::clamp(pay->value("loathed", d.payLoathed), 0.0f, 0.9f);
    }
    d.loaded = true;
    return d;
}

std::string_view toString(JobState s) {
    static constexpr std::string_view names[]{ "offered", "active", "done", "failed", "refused", "expired", "betrayed", "posted" };
    return names[static_cast<int>(s)];
}

const char* difficultyWord(float d) { return d < 0.3f ? "easy" : d < 0.5f ? "fair" : d < 0.75f ? "hard" : "deadly"; }

}  // namespace gb
