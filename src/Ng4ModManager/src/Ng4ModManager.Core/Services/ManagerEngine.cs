using System.Diagnostics;
using System.IO.Compression;
using Ng4ModManager.Core.Logging;
using Ng4ModManager.Core.Models;
using Ng4ModManager.Core.Recipes;

namespace Ng4ModManager.Core.Services;

public sealed class AppSettings
{
    public string? GameRoot { get; set; }
    public string? LastImportedFolder { get; set; }
}

public sealed partial class ManagerEngine
{
    public WorkspacePaths Paths { get; }
    public LogManager Log { get; }
    public ManagerState State { get; private set; } = new();
    public AppSettings Settings { get; private set; } = new();
    public GameInstallation? Game { get; private set; }
    public PlanResult CurrentPlan { get; private set; } = new();

    private readonly SemaphoreSlim _gate = new(1, 1);
    private readonly GameInstallation? _fixedGame;

    public ManagerEngine(WorkspacePaths paths, LogManager log, GameInstallation? testGame = null)
    {
        Paths = paths;
        Log = log;
        _fixedGame = testGame;
    }

    public string StateDirectory => Game is null ? "" : Paths.GameStateDirectory(Game.RootPath);
    public string StateFilePath => Game is null ? "" : Paths.GameStateFile(Game.RootPath);
    public string PendingJournalPath => Game is null ? "" : Path.Combine(Paths.GameJournalDirectory(Game.RootPath), "pending.json");

    private static readonly char[] InvalidChoiceChars = { '\r', '\n' };

    public async Task InitializeAsync(IProgress<ProgressInfo>? progress = null, CancellationToken ct = default)
    {
        Log.Info("engine.init.begin", "开始初始化管理器", new
        {
            workspace = Paths.RootPath,
            modFilesFolder = Paths.ModFilesDirectory,
            testGameOverride = _fixedGame is not null,
        });
        Settings = LoadSettings();

        GameInstallation? detected;
        if (_fixedGame is not null)
        {
            detected = _fixedGame;
            Log.Info("game.detect.skipped", "使用测试注入的游戏目录", new { detected.RootPath, detected.BuildId, detected.ExecutableSha256 });
        }
        else
        {
            var detection = await GameLocator.DetectAsync(Settings.GameRoot, Log, ct).ConfigureAwait(false);
            detected = detection.Installation;
            if (detected is null)
            {
                Game = null;
                State = new ManagerState();
                CurrentPlan = new PlanResult();
                CurrentPlan.AddBlocker(null, detection.Error ?? "未找到游戏目录");
                Log.Error("engine.init.no-game", detection.Error ?? "未找到游戏目录");
                return;
            }
        }

        await AttachGameAsync(detected, autoImport: true, progress, ct).ConfigureAwait(false);
        Log.Info("engine.init.done", "管理器初始化完成", new
        {
            game = Game?.RootPath,
            catalogCount = State.Catalog.Count,
            enabledCount = State.Desired.EnabledModIds.Count,
            appliedFiles = State.Applied?.Files.Count ?? 0,
            blockers = CurrentPlan.Blockers.Count,
            pending = CurrentPlan.HasPendingChanges,
        });
    }

    public async Task<bool> SwitchGameAsync(string folder, IProgress<ProgressInfo>? progress = null, CancellationToken ct = default)
    {
        await _gate.WaitAsync(ct).ConfigureAwait(false);
        try
        {
            Log.Info("game.switch.begin", "用户选择新的游戏目录", new { folder });
            var root = Path.GetFullPath(folder.Trim().Trim('"'));
            var exe = Path.Combine(root, Ng4GameRules.SteamExecutableName);
            if (!File.Exists(exe))
            {
                Log.Warn("game.switch.failed", "所选目录缺少 NINJAGAIDEN4-Steam.exe", new { root });
                return false;
            }
            var manifest = GameLocator.FindManifest(root);
            string? buildId = null;
            if (manifest is not null)
            {
                var text = await File.ReadAllTextAsync(manifest, ct).ConfigureAwait(false);
                var m = System.Text.RegularExpressions.Regex.Match(text, "\"buildid\"\\s+\"(\\d+)\"");
                if (m.Success) buildId = m.Groups[1].Value;
            }
            var sha = await HashUtil.Sha256FileAsync(exe, ct).ConfigureAwait(false);
            var game = new GameInstallation
            {
                RootPath = root, ExecutablePath = exe, BuildId = buildId, ExecutableSha256 = sha,
                ManifestPath = manifest, DetectionSource = "user-selected",
            };
            Log.Info("game.switch.detected", "已识别用户选择的游戏目录", new { root, buildId, sha, manifest });
            Settings.GameRoot = root;
            SaveSettings();
            await AttachGameAsync(game, autoImport: true, progress, ct).ConfigureAwait(false);
            Log.Info("game.switch.done", "已切换游戏目录", new { root, catalog = State.Catalog.Count });
            return true;
        }
        finally { _gate.Release(); }
    }

