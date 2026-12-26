using System.Collections.ObjectModel;
using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Windows;
using System.Windows.Media;
using Ng4ModManager.Core;
using Ng4ModManager.Core.Logging;
using Ng4ModManager.Core.Models;
using Ng4ModManager.Core.Recipes;
using Ng4ModManager.Core.Services;

namespace Ng4ModManager.UI;

public sealed class MainViewModel : BindableBase, IDisposable
{
    private readonly ManagerEngine _engine;
    private readonly LogManager _log;
    private readonly List<string> _recentLogs = new();
    private bool _busy;
    private bool _disposed;
    private bool _refreshing;
    private bool _isGameRunning;
    private string _idleStatus = "正在准备管理器…";
    private ModItemVm? _selectedMod;
    private string _statusLine = "正在准备管理器…";
    private string _busyText = "";
    private string _applyLabel = "等待初始化";
    private bool _canApply;
    private string _planSummary = "";
    private string _planDetail = "";
    private string _voiceSummary = "";
    private int _voiceChoiceIndex;
    private string _gamePath = "正在探测游戏目录…";
    private string _buildText = "STEAM BUILD  ·  未识别";
    private string _gameStateText = "正在检查游戏状态";
    private Brush _gameStateBrush = UiBrushes.Hex("#9CAEC3");
    private string _recentLogText = "";
    private string _selectedName = "尚未选择 MOD";
    private string _selectedMeta = "";
    private string _selectedDescription = "管理器正在初始化。";
    private string _selectedComponents = "";
    private string _selectedNote = "";
    private Visibility _selectedNoteVisibility = Visibility.Collapsed;
    private string _emptyHint = "正在初始化…";
    private string _modCountText = "模组库";
    private Brush _selectedNoteBrush = UiBrushes.Hex("#9CB2C8");

    public ObservableCollection<ModItemVm> Mods { get; } = new();
    public event Action<string, string, bool>? AlertRequested;

    public bool IsBusy { get => _busy; private set { if (Set(ref _busy, value)) OnPropertyChanged(nameof(IsNotBusy)); } }
    public bool IsNotBusy => !_busy;
    public string StatusLine { get => _statusLine; private set => Set(ref _statusLine, value); }
    public string BusyText { get => _busyText; private set => Set(ref _busyText, value); }
    public string ApplyLabel { get => _applyLabel; private set => Set(ref _applyLabel, value); }
    public bool CanApply { get => _canApply; private set => Set(ref _canApply, value); }
    public string PlanSummary { get => _planSummary; private set => Set(ref _planSummary, value); }
    public string PlanDetail { get => _planDetail; private set => Set(ref _planDetail, value); }
    public string VoiceSummary { get => _voiceSummary; private set => Set(ref _voiceSummary, value); }
    public int VoiceChoiceIndex { get => _voiceChoiceIndex; private set => Set(ref _voiceChoiceIndex, value); }
    public string GamePath { get => _gamePath; private set => Set(ref _gamePath, value); }
    public string BuildText { get => _buildText; private set => Set(ref _buildText, value); }
    public string GameStateText { get => _gameStateText; private set => Set(ref _gameStateText, value); }
    public Brush GameStateBrush { get => _gameStateBrush; private set => Set(ref _gameStateBrush, value); }
    public string RecentLogText { get => _recentLogText; private set => Set(ref _recentLogText, value); }
    public string SelectedName { get => _selectedName; private set => Set(ref _selectedName, value); }
    public string SelectedMeta { get => _selectedMeta; private set => Set(ref _selectedMeta, value); }
    public string SelectedDescription { get => _selectedDescription; private set => Set(ref _selectedDescription, value); }
    public string SelectedComponents { get => _selectedComponents; private set => Set(ref _selectedComponents, value); }
    public string SelectedNote { get => _selectedNote; private set => Set(ref _selectedNote, value); }
    public Visibility SelectedNoteVisibility { get => _selectedNoteVisibility; private set => Set(ref _selectedNoteVisibility, value); }
    public Brush SelectedNoteBrush { get => _selectedNoteBrush; private set => Set(ref _selectedNoteBrush, value); }
    public string EmptyHint { get => _emptyHint; private set => Set(ref _emptyHint, value); }
    public string ModCountText { get => _modCountText; private set => Set(ref _modCountText, value); }
    public string VersionLabel { get; }
    public string SessionLabel => "LOG  " + _log.SessionId;
    public string LogPathForTooltip => _log.LogDirectory;

    public ModItemVm? SelectedMod
    {
        get => _selectedMod;
        set
        {
            if (Set(ref _selectedMod, value)) UpdateSelectedDetails();
        }
    }

