#include "aob_scan.hpp"
#include "ng4coop/local_udp_transport.hpp"
#include "ng4coop/mod_env.hpp"
#include "ng4coop/p2p_protocol.hpp"
#include "ng4coop/unified_config.hpp"
#include "p2_runtime.hpp"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace {

int g_checks = 0;
int g_failures = 0;

void Check(bool ok, const char* msg) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::printf("FAIL: %s\n", msg);
    }
}

bool Near(float a, float b, float eps = 1e-5f) {
    return std::fabs(a - b) <= eps;
}

void TestConfig() {
    ng4coop::UnifiedConfig cfg{};
    Check(cfg.enable_p2_hooks, "default enable_p2_hooks");
    Check(!cfg.auto_spawn_p2, "default auto_spawn_p2=false");
    Check(cfg.block_p2_hud, "default block_p2_hud=true");
    Check(cfg.block_p2_camera, "default block_p2_camera=true");
    Check(cfg.block_p2_lockon_ui, "default block_p2_lockon_ui=true");
    Check(cfg.enable_ui_menu_lock, "default enable_ui_menu_lock=true");
    Check(cfg.enable_save_guard, "default enable_save_guard=true");
    Check(cfg.auto_world_gate, "default auto_world_gate=true");
    Check(cfg.show_net_metrics, "default show_net_metrics=true");
    Check(cfg.separate_yakumo_voice, "default separate_yakumo_voice=true");
    Check(cfg.p2_isolate_mode == 2, "default p2_isolate_mode=2");

    const std::string ini =
        "\xEF\xBB\xBF; comment\n"
        "[p2]\n"
        "auto_spawn_p2 = true # inline\n"
        "p2_isolate_mode = 99\n" // clamped to 3
        "block_p2_hud = 0\n"
        "block_p2_camera = 0\n"
        "block_p2_lockon_ui = 0\n"
        "enable_ui_menu_lock = 0\n"
        "enable_save_guard = 0\n"
        "auto_world_gate = 0\n"
        "separate_yakumo_voice = 0\n"
        "force_p2_character = 2\n"
        "force_p2_costume = 3\n"
        "drive_mode = 0\n"
        "drift_snap_distance = 2.75\n"
        "[mirror]\n"
        "mirror_test = on\n"
        "mirror_delay_frames = 20\n"
        "mirror_offset_x = 3.5\n"
        "[p2p]\n"
        "p2p_send_hz = 60\n"
        "[enemy]\n"
        "enable_enemy_hooks = 1\n"
        "enemy_radar_hud = true\n"
        "enemy_sync_mode = 2\n"
        "enemy_send_hz = 25\n"
        "[ui]\n"
        "show_hud_toast = false\n"
        "show_net_metrics = false\n";
    ng4coop::ParseUnifiedConfigText(ini, cfg);
    Check(cfg.auto_spawn_p2, "parse bool true");
    Check(cfg.p2_isolate_mode == 3, "clamp isolate_mode to 3");
    Check(!cfg.block_p2_hud, "parse bool 0");
    Check(!cfg.block_p2_camera, "parse block_p2_camera 0");
    Check(!cfg.block_p2_lockon_ui && !cfg.enable_ui_menu_lock && !cfg.enable_save_guard &&
          !cfg.auto_world_gate && !cfg.separate_yakumo_voice, "parse lockon/ui_lock/save_guard/world_gate/voice");
    Check(!cfg.show_net_metrics, "parse show_net_metrics false");
    Check(cfg.force_p2_character == 2 && cfg.force_p2_costume == 3, "parse force char/costume");
    Check(cfg.drive_mode == 0, "parse drive_mode 0");
    Check(Near(cfg.drift_snap_distance, 2.75f), "parse drift_snap_distance");
    Check(!cfg.show_hud_toast, "parse show_hud_toast false");
    Check(cfg.mirror_test, "parse bool on");
    Check(cfg.mirror_delay_frames == 20, "parse delay frames");
    Check(Near(cfg.mirror_offset_x, 3.5f), "parse offset float");
    Check(cfg.p2p_send_hz == 60, "parse send hz");
    Check(cfg.enable_enemy_hooks && cfg.enemy_radar_hud && cfg.enemy_sync_mode == 2 && cfg.enemy_send_hz == 25,
          "parse [enemy] config");

    const std::string serialized = ng4coop::FormatUnifiedConfigText(cfg);
    ng4coop::UnifiedConfig roundtrip{};
    ng4coop::ParseUnifiedConfigText(serialized, roundtrip);
    Check(roundtrip.auto_spawn_p2 == cfg.auto_spawn_p2, "roundtrip auto_spawn_p2");
    Check(roundtrip.p2_isolate_mode == cfg.p2_isolate_mode, "roundtrip isolate_mode");
    Check(roundtrip.block_p2_hud == cfg.block_p2_hud, "roundtrip block_p2_hud");
    Check(roundtrip.block_p2_camera == cfg.block_p2_camera, "roundtrip block_p2_camera");
    Check(roundtrip.block_p2_lockon_ui == cfg.block_p2_lockon_ui &&
          roundtrip.enable_ui_menu_lock == cfg.enable_ui_menu_lock &&
          roundtrip.enable_save_guard == cfg.enable_save_guard &&
          roundtrip.auto_world_gate == cfg.auto_world_gate &&
          roundtrip.show_net_metrics == cfg.show_net_metrics &&
          roundtrip.separate_yakumo_voice == cfg.separate_yakumo_voice &&
          roundtrip.force_p2_character == cfg.force_p2_character &&
          roundtrip.force_p2_costume == cfg.force_p2_costume, "roundtrip 0.8.0 config");
    Check(roundtrip.drive_mode == cfg.drive_mode, "roundtrip drive_mode");
    Check(Near(roundtrip.drift_snap_distance, cfg.drift_snap_distance), "roundtrip drift_snap");
    Check(roundtrip.show_hud_toast == cfg.show_hud_toast, "roundtrip show_hud_toast");
    Check(roundtrip.mirror_test == cfg.mirror_test, "roundtrip mirror_test");
    Check(roundtrip.mirror_delay_frames == cfg.mirror_delay_frames, "roundtrip delay");
    Check(Near(roundtrip.mirror_offset_x, cfg.mirror_offset_x), "roundtrip offset");
    Check(roundtrip.p2p_send_hz == cfg.p2p_send_hz, "roundtrip send_hz");
    Check(roundtrip.enable_enemy_hooks == cfg.enable_enemy_hooks &&
          roundtrip.enemy_radar_hud == cfg.enemy_radar_hud &&
          roundtrip.enemy_sync_mode == cfg.enemy_sync_mode &&
          roundtrip.enemy_send_hz == cfg.enemy_send_hz, "roundtrip [enemy] config");
}

