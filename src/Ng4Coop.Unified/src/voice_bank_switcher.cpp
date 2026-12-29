#include "voice_bank_switcher.hpp"

#include "ng4coop/log.hpp"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace ng4coop {
namespace {

constexpr uint32_t kBankIds[] = {
    3874080089u, // pl0000_vo (Yakumo combat grunts / attack / damage / death voices)
    2690450041u, // Voice_Global (shared global voice bank)
};

const wchar_t* kLanguages[] = {
    L"Japanese",
    L"English(US)",
};

bool FileExistsW(const std::wstring& path) {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool ReadWholeFileW(const std::wstring& path, std::vector<uint8_t>& out, size_t maxBytes) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || static_cast<size_t>(sz.QuadPart) > maxBytes) {
        CloseHandle(h);
        return false;
    }
    out.resize(static_cast<size_t>(sz.QuadPart));
    DWORD got = 0;
    const BOOL ok = ReadFile(h, out.data(), static_cast<DWORD>(out.size()), &got, nullptr);
    CloseHandle(h);
    if (!ok || got != out.size()) {
        out.clear();
        return false;
    }
    return true;
}

std::string ToLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::wstring Utf8ToWideLocal(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &w[0], n);
    return w;
}

} // namespace

void VoiceBankSwitcher::Init(const std::wstring& gameRoot, bool enabled) {
    gameRoot_ = gameRoot;
    enabled_ = enabled;
    initialized_ = true;
    DiscoverBankPaths();
}

void VoiceBankSwitcher::SetEnabled(bool enabled) {
    if (enabled_ == enabled) return;
    enabled_ = enabled;
    if (enabled_) {
        needStageReapply_ = true;
        appliedProfile_ = Profile::None;
    }
}

const char* VoiceBankSwitcher::ActiveProfileName() const {
    switch (appliedProfile_) {
    case Profile::Yakumo: return "yakumo";
    case Profile::Ayane: return "ayane";
    default: return "none";
    }
}

bool VoiceBankSwitcher::ResolveWwiseApi() {
    if (wwiseChecked_) return wwiseReady_;
    wwiseChecked_ = true;
    HMODULE exe = GetModuleHandleW(nullptr);
    if (!exe) return false;
    getLangFn_ = reinterpret_cast<GetCurrentLanguageFn>(
        GetProcAddress(exe, "?GetCurrentLanguage@StreamMgr@AK@@YAPEB_WXZ"));
    unloadBankFn_ = reinterpret_cast<UnloadBankFn>(
        GetProcAddress(exe, "?UnloadBank@SoundEngine@AK@@YA?AW4AKRESULT@@IPEBXI@Z"));
    loadBankMemCopyFn_ = reinterpret_cast<LoadBankMemoryCopyFn>(
        GetProcAddress(exe, "?LoadBankMemoryCopy@SoundEngine@AK@@YA?AW4AKRESULT@@PEBXIAEAI@Z"));
    wwiseReady_ = (getLangFn_ != nullptr && unloadBankFn_ != nullptr && loadBankMemCopyFn_ != nullptr);
    LogInfo(std::string("voice_split.wwise_api ready=") + (wwiseReady_ ? "1" : "0") +
            " yakumo_banks=" + (hasYakumoBanks_ ? "1" : "0"));
    return wwiseReady_;
}

std::wstring VoiceBankSwitcher::FindSnapshotPathFromStateJson(
    const std::string& stateJson, const std::string& relPathLower) const {
    const std::string lower = ToLowerAscii(stateJson);
    const std::string needle = "\"" + relPathLower + "\"";
    size_t pos = lower.find(needle);
    if (pos == std::string::npos) return {};
    const size_t objEnd = lower.find('}', pos);
    if (objEnd == std::string::npos || objEnd - pos > 2048) return {};
    const size_t snapKey = lower.find("\"snapshotrel\"", pos);
    if (snapKey == std::string::npos || snapKey > objEnd) return {};
    const size_t colon = stateJson.find(':', snapKey + 13);
    if (colon == std::string::npos || colon > objEnd) return {};
    const size_t q1 = stateJson.find('"', colon + 1);
    if (q1 == std::string::npos || q1 > objEnd) return {};
    const size_t q2 = stateJson.find('"', q1 + 1);
    if (q2 == std::string::npos || q2 > objEnd) return {};
    std::string rel = stateJson.substr(q1 + 1, q2 - q1 - 1);
    std::replace(rel.begin(), rel.end(), '/', '\\');
    std::wstring full = gameRoot_ + L"\\" + Utf8ToWideLocal(rel);
    return FileExistsW(full) ? full : std::wstring();
}

