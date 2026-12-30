// The world rides in the SKSE co-save, so it follows each save file (and dies
// with it). A readable copy of the last saved world goes next to the log.
#include "state.h"

#include <fstream>

namespace grudge::persistence {
namespace {

constexpr std::uint32_t kUniqueId = 'GRDG';
constexpr std::uint32_t kWorldRecord = 'WRLD';
constexpr std::uint32_t kWorldVersion = 1;

std::string g_last;  // the world as last written or read this session: written again if it can't be put into words now

// One part of ours failing never costs the others their place in the co-save, nor the other mods theirs: an error let out
// of here ends SKSE's whole save (Nexus, 2026-12-27).
template <class F>
void Part(const char* what, F&& write) {
    try {
        write();
    } catch (const std::exception& e) {
        spdlog::error("save: {} not written: {}", what, e.what());
    } catch (...) {
        spdlog::error("save: {} not written", what);
    }
}

void DumpCopy(const std::string& blob) {
    auto dir = SKSE::log::log_directory();
    if (!dir) return;
    *dir /= "Grudgeborn_lastworld.json";
    std::ofstream out(*dir, std::ios::binary | std::ios::trunc);
    out.write(blob.data(), static_cast<std::streamsize>(blob.size()));
}

void OnSave(SKSE::SerializationInterface* s) {
    auto& st = S();
    if (!st.worldReady || !st.sim) return;
    Part("the world", [&] {
        try {
            g_last = st.sim->save();
        } catch (const std::exception& e) {
            spdlog::error("save: the world can't be written now ({}) - {}", e.what(), g_last.empty() ? "and there is no older one" : "the last good one is kept");
        }
        if (g_last.empty()) return;
        if (!s->OpenRecord(kWorldRecord, kWorldVersion)) {
            spdlog::error("save: could not open the co-save record");
            return;
        }
        const auto size = static_cast<std::uint32_t>(g_last.size());
        s->WriteRecordData(&size, sizeof(size));
        s->WriteRecordData(g_last.data(), size);
        spdlog::info("save: world written ({:.1f} KB)", size / 1024.0);
        DumpCopy(g_last);
    });
    Part("camps", [&] { camps::Save(s); });
    Part("portraits", [&] { portraits::Save(s); });
    Part("stand-ins", [&] { standins::Save(s); });
    Part("bodies", [&] { bodies::Save(s); });
    Part("scars", [&] { scars::Save(s); });
    Part("squads", [&] { alife::Save(s); });
    Part("carts", [&] { carts::Save(s); });
    Part("minds", [&] { minds::Save(s); });
    Part("street", [&] { street::Save(s); });
    Part("rites", [&] { rites::Save(s); });
    Part("tendrils", [&] { tendrils::Save(s); });
    Part("kidnappings", [&] { kidnap::Save(s); });
    Part("jobs in the field", [&] { jobfield::Save(s); });
    Part("rooms", [&] { jobs::Save(s); });
    Part("defeat", [&] { defeat::Save(s); });
}

void OnLoad(SKSE::SerializationInterface* s) {
    auto& st = S();
    std::uint32_t type = 0, version = 0, length = 0;
    while (s->GetNextRecordInfo(type, version, length)) {
        st.savedWithUs = true;
        if (camps::Load(s, type, version, length)) continue;
        if (portraits::Load(s, type, version, length)) continue;
        if (standins::Load(s, type, version, length)) continue;
        if (bodies::Load(s, type, version, length)) continue;
        if (scars::Load(s, type, version, length)) continue;
        if (alife::Load(s, type, version, length)) continue;
        if (carts::Load(s, type, version, length)) continue;
        if (minds::Load(s, type, version, length)) continue;
        if (street::Load(s, type, version, length)) continue;
        if (rites::Load(s, type, version, length)) continue;
        if (tendrils::Load(s, type, version, length)) continue;
        if (kidnap::Load(s, type, version, length)) continue;
        if (jobfield::Load(s, type, version, length)) continue;
        if (jobs::Load(s, type, version, length)) continue;
        if (defeat::Load(s, type, version, length)) continue;
        if (type != kWorldRecord || version != kWorldVersion) continue;
        std::uint32_t size = 0;
        if (!s->ReadRecordData(&size, sizeof(size)) || size == 0 || size > length) continue;
        std::string blob(size, '\0');
        if (s->ReadRecordData(blob.data(), size) != size) {
            spdlog::error("load: short world record");
            continue;
        }
        std::string err;
        if (st.dataOk && st.sim->load(blob, &err)) {
            st.loadedFromSave = true;
            g_last = std::move(blob);
            othernames::Loaded();
            spdlog::info("load: world read ({:.1f} KB)", size / 1024.0);
        } else {
            spdlog::error("load: world unreadable ({}) - a new one starts", err);
        }
        // Game references in the world are resolved lazily: a temporary ref from an old save simply won't be found,
        // and that person gets his body for life when he next appears (bodies.cpp).
    }
}

void OnRevert(SKSE::SerializationInterface*) {
    auto& st = S();
    st.worldReady = false;
    st.loadedFromSave = false;
    st.savedWithUs = false;
    g_last.clear();
    camps::Revert();
    travel::Reset();
    portraits::Revert();
    standins::Revert();
    bodies::Revert();
    scars::Revert();
    othernames::Revert();
    alife::Revert();
    carts::Revert();
    minds::Revert();
    street::Revert();
    rites::Revert();
    tendrils::Revert();
    kidnap::Revert();
    jobfield::Revert();
    jobs::Revert();
    defeat::Revert();
    mercy::Revert();
}

}  // namespace

void Register() {
    auto* s = SKSE::GetSerializationInterface();
    s->SetUniqueID(kUniqueId);
    s->SetSaveCallback(OnSave);
    s->SetLoadCallback(OnLoad);
    s->SetRevertCallback(OnRevert);
}

}  // namespace grudge::persistence