    private AppSettings LoadSettings()
    {
        try
        {
            if (File.Exists(Paths.SettingsFile))
            {
                var s = JsonDefaults.Read<AppSettings>(Paths.SettingsFile) ?? new AppSettings();
                Log.Info("settings.loaded", "已加载管理器设置", new { path = Paths.SettingsFile, s.GameRoot, s.LastImportedFolder });
                return s;
            }
        }
        catch (Exception ex) { Log.Warn("settings.load.failed", "读取设置失败，使用默认值", new { error = ex.Message }); }
        return new AppSettings();
    }

    private void SaveSettings()
    {
        try { JsonDefaults.WriteAtomic(Paths.SettingsFile, Settings); }
        catch (Exception ex) { Log.Warn("settings.save.failed", "保存设置失败", new { error = ex.Message }); }
    }

    private async Task AttachGameAsync(GameInstallation game, bool autoImport, IProgress<ProgressInfo>? progress, CancellationToken ct)
    {
        Game = game;
        Settings.GameRoot = game.RootPath;
        SaveSettings();
        Log.Info("game.attach.begin", "载入游戏安装与状态", new { game.RootPath, game.BuildId, game.ExecutableSha256, game.DetectionSource, stateDirectory = Paths.GameStateDirectory(game.RootPath) });

        State = await LoadOrCreateStateAsync(ct).ConfigureAwait(false);
        if (File.Exists(PendingJournalPath))
            await RecoverPendingJournalAsync(progress, ct).ConfigureAwait(false);

        if (autoImport && State.Catalog.Count == 0 && Directory.Exists(Paths.ModFilesDirectory))
        {
            Log.Info("package.autoscan.begin", "首次运行：自动扫描 exe 同级的 mods 目录", new { folder = Paths.ModFilesDirectory });
            await ImportFolderCoreAsync(Paths.ModFilesDirectory, progress, ct).ConfigureAwait(false);
            Log.Info("package.autoscan.done", "自动扫描完成", new { catalog = State.Catalog.Count });
        }

        State.GameRoot = game.RootPath;
        State.GameBuildId = game.BuildId;
        State.GameExecutableSha256 = game.ExecutableSha256;
        SaveState();
        await VerifyAppliedStateAsync(logEveryFile: false, progress, ct).ConfigureAwait(false);
        RecomputePlan("attached", logDetails: true);
        Log.Info("game.attach.done", "游戏安装已附加", new { catalog = DescribeCatalog(), applied = DescribeApplied() });
    }

    private async Task<ManagerState> LoadOrCreateStateAsync(CancellationToken ct)
    {
        var path = StateFilePath;
        if (!File.Exists(path))
        {
            Log.Info("state.new", "该游戏目录尚无管理器状态，将创建新的 .ng4mm 状态", new { path });
            return new ManagerState { GameRoot = Game!.RootPath };
        }
        try
        {
            var state = await JsonDefaults.ReadAsync<ManagerState>(path, ct).ConfigureAwait(false)
                        ?? throw new InvalidDataException("state.json 为空");
            if (state.SchemaVersion != 1) throw new InvalidDataException($"不支持的状态版本 {state.SchemaVersion}");
            state.Catalog ??= new();
            state.Desired ??= new();
            state.Snapshots ??= new();
            if (state.Applied is not null)
            {
                state.Applied.Files ??= new();
                state.Applied.PatchSlots ??= new();
                state.Applied.EnabledModIds ??= new();
            }
            Log.Info("state.loaded", "已加载管理器状态", new { path, catalog = state.Catalog.Count, desiredEnabled = state.Desired.EnabledModIds.Count, appliedFiles = state.Applied?.Files.Count ?? 0, snapshots = state.Snapshots.Count, appliedUtc = state.Applied?.AppliedUtc });
            return state;
        }
        catch (Exception ex)
        {
            Log.Error("state.load.failed", "状态文件损坏或无法读取", ex, new { path });
            throw new InvalidDataException($"无法读取管理器状态 {path}：{ex.Message}", ex);
        }
    }

