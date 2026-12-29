#include "ng4coop/flow.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace ng4coop {

FlowDirector::FlowDirector() = default;

bool FlowDirector::Fail(const std::string& message) {
    lastError_ = message;
    lastMessage_.clear();
    return false;
}

bool FlowDirector::Ok(const std::string& message) {
    lastError_.clear();
    lastMessage_ = message;
    return true;
}

void FlowDirector::ClearRunState(bool clearReady) {
    challengeTypeId_.clear();
    saveSlotId_.clear();
    stageId_.clear();
    storyStartKind_ = StoryStartKind::NewGame;
    lastCutsceneSkipped_ = false;
    for (auto& [id, member] : members_) {
        member.characterId.clear();
        member.loadoutConfirmed = false;
        member.cutsceneReady = false;
        member.worldReady = false;
        member.worldSynced = false;
        if (clearReady) member.ready = false;
    }
}

void FlowDirector::ResetGates() {
    for (auto& [id, member] : members_) {
        member.cutsceneReady = false;
        member.worldReady = false;
        member.worldSynced = false;
    }
    lastCutsceneSkipped_ = false;
}

MemberView FlowDirector::ToView(const Member& m) const {
    MemberView v;
    v.id = m.id;
    v.name = m.name;
    v.isHost = m.isHost;
    v.ready = m.ready;
    v.characterId = m.characterId;
    v.loadoutConfirmed = m.loadoutConfirmed;
    v.cutsceneReady = m.cutsceneReady;
    v.worldReady = m.worldReady;
    v.worldSynced = m.worldSynced;
    return v;
}

bool FlowDirector::CreateRoom(const std::string& hostId, const std::string& hostName) {
    if (hostId.empty()) return Fail("房主身份为空");
    members_.clear();
    order_.clear();
    hostId_ = hostId;
    Member host;
    host.id = hostId;
    host.name = hostName.empty() ? "房主" : hostName;
    host.isHost = true;
    members_[host.id] = host;
    order_.push_back(host.id);
    mode_ = GameMode::None;
    phase_ = Phase::RoomWaiting;
    lastError_.clear();
    lastMessage_.clear();
    ++epoch_;
    ClearRunState(true);
    return Ok("房间已创建。");
}

bool FlowDirector::AddGuest(const std::string& id, const std::string& name) {
    if (phase_ != Phase::RoomWaiting) return Fail("只能在等待房间中加入新玩家");
    if (id.empty() || id == hostId_) return Fail("玩家身份无效");
    if (members_.count(id)) return Fail("该玩家已在房间里");
    Member guest;
    guest.id = id;
    guest.name = name.empty() ? "好友" : name;
    members_[id] = guest;
    order_.push_back(id);
    return Ok("有玩家加入房间。");
}

bool FlowDirector::LeaveRoom(const std::string& id) {
    auto it = members_.find(id);
    if (it == members_.end()) return Fail("玩家不在房间里");
    if (id == hostId_) {
        EndSession();
        return Ok("房主离开，房间已关闭。");
    }
    members_.erase(id);
    order_.erase(std::remove(order_.begin(), order_.end(), id), order_.end());
    if (phase_ != Phase::RoomWaiting) {
        mode_ = GameMode::None;
        phase_ = Phase::RoomWaiting;
        ClearRunState(true);
        return Ok("客人离开，已取消本次出发并回到等待房间。");
    }
    return Ok("玩家已离开房间。");
}

void FlowDirector::EndSession() {
    members_.clear();
    order_.clear();
    hostId_.clear();
    mode_ = GameMode::None;
    phase_ = Phase::Offline;
    lastError_.clear();
    lastMessage_.clear();
    ++epoch_;
    ClearRunState(true);
}

bool FlowDirector::SetReady(const std::string& id, bool ready) {
    if (phase_ != Phase::RoomWaiting) return Fail("当前不处于等待房间");
    auto it = members_.find(id);
    if (it == members_.end()) return Fail("玩家不在房间里");
    it->second.ready = ready;
    return Ok(ready ? "已准备。" : "已取消准备。");
}

