#include "ng4coop/c2_observer.hpp"

#include "ng4coop/log.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

namespace ng4coop {
namespace {

int FieldInt(const std::string& line, const char* key) {
    const size_t at = line.find(key);
    if (at == std::string::npos) return -1;
    return std::atoi(line.c_str() + at + std::char_traits<char>::length(key));
}

} // namespace

C2Observer::C2Observer(std::wstring inputLogPath) : path_(std::move(inputLogPath)) {}
C2Observer::~C2Observer() = default;

void C2Observer::Poll() {
    const ULONGLONG now = GetTickCount64();
    if (lastPollTick_ && now - lastPollTick_ < 300) return;
    lastPollTick_ = now;

    if (!started_) {
        HANDLE file = CreateFileW(path_.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            if (!missingLogged_) {
                LogWarn("c2.observe.waiting input=" + WideToUtf8(path_) + " (silent until the helper writes its log)");
                missingLogged_ = true;
            }
            return;
        }
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(file, &size)) size.QuadPart = 0;
        CloseHandle(file);
        offset_ = static_cast<unsigned long long>(size.QuadPart);
        fileSize_ = offset_;
        started_ = true;
        LogInfo("c2.observe.start mode=read-only-tail input=" + WideToUtf8(path_) +
                " offset=" + std::to_string(offset_));
        return;
    }
    ReadNewBytes();
}

bool C2Observer::ReadNewBytes() {
    HANDLE file = CreateFileW(path_.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        if (!missingLogged_) {
            LogWarn("c2.observe.waiting input=" + WideToUtf8(path_));
            missingLogged_ = true;
        }
        return false;
    }
    missingLogged_ = false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size)) { CloseHandle(file); return false; }
    fileSize_ = static_cast<unsigned long long>(size.QuadPart);
    if (fileSize_ < offset_) offset_ = fileSize_; // helper truncated/rotated its log
    if (fileSize_ == offset_) { CloseHandle(file); return false; }
    const unsigned long long remaining = fileSize_ - offset_;
    if (remaining > 1024ULL * 1024ULL) {
        offset_ = fileSize_ - 1024ULL * 1024ULL;
        pending_.clear();
        if (!limitLogged_) {
            LogWarn("c2.observe.catchup limited to last 1MiB of new input");
            limitLogged_ = true;
        }
    }
    const unsigned long long want = fileSize_ - offset_;
    std::vector<char> buffer(static_cast<size_t>(want));
    OVERLAPPED overlap{};
    overlap.Offset = static_cast<DWORD>(offset_ & 0xffffffffULL);
    overlap.OffsetHigh = static_cast<DWORD>(offset_ >> 32);
    DWORD got = 0;
    const BOOL ok = ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &got, &overlap);
    CloseHandle(file);
    if (!ok || got == 0) return false;
    offset_ += got;
    rawBytes_ += got;
    pending_.append(buffer.data(), got);
    size_t newline = 0;
    while ((newline = pending_.find('\n')) != std::string::npos) {
        std::string line = pending_.substr(0, newline);
        pending_.erase(0, newline + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        HandleLine(line);
    }
    if (pending_.size() > 8192) pending_.clear(); // never retain an unbounded partial line
    return true;
}

void C2Observer::HandleLine(const std::string& line) {
    // Track live Seori vs Yakumo/Ryu/Ayane identity from DINPUT8.log (for voice separation).
    if (line.find("Seori prototype v1 request roster=3") != std::string::npos ||
        line.find("Seori resource NewPlayer -> Seori_Player") != std::string::npos ||
        line.find("seori=1") != std::string::npos) {
        seoriActive_ = true;
    } else if (line.find("Seori prototype v1 request roster=0") != std::string::npos ||
               line.find("Seori prototype v1 request roster=1") != std::string::npos ||
               line.find("Seori prototype v1 request roster=2") != std::string::npos ||
               line.find("seori=0") != std::string::npos ||
               line.find("player spawn begin id=1") != std::string::npos ||
               line.find("player spawn begin id=2") != std::string::npos) {
        seoriActive_ = false;
    }

    struct Rule { const char* needle; const char* tag; C2ObservationKind kind; };
    static constexpr Rule rules[] = {
        {"Campaign title probe ", "title_probe", C2ObservationKind::TitleProbe},
        {"selector confirmation ", "selector_confirmation", C2ObservationKind::SelectorConfirmation},
        {"selector initialized", "selector_initialized", C2ObservationKind::SelectorInitialized},
        {"Campaign picker ", "campaign_picker", C2ObservationKind::CampaignPicker},
        {"Campaign launch resumed ", "campaign_launch", C2ObservationKind::CampaignLaunch},
        {"Campaign selection cleared", "campaign_selection_cleared", C2ObservationKind::SelectionCleared},
        {"Training state ", "training_state", C2ObservationKind::TrainingState},
    };
    for (const auto& rule : rules) {
        if (line.find(rule.needle) != std::string::npos) {
            ++observed_;
            lastKind_ = rule.kind;
            lastLine_ = line;
            if (rule.kind == C2ObservationKind::TitleProbe) {
                const int state = FieldInt(line, "state=");
                const int phase = FieldInt(line, "phase=");
                if (state == 2 && phase == 0) lastScreen_ = C2ObservedScreen::TitleMain;
                else if (state == 3 && (phase == 40 || phase == 41)) lastScreen_ = C2ObservedScreen::ChallengeResumePrompt;
                else if (state == 3 && phase >= 10 && phase <= 13) lastScreen_ = C2ObservedScreen::ChallengeLoadSlots;
                else if (state == 9 && phase == 1) lastScreen_ = C2ObservedScreen::StoryCheckpointOverwritePrompt;
                else lastScreen_ = C2ObservedScreen::Unknown;
            }
            observationQueue_.push_back(C2Observation{rule.kind, lastScreen_, line});
            LogInfo(std::string("c2.observe.") + rule.tag + " " + line);
            return;
        }
    }
}

std::vector<C2Observation> C2Observer::TakeObservations() {
    std::vector<C2Observation> out;
    out.swap(observationQueue_);
    return out;
}

} // namespace ng4coop
