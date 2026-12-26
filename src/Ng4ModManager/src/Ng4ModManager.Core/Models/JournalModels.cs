namespace Ng4ModManager.Core.Models;

public sealed class PendingJournal
{
    public int SchemaVersion { get; set; } = 1;
    public string TransactionId { get; set; } = "";
    public string TransactionDirRel { get; set; } = "";
    public string Phase { get; set; } = "prepared"; // prepared | committed
    public string Reason { get; set; } = "apply";
    public DateTimeOffset StartedUtc { get; set; }
    public AppliedState? PreviousApplied { get; set; }
    public AppliedState? NewApplied { get; set; }
    public List<JournalChange> Changes { get; set; } = new();
    public List<string> CreatedDirectories { get; set; } = new();
}

public sealed class JournalChange
{
    public string RelativePath { get; set; } = "";
    public string Action { get; set; } = "write"; // write | restore | delete
    public string BeforeKind { get; set; } = "absent"; // managed | original | absent
    public string? BeforeBackupRel { get; set; }
    public string? BeforeSha256 { get; set; }
    public string? BeforeSnapshotRel { get; set; }
    public bool BeforeOriginalExisted { get; set; }
    public string? BeforeOriginalSha256 { get; set; }
    public string? NewSha256 { get; set; }
    public long NewSize { get; set; }
    public string? StagedRel { get; set; }
    public string? SnapshotRestoreRel { get; set; }
    public string? OwnerModId { get; set; }
    public string? OwnerName { get; set; }
    public string? Role { get; set; }
    public string? SourceKey { get; set; }
}
