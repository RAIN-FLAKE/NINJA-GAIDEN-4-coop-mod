#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace ng4coop {

enum class C2ObservationKind {
    None, TitleProbe, SelectorConfirmation, SelectorInitialized, CampaignPicker, CampaignLaunch, SelectionCleared, TrainingState
};
// C2-read screen classification. These values were derived from one real
// 2026-12-24 19:37 run (title -> CHALLENGE -> 章节挑战 -> resume prompt -> 否 ->
// 加载槽). Unknown is intentional for every state not verified in that run.
enum class C2ObservedScreen { Unknown, TitleMain, ChallengeResumePrompt, ChallengeLoadSlots, StoryCheckpointOverwritePrompt };

struct C2Observation {
    C2ObservationKind kind = C2ObservationKind::None;
    C2ObservedScreen screen = C2ObservedScreen::Unknown;
    std::string line;
};

// C2-read 第 0 层：只读跟随 DINPUT8.log 中已有的游戏诊断行。
// It does not hook game memory, inject input, or change any menu. The game's
// existing Playable/Seori helper writes the log; this class only tails it.
class C2Observer {
public:
    explicit C2Observer(std::wstring inputLogPath);
    ~C2Observer();
    C2Observer(const C2Observer&) = delete;
    C2Observer& operator=(const C2Observer&) = delete;

    // Call from the WINMM worker message loop. Internally throttled to ~300ms.
    void Poll();
    bool Started() const { return started_; }
    unsigned long long ObservedLines() const { return observed_; }
    C2ObservationKind LastKind() const { return lastKind_; }
    const std::string& LastLine() const { return lastLine_; }
    C2ObservedScreen LastScreen() const { return lastScreen_; }
    bool IsSeoriActive() const { return seoriActive_; }
    // Every matching line is queued; call once after each Poll and handle all
    // of them. A Poll may read several lines at once (e.g. selector
    // confirmation followed by campaign picker visibility in the same batch).
    std::vector<C2Observation> TakeObservations();

private:
    bool ReadNewBytes();
    void HandleLine(const std::string& line);

    std::wstring path_;
    std::string pending_;
    unsigned long long offset_ = 0;
    unsigned long long fileSize_ = 0;
    unsigned long long lastPollTick_ = 0;
    unsigned long long rawBytes_ = 0;
    unsigned long long observed_ = 0;
    C2ObservationKind lastKind_ = C2ObservationKind::None;
    std::string lastLine_;
    C2ObservedScreen lastScreen_ = C2ObservedScreen::Unknown;
    std::vector<C2Observation> observationQueue_;
    bool started_ = false;
    bool missingLogged_ = false;
    bool limitLogged_ = false;
    bool seoriActive_ = false;
};

} // namespace ng4coop
