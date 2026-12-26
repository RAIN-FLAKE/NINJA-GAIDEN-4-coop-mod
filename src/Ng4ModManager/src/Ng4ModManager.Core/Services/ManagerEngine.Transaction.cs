using System.Buffers;
using System.Diagnostics;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text.Json;
using Ng4ModManager.Core.Models;
using Ng4ModManager.Core.Recipes;

namespace Ng4ModManager.Core.Services;

public sealed partial class ManagerEngine
{
    private readonly Dictionary<string, string> _verifiedPackageHashes = new(StringComparer.OrdinalIgnoreCase);

    private sealed class DriftInfo
    {
        public string RelativePath { get; set; } = "";
        public bool Missing { get; set; }
        public bool SizeMismatch { get; set; }
        public string ExpectedSha256 { get; set; } = "";
        public string? ActualSha256 { get; set; }
        public string Reason { get; set; } = "";
    }

    private sealed class StagedWrite
    {
        public PlannedFile Planned { get; set; } = null!;
        public string StageRel { get; set; } = "";
        public string Sha256 { get; set; } = "";
        public long Size { get; set; }
    }

    private sealed class InjectedFailureException : Exception
    {
        public InjectedFailureException(string message) : base(message) { }
    }

    private static bool IsSameFile(AppliedFile old, PlannedFile planned) =>
        old.SourceKey == planned.SourceKey &&
        old.Size == planned.Size &&
        !string.IsNullOrEmpty(old.ContentSha256);

    private async Task<List<DriftInfo>> CollectDriftAsync(bool logEveryFile, IProgress<ProgressInfo>? progress, CancellationToken ct)
    {
        var result = new List<DriftInfo>();
        var files = State.Applied?.Files ?? new List<AppliedFile>();
        long totalBytes = 0;
        for (var i = 0; i < files.Count; i++)
        {
            ct.ThrowIfCancellationRequested();
            var f = files[i];
            Report(progress, "verify", $"校验已应用文件 {i + 1}/{files.Count}：{Path.GetFileName(f.RelativePath)}", i, files.Count);
            string full;
            try { full = PathSafety.ToFullPath(Game!.RootPath, f.RelativePath); }
            catch (Exception ex)
            {
                result.Add(new DriftInfo { RelativePath = f.RelativePath, ExpectedSha256 = f.ContentSha256, Reason = "路径不安全：" + ex.Message });
                continue;
            }
            if (!File.Exists(full))
            {
                var d = new DriftInfo { RelativePath = f.RelativePath, Missing = true, ExpectedSha256 = f.ContentSha256, Reason = "文件不存在" };
                result.Add(d);
                Log.Warn("drift.file", "账本中的文件缺失", new { f.RelativePath, f.OwnerModId, expectedSha256 = f.ContentSha256 });
                continue;
            }
            var len = new FileInfo(full).Length;
            if (len != f.Size)
            {
                string? actual = null;
                if (len <= 512L * 1024 * 1024)
                {
                    try { actual = await HashUtil.Sha256FileAsync(full, ct).ConfigureAwait(false); } catch { /* diagnosed by size anyway */ }
                }
                var d = new DriftInfo
                {
                    RelativePath = f.RelativePath, SizeMismatch = true, ExpectedSha256 = f.ContentSha256, ActualSha256 = actual,
                    Reason = $"文件长度 {len} 与账本 {f.Size} 不一致",
                };
                result.Add(d);
                Log.Warn("drift.file", "文件长度与账本不一致", new { f.RelativePath, f.OwnerModId, expectedSize = f.Size, actualSize = len, expectedSha256 = f.ContentSha256, actualSha256 = actual });
                continue;
            }
            var sha = await HashUtil.Sha256FileAsync(full, ct).ConfigureAwait(false);
            totalBytes += len;
            if (!string.Equals(sha, f.ContentSha256, StringComparison.OrdinalIgnoreCase))
            {
                var d = new DriftInfo { RelativePath = f.RelativePath, ExpectedSha256 = f.ContentSha256, ActualSha256 = sha, Reason = "SHA-256 与账本不一致" };
                result.Add(d);
                Log.Warn("drift.file", "文件内容与账本不一致（可能被外部修改、游戏更新或 Steam 修复改动）", new { f.RelativePath, f.OwnerModId, expectedSha256 = f.ContentSha256, actualSha256 = sha });
            }
            else if (logEveryFile)
            {
                Log.Debug("drift.file.ok", "已应用文件校验通过", new { f.RelativePath, sha256 = sha, size = len });
            }
        }
        Log.Info("drift.check.summary", "已应用文件一致性检查完成", new
        {
            checkedFiles = files.Count, driftCount = result.Count, bytesHashed = totalBytes,
            mismatches = result.Select(d => new { d.RelativePath, d.Reason, d.Missing, d.SizeMismatch, d.ExpectedSha256, d.ActualSha256 }).ToList(),
        });
        return result;
    }

    private async Task<List<DriftInfo>> VerifyAppliedStateAsync(bool logEveryFile = false, IProgress<ProgressInfo>? progress = null, CancellationToken ct = default)
    {
        Log.Info("drift.check.begin", "开始校验管理器已应用文件", new { appliedFiles = State.Applied?.Files.Count ?? 0, logEveryFile });
        return await CollectDriftAsync(logEveryFile, progress, ct).ConfigureAwait(false);
    }

