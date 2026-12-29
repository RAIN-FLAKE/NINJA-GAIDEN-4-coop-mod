#pragma once

#include <windows.h>

#include <cstdint>
#include <string>

namespace ng4coop {

// Detects whether optional third-party character/costume mods (Playable Ayane,
// Seori Mode Unlocker) are installed in the active game directory so the co-op
// mod runs cleanly on BOTH pure vanilla NG4 and modded installations.
struct ModEnvironment {
    bool hasPlayableAyane = false;
    bool hasSeoriUnlocker = false;
    bool hasVoiceSnapshots = false;

    bool IsPureVanilla() const {
        return !hasPlayableAyane && !hasSeoriUnlocker;
    }

    bool IsCharacterSupported(uint32_t charId) const {
        if (charId <= 1u) return true;            // 0 = Yakumo, 1 = Ryu (always vanilla)
        if (charId == 2u) return hasPlayableAyane; // 2 = Ayane
        if (charId == 3u) return hasSeoriUnlocker; // 3 = Seori
        return false;
    }

    // Clamp unsupported modded characters safely back to an installed vanilla
    // character (Yakumo=0, or Ayane=2 if Ayane is present without Seori).
    uint32_t SanitizeCharacterId(uint32_t charId, bool* fellBack = nullptr) const {
        if (IsCharacterSupported(charId)) {
            if (fellBack) *fellBack = false;
            return charId;
        }
        if (fellBack) *fellBack = true;
        if (charId == 3u && hasPlayableAyane) return 2u;
        return 0u;
    }
};

inline bool FileExistsMinSize(const std::wstring& path, uint64_t minBytes = 1) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return false;
    if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return false;
    const uint64_t size = (static_cast<uint64_t>(data.nFileSizeHigh) << 32) |
                          static_cast<uint64_t>(data.nFileSizeLow);
    return size >= minBytes;
}

inline ModEnvironment DetectModEnvironment(const std::wstring& gameDir) {
    ModEnvironment env{};
    if (gameDir.empty()) return env;
    // Playable Ayane ships a substantial DINPUT8.dll (~1.5-2.5 MB).
    env.hasPlayableAyane = FileExistsMinSize(gameDir + L"\\DINPUT8.dll", 128ull * 1024ull);
    // Seori Mode Unlocker deploys Assets/seori_slot.dat on top of Playable Ayane.
    env.hasSeoriUnlocker = env.hasPlayableAyane &&
                           FileExistsMinSize(gameDir + L"\\Assets\\seori_slot.dat", 1);
    env.hasVoiceSnapshots = FileExistsMinSize(gameDir + L"\\.ng4mm\\state.json", 16) ||
                            FileExistsMinSize(gameDir + L"\\Assets\\Sounds\\YakumoOrig\\3874080089.bnk", 1024);
    return env;
}

} // namespace ng4coop