void TestPackets() {
    ng4coop::PlayerStatePacket src{};
    src.seq = 42;
    src.flags = 0x5A;
    src.senderSteamId = 76561198000000123ULL;
    src.pos[0] = 10.25f; src.pos[1] = -3.5f; src.pos[2] = 7.75f; src.pos[3] = 1.0f;
    src.rot[0] = 0.0f; src.rot[1] = 0.7071f; src.rot[2] = 0.0f; src.rot[3] = 0.7071f;
    src.hp = 3500; src.maxHp = 4000;
    src.weaponId = 2; src.actionState = 11;
    src.timestampMs = 999999;
    src.actionMasks[0] = 0x123456789ABCDEF0ULL;
    src.actionMasks[1] = 0x0F0F0F0F0F0F0F0FULL;
    src.actionMasks[2] = 0x0000000000001001ULL;
    src.actionMasks[3] = 0x0000000000000005ULL;
    src.moveStick[0] = 0.95f; src.moveStick[1] = 0.6f; src.moveStick[2] = -0.8f;
    src.inputSeq = 777;
    src.vel[0] = 4.25f; src.vel[1] = -1.5f; src.vel[2] = 6.75f;
    src.actionSubState = 9;
    src.inputHistory[0] = {777u, 0u, 0x0000000000000101ULL};
    src.inputHistory[1] = {776u, 0u, 0x0000000000000002ULL};
    src.inputHistory[2] = {775u, 0u, 0x0000000000000004ULL};

    const auto enc = ng4coop::EncodePlayerState(src);
    Check(enc.size() == 256, "PlayerStatePacket encoded size 256");
    const auto dec = ng4coop::DecodePlayerState(enc.data(), enc.size());
    Check(dec.has_value(), "PlayerStatePacket decoded");
    if (dec) {
        Check(dec->seq == 42 && dec->flags == 0x5A, "state seq/flags");
        Check(dec->senderSteamId == 76561198000000123ULL, "state steamId");
        Check(Near(dec->pos[0], 10.25f) && Near(dec->pos[1], -3.5f) && Near(dec->pos[2], 7.75f), "state pos");
        Check(Near(dec->rot[1], 0.7071f) && Near(dec->rot[3], 0.7071f), "state rot");
        Check(dec->hp == 3500 && dec->maxHp == 4000, "state hp");
        Check(dec->weaponId == 2 && dec->actionState == 11, "state weapon/action");
        Check(dec->actionMasks[0] == 0x123456789ABCDEF0ULL && dec->actionMasks[2] == 0x1001ULL, "state actionMasks");
        Check(Near(dec->moveStick[0], 0.95f) && Near(dec->moveStick[1], 0.6f) && Near(dec->moveStick[2], -0.8f), "state moveStick");
        Check(dec->inputSeq == 777, "state inputSeq");
        Check(Near(dec->vel[0], 4.25f) && Near(dec->vel[1], -1.5f) && Near(dec->vel[2], 6.75f), "state vel");
        Check(dec->actionSubState == 9, "state actionSubState");
        Check(dec->inputHistory[0].inputSeq == 777u && dec->inputHistory[0].pressedMask == 0x101ULL &&
              dec->inputHistory[1].inputSeq == 776u && dec->inputHistory[1].pressedMask == 0x2ULL &&
              dec->inputHistory[2].inputSeq == 775u && dec->inputHistory[2].pressedMask == 0x4ULL,
              "state inputHistory");
    }
    Check(!ng4coop::DecodePlayerState(enc.data(), enc.size() - 1).has_value(), "reject truncated state");

    ng4coop::ControlPacket ctl{};
    ctl.subKind = static_cast<uint16_t>(ng4coop::ControlSubKind::Ping);
    ctl.senderSteamId = 76561198000000999ULL;
    ctl.nonceOrTickMs = 123456;
    const auto cenc = ng4coop::EncodeControl(ctl);
    const auto cdec = ng4coop::DecodeControl(cenc.data(), cenc.size());
    Check(cdec.has_value() && cdec->nonceOrTickMs == 123456 && cdec->buildId == 22187166, "ControlPacket roundtrip");
    Check(!ng4coop::DecodeControl(enc.data(), enc.size()).has_value(), "reject wrong packet kind");

    ng4coop::EnemyBatchPacket eb{};
    eb.seq = 7;
    eb.count = 2;
    eb.totalActive = 5;
    eb.entries[0].enemyKey = 101;
    eb.entries[0].typeId = 0x42Au;
    eb.entries[0].pos[0] = 3.0f; eb.entries[0].pos[1] = 1.5f; eb.entries[0].pos[2] = -8.0f;
    eb.entries[0].vel[0] = 2.5f; eb.entries[0].vel[1] = 0.0f; eb.entries[0].vel[2] = -1.25f;
    eb.entries[0].hp = 750; eb.entries[0].maxHp = 1000; eb.entries[0].actionState = 14; eb.entries[0].extraBars = 2;
    eb.entries[0].flags = static_cast<uint8_t>(ng4coop::kEnemyFlagHasPos | ng4coop::kEnemyFlagAlive |
                                               ng4coop::kEnemyFlagHasVel | (0x0Au << ng4coop::kEnemyDelimbShift));
    // Dead tombstone entry:
    eb.entries[1].enemyKey = 102;
    eb.entries[1].typeId = 0x3F0u;
    eb.entries[1].hp = 0; eb.entries[1].maxHp = 800; eb.entries[1].extraBars = 0;
    eb.entries[1].flags = ng4coop::kEnemyFlagHasPos;
    const auto ebEnc = ng4coop::EncodeEnemyBatch(eb);
    Check(ebEnc.size() == 992, "EnemyBatchPacket size 992");
    const auto ebDec = ng4coop::DecodeEnemyBatch(ebEnc.data(), ebEnc.size());
    Check(ebDec.has_value() && ebDec->count == 2 && ebDec->entries[0].typeId == 0x42Au &&
          ebDec->entries[0].hp == 750 && ebDec->entries[0].extraBars == 2 &&
          ebDec->entries[0].actionState == 14 &&
          Near(ebDec->entries[0].vel[0], 2.5f) && Near(ebDec->entries[0].vel[2], -1.25f) &&
          ((ebDec->entries[0].flags >> ng4coop::kEnemyDelimbShift) & 0x1Fu) == 0x0Au &&
          (ebDec->entries[1].flags & ng4coop::kEnemyFlagAlive) == 0u &&
          ebDec->entries[1].enemyKey == 102, "EnemyBatchPacket v5 roundtrip");

    ng4coop::EnemyDamagePacket ed{};
    ed.enemyKey = 101; ed.typeId = 0x42Au; ed.rawDamage = 180; ed.actualLost = 150;
    ed.hpAfter = 600; ed.maxHp = 1000;
    ed.flags = ng4coop::kEnemyDmgFlagHasPos | ng4coop::kEnemyDmgFlagHasHostKey |
               (0x05u << ng4coop::kEnemyDmgDelimbShift);
    const auto edEnc = ng4coop::EncodeEnemyDamage(ed);
    Check(edEnc.size() == 64, "EnemyDamagePacket size 64");
    const auto edDec = ng4coop::DecodeEnemyDamage(edEnc.data(), edEnc.size());
    Check(edDec.has_value() && edDec->actualLost == 150 && edDec->hpAfter == 600 &&
          (edDec->flags & ng4coop::kEnemyDmgFlagHasHostKey) != 0u &&
          ((edDec->flags >> ng4coop::kEnemyDmgDelimbShift) & 0x1Fu) == 0x05u,
          "EnemyDamagePacket v5 roundtrip");

    // M1 (0.9.9): StageSyncPacket v7 (80B) + ProgressCounter + encounter/rally/chapter-end flags
    ng4coop::StageSyncPacket ss{};
    ss.seq = 12;
    ss.flags = ng4coop::kStageFlagHostInLevel | ng4coop::kStageFlagWorldGatePaused |
               ng4coop::kStageFlagHostInBattle | ng4coop::kStageFlagBattleCleared |
               ng4coop::kStageFlagHostHasPos | ng4coop::kStageFlagForceRally |
               ng4coop::kStageFlagHostChapterEnded | ng4coop::kStageFlagHasProgress;
    ss.stageToken = 0x1234ABCDu;
    ss.inLevelCount = 2;
    ss.totalPeers = 3;
    ss.hostPos[0] = 14.5f; ss.hostPos[1] = 3.25f; ss.hostPos[2] = -21.0f;
    ss.rallySeq = 7;
    ss.encounterSeq = 4;
    ss.hostAliveEnemies = 6;
    ss.progressMissionId = 101u;
    ss.progressStepIdx = 3;
    ss.progressCounterId = 42;
    ss.worldSigSeq = 19u;
    const auto ssEnc = ng4coop::EncodeStageSync(ss);
    Check(ssEnc.size() == 80, "StageSyncPacket size 80");
    const auto ssDec = ng4coop::DecodeStageSync(ssEnc.data(), ssEnc.size());
    Check(ssDec.has_value() && ssDec->stageToken == 0x1234ABCDu &&
          (ssDec->flags & ng4coop::kStageFlagWorldGatePaused) != 0 &&
          (ssDec->flags & ng4coop::kStageFlagHostInBattle) != 0 &&
          (ssDec->flags & ng4coop::kStageFlagBattleCleared) != 0 &&
          (ssDec->flags & ng4coop::kStageFlagForceRally) != 0 &&
          (ssDec->flags & ng4coop::kStageFlagHostChapterEnded) != 0 &&
          (ssDec->flags & ng4coop::kStageFlagHasProgress) != 0 &&
          Near(ssDec->hostPos[0], 14.5f) && Near(ssDec->hostPos[1], 3.25f) && Near(ssDec->hostPos[2], -21.0f) &&
          ssDec->rallySeq == 7 && ssDec->encounterSeq == 4 && ssDec->hostAliveEnemies == 6 &&
          ssDec->progressMissionId == 101u && ssDec->progressStepIdx == 3 &&
          ssDec->progressCounterId == 42 && ssDec->worldSigSeq == 19u &&
          ssDec->inLevelCount == 2 && ssDec->totalPeers == 3, "StageSyncPacket v7 roundtrip");

    ng4coop::WorldSignalPacket ws{};
    ws.seq = 5;
    ws.flags = ng4coop::kWorldSigFlagFromHost;
    ws.value = 1;
    ws.ttlFrames = 18;
    std::strncpy(ws.signalName, "Door_Stage01_Open", ng4coop::kMaxWorldSignalNameLen - 1);
    const auto wsEnc = ng4coop::EncodeWorldSignal(ws);
    Check(wsEnc.size() == 96, "WorldSignalPacket size 96");
    const auto wsDec = ng4coop::DecodeWorldSignal(wsEnc.data(), wsEnc.size());
    Check(wsDec.has_value() && wsDec->seq == 5 && wsDec->flags == ng4coop::kWorldSigFlagFromHost &&
          wsDec->value == 1 && wsDec->ttlFrames == 18 &&
          std::strcmp(wsDec->signalName, "Door_Stage01_Open") == 0, "WorldSignalPacket roundtrip");
    ng4coop::WorldSignalPacket wsEmpty{};
    const auto wsEmptyEnc = ng4coop::EncodeWorldSignal(wsEmpty);
    Check(!ng4coop::DecodeWorldSignal(wsEmptyEnc.data(), wsEmptyEnc.size()).has_value(),
          "WorldSignalPacket rejects empty signalName");

    ng4coop::PlayerOutfitPayload outfit{};
    outfit.characterId = 2;
    outfit.costumeId = 3;
    outfit.weaponSkinMask = 0x2Bu;
    outfit.hasWeaponSkins = true;
    outfit.isSeori = true;
    outfit.worldGatePaused = true;
    outfit.weaponSlot = 5;
    outfit.weaponPage = 1;
    outfit.outfitRevision = 7;
    outfit.equippedWeaponId = 0x14u;
    uint32_t pf = 0; uint64_t rsv = 0;
    ng4coop::PackPlayerOutfit(outfit, pf, rsv);
    ng4coop::PlayerOutfitPayload outUnpacked{};
    Check(ng4coop::UnpackPlayerOutfit(pf, rsv, outUnpacked) &&
          outUnpacked.characterId == 2 && outUnpacked.costumeId == 3 &&
          outUnpacked.weaponSkinMask == 0x2Bu && outUnpacked.hasWeaponSkins &&
          outUnpacked.isSeori && outUnpacked.worldGatePaused &&
          outUnpacked.weaponSlot == 5 && outUnpacked.weaponPage == 1 &&
          outUnpacked.outfitRevision == 7 && outUnpacked.equippedWeaponId == 0x14u,
          "PlayerOutfitPayload pack/unpack roundtrip");

    ng4coop::PacketLossEstimator loss;
    for (uint32_t s = 1; s <= 10; ++s) loss.OnPacket(s);
    Check(Near(loss.LossPercent(), 0.0f), "PacketLossEstimator 0% loss");
    loss.OnPacket(13); // missed 11, 12 -> 2 lost out of 13 total (~15.38%)
    Check(loss.LossPercent() > 14.0f && loss.LossPercent() < 17.0f, "PacketLossEstimator detects seq gap");

    ng4coop::ModEnvironment vanilla{};
    bool fb = false;
    Check(vanilla.IsPureVanilla(), "ModEnvironment default pure vanilla");
    Check(vanilla.SanitizeCharacterId(0, &fb) == 0 && !fb, "vanilla allows Yakumo");
    Check(vanilla.SanitizeCharacterId(1, &fb) == 1 && !fb, "vanilla allows Ryu");
    Check(vanilla.SanitizeCharacterId(2, &fb) == 0 && fb, "vanilla maps Ayane -> Yakumo");
    Check(vanilla.SanitizeCharacterId(3, &fb) == 0 && fb, "vanilla maps Seori -> Yakumo");
    ng4coop::ModEnvironment ayaneOnly{};
    ayaneOnly.hasPlayableAyane = true;
    Check(ayaneOnly.SanitizeCharacterId(2, &fb) == 2 && !fb, "ayaneOnly allows Ayane");
    Check(ayaneOnly.SanitizeCharacterId(3, &fb) == 2 && fb, "ayaneOnly maps Seori -> Ayane");
}