bool FlowDirector::SetLobbyCharacter(const std::string& id, const std::string& characterId) {
    if (phase_ != Phase::RoomWaiting) return Fail("当前不处于等待房间");
    auto it = members_.find(id);
    if (it == members_.end()) return Fail("玩家不在房间里");
    if (characterId.empty()) return Fail("未选择角色");
    if (it->second.characterId != characterId) {
        it->second.characterId = characterId;
        it->second.ready = false;
    }
    return Ok("已选择本局角色。");
}

bool FlowDirector::AllMembers(bool (*predicate)(const Member&)) const {
    if (order_.empty()) return false;
    for (const auto& id : order_) {
        auto it = members_.find(id);
        if (it == members_.end() || !predicate(it->second)) return false;
    }
    return true;
}

bool FlowDirector::AllReady() const {
    const bool enough = soloTest_ ? !order_.empty() : order_.size() >= 2;
    return enough && AllMembers([](const Member& m) { return m.ready; });
}

bool FlowDirector::AllCharactersSelected() const {
    return !order_.empty() && AllMembers([](const Member& m) { return !m.characterId.empty(); });
}

bool FlowDirector::AllLoadoutConfirmed() const {
    return !order_.empty() && AllMembers([](const Member& m) { return m.loadoutConfirmed; });
}

bool FlowDirector::AllCutsceneReady() const {
    return !order_.empty() && AllMembers([](const Member& m) { return m.cutsceneReady; });
}

bool FlowDirector::AllWorldReady() const {
    return !order_.empty() && AllMembers([](const Member& m) { return m.worldReady; });
}

bool FlowDirector::AllWorldSynced() const {
    return !order_.empty() && AllMembers([](const Member& m) { return m.worldSynced; });
}

int FlowDirector::ReadyCount() const {
    int n = 0;
    for (const auto& id : order_) {
        auto it = members_.find(id);
        if (it != members_.end() && it->second.ready) ++n;
    }
    return n;
}

int FlowDirector::CharactersSelectedCount() const {
    int n = 0;
    for (const auto& id : order_) {
        auto it = members_.find(id);
        if (it != members_.end() && !it->second.characterId.empty()) ++n;
    }
    return n;
}

int FlowDirector::LoadoutConfirmedCount() const {
    int n = 0;
    for (const auto& id : order_) {
        auto it = members_.find(id);
        if (it != members_.end() && it->second.loadoutConfirmed) ++n;
    }
    return n;
}

int FlowDirector::CutsceneReadyCount() const {
    int n = 0;
    for (const auto& id : order_) {
        auto it = members_.find(id);
        if (it != members_.end() && it->second.cutsceneReady) ++n;
    }
    return n;
}

int FlowDirector::WorldReadyCount() const {
    int n = 0;
    for (const auto& id : order_) {
        auto it = members_.find(id);
        if (it != members_.end() && it->second.worldReady) ++n;
    }
    return n;
}

int FlowDirector::WorldSyncedCount() const {
    int n = 0;
    for (const auto& id : order_) {
        auto it = members_.find(id);
        if (it != members_.end() && it->second.worldSynced) ++n;
    }
    return n;
}

const MemberView* FlowDirector::FindMember(const std::string& id) const {
    auto it = members_.find(id);
    if (it == members_.end()) return nullptr;
    thread_local MemberView view;
    view = ToView(it->second);
    return &view;
}

std::vector<MemberView> FlowDirector::Snapshot() const {
    std::vector<MemberView> out;
    for (const auto& id : order_) {
        auto it = members_.find(id);
        if (it != members_.end()) out.push_back(ToView(it->second));
    }
    return out;
}