    public MainViewModel(ManagerEngine engine, LogManager log)
    {
        _engine = engine;
        _log = log;
        _log.RecentLineWritten += OnRecentLogLine;
        foreach (var line in _log.GetRecentLines().TakeLast(6)) _recentLogs.Add(line);
        _recentLogText = string.Join(Environment.NewLine, _recentLogs);
        var version = Assembly.GetExecutingAssembly().GetName().Version?.ToString(3) ?? "0.1.0";
        VersionLabel = $"基础测试版 v{version}";
    }

    private void EnsureUiThread()
    {
        var dispatcher = Application.Current?.Dispatcher;
        if (dispatcher is not null && !dispatcher.CheckAccess())
            throw new InvalidOperationException("MainViewModel method called off the UI thread");
    }

    public async Task InitializeAsync()
    {
        EnsureUiThread();
        SetBusy(true, "正在初始化…");
        _log.Info("ui.init.begin", "界面开始初始化");
        try
        {
            await _engine.InitializeAsync(new Progress<ProgressInfo>(HandleProgress));
            _isGameRunning = GameLocator.IsGameRunning();
            _idleStatus = _engine.Game is null ? "未找到游戏目录：请点击右上角“选择目录…”" : "就绪 · 勾选 MOD 后点击“应用更改”";
            StatusLine = _idleStatus;
            RefreshFromEngine();
            _log.Info("ui.init.done", "界面初始化完成", new
            {
                game = _engine.Game?.RootPath, build = _engine.Game?.BuildId,
                catalog = _engine.State.Catalog.Count, selected = SelectedMod?.Id,
                planSummary = _engine.CurrentPlan.SummaryShort(), blockers = _engine.CurrentPlan.Blockers,
            });
            LogUiState("init");
            if (_engine.Game is null)
                RaiseAlert("未找到游戏", "没有找到 NINJAGAIDEN4-Steam.exe。请点击右上角“选择目录…”选择游戏安装文件夹。", true);
        }
        catch (Exception ex)
        {
            _log.Error("ui.init.failed", "界面初始化失败", ex);
            StatusLine = "初始化失败：" + ex.Message;
            var accessDenied = ex is UnauthorizedAccessException || ex.InnerException is UnauthorizedAccessException;
            var hint = accessDenied
                ? "\n\n当前进程没有写入游戏目录的权限。请关闭本窗口，打开 Windows 资源管理器进入管理器文件夹，" +
                  "双击“启动管理器.cmd”或 Start-Ng4ModManager.cmd。\n" +
                  "不要从聊天窗口的文件卡片直接启动（那种启动方式可能继承受限环境，无法写入游戏目录）。"
                : "";
            RaiseAlert("初始化失败", "管理器初始化失败：\n" + ex.Message + hint + "\n\n日志目录：" + _log.LogDirectory, true);
        }
        finally
        {
            SetBusy(false);
            RefreshFromEngine();
        }
    }

    public void SetBusy(bool busy, string text = "")
    {
        IsBusy = busy;
        BusyText = busy ? text : "";
        foreach (var mod in Mods) mod.CanToggle = !busy;
        if (busy) CanApply = false;
    }

    private void HandleProgress(ProgressInfo p)
    {
        var dispatcher = Application.Current?.Dispatcher;
        if (dispatcher is not null && !dispatcher.CheckAccess())
        {
            dispatcher.BeginInvoke(new Action(() => ApplyProgress(p)));
            return;
        }
        ApplyProgress(p);
    }

    private void ApplyProgress(ProgressInfo p)
    {
        if (_disposed) return;
        BusyText = p.Message;
        StatusLine = p.Message;
    }

    public void OnModDesiredChanged(string modId, bool desired)
    {
        if (_refreshing || IsBusy || _disposed) return;
        _log.Info("ui.click.mod", "用户切换 MOD 复选框", new { modId, desired });
        _engine.SetModDesired(modId, desired);
        RefreshFromEngine();
        LogUiState("toggle");
    }

    public void SetVoiceChoiceFromUi(int index)
    {
        if (_refreshing || IsBusy || _disposed) return;
        var choice = index switch { 1 => VoiceChoices.PreferPlayable, 2 => VoiceChoices.PreferStandalone, _ => VoiceChoices.Auto };
        if (choice == _engine.State.Desired.VoiceSourceChoice) return;
        _log.Info("ui.click.voice", "用户切换语音来源偏好", new { index, choice });
        _engine.SetVoiceChoice(choice);
        RefreshFromEngine();
        LogUiState("voice");
    }

