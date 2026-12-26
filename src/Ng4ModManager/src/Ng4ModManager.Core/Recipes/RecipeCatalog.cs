using System.Reflection;
using System.Text;
using Ng4ModManager.Core.Models;

namespace Ng4ModManager.Core.Recipes;

public sealed class RecipeDefinition
{
    public required string Id { get; init; }
    public required string Sha256 { get; init; }
    public required string Name { get; init; }
    public required string Author { get; init; }
    public required string Version { get; init; }
    public required string Kind { get; init; }
    public required string Description { get; init; }
    public required string[] Tags { get; init; }
    public required int SortOrder { get; init; }
    public string SourceUrl { get; init; } = "";
}

public static class Ng4GameRules
{
    public const string SteamAppId = "2627260";
    public const string SteamFolderName = "NINJAGAIDEN4";
    public const string SteamExecutableName = "NINJAGAIDEN4-Steam.exe";
    public const string SupportedBuildId = "22187166";
    public const string SupportedExecutableSha256 = "3e3ecfe254c33aac2d906126f3b7a0ee9ac92e01ec414f6b7f77ec2f79e8c83a";
    public const string VoiceBankRelativePath = "Assets/Sounds/Japanese/3874080089.bnk";
    public const string StateDirectoryName = ".ng4mm";
    public static readonly string[] GameProcessNames = { "NINJAGAIDEN4-Steam", "NINJAGAIDEN4", "NINJAGAIDEN4-WinGDK" };
}

public static class RecipeCatalog
{
    public static readonly IReadOnlyList<RecipeDefinition> All = new[]
    {
        new RecipeDefinition
        {
            Id = "replace-yakumo",
            Sha256 = "142cd9c357f41d83a652bec9f435719276e0c9c8003b3fbc7dd0d68931206fe2",
            Name = "绫音替换八云",
            Author = "Haluuu",
            Version = "1.0",
            Kind = ModKinds.ReplaceYakumo,
            Description = "用绫音替换八云的外观、动作与过场模型。管理器会把补丁对写入连续空闲的补丁槽，并额外生成小型碰撞覆盖包；不会运行包内批处理，也不会改写 24.5GB 的 @image0.dat。",
            Tags = new[] { "八云外观替换", "补丁包", "碰撞覆盖" },
            SortOrder = 10,
            SourceUrl = "https://www.nexusmods.com/ninjagaidenfour/mods/123",
        },
        new RecipeDefinition
        {
            Id = "ayane-voice",
            Sha256 = "da2d556669db3f78739ebbed252ea8348c575ffccd7be0f599b848027186ebf7",
            Name = "绫音语音包（八云日语）",
            Author = "Haluuu",
            Version = "1.0",
            Kind = ModKinds.Voice,
            Description = "把八云的日语语音银行替换成绫音语音。与 Playable Ayane 同时启用时，两者指向同一个八云日语语音目标，只写入其中一份；可在右侧“八云日语语音来源”中选择当前来源。",
            Tags = new[] { "语音", "仅日语" },
            SortOrder = 20,
            SourceUrl = "https://www.nexusmods.com/ninjagaidenfour/mods/123",
        },
        new RecipeDefinition
        {
            Id = "playable-ayane",
            Sha256 = "79105a5b73caaf90e7974dbd981ebd06540b34ab823d0ee43c14ffbfa29c1bc4",
            Name = "Playable Ayane Overhaul",
            Author = "PerfectDark023",
            Version = "2.3.2",
            Kind = ModKinds.PlayableOverhaul,
            Description = "把绫音作为独立可玩角色加入游戏：独立槽位、Rouge Ninja、Boss、剧情过场、角色档案、音效与 DINPUT8 加载器。要求 Steam 游戏构建 22187166。它与“替换八云”互补，可同时启用。",
            Tags = new[] { "独立角色槽位", "完整内容", "DINPUT8 加载器" },
            SortOrder = 30,
            SourceUrl = "https://www.nexusmods.com/ninjagaidenfour/mods/79",
        },
    };

    public static RecipeDefinition? FindBySha256(string sha256) =>
        All.FirstOrDefault(r => string.Equals(r.Sha256, sha256, StringComparison.OrdinalIgnoreCase));
}

/// <summary>
/// The approved 56-record PL0000 collision fix, expressed as an override row for
/// the game's own patch archive. The 5,616-byte compressed blob is the exact
/// target blob shipped in the mod's collision helper (MD5 c07050e851e1f8021669c74102b8b13a).
/// </summary>
public static class CollisionPatchDefinition
{
    public const string TargetStoragePath = "Assets/Files/b/9/6/b96c4db7-4a88201d-8615e1b8-e16faa1d/asset.bin";
    public const string TargetAssetId = "b96c4db7-4a88201d-8615e1b8-e16faa1d";
    public const string TargetBlobMd5 = "c07050e851e1f8021669c74102b8b13a";
    public const int TargetBlobLength = 5616;
    public const int TargetPayloadLength = 64541;
    public const int TargetTokenSubLength = 64507;
    public const string GeneratedDatId = "collision-dat";
    public const string GeneratedCsvId = "collision-csv";

    private static readonly Lazy<byte[]> LazyBlob = new(LoadBlob);

    public static byte[] Blob => LazyBlob.Value;

    public static string CsvText =>
        "header,2,0,\r\n" +
        TargetStoragePath + ",0,64541,64541,5616,1,25/1/22/,dynajoint.bin/0/34/64507/0/,\r\n";

    public static byte[] CsvBytes => Encoding.UTF8.GetBytes(CsvText);

    private static byte[] LoadBlob()
    {
        var asm = Assembly.GetExecutingAssembly();
        var name = asm.GetManifestResourceNames().SingleOrDefault(n => n.EndsWith("collision_target_blob.bin", StringComparison.OrdinalIgnoreCase))
                   ?? throw new InvalidOperationException("embedded collision_target_blob.bin missing");
        using var stream = asm.GetManifestResourceStream(name)!;
        using var ms = new MemoryStream();
        stream.CopyTo(ms);
        var bytes = ms.ToArray();
        if (bytes.Length != TargetBlobLength || HashUtil.Md5Hex(bytes) != TargetBlobMd5)
            throw new InvalidOperationException("embedded collision blob checksum mismatch");
        return bytes;
    }
}
