// Standalone (no game) smoke for the live Steam lobby backend. Uses the
// Steamworks SDK runtime and a real Steam account. Creates one Friends Only
// lobby, waits for the async LobbyCreated callback, then leaves.
//
// It does not send invitations or change rich presence, so it is safe to run
// while the Steam client is online. Requires steam_appid.txt in the CWD.
#include <windows.h>

#include "ng4coop/flow.hpp"
#include "ng4coop/steam_room.hpp"

#include "steam/steam_api.h"

#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetEnvironmentVariableW(L"SteamAppId", L"2627260");
    SteamErrMsg err{};
    if (SteamAPI_InitEx(&err) != k_ESteamAPIInitResult_OK) {
        std::printf("steam_init_failed error=%s\n", err);
        return 2;
    }
    auto steamModule = GetModuleHandleW(L"steam_api64.dll");
    auto mmAccessor = reinterpret_cast<ISteamMatchmaking* (*)()>(
        GetProcAddress(steamModule, "SteamAPI_SteamMatchmaking_v009"));
    auto flatGetId = reinterpret_cast<uint64_t (*)(ISteamUser*)>(
        GetProcAddress(steamModule, "SteamAPI_ISteamUser_GetSteamID"));
    auto flatGetOwner = reinterpret_cast<uint64_t (*)(ISteamMatchmaking*, uint64_t)>(
        GetProcAddress(steamModule, "SteamAPI_ISteamMatchmaking_GetLobbyOwner"));
    const uint64_t self64 = flatGetId ? flatGetId(SteamUser()) : 0;
    std::printf("hsteam_user=%u hsteam_pipe=%u interface_huser=%u loggedon=%d sizeof_id=%zu\n",
                static_cast<unsigned>(SteamAPI_GetHSteamUser()),
                static_cast<unsigned>(SteamAPI_GetHSteamPipe()),
                static_cast<unsigned>(SteamUser()->GetHSteamUser()),
                SteamUser()->BLoggedOn() ? 1 : 0, sizeof(CSteamID));
    std::printf("steam_init=ok flat_steamid=%llu\n", static_cast<unsigned long long>(self64));
    std::fflush(stdout);

    auto backend = ng4coop::CreateSteamRoomBackend();
    ng4coop::FlowDirector flow;
    if (!backend || !backend->CreateRoom(flow)) {
        std::printf("create_call=failed\n");
        SteamAPI_Shutdown();
        return 3;
    }
    bool ready = false;
    for (int i = 0; i < 300; ++i) {
        SteamAPI_RunCallbacks();
        backend->Tick(flow);
        const std::string notice = backend->TakeNotice();
        if (!notice.empty()) std::printf("notice=%s\n", notice.c_str());
        if (flow.InRoom() && !backend->RoomCode().empty()) {
            ready = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (ready) {
        std::printf("lobby_created=1 room=%s phase=%d members=%d host_id=%s\n",
                    backend->RoomCode().c_str(), static_cast<int>(flow.GetPhase()),
                    flow.MemberCount(), flow.HostId().c_str());
        const uint64_t lobby64 = std::strtoull(backend->RoomCode().c_str(), nullptr, 10);
        const uint64_t owner = mmAccessor && flatGetOwner ? flatGetOwner(mmAccessor(), lobby64) : 0;
        std::printf("lobby_owner=%llu matches_self=%d matches_host=%d\n",
                    static_cast<unsigned long long>(owner), owner == self64 ? 1 : 0,
                    std::to_string(owner) == flow.HostId() ? 1 : 0);
        backend->LeaveRoom(flow);
        SteamAPI_RunCallbacks();
        backend->Tick(flow);
    } else {
        std::printf("lobby_created=0 phase=%d\n", static_cast<int>(flow.GetPhase()));
    }
    backend.reset();
    SteamAPI_Shutdown();
    return ready ? 0 : 1;
}