    public void SaveState()
    {
        if (Game is null) return;
        State.GameRoot = Game.RootPath;
        State.LastSavedUtc = DateTimeOffset.UtcNow;
        JsonDefaults.WriteAtomic(StateFilePath, State);
        Log.Debug("state.saved", "状态已原子写入", new { path = StateFilePath, catalog = State.Catalog.Count, appliedFiles = State.Applied?.Files.Count ?? 0 });
    }

    private object DescribeCatalog() => State.Catalog.Select(m => new { m.Id, m.Name, m.Version, m.Kind, m.Sha256, m.FileCount }).ToList();

    private object DescribeApplied() => State.Applied is null
        ? new { exists = false }
        : new
        {
            state = State.Applied.EnabledModIds,
            voice = State.Applied.EffectiveVoiceProvider,
            files = State.Applied.Files.Count,
            patches = State.Applied.PatchSlots.Select(p => p.Slot).ToList(),
            appliedUtc = State.Applied.AppliedUtc.ToString("O"),
            tx = State.Applied.TransactionId,
        };

    private static object DescribePlan(PlanResult p) => new
    {
        effectiveVoice = p.EffectiveVoiceProvider,
        plannedFiles = p.Files.Count,
        plannedBytes = p.Files.Sum(f => f.Size),
        patchSlots = p.Patches.Select(x => new { x.Slot, x.Purpose }).ToList(),
        pendingWrites = p.PendingWrites,
        pendingRemovals = p.PendingRemovals,
        pendingWriteBytes = p.PendingWriteBytes,
        metadataOnly = p.MetadataOnlyPending,
        hasPending = p.HasPendingChanges,
        blockers = p.Blockers,
        warnings = p.Warnings,
        notes = p.Notes,
        signature = p.Signature,
        pathSample = p.Files.Take(24).Select(f => f.RelativePath).ToList(),
    };

    public void RecomputePlan(string reason, bool logDetails = true)
    {
        if (Game is null) return;
        var plan = ModPlanner.Build(State, Game);
        CurrentPlan = plan;
        if (logDetails)
            Log.Info("plan.computed", "安装计划已重新计算", new
            {
                reason,
                desiredEnabled = State.Desired.EnabledModIds,
                voiceChoice = State.Desired.VoiceSourceChoice,
                plan = DescribePlan(plan),
                voiceNote = plan.VoiceNote,
            });
    }

    public async Task<bool> ImportFolderAsync(string folder, IProgress<ProgressInfo>? progress = null, CancellationToken ct = default)
    {
        await _gate.WaitAsync(ct).ConfigureAwait(false);
        try
        {
            var ok = await ImportFolderCoreAsync(folder, progress, ct).ConfigureAwait(false);
            RecomputePlan("import-folder");
            return ok;
        }
        finally { _gate.Release(); }
    }

    private async Task<bool> ImportFolderCoreAsync(string folder, IProgress<ProgressInfo>? progress, CancellationToken ct)
    {
        if (Game is null) return false;
        if (!Directory.Exists(folder))
        {
            Log.Warn("package.scan.missing", "导入目录不存在", new { folder });
            return false;
        }
        var zips = Directory.EnumerateFiles(folder, "*.zip", SearchOption.TopDirectoryOnly)
            .OrderBy(p => p, StringComparer.OrdinalIgnoreCase).ToList();
        Log.Info("package.scan", "扫描压缩包", new { folder, count = zips.Count, files = zips.Select(Path.GetFileName).ToList() });
        Settings.LastImportedFolder = folder;
        SaveSettings();
        var i = 0;
        var any = false;
        foreach (var zip in zips)
        {
            ct.ThrowIfCancellationRequested();
            i++;
            Report(progress, "import", $"正在检查 {Path.GetFileName(zip)}（{i}/{zips.Count}）", i - 1, zips.Count);
            var outcome = await ImportArchiveCoreAsync(zip, ct).ConfigureAwait(false);
            any |= outcome.Success;
            Log.Info("package.scan.item", "压缩包处理完成", new { zip = Path.GetFileName(zip), outcome.Success, outcome.Duplicate, outcome.Message, sha = outcome.RawSha256 ?? outcome.Record?.Sha256 });
        }
        Report(progress, "import", "扫描完成", zips.Count, zips.Count);
        return any;
    }