void VoiceBankSwitcher::DiscoverBankPaths() {
    bankPaths_.clear();
    hasYakumoBanks_ = false;
    if (gameRoot_.empty()) return;

    std::string stateJson;
    std::vector<uint8_t> rawState;
    if (ReadWholeFileW(gameRoot_ + L"\\.ng4mm\\state.json", rawState, 16u * 1024u * 1024u)) {
        stateJson.assign(reinterpret_cast<const char*>(rawState.data()), rawState.size());
    }

    int foundPairs = 0;
    for (const wchar_t* lang : kLanguages) {
        for (uint32_t bankId : kBankIds) {
            const std::wstring idStr = std::to_wstring(bankId);
            const std::wstring key = std::wstring(lang) + L"/" + idStr;
            const std::wstring ayanePath = gameRoot_ + L"\\Assets\\Sounds\\" + lang + L"\\" + idStr + L".bnk";
            std::wstring yakumoPath = gameRoot_ + L"\\Assets\\Sounds\\YakumoOrig\\" + lang + L"\\" + idStr + L".bnk";
            if (!FileExistsW(yakumoPath) && !stateJson.empty()) {
                const std::string relLower = ToLowerAscii(
                    "assets/sounds/" + WideToUtf8(lang) + "/" + std::to_string(bankId) + ".bnk");
                yakumoPath = FindSnapshotPathFromStateJson(stateJson, relLower);
            }
            if (FileExistsW(ayanePath) && FileExistsW(yakumoPath)) {
                bankPaths_[key] = BankPaths{yakumoPath, ayanePath};
                ++foundPairs;
            }
        }
    }
    hasYakumoBanks_ = (foundPairs > 0);
    LogInfo("voice_split.discover pairs=" + std::to_string(foundPairs) +
            " state_json=" + (stateJson.empty() ? "0" : "1"));
}

const std::vector<uint8_t>* VoiceBankSwitcher::LoadCachedBytes(const std::wstring& path) {
    auto it = byteCache_.find(path);
    if (it != byteCache_.end()) return &it->second;
    std::vector<uint8_t> buf;
    if (!ReadWholeFileW(path, buf, 32u * 1024u * 1024u)) return nullptr;
    if (buf.size() < 16 || std::memcmp(buf.data(), "BKHD", 4) != 0) return nullptr;
    auto [ins, _] = byteCache_.emplace(path, std::move(buf));
    return &ins->second;
}

bool VoiceBankSwitcher::ApplyProfile(Profile profile, const std::wstring& lang) {
    if (!wwiseReady_ || profile == Profile::None) return false;
    bool anyOk = false;
    for (uint32_t bankId : kBankIds) {
        const std::wstring key = lang + L"/" + std::to_wstring(bankId);
        auto it = bankPaths_.find(key);
        if (it == bankPaths_.end()) continue;
        const std::wstring& path = (profile == Profile::Yakumo) ? it->second.yakumoPath : it->second.ayanePath;
        const auto* bytes = LoadCachedBytes(path);
        if (!bytes || bytes->empty()) continue;

        int unloadCount = 0;
        for (int tries = 0; tries < 4; ++tries) {
            const uint32_t ures = unloadBankFn_(bankId, nullptr, 0u);
            if (ures == 1u) {
                ++unloadCount;
            } else {
                break;
            }
        }
        uint32_t outBankId = 0;
        const uint32_t lres = loadBankMemCopyFn_(bytes->data(), static_cast<uint32_t>(bytes->size()), outBankId);
        LogInfo(std::string("voice_split.swap profile=") +
                (profile == Profile::Yakumo ? "yakumo" : "ayane") +
                " lang=" + WideToUtf8(lang) +
                " bank=" + std::to_string(bankId) +
                " bytes=" + std::to_string(bytes->size()) +
                " unloads=" + std::to_string(unloadCount) +
                " load_res=" + std::to_string(lres));
        if (lres == 1u) anyOk = true;
    }
    return anyOk;
}

void VoiceBankSwitcher::Tick(uint32_t localCharId, bool isSeori, uint64_t p1Impl, bool inPlayableLevel) {
    if (!initialized_ || !enabled_ || !hasYakumoBanks_) return;
    if (!inPlayableLevel || !p1Impl) {
        lastP1Impl_ = 0;
        return;
    }
    if (!ResolveWwiseApi()) return;

    // Ryu (charId == 1) uses his own pl0010_vo bank; leave pl0000_vo untouched.
    if (localCharId == 1u) return;

    const Profile desired = (localCharId == 0u && !isSeori) ? Profile::Yakumo : Profile::Ayane;
    const wchar_t* rawLang = getLangFn_ ? getLangFn_() : nullptr;
    std::wstring lang = (rawLang && rawLang[0]) ? std::wstring(rawLang) : L"Japanese";
    if (bankPaths_.find(lang + L"/3874080089") == bankPaths_.end()) {
        lang = L"Japanese";
    }

    const ULONGLONG now = GetTickCount64();
    if (p1Impl != lastP1Impl_) {
        lastP1Impl_ = p1Impl;
        // Wait 500ms after P1 spawns/reloads so the game finishes any stage LoadBank("pl0000_vo").
        pendingProfile_ = desired;
        pendingSwapAtMs_ = now + 500;
        needStageReapply_ = true;
        return;
    }

    if (desired != appliedProfile_ || lang != appliedLang_ || needStageReapply_) {
        if (pendingProfile_ != desired) {
            pendingProfile_ = desired;
            pendingSwapAtMs_ = now + 250;
            return;
        }
        if (pendingSwapAtMs_ && now < pendingSwapAtMs_) return;
        pendingSwapAtMs_ = 0;
        needStageReapply_ = false;
        if (ApplyProfile(desired, lang)) {
            appliedProfile_ = desired;
            appliedLang_ = lang;
        }
    }
}

} // namespace ng4coop
