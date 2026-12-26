#include "ng4coop/flow.hpp"
#include "ng4coop/protocol.hpp"

#include <cstdio>
#include <string>

using ng4coop::FlowDirector;
using ng4coop::GameMode;
using ng4coop::MenuPermissions;
using ng4coop::Phase;
using ng4coop::ProbeMessage;
using ng4coop::StoryStartKind;

namespace {
int g_checks = 0;
int g_failed = 0;

#define CHECK(expr) do { ++g_checks; if (!(expr)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #expr); } } while (0)

bool AnyPermission(const MenuPermissions& p) {
    return p.nativeCharacterSelectAllowed || p.nativeCharacterSelectLocked || p.equipmentEditAllowed ||
           p.stageAndRulesEditAllowed || p.loadoutConfirmAllowed || p.startAllowed || p.storyCutsceneSkipAllowed;
}

void MakeReady(FlowDirector& f) {
    CHECK(f.CreateRoom("host", "Host"));
    CHECK(f.AddGuest("friend", "Friend"));
    CHECK(f.SetReady("host", true));
    CHECK(f.SetReady("friend", true));
    CHECK(f.AllReady());
}

void RejectEverything(const MenuPermissions& p) {
    CHECK(!AnyPermission(p));
}

void TestOfflineAndRoomLocks() {
    FlowDirector f;
    CHECK(f.GetPhase() == Phase::Offline);
    RejectEverything(f.PermissionsFor("host"));
    RejectEverything(f.PermissionsFor("friend"));
    CHECK(!f.InRoom());
    CHECK(!f.HostChooseMode("host", GameMode::Story));

    CHECK(f.CreateRoom("host", "Host"));
    CHECK(f.AddGuest("friend", "Friend"));
    CHECK(f.HostId() == "host");
    CHECK(f.MemberCount() == 2);
    const auto hostBefore = f.PermissionsFor("host");
    const auto guestBefore = f.PermissionsFor("friend");
    CHECK(!hostBefore.nativeCharacterSelectLocked && !hostBefore.equipmentEditAllowed && !hostBefore.startAllowed);
    CHECK(!guestBefore.nativeCharacterSelectLocked && !guestBefore.equipmentEditAllowed && !guestBefore.startAllowed);
    CHECK(!f.HostChooseMode("host", GameMode::Story)); // not ready yet
    CHECK(f.SetReady("host", true));
    CHECK(!f.HostChooseMode("host", GameMode::Story)); // still missing guest readiness
    CHECK(f.SetReady("friend", true));
    CHECK(f.AllReady());
    CHECK(!f.HostChooseMode("friend", GameMode::Story)); // guests cannot choose a mode
    CHECK(f.HostChooseMode("host", GameMode::Story));
    CHECK(f.GetPhase() == Phase::StoryCharacterSelect);
    CHECK(f.PermissionsFor("host").nativeCharacterSelectAllowed);
    CHECK(f.PermissionsFor("friend").nativeCharacterSelectAllowed);
    CHECK(!f.PermissionsFor("host").nativeCharacterSelectLocked);
    CHECK(f.LeaveRoom("host"));
    CHECK(f.GetPhase() == Phase::Offline);
    RejectEverything(f.PermissionsFor("host"));
}

void TestStoryFlow() {
    FlowDirector f;
    MakeReady(f);
    CHECK(f.HostChooseMode("host", GameMode::Story));
    CHECK(f.GetPhase() == Phase::StoryCharacterSelect);
    CHECK(f.ConfirmStoryCharacter("host", "ayane"));
    CHECK(f.GetPhase() == Phase::StoryCharacterSelect); // still waiting for friend
    CHECK(!f.HostConfirmStorySave("host", StoryStartKind::NewGame, "NEW"));
    CHECK(f.ConfirmStoryCharacter("friend", "ryu"));
    CHECK(f.GetPhase() == Phase::StorySaveSelect);
    CHECK(f.AllCharactersSelected());
    CHECK(!f.HostConfirmStorySave("friend", StoryStartKind::NewGame, "NEW"));
    CHECK(!f.HostConfirmStorySave("host", StoryStartKind::Continue, "")); // Continue needs host slot
    CHECK(f.HostConfirmStorySave("host", StoryStartKind::NewGame, "NEW"));
    CHECK(f.GetPhase() == Phase::StartAuthorized);
    CHECK(f.HostConfirmStorySave("host", StoryStartKind::NewGame, "NEW") == false);
    CHECK(f.HostBeginCutscene("host"));
    CHECK(f.GetPhase() == Phase::Cutscene);
    CHECK(!f.PermissionsFor("friend").storyCutsceneSkipAllowed); // not ready yet
    CHECK(!f.HostLeaveCutscene("host", true));
    CHECK(f.SetCutsceneReady("host"));
    CHECK(!f.PermissionsFor("host").storyCutsceneSkipAllowed); // guest is still not ready
    CHECK(!f.PermissionsFor("friend").storyCutsceneSkipAllowed);
    CHECK(f.SetCutsceneReady("friend"));
    CHECK(f.PermissionsFor("host").storyCutsceneSkipAllowed);
    CHECK(!f.PermissionsFor("friend").storyCutsceneSkipAllowed);
    CHECK(!f.HostLeaveCutscene("friend", true));
    CHECK(f.HostLeaveCutscene("host", true));
    CHECK(f.WasLastCutsceneSkipped());
    CHECK(f.GetPhase() == Phase::WorldGate);
    CHECK(!f.SetWorldSynced("host")); // must be paused/ready first
    CHECK(f.SetWorldReady("host"));
    CHECK(f.SetWorldSynced("host"));
    CHECK(f.SetWorldReady("friend"));
    CHECK(!f.HostReleaseWorld("host")); // friend not synced yet
    CHECK(f.SetWorldSynced("friend"));
    CHECK(!f.HostReleaseWorld("friend"));
    CHECK(f.HostReleaseWorld("host"));
    CHECK(f.GetPhase() == Phase::InGame);
    CHECK(f.LeaveRoom("friend"));
    CHECK(f.GetPhase() == Phase::RoomWaiting);
    CHECK(f.MemberCount() == 1);
    CHECK(!f.AllReady());
    RejectEverything(f.PermissionsFor("friend"));
}

void TestChallengeAndSortieLocks() {
    FlowDirector f;
    MakeReady(f);
    CHECK(f.HostChooseMode("host", GameMode::Challenge));
    CHECK(f.GetPhase() == Phase::ChallengeTypeSelect);
    CHECK(!f.HostConfirmChallengeType("friend", "chapter"));
    CHECK(f.HostConfirmChallengeType("host", "chapter"));
    CHECK(f.GetPhase() == Phase::ChallengeResumePrompt);
    CHECK(!f.HostAcceptResume("host")); // intentionally unverified branch
    CHECK(f.GetPhase() == Phase::ChallengeResumePrompt);
    CHECK(!f.HostDeclineResume("friend"));
    CHECK(f.HostDeclineResume("host"));
    CHECK(f.GetPhase() == Phase::ChallengeSaveSelect);
    CHECK(!f.HostConfirmChallengeSave("host", ""));
    CHECK(f.HostConfirmChallengeSave("host", "AUTO_EX_03"));
    CHECK(f.GetPhase() == Phase::ChallengeStageSelect);
    CHECK(f.HostConfirmChallengeStage("host", "chapter_01"));
    CHECK(f.GetPhase() == Phase::CharacterPreset);
    CHECK(!f.PermissionsFor("host").nativeCharacterSelectLocked); // not in sortie yet
    CHECK(f.ChooseCharacter("host", "ayane"));
    CHECK(!f.HostOpenSortie("host")); // friend has not chosen
    CHECK(f.ChooseCharacter("friend", "ryu"));
    CHECK(f.HostOpenSortie("host"));
    CHECK(f.GetPhase() == Phase::SortieSetup);
    const auto host = f.PermissionsFor("host");
    const auto guest = f.PermissionsFor("friend");
    CHECK(host.nativeCharacterSelectLocked && guest.nativeCharacterSelectLocked);
    CHECK(host.equipmentEditAllowed && guest.equipmentEditAllowed);
    CHECK(host.loadoutConfirmAllowed && guest.loadoutConfirmAllowed);
    CHECK(!host.stageAndRulesEditAllowed && !guest.stageAndRulesEditAllowed);
    CHECK(!host.startAllowed && !guest.startAllowed);
    CHECK(!f.ChooseCharacter("host", "seori")); // locked inside sortie
    CHECK(!f.HostStart("host"));
    CHECK(f.ConfirmLoadout("host"));
    CHECK(!f.PermissionsFor("host").startAllowed); // friend still missing
    CHECK(f.ConfirmLoadout("friend"));
    CHECK(f.AllLoadoutConfirmed());
    CHECK(f.PermissionsFor("host").startAllowed);
    CHECK(!f.PermissionsFor("friend").startAllowed); // only host starts
    CHECK(f.MarkLoadoutDirty("friend"));
    CHECK(!f.AllLoadoutConfirmed());
    CHECK(!f.PermissionsFor("host").startAllowed);
    CHECK(!f.HostStart("host"));
    CHECK(f.ConfirmLoadout("friend"));
    CHECK(f.HostStart("host"));
    CHECK(f.GetPhase() == Phase::StartAuthorized);
    CHECK(!f.ChooseCharacter("host", "seori"));
    CHECK(f.HostEnterWorldGate("host"));
    CHECK(f.GetPhase() == Phase::WorldGate);
    CHECK(f.SetWorldReady("host"));
    CHECK(f.SetWorldSynced("host"));
    CHECK(f.SetWorldReady("friend"));
    CHECK(f.SetWorldSynced("friend"));
    CHECK(f.HostReleaseWorld("host"));
    CHECK(f.GetPhase() == Phase::InGame);
    CHECK(f.HostAbortToLobby("host"));
    CHECK(f.GetPhase() == Phase::RoomWaiting);
    CHECK(!f.AllReady()); // next run requires ready again
    CHECK(!f.PermissionsFor("host").nativeCharacterSelectLocked); // no lingering lock
    CHECK(f.LeaveRoom("host"));
    CHECK(f.GetPhase() == Phase::Offline);
    RejectEverything(f.PermissionsFor("host"));
}

void TestTrainingAndGuards() {
    FlowDirector f;
    MakeReady(f);
    CHECK(f.HostChooseMode("host", GameMode::Training));
    CHECK(f.GetPhase() == Phase::TrainingSetup);
    CHECK(f.HostConfirmTraining("host", "training_basic"));
    CHECK(f.GetPhase() == Phase::CharacterPreset);
    CHECK(f.ChooseCharacter("host", "ayane"));
    CHECK(f.ChooseCharacter("friend", "seori"));
    CHECK(f.HostOpenSortie("host"));
    CHECK(f.GetPhase() == Phase::SortieSetup);
    CHECK(f.LeaveRoom("friend"));
    CHECK(f.GetPhase() == Phase::RoomWaiting);
    CHECK(f.GetMode() == GameMode::None);
    CHECK(f.LeaveRoom("nobody") == false);
    CHECK(f.HostChooseMode("host", GameMode::Training) == false); // no guest
}

void TestProtocol() {
    ProbeMessage m;
    m.kind = 1;
    m.senderSteamId = 76561198000000001ULL;
    m.nonce = 0x1122334455667788ULL;
    m.processId = 1234;
    const auto bytes = ng4coop::EncodeProbeMessage(m);
    const auto decoded = ng4coop::DecodeProbeMessage(bytes.data(), bytes.size());
    CHECK(decoded.has_value());
    CHECK(decoded->magic == 0x3443474E && decoded->version == 1 && decoded->kind == 1);
    CHECK(decoded->senderSteamId == m.senderSteamId && decoded->nonce == m.nonce && decoded->processId == 1234);
    CHECK(!ng4coop::DecodeProbeMessage(bytes.data(), 31).has_value());
    CHECK(!ng4coop::DecodeProbeMessage(bytes.data(), 33).has_value());
    auto bad = bytes; bad[0] ^= 0xFF;
    CHECK(!ng4coop::DecodeProbeMessage(bad.data(), bad.size()).has_value());
    bad = bytes; bad[4] = 2;
    CHECK(!ng4coop::DecodeProbeMessage(bad.data(), bad.size()).has_value());
    bad = bytes; bad[6] = 9;
    CHECK(!ng4coop::DecodeProbeMessage(bad.data(), bad.size()).has_value());
    CHECK(!ng4coop::DecodeProbeMessage(nullptr, 32).has_value());
}

void TestFlowSnapshotRoundTrip() {
    FlowDirector a;
    MakeReady(a);
    CHECK(a.HostChooseMode("host", GameMode::Challenge));
    CHECK(a.HostConfirmChallengeType("host", "chapter"));
    CHECK(a.HostDeclineResume("host"));
    CHECK(a.HostConfirmChallengeSave("host", "AUTO_EX_03"));
    CHECK(a.HostConfirmChallengeStage("host", "chapter_01"));
    CHECK(a.ChooseCharacter("host", "ayane"));
    CHECK(a.ChooseCharacter("friend", "ryu"));
    CHECK(a.HostOpenSortie("host"));
    CHECK(a.ConfirmLoadout("host"));
    CHECK(a.MarkLoadoutDirty("host"));

    const std::string snapshot = a.SerializeState();
    CHECK(snapshot.rfind("ng4flow=1\n", 0) == 0);
    FlowDirector b;
    CHECK(b.DeserializeState(snapshot));
    CHECK(b.GetPhase() == a.GetPhase());
    CHECK(b.GetMode() == a.GetMode());
    CHECK(b.HostId() == a.HostId());
    CHECK(b.ChallengeTypeId() == a.ChallengeTypeId());
    CHECK(b.SaveSlotId() == a.SaveSlotId());
    CHECK(b.StageId() == a.StageId());
    CHECK(b.MemberCount() == a.MemberCount());
    CHECK(b.AllCharactersSelected() == a.AllCharactersSelected());
    CHECK(b.LoadoutConfirmedCount() == a.LoadoutConfirmedCount());
    CHECK(b.PermissionsFor("host").startAllowed == a.PermissionsFor("host").startAllowed);
    CHECK(b.PermissionsFor("friend").nativeCharacterSelectLocked);
    CHECK(b.SerializeState() == snapshot);

    // Real Steam ids are long strings; the snapshot is ASCII-only and must
    // round-trip them without losing membership or per-member fields.
    FlowDirector ids;
    CHECK(ids.CreateRoom("76561198000000001", "Host"));
    CHECK(ids.AddGuest("76561198000000002", "Guest"));
    CHECK(ids.SetReady("76561198000000001", true));
    CHECK(ids.SetReady("76561198000000002", true));
    CHECK(ids.HostChooseMode("76561198000000001", GameMode::Story));
    CHECK(ids.ConfirmStoryCharacter("76561198000000002", "seori"));
    CHECK(ids.ConfirmStoryCharacter("76561198000000001", "ayane"));
    FlowDirector idsCopy;
    CHECK(idsCopy.DeserializeState(ids.SerializeState()));
    CHECK(idsCopy.GetPhase() == Phase::StorySaveSelect);
    CHECK(idsCopy.Snapshot()[1].characterId == "seori");
    CHECK(!idsCopy.ConfirmStoryCharacter("76561198000000002", "ryu")); // now host chooses save

    FlowDirector reject;
    CHECK(!reject.DeserializeState(""));
    CHECK(!reject.DeserializeState("ng4flow=2\n"));
    CHECK(!reject.DeserializeState(snapshot.substr(0, snapshot.size() - 12)));
    CHECK(!reject.DeserializeState(snapshot + "junk=1\n"));
    CHECK(!reject.DeserializeState(snapshot + snapshot)); // duplicate header/members
    CHECK(reject.GetPhase() == Phase::Offline);
}

void TestSoloTestMode() {
    FlowDirector normal;
    CHECK(normal.CreateRoom("host", "Host"));
    CHECK(normal.SetReady("host", true));
    CHECK(!normal.AllReady()); // normal room still needs >=2
    CHECK(!normal.HostChooseMode("host", GameMode::Story));

    FlowDirector solo;
    CHECK(!solo.SoloTest());
    solo.SetSoloTest(true);
    CHECK(solo.SoloTest());
    CHECK(solo.CreateRoom("host", "Host"));
    CHECK(solo.SoloTest());
    CHECK(solo.SetReady("host", true));
    CHECK(solo.AllReady());
    CHECK(solo.HostChooseMode("host", GameMode::Challenge));
    CHECK(solo.HostConfirmChallengeType("host", "chapter"));
    CHECK(solo.HostDeclineResume("host"));
    CHECK(solo.HostConfirmChallengeSave("host", "AUTO_EX_03"));
    CHECK(solo.HostConfirmChallengeStage("host", "chapter_01"));
    CHECK(solo.ChooseCharacter("host", "ayane"));
    CHECK(solo.HostOpenSortie("host"));
    CHECK(solo.ConfirmLoadout("host"));
    CHECK(solo.HostStart("host"));
    CHECK(solo.GetPhase() == Phase::StartAuthorized);

    FlowDirector copy;
    CHECK(copy.DeserializeState(solo.SerializeState()));
    CHECK(copy.SoloTest());
    CHECK(copy.GetPhase() == Phase::StartAuthorized);
}

} // namespace

int main() {
    TestOfflineAndRoomLocks();
    TestStoryFlow();
    TestChallengeAndSortieLocks();
    TestTrainingAndGuards();
    TestProtocol();
    TestFlowSnapshotRoundTrip();
    TestSoloTestMode();
    std::printf("NGC4_NATIVE_CHECKS=%d FAILED=%d\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