    public async Task<ImportOutcome> ImportArchiveAsync(string zipPath, IProgress<ProgressInfo>? progress = null, CancellationToken ct = default)
    {
        await _gate.WaitAsync(ct).ConfigureAwait(false);
        try
        {
            Log.Info("package.import.request", "用户请求导入压缩包", new { zipPath });
            Report(progress, "import", "正在检查 " + Path.GetFileName(zipPath));
            var outcome = await ImportArchiveCoreAsync(zipPath, ct).ConfigureAwait(false);
            RecomputePlan("import-archive");
            return outcome;
        }
        finally { _gate.Release(); }
    }

    private async Task<ImportOutcome> ImportArchiveCoreAsync(string zipPath, CancellationToken ct)
    {
        if (Game is null) return new ImportOutcome { Message = "尚未识别游戏目录" };
        var full = Path.GetFullPath(zipPath);
        var sw = Stopwatch.StartNew();
        try
        {
            Log.Info("package.inspect.begin", "开始检查 MOD 压缩包", new { path = full });
            var inspection = await PackageInspector.InspectAsync(full, ct).ConfigureAwait(false);
            Log.Info("package.inspect", "MOD 压缩包检查完成", new
            {
                path = full,
                file = Path.GetFileName(full),
                sha256 = inspection.Sha256,
                archiveBytes = inspection.ArchiveSizeBytes,
                fileCount = inspection.FileCount,
                unpackedBytes = inspection.UnpackedSizeBytes,
                recipe = inspection.Recipe is null ? null : new { inspection.Recipe.Id, inspection.Recipe.Name, inspection.Recipe.Version, inspection.Recipe.Kind },
                manifestSpec = inspection.Manifest?.Spec,
                modules = inspection.Manifest?.Modules.Select(m => new { m.Id, m.Type, m.IndexPath, m.DataPath }).ToList(),
                detectionNote = inspection.DetectionNote,
            });

            if (inspection.Recipe is null)
            {
                var msg = "这个压缩包既没有命中已核实配方，也没有有效的受支持 mod.json 清单，未做任何安装。";
                Log.Warn("package.unsupported", msg, new { sha256 = inspection.Sha256, path = full, detectionNote = inspection.DetectionNote });
                return new ImportOutcome { Success = false, Message = msg, RawSha256 = inspection.Sha256 };
            }
            var existing = State.Catalog.FirstOrDefault(m => m.Sha256.Equals(inspection.Sha256, StringComparison.OrdinalIgnoreCase));
            if (existing is not null)
            {
                Log.Info("package.duplicate", "此压缩包已经导入，跳过重复项", new { existing.Id, existing.Name, sha256 = existing.Sha256 });
                return new ImportOutcome { Success = true, Duplicate = true, Record = existing, RawSha256 = inspection.Sha256, Message = "该包已经在模组库中。" };
            }
            var sameId = State.Catalog.FirstOrDefault(m => m.Id.Equals(inspection.Recipe.Id, StringComparison.OrdinalIgnoreCase));
            if (sameId is not null)
            {
                var msg = $"模组库中已存在同 ID 的另一个版本：{sameId.Name} v{sameId.Version}（SHA {sameId.Sha256[..12]}）。基础版不覆盖已导入版本。";
                Log.Warn("package.duplicate-id", msg, new { sameId.Id, sameId.Version, oldSha = sameId.Sha256, newSha = inspection.Sha256 });
                return new ImportOutcome { Success = false, Message = msg, RawSha256 = inspection.Sha256 };
            }

            var libDir = Paths.GameLibraryDirectory(Game.RootPath);
            Directory.CreateDirectory(libDir);
            var dest = Path.Combine(libDir, inspection.Sha256 + ".zip");
            var copied = false;
            if (!File.Exists(dest) || new FileInfo(dest).Length != inspection.ArchiveSizeBytes)
            {
                var tmp = dest + ".tmp-" + Guid.NewGuid().ToString("N")[..8];
                Log.Info("package.library.copy.begin", "复制压缩包到游戏旁不可变库", new { source = full, dest, bytes = inspection.ArchiveSizeBytes });
                await using (var src = new FileStream(full, FileMode.Open, FileAccess.Read, FileShare.Read, 1 << 20, FileOptions.Asynchronous | FileOptions.SequentialScan))
                await using (var dst = new FileStream(tmp, FileMode.CreateNew, FileAccess.Write, FileShare.None, 1 << 20, FileOptions.Asynchronous | FileOptions.WriteThrough))
                    await src.CopyToAsync(dst, 1 << 20, ct).ConfigureAwait(false);
                File.Move(tmp, dest, overwrite: true);
                copied = true;
                Log.Info("package.library.copy.done", "库副本写入完成", new { dest, ms = sw.ElapsedMilliseconds });
            }
            else Log.Info("package.library.reuse", "复用已有库副本", new { dest, bytes = inspection.ArchiveSizeBytes });

            var recipe = inspection.Recipe;
            var record = new ModRecord
            {
                Id = recipe.Id, Name = recipe.Name, Author = recipe.Author, Version = recipe.Version, Kind = recipe.Kind,
                Sha256 = inspection.Sha256, ArchiveSizeBytes = inspection.ArchiveSizeBytes, UnpackedSizeBytes = inspection.UnpackedSizeBytes,
                FileCount = inspection.FileCount, OriginalFileName = Path.GetFileName(full), SourcePath = full,
                LibraryRelPath = $".ng4mm/library/packages/{inspection.Sha256}.zip",
                Description = recipe.Description, Tags = recipe.Tags.ToList(), SortOrder = recipe.SortOrder,
                ImportedUtc = DateTimeOffset.UtcNow,
                Manifest = inspection.Manifest,
            };
            State.Catalog.Add(record);
            State.Catalog = State.Catalog.OrderBy(m => m.SortOrder).ThenBy(m => m.Id).ToList();
            SaveState();
            Log.Info("package.imported", "MOD 已导入模组库", new { record.Id, record.Name, record.Version, record.Sha256, record.FileCount, record.UnpackedSizeBytes, record.LibraryRelPath, libraryCopied = copied, ms = sw.ElapsedMilliseconds });
            return new ImportOutcome { Success = true, Record = record, RawSha256 = inspection.Sha256, Message = $"已导入：{record.Name}" };
        }
        catch (Exception ex)
        {
            Log.Error("package.import.failed", "导入压缩包失败", ex, new { path = full });
            return new ImportOutcome { Success = false, Message = "导入失败：" + ex.Message };
        }
    }