    private async Task<(bool ok, string detail, long image0Length, DateTime image0LastWrite)> ValidateCollisionBaseAsync(CancellationToken ct)
    {
        var csv = Path.Combine(Game!.AssetsDirectory, "@image0.csv");
        var dat = Path.Combine(Game.AssetsDirectory, "@image0.dat");
        if (!File.Exists(csv)) return (false, "缺少 Assets/@image0.csv", 0, default);
        if (!File.Exists(dat)) return (false, "缺少 Assets/@image0.dat", 0, default);
        var di = new FileInfo(dat);
        string? foundRow = null;
        var lineNo = 0;
        await using (var fs = new FileStream(csv, FileMode.Open, FileAccess.Read, FileShare.ReadWrite, 1 << 20, FileOptions.Asynchronous | FileOptions.SequentialScan))
        using (var reader = new StreamReader(fs, System.Text.Encoding.UTF8, true))
        {
            while (await reader.ReadLineAsync(ct).ConfigureAwait(false) is { } line)
            {
                lineNo++;
                if (line.StartsWith(CollisionPatchDefinition.TargetStoragePath + ",", StringComparison.OrdinalIgnoreCase))
                {
                    foundRow = line;
                    break;
                }
            }
        }
        if (foundRow is null) return (false, "在 @image0.csv 中未找到 PL0000 碰撞资产行（b96c4db7…）", di.Length, di.LastWriteTimeUtc);
        var f = foundRow.Split(',');
        var tokenOk = f.Length >= 8 && f[7].StartsWith("dynajoint.bin/", StringComparison.OrdinalIgnoreCase);
        var ok = tokenOk;
        var detail = $"line={lineNo}; fields={f.Length}; offset={(f.Length > 1 ? f[1] : "?")}; f2={(f.Length > 2 ? f[2] : "?")}; f3={(f.Length > 3 ? f[3] : "?")}; f4={(f.Length > 4 ? f[4] : "?")}; token={(f.Length > 7 ? f[7] : "?")}";
        return (ok, detail, di.Length, di.LastWriteTimeUtc);
    }

    private async Task<bool> VerifyPackageAsync(ModRecord rec, CancellationToken ct)
    {
        var full = PathSafety.ToFullPath(Game!.RootPath, rec.LibraryRelPath);
        if (!File.Exists(full))
        {
            Log.Error("apply.preflight.package", "已导入包的库副本不存在", null, new { rec.Id, full });
            return false;
        }
        var len = new FileInfo(full).Length;
        if (len != rec.ArchiveSizeBytes || _verifiedPackageHashes.TryGetValue(full, out var cached) && cached == rec.Sha256) return true;
        var sw = Stopwatch.StartNew();
        var sha = await HashUtil.Sha256FileAsync(full, ct).ConfigureAwait(false);
        var ok = string.Equals(sha, rec.Sha256, StringComparison.OrdinalIgnoreCase);
        Log.Info("package.integrity", "核验已导入包 SHA-256", new { rec.Id, sha256 = sha, expected = rec.Sha256, ok, ms = sw.ElapsedMilliseconds });
        if (ok) _verifiedPackageHashes[full] = sha;
        return ok;
    }

    private async Task<SnapshotRecord> EnsureSnapshotAsync(string sourceFullPath, CancellationToken ct)
    {
        var sha = await HashUtil.Sha256FileAsync(sourceFullPath, ct).ConfigureAwait(false);
        var length = new FileInfo(sourceFullPath).Length;
        var rel = $".ng4mm/snapshots/{sha}.bin";
        var dest = PathSafety.ToFullPath(Game!.RootPath, rel);
        Directory.CreateDirectory(Path.GetDirectoryName(dest)!);
        var method = "reuse";
        if (!File.Exists(dest))
        {
            if (NativeFile.TryCreateHardLink(sourceFullPath, dest, out var linkErr))
            {
                method = "hardlink";
            }
            else
            {
                method = "copy-fallback";
                await using var src = new FileStream(sourceFullPath, FileMode.Open, FileAccess.Read, FileShare.Read, 1 << 20, FileOptions.Asynchronous | FileOptions.SequentialScan);
                await using var dst = new FileStream(dest, FileMode.CreateNew, FileAccess.Write, FileShare.None, 1 << 20, FileOptions.Asynchronous | FileOptions.WriteThrough);
                await src.CopyToAsync(dst, 1 << 20, ct).ConfigureAwait(false);
                Log.Warn("snapshot.hardlink.failed", "同卷硬链接失败，已改为复制备份（更慢、占更多空间）", new { sourceFullPath, dest, win32Error = linkErr });
            }
            Log.Info("snapshot.created", "原始文件快照已创建", new { method, sourceFullPath, dest = rel, sha256 = sha, size = length });
        }
        else
        {
            if (new FileInfo(dest).Length != length) throw new InvalidDataException("已有快照长度与源文件不一致");
            Log.Info("snapshot.reused", "复用已有原始文件快照", new { dest = rel, sha256 = sha, size = length });
        }

        var rec = State.Snapshots.FirstOrDefault(s => s.Sha256.Equals(sha, StringComparison.OrdinalIgnoreCase));
        if (rec is null)
        {
            rec = new SnapshotRecord { Sha256 = sha, Size = length, RelativePath = rel, CreatedUtc = DateTimeOffset.UtcNow };
            State.Snapshots.Add(rec);
        }
        return rec;
    }

    private static async Task<(string sha256, long size)> CopyStreamWithHashAsync(Stream input, string destFile, CancellationToken ct)
    {
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        var buffer = ArrayPool<byte>.Shared.Rent(1 << 20);
        long total = 0;
        await using var output = new FileStream(destFile, FileMode.CreateNew, FileAccess.Write, FileShare.None, 1 << 20, FileOptions.Asynchronous | FileOptions.WriteThrough);
        try
        {
            int read;
            while ((read = await input.ReadAsync(buffer.AsMemory(0, buffer.Length), ct).ConfigureAwait(false)) > 0)
            {
                hash.AppendData(buffer, 0, read);
                await output.WriteAsync(buffer.AsMemory(0, read), ct).ConfigureAwait(false);
                total += read;
            }
            await output.FlushAsync(ct).ConfigureAwait(false);
            output.Flush(flushToDisk: true);
        }
        finally { ArrayPool<byte>.Shared.Return(buffer); }
        return (Convert.ToHexString(hash.GetHashAndReset()).ToLowerInvariant(), total);
    }