    public async Task ImportFilesAsync(IReadOnlyList<string> paths)
    {
        EnsureUiThread();
        if (IsBusy || paths.Count == 0) return;
        _log.Info("ui.click.import", "用户选择导入文件", new { paths });
        SetBusy(true, "正在导入 MOD…");
        var messages = new List<string>();
        var errors = new List<string>();
        try
        {
            foreach (var path in paths)
            {
                BusyText = "正在检查并导入 " + Path.GetFileName(path) + "…";
                StatusLine = BusyText;
                var outcome = await _engine.ImportArchiveAsync(path, new Progress<ProgressInfo>(HandleProgress));
                messages.Add(outcome.Message);
                if (!outcome.Success) errors.Add(Path.GetFileName(path) + "：" + outcome.Message);
            }
            SetBusy(false);
            RefreshFromEngine();
            StatusLine = errors.Count == 0 ? "导入完成" : "导入完成，但有项目失败（详见日志）";
            LogUiState("import");
            RaiseAlert(errors.Count == 0 ? "导入完成" : "导入结果", string.Join("\n", messages.Concat(errors)), errors.Count > 0);
        }
        catch (Exception ex)
        {
            _log.Error("ui.import.failed", "用户导入流程异常", ex);
            SetBusy(false);
            RefreshFromEngine();
            StatusLine = "导入失败：" + ex.Message;
            RaiseAlert("导入失败", ex.Message, true);
        }
    }

    public async Task ApplyAsync()
    {
        EnsureUiThread();
        if (IsBusy) return;
        if (!CanApply)
        {
            var why = _engine.CurrentPlan.Blockers.Count > 0
                ? "当前计划存在阻塞项：\n" + string.Join("\n", _engine.CurrentPlan.Blockers.Take(8))
                : _isGameRunning ? "游戏正在运行。请完全退出游戏后再应用更改。" : "当前没有待应用的更改。";
            _log.Warn("ui.apply.not-allowed", "点击应用时被界面阻止", new { canApply = CanApply, running = _isGameRunning, blockers = _engine.CurrentPlan.Blockers });
            RaiseAlert("现在无法应用", why, true);
            return;
        }
        _log.Info("ui.click.apply", "用户点击应用更改", new { plan = _engine.CurrentPlan.SummaryShort(), blockers = _engine.CurrentPlan.Blockers });
        SetBusy(true, "正在准备应用更改…");
        StatusLine = BusyText;
        try
        {
            var outcome = await _engine.ApplyCurrentDesiredAsync(new Progress<ProgressInfo>(HandleProgress));
            SetBusy(false);
            RefreshFromEngine();
            _idleStatus = outcome.Success ? "已应用更改 · 游戏目录已更新" : "应用失败 · 已保留修改前状态（详见弹窗与日志）";
            StatusLine = _idleStatus;
            LogUiState("apply");
            if (outcome.Success)
                RaiseAlert("应用完成", outcome.Message + $"\n\n耗时 {outcome.Elapsed.TotalSeconds:0.0} 秒。\n会话：{_log.SessionId}\n日志：{_log.JsonlPath}", false);
            else
                RaiseAlert("应用失败", outcome.Message + (outcome.Errors.Count > 0 ? "\n\n" + string.Join("\n", outcome.Errors.Take(8)) : "") + "\n\n日志目录：" + _log.LogDirectory, true);
        }
        catch (Exception ex)
        {
            _log.Error("ui.apply.failed", "应用流程出现未处理异常", ex);
            SetBusy(false);
            RefreshFromEngine();
            StatusLine = "应用失败：" + ex.Message;
            RaiseAlert("应用失败", ex.Message + "\n\n日志目录：" + _log.LogDirectory, true);
        }
    }

    public async Task RestoreAllConfirmedAsync()
    {
        EnsureUiThread();
        if (IsBusy) return;
        var appliedCount = _engine.State.Applied?.Files.Count ?? 0;
        if (appliedCount == 0)
        {
            _log.Info("ui.restore.noop", "用户点击恢复但账本为空");
            RaiseAlert("无需恢复", "账本里没有管理器写入的文件。", false);
            return;
        }
        _log.Info("ui.confirm.restore", "用户确认恢复原始文件", new { appliedFiles = appliedCount });
        SetBusy(true, "正在恢复原始文件…");
        StatusLine = BusyText;
        try
        {
            var outcome = await _engine.RestoreAllAsync(new Progress<ProgressInfo>(HandleProgress), forceDrift: true);
            SetBusy(false);
            RefreshFromEngine();
            _idleStatus = outcome.Success ? "已恢复原始文件 · 管理器写入的改动均已还原" : "恢复失败 · 请查看日志";
            StatusLine = _idleStatus;
            LogUiState("restore");
            RaiseAlert(outcome.Success ? "恢复完成" : "恢复失败",
                outcome.Success ? outcome.Message + "\n\n日志目录：" + _log.LogDirectory : outcome.Message + "\n\n" + string.Join("\n", outcome.Errors.Take(8)), !outcome.Success);
        }
        catch (Exception ex)
        {
            _log.Error("ui.restore.failed", "恢复流程出现未处理异常", ex);
            SetBusy(false);
            RefreshFromEngine();
            StatusLine = "恢复失败：" + ex.Message;
            RaiseAlert("恢复失败", ex.Message + "\n\n日志目录：" + _log.LogDirectory, true);
        }
    }