    public void SetModDesired(string modId, bool desired)
    {
        if (Game is null) return;
        var rec = State.Catalog.FirstOrDefault(m => m.Id.Equals(modId, StringComparison.OrdinalIgnoreCase));
        if (rec is null) return;
        State.Desired.EnabledModIds.RemoveAll(x => x.Equals(modId, StringComparison.OrdinalIgnoreCase));
        if (desired) State.Desired.EnabledModIds.Add(rec.Id);
        Log.Info("desired.mod", "用户切换 MOD 启用意图", new { modId = rec.Id, name = rec.Name, desired, enabledNow = State.Desired.EnabledModIds });
        SaveState();
        RecomputePlan("desired-mod");
    }

    public void SetVoiceChoice(string choice)
    {
        if (Game is null) return;
        if (choice is not (VoiceChoices.Auto or VoiceChoices.PreferPlayable or VoiceChoices.PreferStandalone)) choice = VoiceChoices.Auto;
        State.Desired.VoiceSourceChoice = choice;
        Log.Info("desired.voice", "用户切换语音来源偏好", new { choice });
        SaveState();
        RecomputePlan("desired-voice");
    }

    public async Task<ApplyOutcome> ApplyCurrentDesiredAsync(IProgress<ProgressInfo>? progress = null, bool forceDrift = false, int? debugFailAfterFiles = null, CancellationToken ct = default)
    {
        await _gate.WaitAsync(ct).ConfigureAwait(false);
        try
        {
            if (Game is null) return new ApplyOutcome { Success = false, Message = "尚未识别游戏目录" };
            Log.Info("apply.requested", "收到应用更改请求", new { desired = State.Desired, applied = DescribeApplied(), forceDrift, debugFailAfterFiles });
            var plan = ModPlanner.Build(State, Game);
            CurrentPlan = plan;
            Log.Info("apply.plan", "应用前计划快照", new { plan = DescribePlan(plan), voiceNote = plan.VoiceNote });
            if (plan.Blockers.Count > 0)
            {
                Log.Warn("apply.blocked.plan", "计划存在阻塞项，未写入游戏目录", new { plan.Blockers });
                return new ApplyOutcome { Success = false, Message = "预检受阻", Errors = plan.Blockers.ToList() };
            }
            return await ApplyPlanInternalAsync(plan, progress, forceDrift, "apply", debugFailAfterFiles, ct).ConfigureAwait(false);
        }
        finally { _gate.Release(); }
    }