    private async Task<(string sha256, long size)> StagePlannedFileAsync(PlannedFile pf, string destAbs, CancellationToken ct)
    {
        if (pf.SourceKind == "zip")
        {
            if (string.IsNullOrEmpty(pf.LibraryRelPath) || string.IsNullOrEmpty(pf.ZipEntryName))
                throw new InvalidDataException("ZIP 计划项缺少库路径或条目名");
            var zipPath = PathSafety.ToFullPath(Game!.RootPath, pf.LibraryRelPath);
            using var archive = ZipFile.OpenRead(zipPath);
            var entry = archive.GetEntry(pf.ZipEntryName)
                        ?? throw new InvalidDataException("库压缩包中找不到条目：" + pf.ZipEntryName);
            await using var stream = entry.Open();
            return await CopyStreamWithHashAsync(stream, destAbs, ct).ConfigureAwait(false);
        }

        if (pf.SourceKind == "zip-patch")
        {
            if (string.IsNullOrEmpty(pf.LibraryRelPath) || string.IsNullOrEmpty(pf.ZipEntryName) ||
                string.IsNullOrEmpty(pf.PatchBaseLibraryRelPath) || string.IsNullOrEmpty(pf.PatchBaseZipEntryName) ||
                string.IsNullOrEmpty(pf.ExpectedResultSha256))
                throw new InvalidDataException("zip-patch 计划项缺少补丁规格或基线信息");

            byte[] specBytes;
            var specZipPath = PathSafety.ToFullPath(Game!.RootPath, pf.LibraryRelPath);
            using (var specArchive = ZipFile.OpenRead(specZipPath))
            {
                var specEntry = specArchive.GetEntry(pf.ZipEntryName)
                    ?? throw new InvalidDataException("库压缩包中找不到差分规格：" + pf.ZipEntryName);
                using var specStream = specEntry.Open();
                using var ms = new MemoryStream();
                await specStream.CopyToAsync(ms, ct).ConfigureAwait(false);
                specBytes = ms.ToArray();
            }

            using var specDoc = JsonDocument.Parse(specBytes);
            var root = specDoc.RootElement;
            if (root.GetProperty("schema").GetString() != "ng4mm.binary-patches/1")
                throw new InvalidDataException("不支持的差分补丁规格");
            var baseSha = root.GetProperty("baseSha256").GetString() ?? "";
            var resultSha = root.GetProperty("resultSha256").GetString() ?? "";
            var fileSize = root.GetProperty("fileSize").GetInt64();
            if (!string.Equals(root.GetProperty("basePath").GetString(), pf.RelativePath, StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("差分规格的基线路径与计划目标不一致");
            if (!resultSha.Equals(pf.ExpectedResultSha256, StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("差分规格结果 SHA 与计划不一致");
            if (fileSize != pf.Size)
                throw new InvalidDataException("差分规格文件大小与计划不一致");

            var baseZipPath = PathSafety.ToFullPath(Game.RootPath, pf.PatchBaseLibraryRelPath);
            using (var baseArchive = ZipFile.OpenRead(baseZipPath))
            {
                var baseEntry = baseArchive.GetEntry(pf.PatchBaseZipEntryName)
                    ?? throw new InvalidDataException("基线库压缩包中找不到：" + pf.PatchBaseZipEntryName);
                if (baseEntry.Length != fileSize)
                    throw new InvalidDataException($"差分的基线文件大小不匹配：期望 {fileSize}，实际 {baseEntry.Length}");
                await using var baseStream = baseEntry.Open();
                var (actualBaseSha, actualSize) = await CopyStreamWithHashAsync(baseStream, destAbs, ct).ConfigureAwait(false);
                if (actualSize != fileSize || !actualBaseSha.Equals(baseSha, StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException("差分的基线文件 SHA-256 不匹配，拒绝应用");
            }

            using (var fs = new FileStream(destAbs, FileMode.Open, FileAccess.ReadWrite, FileShare.None))
            {
                foreach (var patch in root.GetProperty("patches").EnumerateArray())
                {
                    var offset = patch.GetProperty("fileOffset").GetInt64();
                    var original = Convert.FromHexString(patch.GetProperty("originalHex").GetString() ?? "");
                    var patched = Convert.FromHexString(patch.GetProperty("patchedHex").GetString() ?? "");
                    if (original.Length == 0 || original.Length != patched.Length || offset < 0 || offset + original.Length > fs.Length)
                        throw new InvalidDataException("差分补丁条目长度或偏移非法");
                    var existing = new byte[original.Length];
                    fs.Position = offset;
                    fs.ReadExactly(existing);
                    if (!existing.AsSpan().SequenceEqual(original))
                        throw new InvalidDataException($"差分基线字节不匹配 @ {offset}");
                    fs.Position = offset;
                    fs.Write(patched);
                }
                fs.Flush(flushToDisk: true);
            }

            var finalSha = await HashUtil.Sha256FileAsync(destAbs, ct).ConfigureAwait(false);
            if (!finalSha.Equals(resultSha, StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("差分补丁应用后的 SHA-256 与规格不一致");
            return (finalSha, fileSize);
        }

        byte[] bytes;
        if (pf.GeneratedId == CollisionPatchDefinition.GeneratedDatId) bytes = CollisionPatchDefinition.Blob;
        else if (pf.GeneratedId == CollisionPatchDefinition.GeneratedCsvId) bytes = CollisionPatchDefinition.CsvBytes;
        else throw new InvalidDataException("未知的生成源：" + pf.GeneratedId);
        await File.WriteAllBytesAsync(destAbs, bytes, ct).ConfigureAwait(false);
        return (HashUtil.Sha256Bytes(bytes), bytes.Length);
    }

    private async Task<bool> EnsureRecoveryBackupAsync(string sourceAbs, string backupAbs, string eventName)
    {
        if (!File.Exists(sourceAbs)) return false;
        if (NativeFile.TryCreateHardLink(sourceAbs, backupAbs, out var linkErr))
        {
            Log.Info(eventName, "修改前恢复副本已创建（硬链接）", new { source = sourceAbs, backup = backupAbs, method = "hardlink" });
            return true;
        }
        await using (var src = new FileStream(sourceAbs, FileMode.Open, FileAccess.Read, FileShare.Read, 1 << 20, FileOptions.Asynchronous | FileOptions.SequentialScan))
        await using (var dst = new FileStream(backupAbs, FileMode.CreateNew, FileAccess.Write, FileShare.None, 1 << 20, FileOptions.Asynchronous | FileOptions.WriteThrough))
            await src.CopyToAsync(dst, 1 << 20).ConfigureAwait(false);
        Log.Warn(eventName, "硬链接失败，恢复副本改为复制", new { source = sourceAbs, backup = backupAbs, win32Error = linkErr });
        return true;
    }

    private static async Task CopyAndVerifyAsync(string sourceAbs, string targetAbs, string? expectedSha256, CancellationToken ct)
    {
        var dir = Path.GetDirectoryName(targetAbs)!;
        Directory.CreateDirectory(dir);
        var temp = Path.Combine(dir, "." + Path.GetFileName(targetAbs) + ".ng4mm-" + Guid.NewGuid().ToString("N")[..8] + ".tmp");
        try
        {
            await using (var src = new FileStream(sourceAbs, FileMode.Open, FileAccess.Read, FileShare.Read, 1 << 20, FileOptions.Asynchronous | FileOptions.SequentialScan))
            await using (var dst = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None, 1 << 20, FileOptions.Asynchronous | FileOptions.WriteThrough))
                await src.CopyToAsync(dst, 1 << 20, ct).ConfigureAwait(false);
            if (!string.IsNullOrEmpty(expectedSha256))
            {
                var sha = await HashUtil.Sha256FileAsync(temp, ct).ConfigureAwait(false);
                if (!sha.Equals(expectedSha256, StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException($"恢复副本 SHA-256 不匹配：{sourceAbs} expected={expectedSha256} actual={sha}");
            }
            File.Move(temp, targetAbs, overwrite: true);
        }
        finally
        {
            try { if (File.Exists(temp)) File.Delete(temp); } catch { /* best effort */ }
        }
    }

    private async Task RollbackJournalChangesAsync(PendingJournal journal, CancellationToken ct)
    {
        Log.Info("rollback.begin", "开始按事务日志回滚", new { journal.TransactionId, journal.Reason, changeCount = journal.Changes.Count });
        for (var i = journal.Changes.Count - 1; i >= 0; i--)
        {
            ct.ThrowIfCancellationRequested();
            var ch = journal.Changes[i];
            var target = PathSafety.ToFullPath(Game!.RootPath, ch.RelativePath);
            switch (ch.BeforeKind)
            {
                case "managed":
                    if (string.IsNullOrEmpty(ch.BeforeBackupRel)) throw new InvalidDataException("事务日志缺少 managed 恢复副本：" + ch.RelativePath);
                    var backupAbs = PathSafety.ToFullPath(Game.RootPath, ch.BeforeBackupRel);
                    if (!File.Exists(backupAbs)) throw new FileNotFoundException("事务恢复副本不存在", backupAbs);
                    await CopyAndVerifyAsync(backupAbs, target, ch.BeforeSha256, ct).ConfigureAwait(false);
                    Log.Info("rollback.file", "已恢复为修改前的管理器文件", new { ch.RelativePath, sha256 = ch.BeforeSha256, kind = "managed" });
                    break;
                case "original":
                    if (string.IsNullOrEmpty(ch.BeforeSnapshotRel)) throw new InvalidDataException("事务日志缺少原始快照：" + ch.RelativePath);
                    var snapAbs = PathSafety.ToFullPath(Game.RootPath, ch.BeforeSnapshotRel);
                    if (!File.Exists(snapAbs)) throw new FileNotFoundException("原始文件快照不存在", snapAbs);
                    await CopyAndVerifyAsync(snapAbs, target, ch.BeforeSha256, ct).ConfigureAwait(false);
                    Log.Info("rollback.file", "已恢复为游戏原始文件", new { ch.RelativePath, sha256 = ch.BeforeSha256, kind = "original" });
                    break;
                default:
                    if (File.Exists(target)) File.Delete(target);
                    Log.Info("rollback.file", "已移除修改前不存在的文件", new { ch.RelativePath, kind = "absent" });
                    break;
            }
        }
        CleanupCreatedDirectories(journal);
        Log.Info("rollback.done", "事务回滚完成", new { journal.TransactionId });
        await Task.CompletedTask;
    }

    private void CleanupCreatedDirectories(PendingJournal journal)
    {
        foreach (var dirRel in journal.CreatedDirectories.OrderByDescending(x => x.Length))
        {
            try
            {
                var dir = PathSafety.ToFullPath(Game!.RootPath, dirRel);
                if (Directory.Exists(dir) && !Directory.EnumerateFileSystemEntries(dir).Any())
                {
                    Directory.Delete(dir, false);
                    Log.Info("rollback.directory.removed", "已删除事务创建的空目录", new { dirRel });
                }
            }
            catch (Exception ex) { Log.Debug("rollback.directory.skip", "空目录清理跳过", new { dirRel, error = ex.Message }); }
        }
    }

    private void CleanupJournalFiles(PendingJournal journal)
    {
        try { if (File.Exists(PendingJournalPath)) File.Delete(PendingJournalPath); } catch (Exception ex) { Log.Warn("journal.cleanup", "删除 pending.json 失败", new { error = ex.Message }); }
        try
        {
            var dir = PathSafety.ToFullPath(Game!.RootPath, journal.TransactionDirRel);
            if (Directory.Exists(dir)) Directory.Delete(dir, true);
        }
        catch (Exception ex) { Log.Warn("journal.cleanup", "删除事务目录失败", new { error = ex.Message, journal.TransactionDirRel }); }
    }

    public async Task RecoverPendingJournalAsync(IProgress<ProgressInfo>? progress = null, CancellationToken ct = default)
    {
        if (!File.Exists(PendingJournalPath)) return;
        Log.Warn("recovery.begin", "发现未完成事务日志，开始恢复", new { PendingJournalPath });
        PendingJournal journal;
        try { journal = JsonDefaults.Read<PendingJournal>(PendingJournalPath) ?? throw new InvalidDataException("pending.json 为空"); }
        catch (Exception ex)
        {
            Log.Error("recovery.read.failed", "事务日志无法读取；不会继续写入", ex, new { PendingJournalPath });
            throw;
        }
        Log.Info("recovery.journal", "读取到未完成事务", new { journal.TransactionId, journal.Phase, journal.Reason, changes = journal.Changes.Count, newAppliedFiles = journal.NewApplied?.Files.Count ?? 0 });
        Report(progress, "recover", "正在恢复上次中断的事务…");
        if (journal.Phase == "committed")
        {
            if (journal.NewApplied is null) throw new InvalidDataException("committed 日志缺少 NewApplied");
            State.Applied = journal.NewApplied;
            State.Desired = new DesiredState
            {
                EnabledModIds = journal.NewApplied.EnabledModIds.ToList(),
                VoiceSourceChoice = journal.NewApplied.VoiceSourceChoice,
            };
            SaveState();
            Log.Info("recovery.commit.rollforward", "上次事务已标记提交，已补写最终状态", DescribeApplied());
        }
        else
        {
            await RollbackJournalChangesAsync(journal, CancellationToken.None).ConfigureAwait(false);
            Log.Info("recovery.rollback.done", "上次未完成事务已回滚到修改前状态", new { journal.TransactionId });
        }
        CleanupJournalFiles(journal);
        Log.Info("recovery.complete", "未完成事务恢复结束", new { journal.TransactionId, journal.Phase });
    }

    private async Task<ApplyOutcome> ApplyPlanInternalAsync(PlanResult plan, IProgress<ProgressInfo>? progress, bool forceDrift, string reason, int? debugFailAfterFiles, CancellationToken ct)
    {
        var game = Game!;
        var sw = Stopwatch.StartNew();
        var txId = $"tx-{DateTime.Now:yyyyMMdd-HHmmss}-{Guid.NewGuid().ToString("N")[..6]}";
        var txDirRel = $".ng4mm/journal/{txId}";
        var txDirAbs = Path.Combine(Paths.GameJournalDirectory(game.RootPath), txId);
        var outcome = new ApplyOutcome { TransactionId = txId };
        var journalPrepared = false;
        PendingJournal? journal = null;
        var image0BeforeLength = 0L;
        var image0BeforeWrite = DateTime.MinValue;
        try
        {
            Log.Info("apply.begin", "开始应用计划", new
            {
                txId, reason, forceDrift, debugFailAfterFiles, game = game.RootPath,
                desiredEnabled = State.Desired.EnabledModIds, voiceChoice = State.Desired.VoiceSourceChoice,
                plan = DescribePlan(plan), previousApplied = DescribeApplied(),
            });
            Report(progress, "preflight", "预检：检查游戏进程与版本…");

            var preflight = new List<string>();
            var running = GameLocator.GetRunningGames();
            Log.Info("apply.preflight.game-process", "检查游戏是否正在运行", new { running });
            if (running.Count > 0)
                preflight.Add("游戏正在运行，请先保存并退出游戏，再点击“应用更改”。");

            Report(progress, "preflight", "预检：核验已导入包完整性…");
            foreach (var rec in State.Catalog.Where(m => plan.Files.Any(f => f.OwnerModId.Equals(m.Id, StringComparison.OrdinalIgnoreCase))).ToList())
            {
                try
                {
                    if (!await VerifyPackageAsync(rec, ct).ConfigureAwait(false))
                        preflight.Add($"已导入包完整性校验失败：{rec.Name}");
                }
                catch (Exception ex) { preflight.Add($"校验已导入包失败：{rec.Name}：{ex.Message}"); }
            }

            var drift = new List<DriftInfo>();
            if (State.Applied is not null)
            {
                Report(progress, "verify", "预检：校验管理器已写入的文件…");
                drift = await CollectDriftAsync(false, progress, ct).ConfigureAwait(false);
                Log.Info("apply.preflight.drift", "应用前已应用文件一致性检查", new
                {
                    count = drift.Count, forceDrift,
                    items = drift.Select(d => new { d.RelativePath, d.Reason, d.Missing, d.SizeMismatch, d.ExpectedSha256, d.ActualSha256 }).ToList(),
                });
                if (drift.Count > 0 && !forceDrift)
                    preflight.Add($"检测到 {drift.Count} 个已被外部改动或缺失的管理器文件。为避免覆盖外部改动，本次写入已阻止；可先点击“恢复原始文件”并确认强制恢复。");
            }

            // A new managed native entry (currently only WINMM.dll) must not
            // overwrite a file that the ledger does not own. Re-check at apply
            // time so a file created after planning still blocks the write.
            foreach (var pf in plan.Files.Where(f => f.Role.EndsWith(".native-proxy", StringComparison.OrdinalIgnoreCase)))
            {
                var targetAbs = PathSafety.ToFullPath(game.RootPath, pf.RelativePath);
                if (!File.Exists(targetAbs)) continue;
                var owned = State.Applied?.Files.Any(f =>
                    PathSafety.TryNormalizeRelativeFile(f.RelativePath, out var oldNorm, out _) &&
                    oldNorm.Equals(pf.RelativePath, StringComparison.OrdinalIgnoreCase) &&
                    f.OwnerModId.Equals(pf.OwnerModId, StringComparison.OrdinalIgnoreCase)) == true;
                if (!owned)
                    preflight.Add($"受管入口 {pf.RelativePath} 已被非本管理器账本中的文件占用，本次写入已阻止，不会覆盖它。");
            }

            if (plan.Patches.Count > 0)
            {
                Report(progress, "preflight", "预检：核对 @image0 碰撞目标…");
                var cbase = await ValidateCollisionBaseAsync(ct).ConfigureAwait(false);
                image0BeforeLength = cbase.image0Length;
                image0BeforeWrite = cbase.image0LastWrite;
                Log.Info("apply.preflight.collision-base", "核对 @image0 碰撞目标行（只读，不修改基础归档）", new { ok = cbase.ok, cbase.detail, image0Length = cbase.image0Length, image0LastWriteUtc = cbase.image0LastWrite });
                if (!cbase.ok) preflight.Add("碰撞覆盖的目标校验失败：" + cbase.detail);
            }

            var plannedBytes = plan.Files.Sum(f => f.Size);
            long available = -1;
            try { available = new DriveInfo(Path.GetPathRoot(game.RootPath)!).AvailableFreeSpace; } catch { /* unknown */ }
            var required = plannedBytes + 16L * 1024 * 1024;
            Log.Info("apply.preflight.disk", "检查磁盘空间", new { plannedBytes, required, available, ok = available < 0 || available >= required });
            if (available >= 0 && available < required) preflight.Add($"磁盘可用空间不足：至少需要 {PlanResult.FormatBytes(required)}，当前可用 {PlanResult.FormatBytes(available)}。");

            if (preflight.Count > 0)
            {
                Log.Warn("apply.preflight.failed", "预检未通过，未写入任何游戏文件", new { txId, preflight });
                outcome.Message = string.Join("\n", preflight);
                outcome.Errors = preflight;
                outcome.Elapsed = sw.Elapsed;
                TryDeleteDirectory(txDirAbs);
                return outcome;
            }

            if (!plan.HasPendingChanges)
            {
                Log.Info("apply.noop", "没有待应用的更改，跳过写入", new { txId });
                outcome.Success = true; outcome.WasNoOp = true; outcome.Message = "没有待应用的更改。"; outcome.Elapsed = sw.Elapsed;
                return outcome;
            }

            Directory.CreateDirectory(txDirAbs);
            var oldFiles = new Dictionary<string, AppliedFile>(StringComparer.OrdinalIgnoreCase);
            foreach (var f in State.Applied?.Files ?? new List<AppliedFile>())
                if (PathSafety.TryNormalizeRelativeFile(f.RelativePath, out var norm, out _)) oldFiles[norm] = f;

            // Phase 1: stage every changed source into the transaction directory.
            // Unchanged content is skipped before decompression, so changing only
            // the voice source or one mod does not re-extract the 2.65 GiB payload.
            var staged = new Dictionary<string, StagedWrite>(StringComparer.OrdinalIgnoreCase);
            var stageCounter = 0;
            for (var i = 0; i < plan.Files.Count; i++)
            {
                ct.ThrowIfCancellationRequested();
                var pf = plan.Files[i];
                if (oldFiles.TryGetValue(pf.RelativePath, out var oldSame) && IsSameFile(oldSame, pf))
                {
                    Log.Debug("apply.file.unchanged", "计划文件内容/来源未变，跳过重复写入", new { pf.RelativePath, oldSame.ContentSha256 });
                    continue;
                }
                stageCounter++;
                Report(progress, "stage", $"准备写入 {i + 1}/{plan.Files.Count}：{Path.GetFileName(pf.RelativePath)}", i, plan.Files.Count);
                var stageRel = $"{txDirRel}/stage-{stageCounter:D4}.bin";
                var stageAbs = PathSafety.ToFullPath(game.RootPath, stageRel);
                var stageSw = Stopwatch.StartNew();
                var (sha, size) = await StagePlannedFileAsync(pf, stageAbs, ct).ConfigureAwait(false);
                if (size != pf.Size)
                    throw new InvalidDataException($"源文件大小与计划不符：{pf.RelativePath} planned={pf.Size} actual={size}");
                staged[pf.RelativePath] = new StagedWrite { Planned = pf, StageRel = stageRel, Sha256 = sha, Size = size };
                Log.Info("apply.file.staged", "文件已暂存到事务目录", new
                {
                    txId, pf.RelativePath, pf.OwnerModId, pf.Role, pf.SourceKind, pf.ZipEntryName, pf.GeneratedId,
                    size, sha256 = sha, ms = stageSw.ElapsedMilliseconds,
                });
            }

            // Phase 2: build the journal changes, snapshots and restore copies.
            var changes = new List<JournalChange>();
            var stagedIndex = 0;
            foreach (var st in staged.Values.OrderBy(x => x.Planned.RelativePath, StringComparer.OrdinalIgnoreCase))
            {
                var pf = st.Planned;
                var targetAbs = PathSafety.ToFullPath(game.RootPath, pf.RelativePath);
                var ch = new JournalChange
                {
                    RelativePath = pf.RelativePath, Action = "write", BeforeKind = "absent",
                    NewSha256 = st.Sha256, NewSize = st.Size, StagedRel = st.StageRel,
                    OwnerModId = pf.OwnerModId, OwnerName = pf.OwnerName, Role = pf.Role, SourceKey = pf.SourceKey,
                };
                if (oldFiles.TryGetValue(pf.RelativePath, out var old))
                {
                    ch.BeforeKind = "managed";
                    ch.BeforeSha256 = old.ContentSha256;
                    ch.BeforeOriginalExisted = old.OriginalExisted;
                    ch.BeforeOriginalSha256 = old.OriginalSha256;
                    ch.BeforeSnapshotRel = old.SnapshotRel;
                }
                else if (File.Exists(targetAbs))
                {
                    var snap = await EnsureSnapshotAsync(targetAbs, ct).ConfigureAwait(false);
                    ch.BeforeKind = "original";
                    ch.BeforeSha256 = snap.Sha256;
                    ch.BeforeSnapshotRel = snap.RelativePath;
                    ch.BeforeOriginalExisted = true;
                    ch.BeforeOriginalSha256 = snap.Sha256;
                }
                changes.Add(ch);
            }
            stagedIndex = 0;
            foreach (var old in oldFiles.Values.Where(f => !plan.Files.Any(p => p.RelativePath.Equals(f.RelativePath, StringComparison.OrdinalIgnoreCase)))
                         .OrderBy(f => f.RelativePath, StringComparer.OrdinalIgnoreCase))
            {
                var ch = new JournalChange
                {
                    RelativePath = old.RelativePath,
                    Action = old.OriginalExisted ? "restore" : "delete",
                    BeforeKind = "managed",
                    BeforeSha256 = old.ContentSha256,
                    BeforeOriginalExisted = old.OriginalExisted,
                    BeforeOriginalSha256 = old.OriginalSha256,
                    BeforeSnapshotRel = old.SnapshotRel,
                    NewSha256 = old.OriginalSha256,
                };
                if (old.OriginalExisted)
                {
                    if (string.IsNullOrEmpty(old.SnapshotRel)) throw new InvalidDataException("旧账本缺少原始快照引用：" + old.RelativePath);
                    var snapAbs = PathSafety.ToFullPath(game.RootPath, old.SnapshotRel);
                    if (!File.Exists(snapAbs)) throw new FileNotFoundException("恢复原始文件时缺少快照", snapAbs);
                    stagedIndex++;
                    var restoreRel = $"{txDirRel}/restore-{stagedIndex:D4}.bin";
                    await CopyAndVerifyAsync(snapAbs, PathSafety.ToFullPath(game.RootPath, restoreRel), old.OriginalSha256, ct).ConfigureAwait(false);
                    ch.SnapshotRestoreRel = restoreRel;
                    ch.NewSize = new FileInfo(snapAbs).Length;
                    Log.Info("apply.restore.staged", "原始文件恢复副本已暂存", new { old.RelativePath, snapshot = old.SnapshotRel, sha256 = old.OriginalSha256, size = ch.NewSize });
                }
                changes.Add(ch);
            }

            // Phase 3: pre-create before-images for every managed file that will be touched.
            var changesByPath = changes.ToDictionary(c => c.RelativePath, StringComparer.OrdinalIgnoreCase);
            for (var i = 0; i < changes.Count; i++)
            {
                var ch = changes[i];
                if (ch.BeforeKind != "managed") continue;
                var targetAbs = PathSafety.ToFullPath(game.RootPath, ch.RelativePath);
                if (!File.Exists(targetAbs))
                {
                    if (forceDrift)
                    {
                        Log.Warn("apply.backup.missing-managed", "强制模式下旧的已管理文件缺失，将按修改前不存在处理", new { ch.RelativePath });
                        ch.BeforeKind = "absent"; ch.BeforeBackupRel = null; ch.BeforeSha256 = null;
                        if (ch.Action == "write")
                        {
                            ch.BeforeOriginalExisted = false; ch.BeforeOriginalSha256 = null; ch.BeforeSnapshotRel = null;
                        }
                        continue;
                    }
                    throw new FileNotFoundException("预检后管理器文件消失", targetAbs);
                }
                var backupRel = $"{txDirRel}/before-{i:D4}.bin";
                var backupAbs = PathSafety.ToFullPath(game.RootPath, backupRel);
                Directory.CreateDirectory(Path.GetDirectoryName(backupAbs)!);
                await EnsureRecoveryBackupAsync(targetAbs, backupAbs, "apply.backup.created").ConfigureAwait(false);
                ch.BeforeBackupRel = backupRel;
                if (forceDrift)
                {
                    var known = drift.FirstOrDefault(d => d.RelativePath.Equals(ch.RelativePath, StringComparison.OrdinalIgnoreCase));
                    if (known is not null && !string.IsNullOrEmpty(known.ActualSha256)) ch.BeforeSha256 = known.ActualSha256;
                    else if (new FileInfo(targetAbs).Length != oldFiles[ch.RelativePath].Size)
                        ch.BeforeSha256 = await HashUtil.Sha256FileAsync(targetAbs, ct).ConfigureAwait(false);
                }
                Log.Info("apply.before.ready", "修改前状态已可恢复", new { ch.RelativePath, ch.BeforeKind, ch.BeforeSha256, ch.BeforeBackupRel });
            }

            // Phase 4: ensure target directories exist and record any we create.
            var createdDirs = new List<string>();
            var ensuredDirs = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var ch in changes.Where(c => c.Action is "write" or "restore"))
            {
                var targetAbs = PathSafety.ToFullPath(game.RootPath, ch.RelativePath);
                var dir = Path.GetDirectoryName(targetAbs)!;
                if (ensuredDirs.Add(dir)) EnsureDirectoryAndTrack(game.RootPath, dir, createdDirs);
            }

            // Phase 5: calculate the ledger that will describe the final state.
            var newFiles = new List<AppliedFile>();
            foreach (var pf in plan.Files)
            {
                if (oldFiles.TryGetValue(pf.RelativePath, out var old) && IsSameFile(old, pf))
                {
                    newFiles.Add(new AppliedFile
                    {
                        RelativePath = pf.RelativePath, OwnerModId = pf.OwnerModId, OwnerName = pf.OwnerName, Role = pf.Role,
                        SourceKey = pf.SourceKey, ContentSha256 = old.ContentSha256, Size = old.Size,
                        OriginalExisted = old.OriginalExisted, OriginalSha256 = old.OriginalSha256, SnapshotRel = old.SnapshotRel,
                    });
                }
                else
                {
                    var ch = changesByPath[pf.RelativePath];
                    var origExisted = ch.BeforeKind == "original" || (ch.BeforeKind == "managed" && ch.BeforeOriginalExisted);
                    var origSha = ch.BeforeKind == "original" ? ch.BeforeSha256 : ch.BeforeKind == "managed" ? ch.BeforeOriginalSha256 : null;
                    var snapRel = ch.BeforeKind == "original" ? ch.BeforeSnapshotRel : ch.BeforeKind == "managed" ? ch.BeforeSnapshotRel : null;
                    newFiles.Add(new AppliedFile
                    {
                        RelativePath = pf.RelativePath, OwnerModId = pf.OwnerModId, OwnerName = pf.OwnerName, Role = pf.Role,
                        SourceKey = pf.SourceKey, ContentSha256 = ch.NewSha256 ?? "", Size = ch.NewSize,
                        OriginalExisted = origExisted, OriginalSha256 = origSha, SnapshotRel = snapRel,
                    });
                }
            }
            var newApplied = new AppliedState
            {
                EnabledModIds = State.Desired.EnabledModIds.Distinct(StringComparer.OrdinalIgnoreCase).ToList(),
                EffectiveVoiceProvider = plan.EffectiveVoiceProvider,
                VoiceSourceChoice = State.Desired.VoiceSourceChoice,
                Files = newFiles,
                PatchSlots = plan.Patches.ToList(),
                AppliedUtc = DateTimeOffset.UtcNow,
                TransactionId = txId,
                Signature = plan.Signature,
            };

            journal = new PendingJournal
            {
                TransactionId = txId, TransactionDirRel = txDirRel, Phase = "prepared", Reason = reason,
                StartedUtc = DateTimeOffset.UtcNow, PreviousApplied = State.Applied, NewApplied = newApplied,
                Changes = changes, CreatedDirectories = createdDirs,
            };
            Directory.CreateDirectory(Path.GetDirectoryName(PendingJournalPath)!);
            JsonDefaults.WriteAtomic(PendingJournalPath, journal);
            journalPrepared = true;
            Log.Info("apply.journal.prepared", "写前事务日志已落盘", new
            {
                txId, changes = changes.Count,
                writes = changes.Count(c => c.Action == "write"),
                restores = changes.Count(c => c.Action == "restore"),
                deletes = changes.Count(c => c.Action == "delete"),
                createdDirs = createdDirs.Count,
                beforeManaged = changes.Count(c => c.BeforeKind == "managed"),
                beforeOriginal = changes.Count(c => c.BeforeKind == "original"),
                beforeAbsent = changes.Count(c => c.BeforeKind == "absent"),
                newAppliedFiles = newApplied.Files.Count,
            });

            // Phase 6: apply each change via a same-volume atomic rename.
            var opIndex = 0;
            foreach (var ch in changes)
            {
                ct.ThrowIfCancellationRequested();
                opIndex++;
                var targetAbs = PathSafety.ToFullPath(game.RootPath, ch.RelativePath);
                var opSw = Stopwatch.StartNew();
                if (ch.Action == "delete")
                {
                    if (File.Exists(targetAbs)) File.Delete(targetAbs);
                    outcome.DeletedFiles++;
                    Log.Info("apply.file.deleted", "已删除管理器新增的文件", new { txId, ch.RelativePath, ms = opSw.ElapsedMilliseconds });
                }
                else
                {
                    var srcRel = ch.Action == "write" ? ch.StagedRel! : ch.SnapshotRestoreRel!;
                    var stageAbs = PathSafety.ToFullPath(game.RootPath, srcRel);
                    if (!File.Exists(stageAbs)) throw new FileNotFoundException("事务暂存文件不存在", stageAbs);
                    File.Move(stageAbs, targetAbs, overwrite: true);
                    var afterLen = new FileInfo(targetAbs).Length;
                    var afterSha = await HashUtil.Sha256FileAsync(targetAbs, ct).ConfigureAwait(false);
                    if (afterLen != ch.NewSize || !string.Equals(afterSha, ch.NewSha256, StringComparison.OrdinalIgnoreCase))
                        throw new InvalidDataException($"落盘后校验失败：{ch.RelativePath} expected={ch.NewSha256}/{ch.NewSize} actual={afterSha}/{afterLen}");
                    if (ch.Action == "write") { outcome.WrittenFiles++; outcome.BytesWritten += ch.NewSize; }
                    else outcome.RestoredFiles++;
                    Log.Info("apply.file.placed", ch.Action == "write" ? "文件已原子替换" : "已恢复原始文件", new
                    {
                        txId, ch.RelativePath, action = ch.Action, beforeKind = ch.BeforeKind,
                        beforeSha256 = ch.BeforeSha256, newSha256 = afterSha, size = afterLen,
                        ch.OwnerModId, ch.Role, ms = opSw.ElapsedMilliseconds,
                    });
                }
                Report(progress, "apply", $"应用更改 {opIndex}/{changes.Count}：{ch.RelativePath}", opIndex, changes.Count);
                if (debugFailAfterFiles.HasValue && opIndex >= debugFailAfterFiles.Value)
                    throw new InjectedFailureException($"自测故障注入：已执行 {opIndex} 个文件操作后抛出");
            }

            // Phase 7: mark committed in the journal, then persist state.
            journal.Phase = "committed";
            JsonDefaults.WriteAtomic(PendingJournalPath, journal);
            Log.Info("apply.journal.committed", "所有文件操作成功，事务标记为 committed", new { txId });
            State.Applied = newApplied;
            SaveState();
            Log.Info("apply.state.saved", "应用状态账本已保存", new { txId, applied = DescribeApplied() });
            CleanupJournalFiles(journal);
            Log.Info("apply.journal.cleaned", "事务日志与暂存目录已清理", new { txId });

            outcome.Success = true;
            outcome.Message = $"已应用：写入 {outcome.WrittenFiles} 个，恢复 {outcome.RestoredFiles} 个，删除 {outcome.DeletedFiles} 个文件。";
            outcome.Elapsed = sw.Elapsed;
            Log.Info("apply.commit", "应用更改成功", new
            {
                txId, outcome.WrittenFiles, outcome.RestoredFiles, outcome.DeletedFiles, outcome.BytesWritten,
                elapsedMs = sw.ElapsedMilliseconds, voice = plan.EffectiveVoiceProvider,
                patches = plan.Patches.Select(p => p.Slot).ToList(), appliedFiles = newApplied.Files.Count,
            });
            if (image0BeforeLength > 0)
            {
                var di = new FileInfo(Path.Combine(game.AssetsDirectory, "@image0.dat"));
                Log.Info("apply.image0.verification", "@image0.dat 在应用前后未被管理器改写（只读目标）", new { beforeLength = image0BeforeLength, afterLength = di.Length, beforeWriteUtc = image0BeforeWrite, afterWriteUtc = di.LastWriteTimeUtc, lengthUnchanged = image0BeforeLength == di.Length, writeTimeUnchanged = image0BeforeWrite == di.LastWriteTimeUtc });
            }
            RecomputePlan("apply-committed");
            return outcome;
        }
        catch (Exception ex)
        {
            Log.Error("apply.exception", "应用过程中出现异常", ex, new { txId, journalPrepared, elapsedMs = sw.ElapsedMilliseconds });
            outcome.Success = false;
            outcome.Message = "应用失败：" + ex.Message;
            outcome.Errors.Add(ex.Message);
            outcome.Elapsed = sw.Elapsed;
            if (journalPrepared && journal is not null)
            {
                try
                {
                    Log.Warn("apply.rollback.begin", "开始回滚已准备的事务", new { txId });
                    await RollbackJournalChangesAsync(journal, CancellationToken.None).ConfigureAwait(false);
                    CleanupJournalFiles(journal);
                    Log.Info("apply.rollback.done", "异常后回滚完成，游戏文件已恢复到应用前", new { txId });
                    outcome.Message += "；所有改动已回滚。";
                }
                catch (Exception rex)
                {
                    Log.Error("apply.rollback.failed", "回滚失败，保留事务日志供下次启动恢复", rex, new { txId });
                    outcome.Message += "；回滚失败，重新启动管理器会自动恢复：" + rex.Message;
                    outcome.Errors.Add("rollback: " + rex.Message);
                }
            }
            else
            {
                TryDeleteDirectory(txDirAbs);
            }
            RecomputePlan("apply-failed");
            return outcome;
        }
    }

    private static void EnsureDirectoryAndTrack(string root, string dirFull, List<string> created)
    {
        if (Directory.Exists(dirFull)) return;
        var missing = new Stack<string>();
        var cur = dirFull;
        while (!string.IsNullOrEmpty(cur) && !Directory.Exists(cur))
        {
            missing.Push(cur);
            cur = Path.GetDirectoryName(cur);
        }
        Directory.CreateDirectory(dirFull);
        while (missing.Count > 0)
        {
            var x = missing.Pop();
            try
            {
                var rel = PathSafety.RelativeToRoot(root, x);
                if (!created.Contains(rel, StringComparer.OrdinalIgnoreCase)) created.Add(rel);
            }
            catch { /* outside root is impossible for validated targets */ }
        }
    }

    private static void TryDeleteDirectory(string dir)
    {
        try { if (Directory.Exists(dir)) Directory.Delete(dir, true); } catch { /* best effort */ }
    }
}
