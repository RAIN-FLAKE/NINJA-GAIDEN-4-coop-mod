using System.IO.Compression;
using System.Text;
using System.Text.RegularExpressions;
using Ng4ModManager.Core.Models;
using Ng4ModManager.Core.Recipes;

namespace Ng4ModManager.Core.Services;

public sealed class PatchSlotScanResult
{
    public List<int> ExternalSlots { get; set; } = new();
    public int NextFreeSlot { get; set; }
    public List<string> Errors { get; set; } = new();
}

public static class PatchSlotScanner
{
    private static readonly Regex PatchFileRegex = new(@"^@patch_image(\d+)\.(csv|dat)$", RegexOptions.IgnoreCase | RegexOptions.Compiled);

    public static PatchSlotScanResult Scan(string gameRoot, AppliedState? applied)
    {
        var result = new PatchSlotScanResult();
        var assetsDir = Path.Combine(gameRoot, "Assets");
        if (!Directory.Exists(assetsDir)) { result.Errors.Add("没有找到 Assets 目录"); return result; }

        var managed = new HashSet<string>(
            (applied?.Files ?? new List<AppliedFile>()).Select(f => PathSafety.NormalizeForCompare(f.RelativePath)),
            StringComparer.OrdinalIgnoreCase);
        var present = new Dictionary<int, HashSet<string>>();
        foreach (var file in Directory.EnumerateFiles(assetsDir, "@patch_image*.*", SearchOption.TopDirectoryOnly))
        {
            var name = Path.GetFileName(file);
            var m = PatchFileRegex.Match(name);
            if (!m.Success) continue;
            var index = int.Parse(m.Groups[1].Value);
            var ext = m.Groups[2].Value.ToLowerInvariant();
            if (!present.TryGetValue(index, out var exts)) present[index] = exts = new HashSet<string>();
            exts.Add(ext);
            var rel = $"Assets/{name.ToLowerInvariant()}";
            if (!managed.Contains(rel) && !result.ExternalSlots.Contains(index))
            {
                // A slot is external if any of its files exists outside our ledger.
                // Full pairing is checked below after collecting both files.
            }
        }

        var external = new SortedSet<int>();
        foreach (var (index, exts) in present)
        {
            var csvRel = $"assets/@patch_image{index}.csv";
            var datRel = $"assets/@patch_image{index}.dat";
            var csvManaged = managed.Contains(csvRel);
            var datManaged = managed.Contains(datRel);
            var csvPresent = exts.Contains("csv");
            var datPresent = exts.Contains("dat");
            if (csvManaged && !csvPresent || datManaged && !datPresent)
            {
                // Drift of a manager-owned file is diagnosed by the apply preflight.
                continue;
            }
            var externallyPresent = (csvPresent && !csvManaged) || (datPresent && !datManaged);
            if (externallyPresent)
            {
                external.Add(index);
                if (csvPresent != datPresent)
                    result.Errors.Add($"已有补丁槽 {index} 不完整：@patch_image{index}.csv 与 .dat 必须成对存在");
            }
        }

        result.ExternalSlots = external.ToList();
        if (external.Count > 0)
        {
            for (var i = 0; i <= external.Max; i++)
                if (!external.Contains(i))
                {
                    result.Errors.Add($"已有补丁槽编号不连续：缺少 {i}（已存在 {string.Join(",", external)}）。游戏可能不会加载缺口之后的补丁。");
                    break;
                }
            result.NextFreeSlot = external.Max + 1;
        }
        return result;
    }
}

public static class ModPlanner
{
    private const string VoicePath = Ng4GameRules.VoiceBankRelativePath;

