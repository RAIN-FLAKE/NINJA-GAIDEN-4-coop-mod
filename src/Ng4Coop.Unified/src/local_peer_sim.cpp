// Standalone single-PC local networking test tool for NG4 Co-op Unified 0.3.0+.
// Speaks the exact 128-byte PlayerStatePacket & 32-byte ControlPacket wire
// protocol over UDP 127.0.0.1 (no Steam required).
//
// Modes:
//   [1] Echo / Delayed Mirror over real UDP (default): receives P1's packets on
//       port 42426, delays by ~200ms, offsets X +2.0m, and sends them back to
//       127.0.0.1:42425. Exercises full serialize -> UDP -> deserialize -> auto-spawn -> P2 drive.
//   [2] Autonomous Bot Demo: runs P2 in a smooth circle around P1 over real UDP,
//       independent of P1's controls!
//   [3] Relay Hub (--relay): forwards packets between up to 4 local/LAN game instances.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <conio.h>

#include "ng4coop/p2p_protocol.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct PeerEndpoint {
    sockaddr_in addr{};
    ULONGLONG lastSeenMs = 0;
};

bool SameEndpoint(const sockaddr_in& a, const sockaddr_in& b) {
    return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
}

int RunRelayHub(int bindPort) {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) { std::printf("socket() failed\n"); return 1; }
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = htons(static_cast<u_short>(bindPort));
    if (bind(s, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0) {
        std::printf("bind(%d) failed err=%d\n", bindPort, WSAGetLastError());
        closesocket(s);
        return 2;
    }
    std::printf("=== NG4 Co-op Local 4-Player UDP Relay Hub ===\n");
    std::printf("Listening on UDP port %d. Point up to 4 game instances to 127.0.0.1:%d.\n", bindPort, bindPort);
    std::printf("Press Q to quit.\n\n");

    std::vector<PeerEndpoint> peers;
    uint64_t fwdCount = 0;
    ULONGLONG lastPrint = GetTickCount64();
    uint8_t buf[2048]{};
    while (true) {
        if (_kbhit()) {
            int ch = _getch();
            if (ch == 'q' || ch == 'Q' || ch == 27) break;
        }
        for (int i = 0; i < 64; ++i) {
            sockaddr_in from{};
            int flen = sizeof(from);
            int n = recvfrom(s, reinterpret_cast<char*>(buf), sizeof(buf), 0,
                             reinterpret_cast<sockaddr*>(&from), &flen);
            if (n <= 0) break;
            const ULONGLONG now = GetTickCount64();
            bool found = false;
            for (auto& p : peers) {
                if (SameEndpoint(p.addr, from)) { p.lastSeenMs = now; found = true; break; }
            }
            if (!found && peers.size() < 4) {
                peers.push_back(PeerEndpoint{from, now});
                char ip[64]{};
                inet_ntop(AF_INET, &from.sin_addr, ip, sizeof(ip));
                std::printf("[Relay] Peer joined: %s:%u (total=%zu)\n", ip, ntohs(from.sin_port), peers.size());
            }
            for (const auto& p : peers) {
                if (!SameEndpoint(p.addr, from) && (now - p.lastSeenMs) <= 5000) {
                    sendto(s, reinterpret_cast<const char*>(buf), n, 0,
                           reinterpret_cast<const sockaddr*>(&p.addr), sizeof(p.addr));
                    ++fwdCount;
                }
            }
        }
        const ULONGLONG now = GetTickCount64();
        if (now - lastPrint >= 2000) {
            lastPrint = now;
            size_t alive = 0;
            for (const auto& p : peers) if (now - p.lastSeenMs <= 5000) ++alive;
            std::printf("[Relay] active_peers=%zu forwarded_packets=%llu\n",
                        alive, static_cast<unsigned long long>(fwdCount));
        }
        Sleep(4);
    }
    closesocket(s);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        std::printf("WSAStartup failed\n");
        return 1;
    }

    int bindPort = 42426;
    int targetPort = 42425;
    std::string targetHost = "127.0.0.1";
    int mode = 1; // 1 = UDP Echo Mirror, 2 = Autonomous Circle Bot
    bool relay = false;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--relay") { relay = true; if (i + 1 < argc) bindPort = std::atoi(argv[++i]); }
        else if (a == "--bind" && i + 1 < argc) bindPort = std::atoi(argv[++i]);
        else if (a == "--target-port" && i + 1 < argc) targetPort = std::atoi(argv[++i]);
        else if (a == "--target-host" && i + 1 < argc) targetHost = argv[++i];
        else if (a == "--bot") mode = 2;
        else if (a == "--echo") mode = 1;
    }

    if (relay) {
        const int rc = RunRelayHub(bindPort);
        WSACleanup();
        return rc;
    }

    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) { std::printf("socket() failed\n"); WSACleanup(); return 1; }
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);

    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = htons(static_cast<u_short>(bindPort));
    if (bind(s, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0) {
        std::printf("bind(%d) failed err=%d\n", bindPort, WSAGetLastError());
        closesocket(s);
        WSACleanup();
        return 2;
    }

    sockaddr_in peer{};
    peer.sin_family = AF_INET;
    peer.sin_port = htons(static_cast<u_short>(targetPort));
    inet_pton(AF_INET, targetHost.c_str(), &peer.sin_addr);

    std::printf("=============================================================\n");
    std::printf("  NG4 Co-op Local Peer Simulator (UDP 127.0.0.1 Test Tool)\n");
    std::printf("=============================================================\n");
    std::printf("  Bind Port  : %d\n", bindPort);
    std::printf("  Game Target: %s:%d\n", targetHost.c_str(), targetPort);
    std::printf("  Steps:\n");
    std::printf("    1. Launch NINJA GAIDEN 4 and enter any playable level\n");
    std::printf("    2. Press F5 in-game to enable Local UDP Loopback\n");
    std::printf("    3. P2 will AUTO-SPAWN and be driven over real UDP sockets!\n");
    std::printf("  Keys in this console:\n");
    std::printf("    [1] Mode 1: Real-UDP Delayed Echo (200ms + 2.0m offset)\n");
    std::printf("    [2] Mode 2: Autonomous Bot (runs in circle around P1)\n");
    std::printf("    [Q] Quit\n");
    std::printf("=============================================================\n\n");

    ng4coop::MirrorBuffer echoBuf(128);
    ng4coop::PlayerStatePacket lastP1{};
    bool haveP1 = false;
    uint32_t txSeq = 0;
    uint64_t rxCount = 0;
    uint64_t txCount = 0;
    uint64_t rxEnemyBatches = 0;
    uint64_t rxEnemyDamages = 0;
    uint16_t lastEnemyCount = 0;
    int32_t lastEnemyHitDmg = 0;
    uint32_t lastRtt = 0;
    ULONGLONG lastSend = 0;
    ULONGLONG lastPing = 0;
    ULONGLONG lastPrint = GetTickCount64();
    float botAngle = 0.0f;
    uint8_t buf[2048]{};

    while (true) {
        if (_kbhit()) {
            int ch = _getch();
            if (ch == 'q' || ch == 'Q' || ch == 27) break;
            if (ch == '1') { mode = 1; std::printf("\n>>> Switched to Mode [1]: Real-UDP Delayed Echo\n"); }
            if (ch == '2') { mode = 2; std::printf("\n>>> Switched to Mode [2]: Autonomous Circle Bot\n"); }
        }

        // 1. Receive real UDP packets from WINMM.dll
        for (int i = 0; i < 32; ++i) {
            sockaddr_in from{};
            int flen = sizeof(from);
            int n = recvfrom(s, reinterpret_cast<char*>(buf), sizeof(buf), 0,
                             reinterpret_cast<sockaddr*>(&from), &flen);
            if (n <= 0) break;
            const ULONGLONG now = GetTickCount64();
            if (auto st = ng4coop::DecodePlayerState(buf, static_cast<size_t>(n))) {
                lastP1 = *st;
                haveP1 = true;
                echoBuf.Push(*st);
                ++rxCount;
            } else if (auto eb = ng4coop::DecodeEnemyBatch(buf, static_cast<size_t>(n))) {
                ++rxEnemyBatches;
                lastEnemyCount = eb->count;
            } else if (auto ed = ng4coop::DecodeEnemyDamage(buf, static_cast<size_t>(n))) {
                ++rxEnemyDamages;
                lastEnemyHitDmg = ed->actualLost;
                std::printf("  [Combat] Enemy #0x%X took -%d dmg (HP=%d/%d)%s\n",
                            ed->typeId, ed->actualLost, ed->hpAfter, ed->maxHp,
                            (ed->flags & 2u) ? " [KILLED]" : "");
            } else if (auto ctl = ng4coop::DecodeControl(buf, static_cast<size_t>(n))) {
                const auto sub = static_cast<ng4coop::ControlSubKind>(ctl->subKind);
                if (sub == ng4coop::ControlSubKind::Ping) {
                    ng4coop::ControlPacket pong = *ctl;
                    pong.subKind = static_cast<uint16_t>(ng4coop::ControlSubKind::Pong);
                    const auto b = ng4coop::EncodeControl(pong);
                    sendto(s, reinterpret_cast<const char*>(b.data()), static_cast<int>(b.size()), 0,
                           reinterpret_cast<const sockaddr*>(&peer), sizeof(peer));
                } else if (sub == ng4coop::ControlSubKind::Pong && now >= ctl->nonceOrTickMs) {
                    lastRtt = static_cast<uint32_t>(now - ctl->nonceOrTickMs);
                }
            }
        }

        // 2. Send simulated P2 PlayerStatePacket back to WINMM.dll at 60 Hz
        const ULONGLONG now = GetTickCount64();
        if (haveP1 && now - lastSend >= 16) {
            lastSend = now;
            ng4coop::PlayerStatePacket out{};
            bool ready = false;
            if (mode == 1) {
                ready = echoBuf.SampleDelayed(10, 2.0f, out); // 10 ticks @ 60Hz = ~166ms
            } else {
                // Autonomous circle bot around P1: independent of P1's keyboard!
                botAngle += 0.05f;
                out = lastP1;
                out.pos[0] += std::cos(botAngle) * 2.5f;
                out.pos[2] += std::sin(botAngle) * 2.5f;
                for (int k = 0; k < 4; ++k) out.actionMasks[k] = 0;
                out.moveStick[0] = 1.0f;
                out.moveStick[1] = -std::sin(botAngle);
                out.moveStick[2] = std::cos(botAngle);
                ready = true;
            }
            if (ready) {
                out.seq = ++txSeq;
                out.senderSteamId = 90000000000000002ULL;
                out.timestampMs = now;
                const auto b = ng4coop::EncodePlayerState(out);
                if (sendto(s, reinterpret_cast<const char*>(b.data()), static_cast<int>(b.size()), 0,
                           reinterpret_cast<const sockaddr*>(&peer), sizeof(peer)) == static_cast<int>(b.size())) {
                    ++txCount;
                }
            }
        }

        if (now - lastPing >= 1500) {
            lastPing = now;
            ng4coop::ControlPacket ping{};
            ping.subKind = static_cast<uint16_t>(ng4coop::ControlSubKind::Ping);
            ping.senderSteamId = 90000000000000002ULL;
            ping.nonceOrTickMs = now;
            const auto b = ng4coop::EncodeControl(ping);
            sendto(s, reinterpret_cast<const char*>(b.data()), static_cast<int>(b.size()), 0,
                   reinterpret_cast<const sockaddr*>(&peer), sizeof(peer));
        }

        if (now - lastPrint >= 1000) {
            lastPrint = now;
            if (haveP1) {
                std::printf("[Mode %d] RX=%llu TX=%llu RTT=%ums | P1 pos=(%.2f,%.2f,%.2f) HP=%d/%d | Em=%u (batches=%llu hits=%llu last=-%d)\n",
                            mode, static_cast<unsigned long long>(rxCount),
                            static_cast<unsigned long long>(txCount), lastRtt,
                            lastP1.pos[0], lastP1.pos[1], lastP1.pos[2],
                            lastP1.hp, lastP1.maxHp, lastEnemyCount,
                            static_cast<unsigned long long>(rxEnemyBatches),
                            static_cast<unsigned long long>(rxEnemyDamages),
                            lastEnemyHitDmg);
            } else {
                std::printf("[Waiting] Listening on UDP %d -> press F5 in-game to connect...\n", bindPort);
            }
        }
        Sleep(2);
    }

    closesocket(s);
    WSACleanup();
    return 0;
}