void TestMirrorBuffer() {
    ng4coop::MirrorBuffer buf(16);
    ng4coop::PlayerStatePacket out{};
    Check(!buf.SampleDelayed(3, 2.0f, out), "empty mirror buffer returns false");
    for (int i = 0; i < 10; ++i) {
        ng4coop::PlayerStatePacket p{};
        p.seq = static_cast<uint32_t>(i);
        p.pos[0] = static_cast<float>(i);
        buf.Push(p);
    }
    Check(buf.SampleDelayed(0, 2.0f, out) && out.seq == 9 && Near(out.pos[0], 11.0f), "mirror delay 0");
    Check(buf.SampleDelayed(3, 2.0f, out) && out.seq == 6 && Near(out.pos[0], 8.0f), "mirror delay 3");
    Check(buf.SampleDelayed(50, -1.5f, out) && out.seq == 0 && Near(out.pos[0], -1.5f), "mirror delay clamped");
}

void TestLocalUdpLoopback() {
    ng4coop::LocalUdpTransport a;
    ng4coop::LocalUdpTransport b;
    a.Configure(true, 45425, "127.0.0.1", 45426);
    b.Configure(true, 45426, "127.0.0.1", 45425);

    ng4coop::PlayerStatePacket sent{};
    sent.pos[0] = 12.5f; sent.pos[1] = 1.0f; sent.pos[2] = -4.25f;
    sent.hp = 3800; sent.maxHp = 4000; sent.weaponId = 4;
    sent.actionMasks[0] = 0xAA55ULL;
    sent.moveStick[0] = 1.0f; sent.moveStick[1] = 0.5f; sent.moveStick[2] = -0.5f;

    Check(a.SendPlayerState(sent), "LocalUDP A -> B send");
    ng4coop::PlayerStatePacket recvB{};
    bool gotB = false;
    for (int i = 0; i < 20 && !gotB; ++i) {
        a.Tick();
        b.Tick();
        gotB = b.TryGetLatestRemoteState(recvB);
        if (!gotB) Sleep(10);
    }
    Check(gotB, "LocalUDP B received packet from A");
    if (gotB) {
        Check(Near(recvB.pos[0], 12.5f) && Near(recvB.pos[2], -4.25f), "LocalUDP pos intact");
        Check(recvB.weaponId == 4 && recvB.actionMasks[0] == 0xAA55ULL, "LocalUDP weapon & input mask intact");
    }
    Check(b.GetStats().peerAlive, "LocalUDP B marks peerAlive");

    // Verify 992B EnemyBatchPacket & 64B EnemyDamagePacket over real LocalUDP loopback.
    ng4coop::EnemyBatchPacket eb{};
    eb.count = 1; eb.totalActive = 1;
    eb.entries[0].enemyKey = 9; eb.entries[0].typeId = 0x3F0u;
    eb.entries[0].hp = 420; eb.entries[0].maxHp = 800; eb.entries[0].flags = 3;
    ng4coop::EnemyDamagePacket ed{};
    ed.enemyKey = 9; ed.typeId = 0x3F0u; ed.actualLost = 95; ed.hpAfter = 325; ed.maxHp = 800;
    Check(a.SendEnemyBatch(eb), "LocalUDP A -> B SendEnemyBatch");
    Check(a.SendEnemyDamage(ed), "LocalUDP A -> B SendEnemyDamage");
    ng4coop::EnemyBatchPacket rxEb{};
    ng4coop::EnemyDamagePacket rxEd{};
    bool gotEb = false, gotEd = false;
    for (int i = 0; i < 20 && (!gotEb || !gotEd); ++i) {
        a.Tick();
        b.Tick();
        if (!gotEb) gotEb = b.TryGetLatestRemoteEnemyBatch(rxEb);
        if (!gotEd) gotEd = b.TryPopRemoteEnemyDamage(rxEd);
        if (!gotEb || !gotEd) Sleep(10);
    }
    Check(gotEb && rxEb.count == 1 && rxEb.entries[0].hp == 420, "LocalUDP B received EnemyBatchPacket");
    Check(gotEd && rxEd.actualLost == 95 && rxEd.hpAfter == 325, "LocalUDP B received EnemyDamagePacket");

    // Verify 96B WorldSignalPacket & 80B StageSyncPacket v7 over LocalUDP loopback.
    ng4coop::WorldSignalPacket txWs{};
    txWs.flags = ng4coop::kWorldSigFlagFromHost;
    txWs.value = 1;
    txWs.ttlFrames = 15;
    std::strncpy(txWs.signalName, "Switch_GateA", ng4coop::kMaxWorldSignalNameLen - 1);
    ng4coop::StageSyncPacket txSs{};
    txSs.flags = ng4coop::kStageFlagHostInLevel | ng4coop::kStageFlagHasProgress;
    txSs.progressMissionId = 202u;
    txSs.progressStepIdx = 4;
    txSs.progressCounterId = 77;
    Check(a.SendWorldSignal(txWs), "LocalUDP A -> B SendWorldSignal");
    Check(a.SendStageSync(txSs), "LocalUDP A -> B SendStageSync v7");
    ng4coop::WorldSignalPacket rxWs{};
    ng4coop::StageSyncPacket rxSs{};
    bool gotWs = false, gotSs = false;
    for (int i = 0; i < 20 && (!gotWs || !gotSs); ++i) {
        a.Tick();
        b.Tick();
        if (!gotWs) gotWs = b.TryPopRemoteWorldSignal(rxWs);
        if (!gotSs) gotSs = b.TryGetLatestStageSync(rxSs);
        if (!gotWs || !gotSs) Sleep(10);
    }
    Check(gotWs && rxWs.value == 1 && rxWs.ttlFrames == 15 &&
          std::strcmp(rxWs.signalName, "Switch_GateA") == 0, "LocalUDP B received WorldSignalPacket");
    Check(gotSs && (rxSs.flags & ng4coop::kStageFlagHasProgress) != 0 &&
          rxSs.progressMissionId == 202u && rxSs.progressStepIdx == 4 && rxSs.progressCounterId == 77,
          "LocalUDP B received StageSyncPacket v7 progress");
    a.Stop();
    b.Stop();
}