    public static string ResolveVoiceProvider(string choice, bool playableActive, bool voiceActive, out string note)
    {
        if (playableActive && voiceActive)
        {
            if (string.Equals(choice, VoiceChoices.PreferStandalone, StringComparison.OrdinalIgnoreCase))
            {
                note = "语音：使用独立语音包，覆盖 Playable 内置的同目标日语语音文件（推荐先在游戏内确认效果）。";
                return VoiceProviders.Standalone;
            }
            if (string.Equals(choice, VoiceChoices.PreferPlayable, StringComparison.OrdinalIgnoreCase))
            {
                note = "语音：使用 Playable 内置版本；独立语音包已勾选，但同一目标只写入 Playable 的版本。";
                return VoiceProviders.PlayableBuiltIn;
            }
            note = "语音：Playable 内置已满足八云日语语音目标；独立语音包不需要重复写入（可在右侧切换为独立语音包）。";
            return VoiceProviders.PlayableBuiltIn;
        }
        if (playableActive)
        {
            note = "语音：写入 Playable 内置的八云日语语音银行。";
            return VoiceProviders.PlayableBuiltIn;
        }
        if (voiceActive)
        {
            note = "语音：写入独立语音包（当前只有它提供八云日语语音）。";
            return VoiceProviders.Standalone;
        }
        note = "语音：未启用任何语音来源。";
        return VoiceProviders.None;
    }