    public async Task<ApplyOutcome> RestoreAllAsync(IProgress<ProgressInfo>? progress = null, bool forceDrift = true, CancellationToken ct = default)
    {
        await _gate.WaitAsync(ct).ConfigureAwait(false);
        try
        {
            if (Game is null) return new ApplyOutcome { Success = false, Message = "尚未识别游戏目录" };
            if (State.Applied is null || State.Applied.Files.Count == 0)
            {
                Log.Info("restore.noop", "当前账本没有管理器写入的文件，无需恢复");
                return new ApplyOutcome { Success = true, WasNoOp = true, Message = "没有需要恢复的文件。" };
            }
            Log.Info("restore.requested", "收到恢复原始文件请求", new { forceDrift, applied = DescribeApplied() });
            var oldDesired = new DesiredState
            {
                EnabledModIds = State.Desired.EnabledModIds.ToList(),
                VoiceSourceChoice = State.Desired.VoiceSourceChoice,
            };
            State.Desired = new DesiredState();
            PlanResult plan;
            try { plan = ModPlanner.Build(State, Game); }
            finally
            {
                // ApplyPlanInternalAsync commits State.Desired when it succeeds.
                // Keep the temporary empty desired state for the transaction.
            }
            CurrentPlan = plan;
            Log.Info("restore.plan", "恢复原始文件计划", new { plan = DescribePlan(plan) });
            if (plan.Blockers.Count > 0)
            {
                State.Desired = oldDesired;
                RecomputePlan("restore-blocked");
                return new ApplyOutcome { Success = false, Message = "无法生成恢复计划", Errors = plan.Blockers.ToList() };
            }
            var outcome = await ApplyPlanInternalAsync(plan, progress, forceDrift, "restore-all", null, ct).ConfigureAwait(false);
            if (!outcome.Success)
            {
                State.Desired = oldDesired;
                RecomputePlan("restore-failed");
            }
            return outcome;
        }
        finally { _gate.Release(); }
    }

    public async Task<ApplyOutcome> LaunchGameAsync()
    {
        if (Game is null) return new ApplyOutcome { Success = false, Message = "尚未识别游戏目录" };
        try
        {
            var running = GameLocator.GetRunningGames();
            if (running.Count > 0)
            {
                Log.Info("game.launch.already-running", "游戏已经在运行", new { running });
                return new ApplyOutcome { Success = true, Message = "游戏已经在运行。" };
            }
            Log.Info("game.launch.begin", "启动游戏", new { Game.ExecutablePath });
            var psi = new ProcessStartInfo
            {
                FileName = Game.ExecutablePath,
                WorkingDirectory = Game.RootPath,
                UseShellExecute = true,
            };
            var p = Process.Start(psi);
            Log.Info("game.launch.started", "游戏进程已启动", new { pid = p?.Id, p?.ProcessName, exe = Game.ExecutablePath });
            await Task.Delay(300).ConfigureAwait(false);
            var now = GameLocator.GetRunningGames();
            Log.Info("game.launch.state", "启动后进程状态", new { now });
            return new ApplyOutcome { Success = true, Message = "已启动游戏。" };
        }
        catch (Exception ex)
        {
            Log.Error("game.launch.failed", "启动游戏失败", ex);
            return new ApplyOutcome { Success = false, Message = "启动失败：" + ex.Message };
        }
    }

    public void LogGenerationState(string evt, string message, object? data = null) => Log.Info(evt, message, data);
    public string EffectiveVoiceLabel()
    {
        return CurrentPlan.EffectiveVoiceProvider switch
        {
            VoiceProviders.PlayableBuiltIn => "Playable 内置",
            VoiceProviders.Standalone => "独立语音包",
            _ => "未启用",
        };
    }

    private static void Report(IProgress<ProgressInfo>? progress, string stage, string message, int? completed = null, int? total = null, double? fraction = null)
    {
        try { progress?.Report(new ProgressInfo { Stage = stage, Message = message, Completed = completed, Total = total, Fraction = fraction }); }
        catch { /* UI progress callbacks are advisory */ }
    }
}