void TestNewAobsOnOrg(const wchar_t* orgPath) {
    std::ifstream f(orgPath, std::ios::binary | std::ios::ate);
    if (!f) {
        std::printf("WARN: could not open offline org image for AOB test\n");
        return;
    }
    const auto sz = static_cast<size_t>(f.tellg());
    f.seekg(0);
    std::vector<uint8_t> img(sz);
    f.read(reinterpret_cast<char*>(img.data()), static_cast<std::streamsize>(sz));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(img.data());
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(img.data() + dos->e_lfanew);
    const auto* sec = IMAGE_FIRST_SECTION(nt);
    const uint8_t* text = nullptr;
    size_t textSize = 0;
    uint32_t textRva = 0;
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (std::memcmp(sec[i].Name, ".text", 5) == 0) {
            text = img.data() + sec[i].PointerToRawData;
            textSize = sec[i].Misc.VirtualSize;
            textRva = sec[i].VirtualAddress;
            break;
        }
    }
    Check(text != nullptr, "found .text in offline org");
    if (!text) return;

    for (size_t i = 0; i < ng4coop::p2_runtime::kVerifiedAobRuleCount; ++i) {
        const auto& r = ng4coop::p2_runtime::kVerifiedAobRules[i];
        const auto hit = ScanAobPattern(text, textSize, textRva, r.pattern);
        Check(hit.pattern_valid, r.id);
        std::printf("AOB %s -> count=%llu rva=0x%llx (expected 0x%x)\n",
                    r.id, static_cast<unsigned long long>(hit.hit_count),
                    static_cast<unsigned long long>(hit.first_address), r.expectedRva);
        Check(hit.hit_count == 1 && hit.first_address == r.expectedRva, r.id);
    }
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    TestConfig();
    TestPackets();
    TestMirrorBuffer();
    TestLocalUdpLoopback();
    if (argc >= 2) TestNewAobsOnOrg(argv[1]);
    std::printf("UNIFIED TESTS: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