    public async Task SwitchGameAsync(string folder)
    {
        EnsureUiThread();
        if (IsBusy) return;
        _log.Info("ui.click.choose-game", "用户选择游戏目录", new { folder });
        SetBusy(true, "正在切换游戏目录并检查状态…");
        StatusLine = BusyText;
        try
        {
            var ok = await _engine.SwitchGameAsync(folder, new Progress<ProgressInfo>(HandleProgress));
            _isGameRunning = GameLocator.IsGameRunning();
            SetBusy(false);
            RefreshFromEngine();
            if (ok)
            {
                _idleStatus = "已切换游戏目录 · 请确认模组库与构建号";
                StatusLine = _idleStatus;
                LogUiState("switch-game");
            }
            else
            {
                StatusLine = "所选目录不是有效的忍者龙剑传4安装";
                RaiseAlert("目录无效", "所选文件夹里找不到 NINJAGAIDEN4-Steam.exe。", true);
            }
        }
        catch (Exception ex)
        {
            _log.Error("ui.switch-game.failed", "切换游戏目录失败", ex);
            SetBusy(false);
            RefreshFromEngine();
            StatusLine = "切换目录失败：" + ex.Message;
            RaiseAlert("切换目录失败", ex.Message, true);
        }
    }

    public async Task LaunchAsync()
    {
        EnsureUiThread();
        if (IsBusy) return;
        _log.Info("ui.click.launch", "用户点击启动游戏");
        var outcome = await _engine.LaunchGameAsync();
        PollGameState(forceRefresh: true);
        if (outcome.Success)
        {
            _idleStatus = "已发送游戏启动请求";
            StatusLine = _idleStatus;
        }
        else
        {
            StatusLine = "启动失败：" + outcome.Message;
            RaiseAlert("启动失败", outcome.Message + "\n\n日志目录：" + _log.LogDirectory, true);
        }
    }

    public void OpenGameFolder()
    {
        if (_engine.Game is null) { RaiseAlert("未找到游戏", "尚未识别游戏目录。", true); return; }
        _log.Info("ui.click.open-game-folder", "用户打开游戏目录", new { _engine.Game.RootPath });
        try
        {
            Process.Start(new ProcessStartInfo("explorer.exe", "\"" + _engine.Game.RootPath + "\"") { UseShellExecute = true });
        }
        catch (Exception ex) { _log.Error("ui.open-game-folder.failed", "打开游戏目录失败", ex); RaiseAlert("无法打开目录", ex.Message, true); }
    }

    public void OpenLogFolder()
    {
        _log.Info("ui.click.open-log-folder", "用户打开日志目录", new { _log.LogDirectory });
        try
        {
            Process.Start(new ProcessStartInfo("explorer.exe", "\"" + _log.LogDirectory + "\"") { UseShellExecute = true });
        }
        catch (Exception ex) { _log.Error("ui.open-log-folder.failed", "打开日志目录失败", ex); RaiseAlert("无法打开日志目录", ex.Message, true); }
    }

    public void RefreshFromUi()
    {
        if (IsBusy || _disposed) return;
        _log.Info("ui.click.refresh", "用户点击刷新计划");
        _engine.RecomputePlan("ui-refresh", logDetails: true);
        PollGameState(forceRefresh: true);
        RefreshFromEngine();
        StatusLine = _engine.CurrentPlan.HasPendingChanges ? "计划已刷新 · 仍有待应用的更改" : "计划已刷新 · 与游戏目录一致";
        LogUiState("refresh");
    }

    public void LogUiEvent(string evt, string message, object? data = null) => _log.Info(evt, message, data);

    public void PollGameState(bool forceRefresh = false)
    {
        if (_disposed) return;
        bool running;
        try { running = GameLocator.IsGameRunning(); }
        catch { return; }
        if (forceRefresh || running != _isGameRunning)
        {
            if (running != _isGameRunning)
            {
                _log.Info("game.process.transition", running ? "检测到游戏进程已启动" : "检测到游戏进程已退出", new { running, processes = GameLocator.GetRunningGames() });
            }
            _isGameRunning = running;
            RefreshFromEngine();
            if (!IsBusy)
            {
                if (running) StatusLine = "游戏正在运行 · 退出后才能应用或恢复更改";
                else if (_engine.CurrentPlan.HasPendingChanges) StatusLine = "游戏已退出 · 有待应用的更改";
                else { StatusLine = _idleStatus; }
            }
        }
    }

