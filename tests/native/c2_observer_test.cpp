#include "ng4coop/c2_observer.hpp"
#include "ng4coop/log.hpp"

#include <windows.h>

#include <cstdio>
#include <string>

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) return 2;
    const std::wstring dataDir = argv[1];
    const std::wstring input = argv[2];
    CreateDirectoryW(dataDir.c_str(), nullptr);
    HANDLE h = CreateFileW(input.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    ng4coop::LogScope log(dataDir, L"observer-test", L"C2TEST");
    ng4coop::C2Observer observer(input);
    observer.Poll();
    if (!observer.Started()) { std::printf("not_started\n"); return 3; }
    const char sample[] =
        "100 Campaign title probe state=2 next=5 phase=0\n"
        "101 selector confirmation phase=0 index=3\n"
        "102 Campaign picker interactive\n"
        "103 ignored unrelated line\n"
        "104 Training state unknown\n";
    FILE* f = _wfopen(input.c_str(), L"ab");
    if (!f) return 4;
    fwrite(sample, 1, sizeof(sample) - 1, f);
    fclose(f);
    Sleep(350);
    observer.Poll();
    std::printf("c2_observer_started=%d observed=%llu\n", observer.Started() ? 1 : 0, observer.ObservedLines());
    if (!observer.Started() || observer.ObservedLines() != 4) return 5;
    if (observer.LastKind() != ng4coop::C2ObservationKind::TrainingState) return 6;
    if (observer.LastLine().find("Training state") == std::string::npos) return 7;
    if (observer.LastScreen() != ng4coop::C2ObservedScreen::TitleMain) return 8;
    const auto first = observer.TakeObservations();
    if (first.size() != 4 || first[1].kind != ng4coop::C2ObservationKind::SelectorConfirmation) return 12;
    const char more[] =
        "200 Campaign title probe state=3 next=-1 phase=40 title=1 scene=1 component_count=66 selector_index=47 selector=1 background=0\n"
        "201 Campaign title probe state=3 next=-1 phase=41 title=1 scene=1 component_count=66 selector_index=47 selector=1 background=0\n"
        "202 Campaign title probe state=3 next=-1 phase=13 title=1 scene=1 component_count=66 selector_index=47 selector=1 background=0\n";
    f = _wfopen(input.c_str(), L"ab");
    if (!f) return 9;
    fwrite(more, 1, sizeof(more) - 1, f);
    fclose(f);
    Sleep(350);
    observer.Poll();
    std::printf("c2_observer_screens=%d observed=%llu\n", static_cast<int>(observer.LastScreen()), observer.ObservedLines());
    if (observer.ObservedLines() != 7) return 10;
    if (observer.LastScreen() != ng4coop::C2ObservedScreen::ChallengeLoadSlots) return 11;
    const auto second = observer.TakeObservations();
    if (second.size() != 3) return 13;
    if (second[0].screen != ng4coop::C2ObservedScreen::ChallengeResumePrompt) return 14;
    if (second[2].screen != ng4coop::C2ObservedScreen::ChallengeLoadSlots) return 15;
    const char checkpoint[] =
        "203 Campaign title probe state=9 next=-1 phase=1 title=1 scene=1 component_count=66 selector_index=47 selector=1 background=0\n";
    f = _wfopen(input.c_str(), L"ab");
    if (!f) return 16;
    fwrite(checkpoint, 1, sizeof(checkpoint) - 1, f);
    fclose(f);
    Sleep(350);
    observer.Poll();
    const auto third = observer.TakeObservations();
    if (third.size() != 1 || third[0].screen != ng4coop::C2ObservedScreen::StoryCheckpointOverwritePrompt) return 17;
    return 0;
}
