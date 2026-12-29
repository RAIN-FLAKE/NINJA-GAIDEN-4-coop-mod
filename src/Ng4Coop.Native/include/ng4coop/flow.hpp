#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ng4coop {

enum class GameMode { None, Story, Challenge, Training };
enum class Phase {
    Offline,
    RoomWaiting,
    StoryCharacterSelect,
    StorySaveSelect,
    ChallengeTypeSelect,
    ChallengeResumePrompt,
    ChallengeSaveSelect,
    ChallengeStageSelect,
    TrainingSetup,
    CharacterPreset,
    SortieSetup,
    StartAuthorized,
    Cutscene,
    WorldGate,
    InGame,
};
enum class StoryStartKind { NewGame, Continue, LoadGame };

struct MemberView {
    std::string id;
    std::string name;
    bool isHost = false;
    bool ready = false;
    std::string characterId;
    bool loadoutConfirmed = false;
    bool cutsceneReady = false;
    bool worldReady = false;
    bool worldSynced = false;
};

// These are the menu gates the future game adapter must enforce. In the
// offline state every value is false, so installing the mod alone never locks
// a single-player menu.
struct MenuPermissions {
    bool nativeCharacterSelectAllowed = false;
    bool nativeCharacterSelectLocked = false;
    bool equipmentEditAllowed = false;
    bool stageAndRulesEditAllowed = false;
    bool loadoutConfirmAllowed = false;
    bool startAllowed = false;
    bool storyCutsceneSkipAllowed = false;
};

// Pure, UI-independent co-op session state machine. No game memory or network
// objects enter this class, so its behaviour is unit-testable and deterministic.
class FlowDirector {
public:
    FlowDirector();

    bool CreateRoom(const std::string& hostId, const std::string& hostName);
    bool AddGuest(const std::string& id, const std::string& name);
    bool LeaveRoom(const std::string& id);
    void EndSession();
    bool SetReady(const std::string& id, bool ready);
    bool SetLobbyCharacter(const std::string& id, const std::string& characterId);
    bool HostChooseMode(const std::string& hostId, GameMode mode);

    bool ConfirmStoryCharacter(const std::string& id, const std::string& characterId);
    bool HostConfirmStorySave(const std::string& hostId, StoryStartKind kind, const std::string& slotId);

    bool HostConfirmChallengeType(const std::string& hostId, const std::string& typeId);
    bool HostDeclineResume(const std::string& hostId);
    bool HostAcceptResume(const std::string& hostId);
    bool HostConfirmChallengeSave(const std::string& hostId, const std::string& slotId);
    bool HostConfirmChallengeStage(const std::string& hostId, const std::string& stageId);
    bool HostConfirmTraining(const std::string& hostId, const std::string& settingId);
    bool HostOpenSortie(const std::string& hostId);

    bool ChooseCharacter(const std::string& id, const std::string& characterId);
    bool MarkLoadoutDirty(const std::string& id);
    bool ConfirmLoadout(const std::string& id);
    bool HostStart(const std::string& hostId);

    bool HostBeginCutscene(const std::string& hostId);
    bool SetCutsceneReady(const std::string& id);
    bool HostLeaveCutscene(const std::string& hostId, bool skipped);
    bool HostEnterWorldGate(const std::string& hostId);
    bool SetWorldReady(const std::string& id);
    bool SetWorldSynced(const std::string& id);
    bool HostReleaseWorld(const std::string& hostId);
    bool HostAbortToLobby(const std::string& hostId);

    Phase GetPhase() const { return phase_; }
    GameMode GetMode() const { return mode_; }
    void SetSoloTest(bool enabled) { soloTest_ = enabled; }
    bool SoloTest() const { return soloTest_; }
    bool InRoom() const { return phase_ != Phase::Offline; }
    const std::string& HostId() const { return hostId_; }
    const std::string& LastError() const { return lastError_; }
    const std::string& LastMessage() const { return lastMessage_; }
    const std::string& ChallengeTypeId() const { return challengeTypeId_; }
    const std::string& SaveSlotId() const { return saveSlotId_; }
    const std::string& StageId() const { return stageId_; }
    StoryStartKind GetStoryStartKind() const { return storyStartKind_; }
    bool WasLastCutsceneSkipped() const { return lastCutsceneSkipped_; }
    std::uint64_t Epoch() const { return epoch_; }

    std::vector<MemberView> Snapshot() const;
    MenuPermissions PermissionsFor(const std::string& id) const;
    int ReadyCount() const;
    int MemberCount() const { return static_cast<int>(order_.size()); }
    int CharactersSelectedCount() const;
    int LoadoutConfirmedCount() const;
    int CutsceneReadyCount() const;
    int WorldReadyCount() const;
    int WorldSyncedCount() const;
    bool AllReady() const;
    bool AllCharactersSelected() const;
    bool AllLoadoutConfirmed() const;
    bool AllCutsceneReady() const;
    bool AllWorldReady() const;
    bool AllWorldSynced() const;
    bool IsHost(const std::string& id) const { return id == hostId_ && !hostId_.empty(); }
    const MemberView* FindMember(const std::string& id) const;

    // Whole-room snapshot used by the Steam room transport (B2/C2). The
    // format is ASCII-only and bounded because Steam lobby metadata is a C
    // string. Restore rejects malformed or over-long input atomically.
    std::string SerializeState() const;
    bool DeserializeState(const std::string& data);

private:
    struct Member {
        std::string id;
        std::string name;
        bool isHost = false;
        bool ready = false;
        std::string characterId;
        bool loadoutConfirmed = false;
        bool cutsceneReady = false;
        bool worldReady = false;
        bool worldSynced = false;
    };

    bool Fail(const std::string& message);
    bool Ok(const std::string& message);
    bool HostInPhase(const std::string& hostId, Phase phase);
    bool MemberExists(const std::string& id);
    void ClearRunState(bool clearReady);
    void ResetGates();
    MemberView ToView(const Member& member) const;
    bool AllMembers(bool (*predicate)(const Member&)) const;

    std::map<std::string, Member> members_;
    std::vector<std::string> order_;
    std::string hostId_;
    std::string lastError_;
    std::string lastMessage_;
    GameMode mode_ = GameMode::None;
    Phase phase_ = Phase::Offline;
    StoryStartKind storyStartKind_ = StoryStartKind::NewGame;
    std::string challengeTypeId_;
    std::string saveSlotId_;
    std::string stageId_;
    bool lastCutsceneSkipped_ = false;
    std::uint64_t epoch_ = 0;
    bool soloTest_ = false;
};

} // namespace ng4coop