    public void RefreshFromEngine()
    {
        if (_disposed) return;
        try
        {
            _refreshing = true;
            SyncModCollection();
            var plan = _engine.CurrentPlan;
            var state = _engine.State;
            var appliedActive = new HashSet<string>(state.Applied?.EnabledModIds ?? new List<string>(), StringComparer.OrdinalIgnoreCase);
            var appliedFiles = state.Applied?.Files.ToDictionary(f => f.RelativePath, StringComparer.OrdinalIgnoreCase) ??
                               new Dictionary<string, AppliedFile>(StringComparer.OrdinalIgnoreCase);

            foreach (var item in Mods)
            {
                var desired = state.Desired.EnabledModIds.Contains(item.Id, StringComparer.OrdinalIgnoreCase);
                if (item.Desired != desired) item.Desired = desired;
                item.CanToggle = !IsBusy;

                plan.ModBlockers.TryGetValue(item.Id, out var blockers);
                if (blockers is { Count: > 0 })
                {
                    item.SetStatus("受阻", "#2D161C", "#FF8A96", "#6D2A35");
                    item.SetNote(blockers[0]);
                }
                else if (desired && appliedActive.Contains(item.Id))
                {
                    var hasPendingOwned = plan.Files.Any(f => f.OwnerModId.Equals(item.Id, StringComparison.OrdinalIgnoreCase) &&
                        (!appliedFiles.TryGetValue(f.RelativePath, out var appliedFile) || appliedFile.SourceKey != f.SourceKey ||
                         appliedFile.Size != f.Size || string.IsNullOrEmpty(appliedFile.ContentSha256)));
                    if (hasPendingOwned)
                    {
                        item.SetStatus("待更新", "#2B2415", "#F4C86A", "#5B4920");
                        item.SetNote("更新包已导入；点击“应用更改”后生效");
                    }
                    else
                    {
                        item.SetStatus("已生效", "#122A24", "#7CE3B3", "#1E5646");
                        item.SetNote(ActiveNote(item, plan));
                    }
                }
                else if (desired)
                {
                    item.SetStatus("待应用", "#2B2415", "#F4C86A", "#5B4920");
                    item.SetNote(DesiredNote(item, plan));
                }
                else if (appliedActive.Contains(item.Id))
                {
                    item.SetStatus("待停用", "#2B2415", "#F4C86A", "#5B4920");
                    item.SetNote("取消勾选后等待点击“应用更改”");
                }
                else
                {
                    item.SetStatus("未启用", "#141C27", "#9CAEC3", "#273548");
                    item.SetNote(item.Kind == ModKinds.Voice && plan.EffectiveVoiceProvider == VoiceProviders.PlayableBuiltIn
                        ? "当前八云日语语音目标由 Playable 内置提供" : "");
                }
            }

            ModCountText = $"模组库  ·  {Mods.Count} 项";
            EmptyHint = Mods.Count == 0 ? (_engine.Game is null ? "未找到游戏目录，请先选择游戏安装文件夹。" : "没有可显示的 MOD。点击“导入 MOD…”或把 ZIP 拖到窗口。") : "";
            if (SelectedMod is not null) UpdateSelectedDetails();

            // Apply button state and the right-hand plan card.
            CanApply = !IsBusy && !_isGameRunning && plan.HasPendingChanges && plan.Blockers.Count == 0;
            ApplyLabel = plan.HasPendingChanges
                ? (plan.MetadataOnlyPending ? "应用更改  ·  更新状态" : $"应用更改  ·  {plan.PendingWrites + plan.PendingRemovals} 项")
                : "没有待应用的更改";
            PlanSummary = plan.SummaryShort();
            var extra = new List<string>();
            if (plan.PendingWrites > 0) extra.Add($"预计写入 {PlanResult.FormatBytes(plan.PendingWriteBytes)}");
            if (plan.Patches.Count > 0) extra.Add("补丁槽：" + string.Join("、", plan.Patches.Select(p => p.Slot).Distinct().OrderBy(x => x)));
            if (!string.IsNullOrWhiteSpace(plan.VoiceNote)) extra.Add("语音：" + VoiceProviderLabel(plan.EffectiveVoiceProvider));
            if (extra.Count > 0) PlanDetail = string.Join("\n", extra) + (plan.Blockers.Count > 0 ? "\n首个阻塞：" + plan.Blockers[0] : "");
            else PlanDetail = plan.Blockers.Count > 0 ? string.Join("\n", plan.Blockers.Take(3)) : "当前启用的 MOD 已与游戏目录一致。";
            VoiceSummary = plan.VoiceNote;
            VoiceChoiceIndex = state.Desired.VoiceSourceChoice switch
            {
                VoiceChoices.PreferPlayable => 1,
                VoiceChoices.PreferStandalone => 2,
                _ => 0,
            };

            if (_engine.Game is null)
            {
                GamePath = "未识别游戏目录 · 请点击“选择目录…”";
                BuildText = "STEAM BUILD  ·  未知";
            }
            else
            {
                GamePath = _engine.Game.RootPath;
                BuildText = $"STEAM BUILD  ·  {_engine.Game.BuildId ?? "未知"}";
            }
            UpdateGameState();
        }
        finally { _refreshing = false; }
    }