bool FlowDirector::HostInPhase(const std::string& hostId, Phase phase) {
    if (hostId != hostId_ || hostId.empty()) return Fail("只有房主可以执行该操作");
    if (phase_ != phase) return Fail("当前阶段不允许该操作");
    return true;
}

bool FlowDirector::MemberExists(const std::string& id) {
    if (!members_.count(id)) return Fail("玩家不在房间里");
    return true;
}

bool FlowDirector::HostChooseMode(const std::string& hostId, GameMode mode) {
    if (!HostInPhase(hostId, Phase::RoomWaiting)) return false;
    if (!soloTest_ && order_.size() < 2) return Fail("至少需要一名好友加入后才能选择模式");
    if (!AllReady()) return Fail("等待全员准备后才能选择模式");
    if (mode == GameMode::None) return Fail("未选择游戏模式");
    mode_ = mode;
    ClearRunState(false);
    switch (mode) {
        case GameMode::Story: phase_ = Phase::StoryCharacterSelect; return Ok("进入剧情选角步骤。");
        case GameMode::Challenge: phase_ = Phase::ChallengeTypeSelect; return Ok("请选择挑战类型。");
        case GameMode::Training: phase_ = Phase::TrainingSetup; return Ok("请选择训练项目。");
        default: return Fail("未知模式");
    }
}

bool FlowDirector::ConfirmStoryCharacter(const std::string& id, const std::string& characterId) {
    if (phase_ != Phase::StoryCharacterSelect) return Fail("当前不在剧情选角步骤");
    if (!MemberExists(id)) return false;
    if (characterId.empty()) return Fail("未选择角色");
    members_[id].characterId = characterId;
    if (AllCharactersSelected()) {
        phase_ = Phase::StorySaveSelect;
        return Ok("全员已选角，等待房主选择存档。");
    }
    return Ok("角色已选好，等待其他玩家。");
}

bool FlowDirector::ChooseCharacter(const std::string& id, const std::string& characterId) {
    if (phase_ == Phase::StoryCharacterSelect) return ConfirmStoryCharacter(id, characterId);
    if (phase_ != Phase::CharacterPreset) return Fail("只有联机选角步骤可以选择角色；出击设置中角色已锁定");
    if (!MemberExists(id)) return false;
    if (characterId.empty()) return Fail("未选择角色");
    members_[id].characterId = characterId;
    return Ok("联机本局角色已选定。");
}

bool FlowDirector::HostConfirmStorySave(const std::string& hostId, StoryStartKind kind, const std::string& slotId) {
    if (!HostInPhase(hostId, Phase::StorySaveSelect)) return false;
    if (!AllCharactersSelected()) return Fail("仍有人未选好角色");
    if (kind != StoryStartKind::NewGame && slotId.empty()) return Fail("继续/加载游戏必须选择房主的存档槽");
    storyStartKind_ = kind;
    saveSlotId_ = slotId.empty() ? "NEW" : slotId;
    phase_ = Phase::StartAuthorized;
    ResetGates();
    return Ok("房主已选定剧情入口；由房主先进入，其他玩家跟随。");
}

bool FlowDirector::HostConfirmChallengeType(const std::string& hostId, const std::string& typeId) {
    if (!HostInPhase(hostId, Phase::ChallengeTypeSelect)) return false;
    if (typeId.empty()) return Fail("未选择挑战类型");
    challengeTypeId_ = typeId;
    phase_ = Phase::ChallengeResumePrompt;
    return Ok("请房主回答是否使用自己的中断挑战数据。");
}

bool FlowDirector::HostDeclineResume(const std::string& hostId) {
    if (!HostInPhase(hostId, Phase::ChallengeResumePrompt)) return false;
    phase_ = Phase::ChallengeSaveSelect;
    saveSlotId_.clear();
    stageId_.clear();
    return Ok("房主选择不续战，请选择存档。");
}

