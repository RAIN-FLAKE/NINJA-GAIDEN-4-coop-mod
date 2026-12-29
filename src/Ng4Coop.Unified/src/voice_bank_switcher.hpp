#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ng4coop {

// Separates Yakumo's original Wwise voice banks (pl0000_vo = 3874080089,
// Voice_Global = 2690450041) from Playable Ayane's replacement banks at runtime.
// - Yakumo (charId == 0 && !isSeori) -> original Yakumo voice banks
// - Ayane (charId == 2) & Seori (charId == 0 && isSeori) -> Playable Ayane voice banks
// - Ryu (charId == 1) -> untouched (uses pl0010_vo)
// Uses NG4's official PE-exported AK::SoundEngine APIs; reads original Yakumo
// backups automatically from .ng4mm/state.json snapshots (or Assets/Sounds/YakumoOrig).
class VoiceBankSwitcher {
public:
    void Init(const std::wstring& gameRoot, bool enabled);
    void SetEnabled(bool enabled);
    // Call periodically from the WINMM worker thread (never from render/physics hot path).
    void Tick(uint32_t localCharId, bool isSeori, uint64_t p1Impl, bool inPlayableLevel);

    bool HasYakumoBanks() const { return hasYakumoBanks_; }
    const char* ActiveProfileName() const;

private:
    enum class Profile { None, Yakumo, Ayane };

    struct BankPaths {
        std::wstring yakumoPath;
        std::wstring ayanePath;
    };

    bool ResolveWwiseApi();
    void DiscoverBankPaths();
    std::wstring FindSnapshotPathFromStateJson(const std::string& stateJson,
                                               const std::string& relPathLower) const;
    const std::vector<uint8_t>* LoadCachedBytes(const std::wstring& path);
    bool ApplyProfile(Profile profile, const std::wstring& lang);

    std::wstring gameRoot_;
    bool initialized_ = false;
    bool enabled_ = true;
    bool wwiseChecked_ = false;
    bool wwiseReady_ = false;
    bool hasYakumoBanks_ = false;

    using GetCurrentLanguageFn = const wchar_t* (*)();
    using UnloadBankFn = uint32_t (*)(uint32_t bankId, const void* inMemoryPtr, uint32_t memPoolId);
    using LoadBankMemoryCopyFn = uint32_t (*)(const void* memPtr, uint32_t size, uint32_t& outBankId);

    GetCurrentLanguageFn getLangFn_ = nullptr;
    UnloadBankFn unloadBankFn_ = nullptr;
    LoadBankMemoryCopyFn loadBankMemCopyFn_ = nullptr;

    // Key: "<lang>/<bankId>" -> {yakumoPath, ayanePath}
    std::map<std::wstring, BankPaths> bankPaths_;
    std::map<std::wstring, std::vector<uint8_t>> byteCache_;

    Profile appliedProfile_ = Profile::None;
    std::wstring appliedLang_;
    uint64_t lastP1Impl_ = 0;
    uint64_t pendingSwapAtMs_ = 0;
    Profile pendingProfile_ = Profile::None;
    bool needStageReapply_ = false;
};

} // namespace ng4coop