    private void SyncModCollection()
    {
        var catalog = _engine.State.Catalog.OrderBy(m => m.SortOrder).ThenBy(m => m.Id).ToList();
        var same = Mods.Count == catalog.Count && Mods.Zip(catalog).All(p => p.First.Id == p.Second.Id);
        if (!same)
        {
            var selectedId = SelectedMod?.Id;
            Mods.Clear();
            foreach (var rec in catalog) Mods.Add(new ModItemVm(rec));
            SelectedMod = Mods.FirstOrDefault(m => m.Id == selectedId) ?? Mods.FirstOrDefault();
            OnPropertyChanged(nameof(Mods));
        }
        else if (SelectedMod is null && Mods.Count > 0)
        {
            SelectedMod = Mods[0];
        }
    }

    private static string VoiceProviderLabel(string provider) => provider switch
    {
        VoiceProviders.PlayableBuiltIn => "Playable 内置",
        VoiceProviders.Standalone => "独立语音包",
        _ => "未启用",
    };

    private static string ActiveNote(ModItemVm item, PlanResult plan)
    {
        if (item.Kind == ModKinds.Voice)
        {
            if (plan.EffectiveVoiceProvider == VoiceProviders.PlayableBuiltIn) return "同目标语音由 Playable 内置提供（只写入一份）";
            if (plan.EffectiveVoiceProvider == VoiceProviders.Standalone) return "将写入独立语音包（715,165 字节）";
        }
        if (item.Kind == ModKinds.PlayableOverhaul && plan.EffectiveVoiceProvider == VoiceProviders.Standalone)
            return "日语语音银行由独立语音包覆盖";
        return "";
    }

    private static string DesiredNote(ModItemVm item, PlanResult plan)
    {
        if (item.Kind == ModKinds.Voice)
        {
            if (plan.EffectiveVoiceProvider == VoiceProviders.PlayableBuiltIn) return "待应用 · 语音目标由 Playable 内置提供";
            if (plan.EffectiveVoiceProvider == VoiceProviders.Standalone) return "待应用 · 将写入独立语音包";
        }
        if (item.Kind == ModKinds.PlayableOverhaul && plan.EffectiveVoiceProvider == VoiceProviders.Standalone)
            return "待应用 · 独立语音包将覆盖同目标日语文件";
        return "等待点击右侧“应用更改”";
    }

    private void UpdateGameState()
    {
        GameStateText = _isGameRunning ? "游戏运行中" : "游戏未运行";
        GameStateBrush = _isGameRunning ? UiBrushes.Hex("#FF8A96") : UiBrushes.Hex("#78D8B0");
    }

    private void UpdateSelectedDetails()
    {
        var item = SelectedMod;
        if (item is null)
        {
            SelectedName = "尚未选择 MOD";
            SelectedMeta = "";
            SelectedDescription = Mods.Count == 0 ? "导入 MOD 后在这里查看说明、组件与阻塞原因。" : "从左侧列表选择一个 MOD 查看详情。";
            SelectedComponents = "";
            SelectedNote = "";
            SelectedNoteVisibility = Visibility.Collapsed;
            return;
        }
        SelectedName = item.Name;
        SelectedMeta = item.Subtitle + "  ·  " + item.FileFacts;
        SelectedDescription = item.DetailDescription;
        SelectedComponents = BuildComponents(item);
        var plan = _engine.CurrentPlan;
        plan.ModBlockers.TryGetValue(item.Id, out var blockers);
        if (blockers is { Count: > 0 })
        {
            SelectedNote = "阻塞：\n" + string.Join("\n", blockers.Take(4));
            SelectedNoteBrush = UiBrushes.Hex("#FF9DAA");
        }
        else if (plan.Warnings.Count > 0)
        {
            SelectedNote = "注意：" + string.Join("；", plan.Warnings.Take(2));
            SelectedNoteBrush = UiBrushes.Hex("#F4C86A");
        }
        else if (!string.IsNullOrWhiteSpace(plan.VoiceNote) && (item.Kind == ModKinds.Voice || item.Kind == ModKinds.PlayableOverhaul))
        {
            SelectedNote = plan.VoiceNote;
            SelectedNoteBrush = UiBrushes.Hex("#A8C6E6");
        }
        else
        {
            SelectedNote = _engine.Game is null ? "未识别游戏目录，请先选择游戏目录。" : "没有已知阻塞。勾选后点击右侧“应用更改”才会写入游戏目录。";
            SelectedNoteBrush = UiBrushes.Hex("#9CB2C8");
        }
        SelectedNoteVisibility = string.IsNullOrWhiteSpace(SelectedNote) ? Visibility.Collapsed : Visibility.Visible;
    }