bool FlowDirector::HostAcceptResume(const std::string& hostId) {
    if (!InRoom() || hostId != hostId_) return Fail("只有房主可以执行该操作");
    if (phase_ != Phase::ChallengeResumePrompt) return Fail("当前阶段不允许该操作");
    return Fail("“是”的中断续战落点尚未动态验证；当前原型只开放选“否”的路径。");
}

bool FlowDirector::HostConfirmChallengeSave(const std::string& hostId, const std::string& slotId) {
    if (!HostInPhase(hostId, Phase::ChallengeSaveSelect)) return false;
    if (slotId.empty()) return Fail("请选择房主的存档槽");
    saveSlotId_ = slotId;
    phase_ = Phase::ChallengeStageSelect;
    return Ok("存档已选，请选择挑战关卡与难度。");
}

bool FlowDirector::HostConfirmChallengeStage(const std::string& hostId, const std::string& stageId) {
    if (!HostInPhase(hostId, Phase::ChallengeStageSelect)) return false;
    if (stageId.empty()) return Fail("未选择关卡");
    stageId_ = stageId;
    phase_ = Phase::CharacterPreset;
    for (auto& [id, member] : members_) member.characterId.clear();
    return Ok("关卡已选；所有玩家请在联机面板选择本局角色。");
}

bool FlowDirector::HostConfirmTraining(const std::string& hostId, const std::string& settingId) {
    if (!HostInPhase(hostId, Phase::TrainingSetup)) return false;
    if (settingId.empty()) return Fail("未选择训练项目");
    stageId_ = settingId;
    phase_ = Phase::CharacterPreset;
    for (auto& [id, member] : members_) member.characterId.clear();
    return Ok("训练项目已选；所有玩家请在联机面板选择本局角色。");
}

bool FlowDirector::HostOpenSortie(const std::string& hostId) {
    if (!HostInPhase(hostId, Phase::CharacterPreset)) return false;
    if (!AllCharactersSelected()) return Fail("等待全员选好本局角色");
    for (auto& [id, member] : members_) member.loadoutConfirmed = false;
    phase_ = Phase::SortieSetup;
    return Ok("已进入出击设置：操控角色锁定，可编辑装备；全员确认后房主才可开始。");
}

bool FlowDirector::MarkLoadoutDirty(const std::string& id) {
    if (phase_ != Phase::SortieSetup) return Fail("当前不在出击设置阶段");
    if (!MemberExists(id)) return false;
    members_[id].loadoutConfirmed = false;
    return Ok("装备有改动，请重新确认配装。");
}

bool FlowDirector::ConfirmLoadout(const std::string& id) {
    if (phase_ != Phase::SortieSetup) return Fail("当前不在出击设置阶段");
    if (!MemberExists(id)) return false;
    members_[id].loadoutConfirmed = true;
    return AllLoadoutConfirmed() ? Ok("全员确认，房主可以开始出击。") : Ok("配装已确认，等待其他玩家。");
}

bool FlowDirector::HostStart(const std::string& hostId) {
    if (!HostInPhase(hostId, Phase::SortieSetup)) return false;
    if (!soloTest_ && order_.size() < 2) return Fail("需要至少一名客人");
    if (!AllLoadoutConfirmed()) return Fail("仍有玩家未确认配装");
    phase_ = Phase::StartAuthorized;
    ResetGates();
    return Ok("已满足全部确认条件，房主开始出击。");
}

bool FlowDirector::HostBeginCutscene(const std::string& hostId) {
    if (!HostInPhase(hostId, Phase::StartAuthorized)) return false;
    phase_ = Phase::Cutscene;
    ResetGates();
    return Ok("入场过场开始：待客人过场就绪后，仅房主可以跳过或自然看完。");
}

bool FlowDirector::SetCutsceneReady(const std::string& id) {
    if (phase_ != Phase::Cutscene) return Fail("当前不在过场阶段");
    if (!MemberExists(id)) return false;
    members_[id].cutsceneReady = true;
    return AllCutsceneReady() ? Ok("全员过场已就绪，只有房主可以跳过或继续。") : Ok("过场已就绪，等待其他玩家。");
}