    public static PlanResult Build(ManagerState state, GameInstallation game)
    {
        var plan = new PlanResult();
        var desired = state.Desired ?? new DesiredState();
        var enabledIds = desired.EnabledModIds.Distinct(StringComparer.OrdinalIgnoreCase).ToList();
        var active = new List<ModRecord>();
        foreach (var id in enabledIds)
        {
            var rec = state.Catalog.FirstOrDefault(m => string.Equals(m.Id, id, StringComparison.OrdinalIgnoreCase));
            if (rec is null) plan.AddBlocker(id, $"启用的 MOD '{id}' 不在本地目录中");
            else if (rec.Kind == ModKinds.Unsupported) { plan.AddBlocker(rec.Id, $"'{rec.Name}' 未适配，基础版不会安装它"); }
            else active.Add(rec);
        }
        active = active.OrderBy(m => m.SortOrder).ThenBy(m => m.Id).ToList();
        var activeIds = new HashSet<string>(active.Select(m => m.Id), StringComparer.OrdinalIgnoreCase);
        var playable = active.FirstOrDefault(m => m.Kind == ModKinds.PlayableOverhaul);
        var voice = active.FirstOrDefault(m => m.Kind == ModKinds.Voice);
        var replace = active.FirstOrDefault(m => m.Kind == ModKinds.ReplaceYakumo);
        var seoriCostumes = active.Where(m => m.Kind == ModKinds.SeoriCostume).ToList();
        if (seoriCostumes.Count > 1)
        {
            foreach (var duplicate in seoriCostumes)
                plan.AddBlocker(duplicate.Id, "同一时间只能启用一个 Seori 黑龙后裔服装模块");
        }
        var seoriCostume = seoriCostumes.FirstOrDefault();
        var seoriUnlockers = active.Where(m => m.Kind == ModKinds.SeoriModeUnlocker).ToList();
        if (seoriUnlockers.Count > 1)
        {
            foreach (var duplicate in seoriUnlockers)
                plan.AddBlocker(duplicate.Id, "同一时间只能启用一个 Seori 多模式解锁器");
        }
        var seoriUnlocker = seoriUnlockers.FirstOrDefault();
        var steamCoops = active.Where(m => m.Kind == ModKinds.SteamCoop).ToList();
        if (steamCoops.Count > 1)
        {
            foreach (var duplicate in steamCoops)
                plan.AddBlocker(duplicate.Id, "同一时间只能启用一个 ng4-steam-coop 入口");
        }
        var steamCoop = steamCoops.FirstOrDefault();

        var choice = desired.VoiceSourceChoice;
        if (choice is not (VoiceChoices.Auto or VoiceChoices.PreferPlayable or VoiceChoices.PreferStandalone))
        {
            choice = VoiceChoices.Auto;
            plan.Warnings.Add($"未知语音来源选项 '{desired.VoiceSourceChoice}'，已回退为自动。");
        }
        var provider = ResolveVoiceProvider(choice, playable is not null, voice is not null, out var voiceNote);
        plan.EffectiveVoiceProvider = provider;
        plan.VoiceNote = voiceNote;
        if (provider != VoiceProviders.None) plan.Notes.Add(voiceNote);

        foreach (var seoriPrerequisite in new ModRecord?[] { seoriCostume, seoriUnlocker }.OfType<ModRecord>())
        {
            var manifest = seoriPrerequisite.Manifest;
            var purpose = seoriPrerequisite.Kind == ModKinds.SeoriModeUnlocker ? "Seori 多模式解锁器" : "Seori 黑龙后裔服装原型";
            if (manifest is null)
            {
                plan.AddBlocker(seoriPrerequisite.Id, "模块缺少 mod.json 清单元数据，无法检查依赖。");
            }
            else
            {
                if (!string.Equals(game.BuildId, manifest.GameBuild ?? Ng4GameRules.SupportedBuildId, StringComparison.Ordinal))
                    plan.AddBlocker(seoriPrerequisite.Id, $"{purpose}要求 Steam 构建 {manifest.GameBuild ?? Ng4GameRules.SupportedBuildId}，当前识别为 {game.BuildId ?? "未知"}。");
                foreach (var dep in manifest.Dependencies)
                {
                    var depRec = state.Catalog.FirstOrDefault(m => m.Id.Equals(dep.ModId, StringComparison.OrdinalIgnoreCase));
                    if (depRec is null)
                    {
                        plan.AddBlocker(seoriPrerequisite.Id, $"缺少前置 MOD：{dep.ModId} v{dep.Version}");
                        continue;
                    }
                    if (!depRec.Version.Equals(dep.Version, StringComparison.OrdinalIgnoreCase))
                    {
                        plan.AddBlocker(seoriPrerequisite.Id, $"需要前置 MOD {depRec.Name} v{dep.Version}，目录中为 v{depRec.Version}（版本不匹配）。");
                        continue;
                    }
                    if (!activeIds.Contains(depRec.Id))
                        plan.AddBlocker(seoriPrerequisite.Id, $"需要先启用前置 MOD：{depRec.Name} v{depRec.Version}");
                }
                if (!manifest.Dependencies.Any(d => d.ModId.Equals("playable-ayane", StringComparison.OrdinalIgnoreCase)))
                    plan.AddBlocker(seoriPrerequisite.Id, "清单缺少必需的 Playable Ayane 2.3.2 依赖声明。");
            }
        }
        if (seoriCostume is not null && replace is not null)
            plan.Warnings.Add("原型提示：替换八云会改写 PL0000 共享动作，Seori 身体在部分动作上可能不完全匹配，需实机验证。");

        // Load central-directory listings for active archives. A missing or unreadable
        // library package is a blocking condition, never a reason to guess.
        var entries = new Dictionary<string, List<ZipEntryInfo>>(StringComparer.OrdinalIgnoreCase);
        foreach (var rec in active)
        {
            try
            {
                entries[rec.Id] = PackageInspector.ReadEntriesFromRecord(rec, game.RootPath);
            }
            catch (Exception ex)
            {
                plan.AddBlocker(rec.Id, $"读取已导入包失败：{rec.Name}：{ex.Message}");
            }
        }

        var files = new Dictionary<string, PlannedFile>(StringComparer.OrdinalIgnoreCase);
        void AddFile(PlannedFile file)
        {
            if (!PathSafety.TryNormalizeRelativeFile(file.RelativePath, out var norm, out var err))
            {
                plan.AddBlocker(file.OwnerModId, $"计划中的路径不安全 '{file.RelativePath}': {err}");
                return;
            }
            file.RelativePath = norm;
            if (files.TryGetValue(norm, out var existing))
            {
                if (existing.OwnerModId == file.OwnerModId && existing.SourceKey == file.SourceKey) return;
                plan.AddBlocker(file.OwnerModId, $"目标文件冲突：{norm} 同时由 {existing.OwnerName} 与 {file.OwnerName} 提供");
                return;
            }
            files[norm] = file;
        }

        // Patch-slot allocation is global: existing external patches must form a
        // contiguous prefix, then all generated/family patch pairs follow densely.
        var needsPatchSlots = replace is not null || seoriCostume is not null;
        PatchSlotScanResult? scanned = null;
        if (needsPatchSlots)
        {
            scanned = PatchSlotScanner.Scan(game.RootPath, state.Applied);
            foreach (var err in scanned.Errors)
            {
                if (replace is not null) plan.AddBlocker(replace.Id, err);
                if (seoriCostume is not null) plan.AddBlocker(seoriCostume.Id, err);
            }
            if (replace is not null)
            {
                if (!File.Exists(Path.Combine(game.AssetsDirectory, "@image0.csv")))
                    plan.AddBlocker(replace.Id, "缺少基础归档索引 Assets/@image0.csv，无法确认补丁覆盖目标。");
                if (!File.Exists(Path.Combine(game.AssetsDirectory, "@image0.dat")))
                    plan.AddBlocker(replace.Id, "缺少基础归档 Assets/@image0.dat。");
            }
        }
        var nextFreeSlot = scanned is null ? 0 : scanned.NextFreeSlot;
        if (replace is not null && entries.TryGetValue(replace.Id, out var replaceEntries) && scanned is not null && scanned.Errors.Count == 0)
        {
            var srcCsv = replaceEntries.FirstOrDefault(e => e.RelativePath.Equals("@patch_image2.csv", StringComparison.OrdinalIgnoreCase));
            var srcDat = replaceEntries.FirstOrDefault(e => e.RelativePath.Equals("@patch_image2.dat", StringComparison.OrdinalIgnoreCase));
            if (srcCsv is null || srcDat is null)
            {
                plan.AddBlocker(replace.Id, "替换八云的包内缺少 @patch_image2.csv 或 @patch_image2.dat");
            }
            else
            {
                var slot = nextFreeSlot;
                var collisionSlot = slot + 1;
                AddFile(new PlannedFile
                {
                    RelativePath = $"Assets/@patch_image{slot}.csv", OwnerModId = replace.Id, OwnerName = replace.Name,
                    Role = "replace-yakumo.patch-index", SourceKind = "zip", LibraryRelPath = replace.LibraryRelPath,
                    ZipEntryName = srcCsv.EntryName, Size = srcCsv.Length, Description = $"替换八云补丁索引 → 补丁槽 {slot}",
                });
                AddFile(new PlannedFile
                {
                    RelativePath = $"Assets/@patch_image{slot}.dat", OwnerModId = replace.Id, OwnerName = replace.Name,
                    Role = "replace-yakumo.patch-payload", SourceKind = "zip", LibraryRelPath = replace.LibraryRelPath,
                    ZipEntryName = srcDat.EntryName, Size = srcDat.Length, Description = $"替换八云补丁数据 → 补丁槽 {slot}",
                });
                AddFile(new PlannedFile
                {
                    RelativePath = $"Assets/@patch_image{collisionSlot}.csv", OwnerModId = replace.Id, OwnerName = replace.Name,
                    Role = "replace-yakumo.collision-index", SourceKind = "generated", GeneratedId = CollisionPatchDefinition.GeneratedCsvId,
                    Size = CollisionPatchDefinition.CsvBytes.Length, Description = $"碰撞覆盖索引 → 补丁槽 {collisionSlot}（不改写 @image0.dat）",
                });
                AddFile(new PlannedFile
                {
                    RelativePath = $"Assets/@patch_image{collisionSlot}.dat", OwnerModId = replace.Id, OwnerName = replace.Name,
                    Role = "replace-yakumo.collision-payload", SourceKind = "generated", GeneratedId = CollisionPatchDefinition.GeneratedDatId,
                    Size = CollisionPatchDefinition.Blob.Length, Description = $"碰撞覆盖数据（56 条参数，5616 字节）→ 补丁槽 {collisionSlot}",
                });
                plan.Patches.Add(new PatchAssignment { Slot = slot, ModId = replace.Id, Purpose = "replace-yakumo.patch" });
                plan.Patches.Add(new PatchAssignment { Slot = collisionSlot, ModId = replace.Id, Purpose = "replace-yakumo.collision" });
                nextFreeSlot += 2;
            }
        }

        if (seoriCostume is not null && entries.TryGetValue(seoriCostume.Id, out var seoriEntries) && scanned is not null && scanned.Errors.Count == 0)
        {
            var module = seoriCostume.Manifest?.Modules.FirstOrDefault(m => m.Type.Equals("patch-pack", StringComparison.OrdinalIgnoreCase));
            if (module is null)
            {
                plan.AddBlocker(seoriCostume.Id, "清单中没有可用的 patch-pack 模块");
            }
            else
            {
                string? pathError = null;
                var indexNorm = "";
                var dataNorm = "";
                if (!PathSafety.TryNormalizeRelativeFile(module.IndexPath, out indexNorm, out var indexErr)) pathError = indexErr;
                if (pathError is null && !PathSafety.TryNormalizeRelativeFile(module.DataPath, out dataNorm, out var dataErr)) pathError = dataErr;
                if (pathError is not null)
                {
                    plan.AddBlocker(seoriCostume.Id, "模块载荷路径不安全：" + pathError);
                }
                else
                {
                    var srcCsv = seoriEntries.FirstOrDefault(e => e.RelativePath.Equals(indexNorm, StringComparison.OrdinalIgnoreCase));
                    var srcDat = seoriEntries.FirstOrDefault(e => e.RelativePath.Equals(dataNorm, StringComparison.OrdinalIgnoreCase));
                    if (srcCsv is null || srcDat is null)
                    {
                        plan.AddBlocker(seoriCostume.Id, "清单 patch-pack 模块声明的索引或数据文件不在包内");
                    }
                    else
                    {
                        var slot = nextFreeSlot;
                        AddFile(new PlannedFile
                        {
                            RelativePath = $"Assets/@patch_image{slot}.csv", OwnerModId = seoriCostume.Id, OwnerName = seoriCostume.Name,
                            Role = $"{module.Id}.patch-index", SourceKind = "zip", LibraryRelPath = seoriCostume.LibraryRelPath,
                            ZipEntryName = srcCsv.EntryName, Size = srcCsv.Length,
                            Description = $"{seoriCostume.Name} 索引 → 补丁槽 {slot}",
                        });
                        AddFile(new PlannedFile
                        {
                            RelativePath = $"Assets/@patch_image{slot}.dat", OwnerModId = seoriCostume.Id, OwnerName = seoriCostume.Name,
                            Role = $"{module.Id}.patch-payload", SourceKind = "zip", LibraryRelPath = seoriCostume.LibraryRelPath,
                            ZipEntryName = srcDat.EntryName, Size = srcDat.Length,
                            Description = $"{seoriCostume.Name} 的 PlayerAssetTable 绑定覆盖 → 补丁槽 {slot}",
                        });
                        plan.Patches.Add(new PatchAssignment { Slot = slot, ModId = seoriCostume.Id, Purpose = $"{module.Id}.patch" });
                        nextFreeSlot += 1;
                        plan.Notes.Add($"Seori 黑龙后裔原型：用模块 {module.Id} 重定向 DDX1 的模型/面部/物理绑定 → 补丁槽 {slot}。");
                    }
                }
            }
        }

        if (voice is not null && provider == VoiceProviders.Standalone && entries.TryGetValue(voice.Id, out var voiceEntries))
        {
            var entry = voiceEntries.FirstOrDefault(e => e.RelativePath.Equals(VoicePath, StringComparison.OrdinalIgnoreCase));
            if (entry is null) plan.AddBlocker(voice.Id, $"独立语音包中缺少目标文件 {VoicePath}");
            else
            {
                AddFile(new PlannedFile
                {
                    RelativePath = VoicePath, OwnerModId = voice.Id, OwnerName = voice.Name,
                    Role = "voice.standalone", SourceKind = "zip", LibraryRelPath = voice.LibraryRelPath,
                    ZipEntryName = entry.EntryName, Size = entry.Length, Description = "独立语音包的八云日语语音银行",
                });
            }
        }

        var unlockPlannedFiles = new List<PlannedFile>();
        var supersededPaths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        if (seoriUnlocker is not null && playable is not null && seoriUnlocker.Manifest is not null &&
            entries.TryGetValue(seoriUnlocker.Id, out var unlockEntries) &&
            entries.TryGetValue(playable.Id, out var playableEntryList))
        {
            foreach (var module in seoriUnlocker.Manifest.Modules)
            {
                if (!PathSafety.TryNormalizeRelativeFile(module.TargetPath, out var targetNorm, out var targetErr))
                {
                    plan.AddBlocker(seoriUnlocker.Id, "解锁器模块目标路径无效：" + targetErr);
                    continue;
                }
                if (!PathSafety.TryNormalizeRelativeFile(module.SourcePath, out var sourceNorm, out var sourceErr))
                {
                    plan.AddBlocker(seoriUnlocker.Id, "解锁器模块来源路径无效：" + sourceErr);
                    continue;
                }
                var sourceEntry = unlockEntries.FirstOrDefault(e => e.RelativePath.Equals(sourceNorm, StringComparison.OrdinalIgnoreCase));
                var baseEntry = playableEntryList.FirstOrDefault(e => e.RelativePath.Equals(targetNorm, StringComparison.OrdinalIgnoreCase));
                if (sourceEntry is null)
                {
                    plan.AddBlocker(seoriUnlocker.Id, $"解锁器模块 {module.Id} 的载荷不在包内：{sourceNorm}");
                    continue;
                }
                if (baseEntry is null)
                {
                    plan.AddBlocker(seoriUnlocker.Id, $"前置 Playable Ayane 2.3.2 包中缺少模块 {module.Id} 的目标 {targetNorm}");
                    continue;
                }
                PlannedFile? planned;
                if (module.Type.Equals("supersede-file", StringComparison.OrdinalIgnoreCase))
                {
                    planned = new PlannedFile
                    {
                        RelativePath = targetNorm, OwnerModId = seoriUnlocker.Id, OwnerName = seoriUnlocker.Name,
                        Role = $"{module.Id}.patched-file", SourceKind = "zip", LibraryRelPath = seoriUnlocker.LibraryRelPath,
                        ZipEntryName = sourceEntry.EntryName, Size = sourceEntry.Length,
                        Description = $"{seoriUnlocker.Name} · {module.Description}",
                    };
                }
                else if (module.Type.Equals("delta-supersede-file", StringComparison.OrdinalIgnoreCase))
                {
                    if (module.ResultSize != baseEntry.Length)
                    {
                        plan.AddBlocker(seoriUnlocker.Id, $"解锁器差分模块 {module.Id} 的结果大小 {module.ResultSize} 与前置文件 {baseEntry.Length} 不一致");
                        continue;
                    }
                    planned = new PlannedFile
                    {
                        RelativePath = targetNorm, OwnerModId = seoriUnlocker.Id, OwnerName = seoriUnlocker.Name,
                        Role = $"{module.Id}.patched-file", SourceKind = "zip-patch", LibraryRelPath = seoriUnlocker.LibraryRelPath,
                        ZipEntryName = sourceEntry.EntryName, Size = module.ResultSize,
                        PatchBaseLibraryRelPath = playable.LibraryRelPath, PatchBaseZipEntryName = baseEntry.EntryName,
                        ExpectedResultSha256 = module.ResultSha256,
                        Description = $"{seoriUnlocker.Name} · {module.Description}",
                    };
                }
                else
                {
                    plan.AddBlocker(seoriUnlocker.Id, $"不支持的解锁器模块类型：{module.Type}");
                    continue;
                }
                unlockPlannedFiles.Add(planned);
                supersededPaths.Add(targetNorm);
            }
        }
        else if (seoriUnlocker is not null && seoriUnlocker.Manifest is null)
        {
            plan.AddBlocker(seoriUnlocker.Id, "解锁器清单缺少模块信息");
        }
        else if (seoriUnlocker is not null && playable is not null)
        {
            plan.AddBlocker(seoriUnlocker.Id, "无法读取解锁器或 Playable 的包条目，无法规划解锁器模块");
        }

        if (playable is not null && entries.TryGetValue(playable.Id, out var playableEntries))
        {
            foreach (var entry in playableEntries)
            {
                if (provider == VoiceProviders.Standalone && entry.RelativePath.Equals(VoicePath, StringComparison.OrdinalIgnoreCase))
                {
                    plan.Notes.Add("已跳过 Playable 自带的日语语音银行同目标条目，由独立语音包写入该路径。");
                    continue;
                }
                if (supersededPaths.Contains(entry.RelativePath))
                {
                    var moduleId = seoriUnlocker?.Manifest?.Modules.FirstOrDefault(m => string.Equals(m.TargetPath, entry.RelativePath, StringComparison.OrdinalIgnoreCase))?.Id ?? "?";
                    plan.Notes.Add($"Seori 多模式解锁器：{entry.RelativePath} 改由解锁器模块 {moduleId} 的已修补版本提供。");
                    continue;
                }
                AddFile(new PlannedFile
                {
                    RelativePath = entry.RelativePath, OwnerModId = playable.Id, OwnerName = playable.Name,
                    Role = "playable-overhaul.payload", SourceKind = "zip", LibraryRelPath = playable.LibraryRelPath,
                    ZipEntryName = entry.EntryName, Size = entry.Length, Description = "Playable Ayane 完整角色载荷",
                });
            }
        }

        foreach (var planned in unlockPlannedFiles) AddFile(planned);

        if (steamCoop is not null)
        {
            var manifest = steamCoop.Manifest;
            if (manifest is null)
            {
                plan.AddBlocker(steamCoop.Id, "联机入口缺少 mod.json 清单，无法规划受管 WINMM 模块。");
            }
            else if (!string.Equals(game.BuildId, Ng4GameRules.SupportedBuildId, StringComparison.Ordinal))
            {
                plan.AddBlocker(steamCoop.Id, $"联机入口基础验证需要 Steam 构建 {Ng4GameRules.SupportedBuildId}，当前识别为 {game.BuildId ?? "未知"}。");
            }
            else if (!string.IsNullOrEmpty(game.ExecutableSha256) &&
                     !string.Equals(game.ExecutableSha256, Ng4GameRules.SupportedExecutableSha256, StringComparison.OrdinalIgnoreCase))
            {
                plan.AddBlocker(steamCoop.Id, "游戏主程序 SHA-256 与联机入口基础验证支持的构建不一致。");
            }
            else if (!entries.TryGetValue(steamCoop.Id, out var coopEntries))
            {
                plan.AddBlocker(steamCoop.Id, "无法读取联机入口包条目，不能规划 WINMM 载荷。");
            }
            else
            {
                var module = manifest.Modules.FirstOrDefault(m => m.Type.Equals("native-proxy", StringComparison.OrdinalIgnoreCase));
                if (module is null)
                {
                    plan.AddBlocker(steamCoop.Id, "联机入口清单缺少 native-proxy 模块。");
                }
                else if (!PathSafety.TryNormalizeRelativeFile(module.TargetPath, out var targetNorm, out var targetErr) ||
                         !targetNorm.Equals("WINMM.dll", StringComparison.OrdinalIgnoreCase))
                {
                    plan.AddBlocker(steamCoop.Id, "native-proxy 模块只能占用 WINMM.dll。");
                }
                else if (!PathSafety.TryNormalizeRelativeFile(module.SourcePath, out var sourceNorm, out var sourceErr))
                {
                    plan.AddBlocker(steamCoop.Id, "联机入口载荷来源路径无效：" + sourceErr);
                }
                else
                {
                    var sourceEntry = coopEntries.FirstOrDefault(e => e.RelativePath.Equals(sourceNorm, StringComparison.OrdinalIgnoreCase));
                    if (sourceEntry is null)
                    {
                        plan.AddBlocker(steamCoop.Id, $"联机入口载荷不在包内：{sourceNorm}");
                    }
                    else
                    {
                        var targetAbs = PathSafety.ToFullPath(game.RootPath, targetNorm);
                        var previouslyManaged = state.Applied?.Files.FirstOrDefault(f =>
                            PathSafety.TryNormalizeRelativeFile(f.RelativePath, out var oldNorm, out _) &&
                            oldNorm.Equals(targetNorm, StringComparison.OrdinalIgnoreCase));
                        if (File.Exists(targetAbs) &&
                            (previouslyManaged is null || !previouslyManaged.OwnerModId.Equals(steamCoop.Id, StringComparison.OrdinalIgnoreCase)))
                        {
                            plan.AddBlocker(steamCoop.Id,
                                $"WINMM.dll 已被非本管理器账本中的文件占用，拒绝覆盖；请先处理现有 WINMM 模组（{previouslyManaged?.OwnerName ?? "外部文件"}）。");
                        }
                        AddFile(new PlannedFile
                        {
                            RelativePath = targetNorm,
                            OwnerModId = steamCoop.Id,
                            OwnerName = steamCoop.Name,
                            Role = $"{module.Id}.native-proxy",
                            SourceKind = "zip",
                            LibraryRelPath = steamCoop.LibraryRelPath,
                            ZipEntryName = sourceEntry.EntryName,
                            Size = sourceEntry.Length,
                            Description = $"{steamCoop.Name} 的受管 WINMM 代理入口（启用时独立多写入该文件；不接管 DINPUT8）",
                        });
                        plan.Notes.Add("联机入口是独立的受管 WINMM.dll 文件：不会取得 Playable Ayane 的 DINPUT8.dll 或 Seori 数据；关闭它只应移除该入口。");
                    }
                }
            }
        }

        if (playable is not null)
        {
            if (!string.Equals(game.BuildId, Ng4GameRules.SupportedBuildId, StringComparison.Ordinal))
                plan.AddBlocker(playable.Id, $"Playable Ayane v2.3.2 需要 Steam 构建 {Ng4GameRules.SupportedBuildId}，当前识别为 {game.BuildId ?? "未知"}。");
            if (!string.IsNullOrEmpty(game.ExecutableSha256) &&
                !string.Equals(game.ExecutableSha256, Ng4GameRules.SupportedExecutableSha256, StringComparison.OrdinalIgnoreCase))
                plan.AddBlocker(playable.Id, "游戏主程序 SHA-256 与 Playable Ayane v2.3.2 支持的构建不一致。");
        }

        plan.Files = files.Values.OrderBy(f => f.RelativePath, StringComparer.OrdinalIgnoreCase).ToList();

        // Compare the desired file map to the last successfully applied ledger.
        var appliedMap = new Dictionary<string, AppliedFile>(StringComparer.OrdinalIgnoreCase);
        foreach (var f in state.Applied?.Files ?? new List<AppliedFile>())
        {
            if (PathSafety.TryNormalizeRelativeFile(f.RelativePath, out var norm, out _))
                appliedMap[norm] = f;
        }
        foreach (var pf in plan.Files)
        {
            if (appliedMap.TryGetValue(pf.RelativePath, out var old) &&
                old.SourceKey == pf.SourceKey &&
                old.Size == pf.Size &&
                !string.IsNullOrEmpty(old.ContentSha256))
                continue;
            plan.PendingWrites++;
            plan.PendingWriteBytes += pf.Size;
            plan.PendingPaths.Add("+ " + pf.RelativePath);
        }
        var desiredPaths = new HashSet<string>(plan.Files.Select(f => f.RelativePath), StringComparer.OrdinalIgnoreCase);
        foreach (var old in appliedMap.Values)
        {
            if (!desiredPaths.Contains(old.RelativePath))
            {
                plan.PendingRemovals++;
                plan.PendingPaths.Add("- " + old.RelativePath);
            }
        }

        var desiredEnabledSorted = activeIds.OrderBy(x => x, StringComparer.OrdinalIgnoreCase).ToList();
        var appliedEnabledSorted = (state.Applied?.EnabledModIds ?? new List<string>()).OrderBy(x => x, StringComparer.OrdinalIgnoreCase).ToList();
        var metadataDifferent = !desiredEnabledSorted.SequenceEqual(appliedEnabledSorted, StringComparer.OrdinalIgnoreCase) ||
                                (state.Applied?.EffectiveVoiceProvider ?? VoiceProviders.None) != provider ||
                                state.Applied is null && (active.Count > 0 || (state.Applied?.Files.Count ?? 0) > 0);
        var hasFileChanges = plan.PendingWrites > 0 || plan.PendingRemovals > 0;
        plan.HasPendingChanges = hasFileChanges || metadataDifferent;
        plan.MetadataOnlyPending = !hasFileChanges && metadataDifferent;
        plan.Signature = BuildSignature(plan, desiredEnabledSorted, provider);
        return plan;
    }

    private static string BuildSignature(PlanResult plan, IEnumerable<string> enabledSorted, string provider)
    {
        var sb = new StringBuilder();
        sb.Append("enabled=").Append(string.Join(',', enabledSorted)).Append("|voice=").Append(provider).Append("|files=");
        foreach (var f in plan.Files.OrderBy(x => x.RelativePath, StringComparer.OrdinalIgnoreCase))
            sb.Append(f.RelativePath).Append(':').Append(f.OwnerModId).Append(':').Append(f.Role).Append(':').Append(f.SourceKey).Append(':').Append(f.Size).Append(';');
        return HashUtil.Sha256Bytes(Encoding.UTF8.GetBytes(sb.ToString()));
    }
}
