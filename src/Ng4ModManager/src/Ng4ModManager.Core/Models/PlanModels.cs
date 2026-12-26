namespace Ng4ModManager.Core.Models;

public sealed class GameInstallation
{
    public string RootPath { get; set; } = "";
    public string ExecutablePath { get; set; } = "";
    public string? BuildId { get; set; }
    public string? ExecutableSha256 { get; set; }
    public string? ManifestPath { get; set; }
    public string DetectionSource { get; set; } = "manual";
    public string AssetsDirectory => Path.Combine(RootPath, "Assets");
}

public sealed class PlannedFile
{
    public string RelativePath { get; set; } = "";
    public string OwnerModId { get; set; } = "";
    public string OwnerName { get; set; } = "";
    public string Role { get; set; } = "";
    public string SourceKind { get; set; } = "zip";        // zip | zip-patch | generated
    public string? LibraryRelPath { get; set; }
    public string? ZipEntryName { get; set; }
    public string? PatchBaseLibraryRelPath { get; set; }
    public string? PatchBaseZipEntryName { get; set; }
    public string? ExpectedResultSha256 { get; set; }
    public string? GeneratedId { get; set; }
    public long Size { get; set; }
    public string SourceKey => SourceKind switch
    {
        "zip" => $"zip:{LibraryRelPath}:{ZipEntryName}",
        "zip-patch" => $"zip-patch:{LibraryRelPath}:{ZipEntryName}|{PatchBaseLibraryRelPath}:{PatchBaseZipEntryName}",
        _ => $"generated:{GeneratedId}",
    };
    public string Description { get; set; } = "";
}

public sealed class PatchAssignment
{
    public int Slot { get; set; }
    public string ModId { get; set; } = "";
    public string Purpose { get; set; } = "";
}

public sealed class PlanResult
{
    public List<PlannedFile> Files { get; set; } = new();
    public List<string> Blockers { get; set; } = new();
    public List<string> Warnings { get; set; } = new();
    public List<string> Notes { get; set; } = new();
    public Dictionary<string, List<string>> ModBlockers { get; set; } = new();
    public List<PatchAssignment> Patches { get; set; } = new();
    public string EffectiveVoiceProvider { get; set; } = VoiceProviders.None;
    public string VoiceNote { get; set; } = "";
    public string Signature { get; set; } = "";
    public int PendingWrites { get; set; }
    public int PendingRemovals { get; set; }
    public long PendingWriteBytes { get; set; }
    public bool HasPendingChanges { get; set; }
    public bool MetadataOnlyPending { get; set; }
    public List<string> PendingPaths { get; set; } = new();

    public void AddBlocker(string? modId, string message)
    {
        Blockers.Add(message);
        if (!string.IsNullOrEmpty(modId))
        {
            if (!ModBlockers.TryGetValue(modId, out var list))
                ModBlockers[modId] = list = new List<string>();
            list.Add(message);
        }
    }

    public string SummaryShort()
    {
        if (Blockers.Count > 0) return $"预检受阻（{Blockers.Count} 项）";
        if (!HasPendingChanges) return "没有待应用的更改";
        if (MetadataOnlyPending) return "仅更新启用状态";
        var parts = new List<string>();
        if (PendingWrites > 0) parts.Add($"写入 {PendingWrites} 个文件");
        if (PendingRemovals > 0) parts.Add($"恢复/移除 {PendingRemovals} 个文件");
        return string.Join(" · ", parts);
    }

    public string SummaryDetail()
    {
        if (Blockers.Count > 0) return string.Join("\n", Blockers.Take(3));
        if (!HasPendingChanges) return "当前启用的 MOD 已与游戏目录一致。";
        if (MetadataOnlyPending) return "文件内容无需改动，只会更新启用记录。";
        var lines = new List<string> { $"预计写入 {FormatBytes(PendingWriteBytes)}" };
        if (Patches.Count > 0)
            lines.Add("补丁槽：" + string.Join("、", Patches.Select(p => p.Slot).Distinct().OrderBy(x => x)));
        if (!string.IsNullOrWhiteSpace(VoiceNote)) lines.Add(VoiceNote);
        return string.Join("\n", lines);
    }

    public static string FormatBytes(long bytes)
    {
        string[] units = { "B", "KB", "MB", "GB" };
        double n = bytes;
        int i = 0;
        while (n >= 1024 && i < units.Length - 1) { n /= 1024; i++; }
        return $"{n:0.##} {units[i]}";
    }
}

public sealed class ProgressInfo
{
    public string Stage { get; set; } = "";
    public string Message { get; set; } = "";
    public int? Completed { get; set; }
    public int? Total { get; set; }
    public double? Fraction { get; set; }
}

public sealed class ApplyOutcome
{
    public bool Success { get; set; }
    public bool WasNoOp { get; set; }
    public string Message { get; set; } = "";
    public List<string> Errors { get; set; } = new();
    public string? TransactionId { get; set; }
    public int WrittenFiles { get; set; }
    public int RestoredFiles { get; set; }
    public int DeletedFiles { get; set; }
    public long BytesWritten { get; set; }
    public TimeSpan Elapsed { get; set; }
}

public sealed class ImportOutcome
{
    public bool Success { get; set; }
    public bool Duplicate { get; set; }
    public string Message { get; set; } = "";
    public ModRecord? Record { get; set; }
    public string? RawSha256 { get; set; }
}