bool FlowDirector::HostLeaveCutscene(const std::string& hostId, bool skipped) {
    if (!HostInPhase(hostId, Phase::Cutscene)) return false;
    if (!AllCutsceneReady()) return Fail("仍有人过场资源未就绪，房主不能提前跳过");
    lastCutsceneSkipped_ = skipped;
    phase_ = Phase::WorldGate;
    for (auto& [id, m] : members_) {
        m.worldReady = false;
        m.worldSynced = false;
    }
    return Ok(skipped ? "房主跳过过场，客人跟随同一落点。" : "过场自然结束，等待世界同步。");
}

bool FlowDirector::HostEnterWorldGate(const std::string& hostId) {
    if (!HostInPhase(hostId, Phase::StartAuthorized)) return false;
    phase_ = Phase::WorldGate;
    for (auto& [id, m] : members_) {
        m.worldReady = false;
        m.worldSynced = false;
    }
    return Ok("入口无过场：世界出现后立刻冻结，等待全员同步。");
}

bool FlowDirector::SetWorldReady(const std::string& id) {
    if (phase_ != Phase::WorldGate) return Fail("当前不在世界入场门阶段");
    if (!MemberExists(id)) return false;
    members_[id].worldReady = true;
    return Ok("世界已加载但保持暂停。");
}

bool FlowDirector::SetWorldSynced(const std::string& id) {
    if (phase_ != Phase::WorldGate) return Fail("当前不在世界入场门阶段");
    if (!MemberExists(id)) return false;
    if (!members_[id].worldReady) return Fail("同步前必须先确认世界已加载并冻结");
    members_[id].worldSynced = true;
    return AllWorldReady() && AllWorldSynced() ? Ok("全员世界已加载并同步，等待房主放行。") : Ok("世界已同步，等待其他玩家。");
}

bool FlowDirector::HostReleaseWorld(const std::string& hostId) {
    if (!HostInPhase(hostId, Phase::WorldGate)) return false;
    if (!AllWorldReady()) return Fail("仍有人尚未加载世界");
    if (!AllWorldSynced()) return Fail("仍有人尚未应用世界同步数据");
    phase_ = Phase::InGame;
    return Ok("GO：全员同步完成，开始游戏。");
}

bool FlowDirector::HostAbortToLobby(const std::string& hostId) {
    if (hostId != hostId_ || hostId.empty()) return Fail("只有房主可以执行该操作");
    if (phase_ == Phase::Offline) return Fail("当前不在房间中");
    mode_ = GameMode::None;
    phase_ = Phase::RoomWaiting;
    ClearRunState(true);
    return Ok("已取消本次启动，回到等待房间。");
}

MenuPermissions FlowDirector::PermissionsFor(const std::string& id) const {
    MenuPermissions p;
    auto it = members_.find(id);
    if (it == members_.end()) return p;
    const bool host = (id == hostId_);
    switch (phase_) {
        case Phase::Offline:
            break;
        case Phase::RoomWaiting:
            break; // No menu locks in a waiting room.
        case Phase::StoryCharacterSelect:
            p.nativeCharacterSelectAllowed = true;
            break;
        case Phase::StorySaveSelect:
        case Phase::ChallengeTypeSelect:
        case Phase::ChallengeResumePrompt:
        case Phase::ChallengeSaveSelect:
        case Phase::ChallengeStageSelect:
        case Phase::TrainingSetup:
            p.stageAndRulesEditAllowed = host;
            break;
        case Phase::CharacterPreset:
            p.equipmentEditAllowed = true;
            break;
        case Phase::SortieSetup:
            p.nativeCharacterSelectLocked = true;
            p.equipmentEditAllowed = true;
            p.loadoutConfirmAllowed = true;
            p.startAllowed = host && AllLoadoutConfirmed();
            break;
        case Phase::StartAuthorized:
        case Phase::WorldGate:
        case Phase::InGame:
            p.stageAndRulesEditAllowed = false;
            break;
        case Phase::Cutscene:
            p.storyCutsceneSkipAllowed = host && AllCutsceneReady();
            break;
    }
    return p;
}