    private string BuildComponents(ModItemVm item)
    {
        var rec = _engine.State.Catalog.FirstOrDefault(m => m.Id == item.Id);
        if (rec is null) return "";
        var plan = _engine.CurrentPlan;
        var lines = new List<string>();
        switch (rec.Kind)
        {
            case ModKinds.ReplaceYakumo:
                var slots = plan.Patches.Where(p => p.ModId == rec.Id).Select(p => p.Slot).Distinct().OrderBy(x => x).ToList();
                if (slots.Count >= 2)
                {
                    lines.Add($"补丁归档 → Assets\\@patch_image{slots[0]}.dat / .csv（补丁槽 {slots[0]}）");
                    lines.Add($"碰撞覆盖 → Assets\\@patch_image{slots[1]}.dat / .csv（补丁槽 {slots[1]}，56 条参数，5616 字节）");
                }
                else
                {
                    lines.Add("补丁槽：应用时使用外部补丁之后的连续空闲编号（当前基线为 2 与 3）");
                    lines.Add("碰撞覆盖：独立的小型 @patch_imageN 覆盖包（56 条参数）");
                }
                lines.Add("不会修改 @image0.dat / @image0.csv；不会运行包内批处理或任何脚本");
                lines.Add("补丁数据：3,430 个已有资产覆盖（模型 / 动作 / 过场 / 武器 / 材质）");
                break;
            case ModKinds.Voice:
                lines.Add("目标：Assets\\Sounds\\Japanese\\3874080089.bnk");
                lines.Add("当前计划的八云日语语音来源：" + VoiceProviderLabel(plan.EffectiveVoiceProvider));
                lines.Add("独立版本：715,165 字节，48kHz 单声道压缩；仅日语");
                lines.Add("与 Playable 内置的八云日语银行同目标：最终只写入一份，可在右侧切换来源");
                break;
            case ModKinds.PlayableOverhaul:
                lines.Add("载荷：104 个文件，展开约 2.65 GB");
                lines.Add("独立角色槽位 AyaneExpansion + Rouge Ninja / Boss / 过场 / 电影 / 音效");
                lines.Add("独占：DINPUT8.dll、Assets\\AssetDatabase.dat（同时间只归该 MOD 所有）");
                lines.Add($"要求 Steam 构建 22187166；当前识别：{_engine.Game?.BuildId ?? "未知"}");
                break;
            case ModKinds.SeoriCostume:
                var ownSlot = plan.Patches.FirstOrDefault(p => p.ModId.Equals(rec.Id, StringComparison.OrdinalIgnoreCase))?.Slot;
                lines.Add("依赖：Playable Ayane Overhaul 2.3.2（必须同时启用，否则计划被阻止）");
                if (ownSlot is int slot)
                    lines.Add($"运行时补丁槽：Assets\\@patch_image{slot}.csv / .dat（只写这两个文件）");
                else
                    lines.Add("运行时补丁槽：接在替换八云所占槽位之后的连续空闲编号");
                lines.Add("重定向：NewPlayer_DDX1_Model / NewPlayer_DDX1_Model_Facial / NewPlayer_DDX1_DynaJoint → Seori");
                lines.Add("原型不改 DINPUT8.dll、不改 Seori 选人权限、不改其它三套八云服装");
                break;
            case ModKinds.SeoriModeUnlocker:
                var patchedDinput = plan.Files.FirstOrDefault(f => f.OwnerModId.Equals(rec.Id, StringComparison.OrdinalIgnoreCase) &&
                                                                f.RelativePath.Equals("DINPUT8.dll", StringComparison.OrdinalIgnoreCase));
                lines.Add("依赖：Playable Ayane Overhaul 2.3.2（必须同时启用，否则计划被阻止）");
                if (patchedDinput is not null)
                    lines.Add($"接管文件：DINPUT8.dll（{patchedDinput.Size:N0} 字节），以解锁补丁版取代 Playable 原版");
                else
                    lines.Add("接管文件：DINPUT8.dll；应用后由解锁器模块提供修补版");
                var idleMotionPatch = plan.Files.FirstOrDefault(f => f.OwnerModId.Equals(rec.Id, StringComparison.OrdinalIgnoreCase) &&
                                                                   f.RelativePath.Equals("Assets/seori_slot.dat", StringComparison.OrdinalIgnoreCase));
                if (idleMotionPatch is not null)
                    lines.Add("待机修复：Assets\\seori_slot.dat 的 14 个 MotionList 待机映射 → Ayane 对应待机动作");
                else
                    lines.Add("待机修复：Assets\\seori_slot.dat 的 14 个待机映射（待应用）");
                lines.Add("解锁：普通/故事模式、Challenge 与训练场的角色选择中启用 Seori 槽位");
                lines.Add("不替换 Seori 模型/其它角色槽；不是作者的完整实机适配");
                break;
            case ModKinds.SteamCoop:
                var winmm = plan.Files.FirstOrDefault(f => f.OwnerModId.Equals(rec.Id, StringComparison.OrdinalIgnoreCase) &&
                                                           f.RelativePath.Equals("WINMM.dll", StringComparison.OrdinalIgnoreCase));
                if (winmm is not null)
                    lines.Add($"受管入口：WINMM.dll（{winmm.Size:N0} 字节），与 DINPUT8 / dxgi 分离");
                else
                    lines.Add("受管入口：WINMM.dll（启用并应用后写入，关闭只移除该受管入口）");
                lines.Add("Insert 面板：房间 / 等待房间 / 玩家状态 / Insert 开关；当前为 C 阶段 UI/流程原型");
                lines.Add("不接管 DINPUT8.dll、Assets\\seori_slot.dat 或 ReShade 的 dxgi.dll");
                lines.Add("基础验证版尚未接入真实菜单 Hook、Steam 房间或战斗同步；请勿当作完整联机 MOD");
                break;
            default:
                lines.Add(rec.Description);
                break;
        }
        return string.Join("\n", lines);
    }

