namespace Ng4ModManager.Core.Models;

public static class ModKinds
{
    public const string Voice = "voice";
    public const string ReplaceYakumo = "replace-yakumo";
    public const string PlayableOverhaul = "playable-overhaul";
    public const string SeoriCostume = "seori-ddx1-costume";
    public const string SeoriModeUnlocker = "seori-mode-unlocker";
    public const string SteamCoop = "ng4-steam-coop";
    public const string Unsupported = "unsupported";
}

public static class VoiceProviders
{
    public const string None = "none";
    public const string PlayableBuiltIn = "playable-builtin";
    public const string Standalone = "standalone-voice";
}

public static class VoiceChoices
{
    public const string Auto = "auto";
    public const string PreferPlayable = "prefer-playable";
    public const string PreferStandalone = "prefer-standalone";
}

public sealed class ManagerState
{
    public int SchemaVersion { get; set; } = 1;
    public string GameRoot { get; set; } = "";
    public string? GameBuildId { get; set; }
    public string? GameExecutableSha256 { get; set; }
    public List<ModRecord> Catalog { get; set; } = new();
    public DesiredState Desired { get; set; } = new();
    public AppliedState? Applied { get; set; }
    public List<SnapshotRecord> Snapshots { get; set; } = new();
    public DateTimeOffset LastSavedUtc { get; set; }
}

public sealed class ModRecord
{
    public string Id { get; set; } = "";
    public string Name { get; set; } = "";
    public string Author { get; set; } = "";
    public string Version { get; set; } = "";
    public string Kind { get; set; } = ModKinds.Unsupported;
    public string Sha256 { get; set; } = "";
    public long ArchiveSizeBytes { get; set; }
    public long UnpackedSizeBytes { get; set; }
    public int FileCount { get; set; }
    public string OriginalFileName { get; set; } = "";
    public string SourcePath { get; set; } = "";
    public string LibraryRelPath { get; set; } = "";
    public string Description { get; set; } = "";
    public List<string> Tags { get; set; } = new();
    public int SortOrder { get; set; }
    public DateTimeOffset ImportedUtc { get; set; }
    public string? UnsupportedReason { get; set; }
    public ModManifest? Manifest { get; set; }
}

/// <summary>
/// NG4 Manager Mod Spec 1: a small declarative manifest for data-driven module
/// packages. The three built-in packages use the pinned legacy recipes; new
/// packages can declare modules and dependencies here.
/// </summary>
public sealed class ModManifest
{
    public string Spec { get; set; } = "";
    public string Id { get; set; } = "";
    public string Name { get; set; } = "";
    public string Version { get; set; } = "";
    public string Author { get; set; } = "";
    public string Kind { get; set; } = "";
    public string Description { get; set; } = "";
    public List<string> Tags { get; set; } = new();
    public int SortOrder { get; set; } = 50;
    public string? GameBuild { get; set; }
    public List<ModDependency> Dependencies { get; set; } = new();
    public List<ModModule> Modules { get; set; } = new();
}

public sealed class ModDependency
{
    public string ModId { get; set; } = "";
    public string Version { get; set; } = "";
    public string? Reason { get; set; }
}

public sealed class ModModule
{
    public string Id { get; set; } = "";
    public string Type { get; set; } = "";
    public string Description { get; set; } = "";
    public string IndexPath { get; set; } = "";
    public string DataPath { get; set; } = "";
    public string TargetPath { get; set; } = "";
    public string SourcePath { get; set; } = "";
    public string BaseModId { get; set; } = "";
    public string BaseSha256 { get; set; } = "";
    public string ResultSha256 { get; set; } = "";
    public long ResultSize { get; set; }
}

public sealed class DesiredState
{
    public List<string> EnabledModIds { get; set; } = new();
    public string VoiceSourceChoice { get; set; } = VoiceChoices.Auto;
}

public sealed class AppliedState
{
    public List<string> EnabledModIds { get; set; } = new();
    public string EffectiveVoiceProvider { get; set; } = VoiceProviders.None;
    public string VoiceSourceChoice { get; set; } = VoiceChoices.Auto;
    public List<AppliedFile> Files { get; set; } = new();
    public List<PatchAssignment> PatchSlots { get; set; } = new();
    public DateTimeOffset AppliedUtc { get; set; }
    public string TransactionId { get; set; } = "";
    public string Signature { get; set; } = "";
}

public sealed class AppliedFile
{
    public string RelativePath { get; set; } = "";
    public string OwnerModId { get; set; } = "";
    public string OwnerName { get; set; } = "";
    public string Role { get; set; } = "";
    public string SourceKey { get; set; } = "";
    public string ContentSha256 { get; set; } = "";
    public long Size { get; set; }
    public bool OriginalExisted { get; set; }
    public string? OriginalSha256 { get; set; }
    public string? SnapshotRel { get; set; }
}

public sealed class SnapshotRecord
{
    public string Sha256 { get; set; } = "";
    public long Size { get; set; }
    public string RelativePath { get; set; } = "";
    public DateTimeOffset CreatedUtc { get; set; }
}