namespace {

std::string HexValue(const std::string& value) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(value.size() * 2);
    for (unsigned char c : value) {
        out.push_back(digits[c >> 4]);
        out.push_back(digits[c & 0x0f]);
    }
    return out;
}

bool UnhexValue(const std::string& value, std::string& out) {
    if (value.size() % 2 != 0 || value.size() > 2048) return false;
    out.clear();
    out.reserve(value.size() / 2);
    for (size_t i = 0; i < value.size(); i += 2) {
        auto digit = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        };
        int hi = digit(value[i]), lo = digit(value[i + 1]);
        if (hi < 0 || lo < 0) return false;
        out.push_back(static_cast<char>((hi << 4) | lo));
    }
    return true;
}

bool ParseUnsigned(const std::string& value, unsigned long long& out) {
    if (value.empty()) return false;
    unsigned long long n = 0;
    for (char c : value) {
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
        if (n > 1000000000000ULL) return false;
        n = n * 10 + static_cast<unsigned>(c - '0');
    }
    out = n;
    return true;
}

std::vector<std::string> Split(const std::string& value, char delimiter) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= value.size()) {
        size_t at = value.find(delimiter, start);
        if (at == std::string::npos) at = value.size();
        parts.push_back(value.substr(start, at - start));
        if (at == value.size()) break;
        start = at + 1;
    }
    return parts;
}

} // namespace

std::string FlowDirector::SerializeState() const {
    std::ostringstream s;
    s << "ng4flow=1\n";
    s << "host=" << HexValue(hostId_) << "\n";
    s << "mode=" << static_cast<int>(mode_) << "\n";
    s << "phase=" << static_cast<int>(phase_) << "\n";
    s << "story=" << static_cast<int>(storyStartKind_) << "\n";
    s << "challenge=" << HexValue(challengeTypeId_) << "\n";
    s << "save=" << HexValue(saveSlotId_) << "\n";
    s << "stage=" << HexValue(stageId_) << "\n";
    s << "skipped=" << (lastCutsceneSkipped_ ? 1 : 0) << "\n";
    s << "epoch=" << epoch_ << "\n";
    s << "solo=" << (soloTest_ ? 1 : 0) << "\n";
    s << "order=";
    for (size_t i = 0; i < order_.size(); ++i) {
        if (i) s << ",";
        s << HexValue(order_[i]);
    }
    s << "\n";
    for (const auto& id : order_) {
        const auto it = members_.find(id);
        if (it == members_.end()) continue;
        const Member& m = it->second;
        unsigned flags = (m.ready ? 1u : 0u) | (m.loadoutConfirmed ? 2u : 0u) | (m.cutsceneReady ? 4u : 0u) |
                         (m.worldReady ? 8u : 0u) | (m.worldSynced ? 16u : 0u);
        s << "member=" << HexValue(m.id) << "," << HexValue(m.name) << "," << flags << "," << HexValue(m.characterId) << "\n";
    }
    return s.str();
}