    private void LogUiState(string action)
    {
        try
        {
            var p = _engine.CurrentPlan;
            _log.Info("ui.state", "界面状态快照", new
            {
                action,
                selected = SelectedMod?.Id,
                desired = _engine.State.Desired,
                plan = new
                {
                    hasPending = p.HasPendingChanges,
                    pendingWrites = p.PendingWrites,
                    pendingRemovals = p.PendingRemovals,
                    effectiveVoice = p.EffectiveVoiceProvider,
                    patches = p.Patches.Select(x => x.Slot).ToList(),
                    blockers = p.Blockers,
                    warnings = p.Warnings,
                    files = p.Files.Count,
                },
                appliedFiles = _engine.State.Applied?.Files.Count ?? 0,
                running = _isGameRunning,
                canApply = CanApply,
                status = StatusLine,
            });
        }
        catch (Exception ex) { _log.Error("ui.state.failed", "记录界面状态失败", ex); }
    }

    private void OnRecentLogLine(string line)
    {
        if (_disposed) return;
        var dispatcher = Application.Current?.Dispatcher;
        if (dispatcher is not null && !dispatcher.CheckAccess())
        {
            dispatcher.BeginInvoke(new Action(() => AppendRecentLog(line)));
            return;
        }
        AppendRecentLog(line);
    }

    private void AppendRecentLog(string line)
    {
        if (_disposed) return;
        _recentLogs.Add(line);
        while (_recentLogs.Count > 6) _recentLogs.RemoveAt(0);
        RecentLogText = string.Join(Environment.NewLine, _recentLogs);
    }

    private void RaiseAlert(string title, string message, bool isError) => AlertRequested?.Invoke(title, message, isError);

    public object BuildSummary()
    {
        var p = _engine.CurrentPlan;
        return new
        {
            sessionId = _log.SessionId,
            jsonlPath = _log.JsonlPath,
            textPath = _log.TextPath,
            workspace = _engine.Paths.RootPath,
            game = _engine.Game is null ? null : new
            {
                _engine.Game.RootPath, _engine.Game.BuildId, _engine.Game.ExecutableSha256, _engine.Game.DetectionSource,
            },
            catalog = _engine.State.Catalog.Select(m => new { m.Id, m.Name, m.Version, m.Kind, m.Sha256, m.FileCount, m.LibraryRelPath }).ToList(),
            desired = _engine.State.Desired,
            plan = new
            {
                p.HasPendingChanges, p.MetadataOnlyPending, p.PendingWrites, p.PendingRemovals, p.PendingWriteBytes,
                files = p.Files.Count, p.EffectiveVoiceProvider, p.VoiceNote, p.Blockers, p.Warnings, p.Notes,
                patches = p.Patches.Select(x => new { x.Slot, x.ModId, x.Purpose }).ToList(),
                signature = p.Signature,
            },
            applied = _engine.State.Applied is null ? null : new
            {
                _engine.State.Applied.EnabledModIds,
                _engine.State.Applied.EffectiveVoiceProvider,
                _engine.State.Applied.VoiceSourceChoice,
                files = _engine.State.Applied.Files.Count,
                patches = _engine.State.Applied.PatchSlots,
                _engine.State.Applied.AppliedUtc,
                _engine.State.Applied.TransactionId,
                _engine.State.Applied.Signature,
            },
            snapshots = _engine.State.Snapshots.Count,
            running = _isGameRunning,
            status = StatusLine,
            selected = SelectedMod?.Id,
        };
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        _log.RecentLineWritten -= OnRecentLogLine;
        try { _log.Info("ui.viewmodel.dispose", "界面模型已释放"); } catch { /* ignore */ }
    }
}
