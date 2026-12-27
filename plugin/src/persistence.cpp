// The world rides in the SKSE co-save, so it follows each save file (and dies
// with it). A readable copy of the last saved world goes next to the log.
#include "state.h"

#include <fstream>

namespace grudge::persistence {
namespace {

constexpr std::uint32_t kUniqueId = 'GRDG';
constexpr std::uint32_t kWorldRecord = 'WRLD';
constexpr std::uint32_t kWorldVersion = 1;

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
    const std::string blob = st.sim->save();
    if (!s->OpenRecord(kWorldRecord, kWorldVersion)) {
        spdlog::error("save: could not open the co-save record");
        return;
    }
    const auto size = static_cast<std::uint32_t>(blob.size());
    s->WriteRecordData(&size, sizeof(size));
    s->WriteRecordData(blob.data(), size);
    spdlog::info("save: world written ({:.1f} KB)", size / 1024.0);
    DumpCopy(blob);
    camps::Save(s);
    portraits::Save(s);
    standins::Save(s);
    bodies::Save(s);
    scars::Save(s);
    alife::Save(s);
    carts::Save(s);
    minds::Save(s);
    street::Save(s);
    rites::Save(s);
    tendrils::Save(s);
    kidnap::Save(s);
    defeat::Save(s);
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
    defeat::Revert();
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