bool FlowDirector::DeserializeState(const std::string& data) {
    if (data.size() < 12 || data.size() > 16000) return false;
    FlowDirector t;
    std::vector<std::string> order;
    std::vector<std::string> ids;
    std::vector<std::string> names;
    std::vector<unsigned> flags;
    std::vector<std::string> chars;
    bool sawHeader = false;
    std::istringstream in(data);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t at = line.find('=');
        if (at == std::string::npos) return false;
        const std::string key = line.substr(0, at), value = line.substr(at + 1);
        unsigned long long n = 0;
        if (key == "ng4flow") {
            if (value != "1" || sawHeader) return false;
            sawHeader = true;
        } else if (key == "host") {
            if (!UnhexValue(value, t.hostId_) || t.hostId_.empty() || t.hostId_.size() > 64) return false;
        } else if (key == "mode") {
            if (!ParseUnsigned(value, n) || n > static_cast<unsigned>(GameMode::Training)) return false;
            t.mode_ = static_cast<GameMode>(n);
        } else if (key == "phase") {
            if (!ParseUnsigned(value, n) || n > static_cast<unsigned>(Phase::InGame)) return false;
            t.phase_ = static_cast<Phase>(n);
        } else if (key == "story") {
            if (!ParseUnsigned(value, n) || n > 2) return false;
            t.storyStartKind_ = static_cast<StoryStartKind>(n);
        } else if (key == "challenge") {
            if (!UnhexValue(value, t.challengeTypeId_)) return false;
        } else if (key == "save") {
            if (!UnhexValue(value, t.saveSlotId_)) return false;
        } else if (key == "stage") {
            if (!UnhexValue(value, t.stageId_)) return false;
        } else if (key == "skipped") {
            if (value != "0" && value != "1") return false;
            t.lastCutsceneSkipped_ = value == "1";
        } else if (key == "epoch") {
            if (!ParseUnsigned(value, n)) return false;
            t.epoch_ = n;
        } else if (key == "solo") {
            if (value != "0" && value != "1") return false;
            t.soloTest_ = value == "1";
        } else if (key == "order") {
            if (value.empty()) return false;
            for (const auto& part : Split(value, ',')) {
                std::string id;
                if (!UnhexValue(part, id) || id.empty() || id.size() > 64) return false;
                if (std::find(order.begin(), order.end(), id) != order.end()) return false;
                order.push_back(std::move(id));
            }
        } else if (key == "member") {
            const auto parts = Split(value, ',');
            if (parts.size() != 4) return false;
            std::string id, name, character;
            if (!UnhexValue(parts[0], id) || !UnhexValue(parts[1], name) || !UnhexValue(parts[3], character)) return false;
            unsigned long long f = 0;
            if (!ParseUnsigned(parts[2], f) || f > 31 || id.empty() || id.size() > 64 || name.size() > 192 || character.size() > 64) return false;
            ids.push_back(std::move(id));
            names.push_back(std::move(name));
            flags.push_back(static_cast<unsigned>(f));
            chars.push_back(std::move(character));
        } else {
            return false;
        }
    }
    if (!sawHeader || t.hostId_.empty() || order.empty() || order.size() > 4 || ids.size() != order.size()) return false;
    if (order.size() > 4) return false;
    for (size_t i = 0; i < order.size(); ++i) {
        if (order[i] != ids[i]) return false;
        Member m;
        m.id = ids[i];
        m.name = names[i];
        m.isHost = (m.id == t.hostId_);
        m.ready = (flags[i] & 1u) != 0;
        m.loadoutConfirmed = (flags[i] & 2u) != 0;
        m.cutsceneReady = (flags[i] & 4u) != 0;
        m.worldReady = (flags[i] & 8u) != 0;
        m.worldSynced = (flags[i] & 16u) != 0;
        m.characterId = chars[i];
        if (t.members_.count(m.id)) return false;
        t.order_.push_back(m.id);
        t.members_[m.id] = std::move(m);
    }
    if (!t.members_.count(t.hostId_)) return false;
    int hosts = 0;
    for (const auto& [id, m] : t.members_) if (m.isHost) ++hosts;
    if (hosts != 1) return false;
    if (t.phase_ == Phase::Offline && !t.order_.empty()) return false;
    if (t.phase_ != Phase::Offline && t.order_.size() < 1) return false;
    t.lastError_.clear();
    t.lastMessage_.clear();
    *this = std::move(t);
    return true;
}

} // namespace ng4coop
