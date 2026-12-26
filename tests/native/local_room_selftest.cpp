#include "ng4coop/flow.hpp"
#include "ng4coop/local_room.hpp"

#include <windows.h>

#include <cstdio>
#include <memory>

static bool Pump(ng4coop::RoomBackend& host, ng4coop::FlowDirector& hf,
                 ng4coop::RoomBackend& guest, ng4coop::FlowDirector& gf,
                 bool (*pred)(ng4coop::FlowDirector&, ng4coop::FlowDirector&), int ms = 3000) {
    const ULONGLONG end = GetTickCount64() + ms;
    while (GetTickCount64() < end) {
        host.Tick(hf);
        guest.Tick(gf);
        if (pred(hf, gf)) return true;
        Sleep(10);
    }
    return false;
}

int main() {
    auto host = ng4coop::CreateLocalRoomBackend();
    auto guest = ng4coop::CreateLocalRoomBackend();
    ng4coop::FlowDirector hf, gf;
    if (!host || !guest || !host->CreateRoom(hf)) { std::printf("local host create failed\n"); return 1; }
    const std::string code = host->RoomCode();
    if (!guest->JoinRoom(gf, code)) { std::printf("local join failed\n"); return 2; }

    auto joined = Pump(*host, hf, *guest, gf, [](auto& h, auto& g) { return h.MemberCount() == 2 && g.MemberCount() == 2; });
    std::printf("local_joined=%d code=%s host_members=%d guest_members=%d\n", joined ? 1 : 0, code.c_str(),
                hf.MemberCount(), gf.MemberCount());
    if (!joined) return 3;

    guest->SetLocalReady(gf, true);
    host->SetLocalReady(hf, true);
    auto ready = Pump(*host, hf, *guest, gf, [](auto& h, auto& g) { return h.AllReady() && g.AllReady(); });
    std::printf("local_ready=%d host_ready=%d guest_ready=%d\n", ready ? 1 : 0, hf.AllReady(), gf.AllReady());
    if (!ready) return 4;

    if (!hf.HostChooseMode("host", ng4coop::GameMode::Story)) return 5;
    auto story = Pump(*host, hf, *guest, gf, [](auto&, auto& g) { return g.GetPhase() == ng4coop::Phase::StoryCharacterSelect; });
    std::printf("local_story_sync=%d guest_phase=%d\n", story ? 1 : 0, static_cast<int>(gf.GetPhase()));
    if (!story) return 6;

    guest->LocalChooseCharacter(gf, "ayane");
    auto guest_char = Pump(*host, hf, *guest, gf, [](auto& h, auto&) { return h.FindMember("friend") && !h.FindMember("friend")->characterId.empty(); });
    if (!guest_char) return 7;
    hf.ConfirmStoryCharacter("host", "yakumo");
    auto selected = Pump(*host, hf, *guest, gf, [](auto& h, auto& g) {
        return h.GetPhase() == ng4coop::Phase::StorySaveSelect && g.GetPhase() == ng4coop::Phase::StorySaveSelect;
    });
    std::printf("local_character_sync=%d host_phase=%d guest_phase=%d\n", selected ? 1 : 0,
                static_cast<int>(hf.GetPhase()), static_cast<int>(gf.GetPhase()));
    if (!selected) return 8;

    guest->LeaveRoom(gf);
    auto left = Pump(*host, hf, *guest, gf, [](auto& h, auto&) { return h.MemberCount() == 1; });
    std::printf("local_guest_left=%d host_members=%d\n", left ? 1 : 0, hf.MemberCount());
    host->LeaveRoom(hf);
    return left ? 0 : 9;
}
