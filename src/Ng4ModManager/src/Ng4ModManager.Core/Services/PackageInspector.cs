using System.IO.Compression;
using System.Text.Json;
using System.Text.RegularExpressions;
using Ng4ModManager.Core.Models;
using Ng4ModManager.Core.Recipes;

namespace Ng4ModManager.Core.Services;

public sealed class ZipEntryInfo
{
    public string EntryName { get; set; } = "";
    public string RelativePath { get; set; } = "";
    public long Length { get; set; }
    public long CompressedLength { get; set; }
}

public sealed class PackageInspection
{
    public string SourcePath { get; set; } = "";
    public string Sha256 { get; set; } = "";
    public long ArchiveSizeBytes { get; set; }
    public int FileCount { get; set; }
    public long UnpackedSizeBytes { get; set; }
    public List<ZipEntryInfo> Entries { get; set; } = new();
    public RecipeDefinition? Recipe { get; set; }
    public ModManifest? Manifest { get; set; }
    public string? DetectionNote { get; set; }
}

public static class PackageInspector
{
    public static async Task<PackageInspection> InspectAsync(string zipPath, CancellationToken ct = default)
    {
        var fi = new FileInfo(zipPath);
        if (!fi.Exists) throw new FileNotFoundException("MOD 压缩包不存在", zipPath);
        var sha = await HashUtil.Sha256FileAsync(zipPath, ct).ConfigureAwait(false);
        var entries = ReadEntries(zipPath);
        long unpacked = 0;
        foreach (var e in entries)
        {
            try { unpacked = checked(unpacked + e.Length); }
            catch (OverflowException) { throw new InvalidDataException("压缩包解压大小溢出"); }
        }
        if (entries.Count > 50000) throw new InvalidDataException("压缩包文件数量超过限制");
        if (unpacked > 64L * 1024 * 1024 * 1024) throw new InvalidDataException("压缩包解压大小超过 64 GB 限制");

        var recipe = RecipeCatalog.FindBySha256(sha);
        ModManifest? manifest = null;
        string? detectionNote = null;
        if (recipe is null)
            (manifest, recipe, detectionNote) = TryReadManifest(zipPath, sha, entries);

        return new PackageInspection
        {
            SourcePath = fi.FullName,
            Sha256 = sha,
            ArchiveSizeBytes = fi.Length,
            FileCount = entries.Count,
            UnpackedSizeBytes = unpacked,
            Entries = entries,
            Recipe = recipe,
            Manifest = manifest,
            DetectionNote = detectionNote,
        };
    }

    private static (ModManifest? Manifest, RecipeDefinition? Recipe, string? Note) TryReadManifest(
        string zipPath, string sha, List<ZipEntryInfo> entries)
    {
        var manifestEntry = entries.FirstOrDefault(e => e.RelativePath.Equals("mod.json", StringComparison.OrdinalIgnoreCase));
        if (manifestEntry is null) return (null, null, "没有命中已核实配方，也没有 mod.json 清单");
        try
        {
            if (manifestEntry.Length > 256 * 1024) throw new InvalidDataException("mod.json 过大");
            using var archive = ZipFile.OpenRead(zipPath);
            using var stream = archive.GetEntry(manifestEntry.EntryName)?.Open()
                               ?? throw new InvalidDataException("mod.json 无法打开");
            using var ms = new MemoryStream();
            stream.CopyTo(ms);
            var manifest = JsonSerializer.Deserialize<ModManifest>(ms.ToArray(), JsonDefaults.Pretty)
                           ?? throw new InvalidDataException("mod.json 为空");
            manifest.Id ??= "";
            manifest.Spec ??= "";
            manifest.Name ??= "";
            manifest.Version ??= "";
            manifest.Kind ??= "";
            manifest.Description ??= "";
            manifest.Tags ??= new();
            manifest.Dependencies ??= new();
            manifest.Modules ??= new();
            if (!string.Equals(manifest.Spec, "ng4mm-mod/1", StringComparison.Ordinal))
                throw new InvalidDataException("不支持的清单规格（需要 ng4mm-mod/1）");
            if (!Regex.IsMatch(manifest.Id ?? "", @"^[a-z0-9][a-z0-9\-]{1,63}$"))
                throw new InvalidDataException("mod id 必须为小写字母、数字和连字符");
            if (string.IsNullOrWhiteSpace(manifest.Name) || string.IsNullOrWhiteSpace(manifest.Version))
                throw new InvalidDataException("清单缺少名称或版本");
            if (manifest.Kind != ModKinds.SeoriCostume && manifest.Kind != ModKinds.SeoriModeUnlocker &&
                manifest.Kind != ModKinds.SteamCoop)
                throw new InvalidDataException($"未知的清单 kind：{manifest.Kind}");
            if (!string.Equals(manifest.GameBuild, Ng4GameRules.SupportedBuildId, StringComparison.Ordinal))
                throw new InvalidDataException($"清单要求不同的游戏构建：{manifest.GameBuild}");
            if (manifest.Kind == ModKinds.SteamCoop)
            {
                // The co-op probe is deliberately independent from Playable
                // Ayane: it must remain loadable when that mod is disabled.
                if (manifest.Dependencies.Count != 0)
                    throw new InvalidDataException("ng4-steam-coop 基础验证包当前不声明依赖");
                if (manifest.Modules.Count != 1)
                    throw new InvalidDataException("ng4-steam-coop 清单需要恰好一个 native-proxy 模块");
                var module = manifest.Modules[0];
                if (string.IsNullOrWhiteSpace(module.Id))
                    throw new InvalidDataException("联机模块缺少 id");
                if (!module.Type.Equals("native-proxy", StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException("ng4-steam-coop 清单需要一个 native-proxy 模块");
                if (!PathSafety.TryNormalizeRelativeFile(module.TargetPath, out var targetNorm, out var targetError))
                    throw new InvalidDataException("native-proxy 目标路径不安全：" + targetError);
                if (!targetNorm.Equals("WINMM.dll", StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException("native-proxy 基础验证只允许占用 WINMM.dll");
                if (!PathSafety.TryNormalizeRelativeFile(module.SourcePath, out var sourceNorm, out var sourceError))
                    throw new InvalidDataException("native-proxy 来源路径不安全：" + sourceError);
                if (!entries.Any(e => e.RelativePath.Equals(sourceNorm, StringComparison.OrdinalIgnoreCase)))
                    throw new InvalidDataException("native-proxy 载荷文件不在包内：" + sourceNorm);
                module.TargetPath = targetNorm;
                module.SourcePath = sourceNorm;
            }
            else
            {
                if (!manifest.Dependencies.Any(d => d.ModId.Equals("playable-ayane", StringComparison.OrdinalIgnoreCase) &&
                                                    d.Version.Equals("2.3.2", StringComparison.Ordinal)))
                    throw new InvalidDataException("清单缺少 playable-ayane 2.3.2 依赖");
                if (manifest.Kind == ModKinds.SeoriCostume)
                {
                    if (manifest.Modules.Count != 1) throw new InvalidDataException("seori-ddx1-costume 清单只支持一个模块");
                    var module = manifest.Modules[0];
                    if (string.IsNullOrWhiteSpace(module.Id)) throw new InvalidDataException("模块缺少 id");
                    if (!module.Type.Equals("patch-pack", StringComparison.OrdinalIgnoreCase))
                        throw new InvalidDataException("seori-ddx1-costume 清单需要一个 patch-pack 模块");
                    if (!PathSafety.TryNormalizeRelativeFile(module.IndexPath, out var indexNorm, out var indexError))
                        throw new InvalidDataException("模块索引路径不安全：" + indexError);
                    if (!PathSafety.TryNormalizeRelativeFile(module.DataPath, out var dataNorm, out var dataError))
                        throw new InvalidDataException("模块数据路径不安全：" + dataError);
                    if (!indexNorm.EndsWith(".csv", StringComparison.OrdinalIgnoreCase) || !dataNorm.EndsWith(".dat", StringComparison.OrdinalIgnoreCase))
                        throw new InvalidDataException("patch-pack 模块需要 .csv 与 .dat");
                    if (!entries.Any(e => e.RelativePath.Equals(indexNorm, StringComparison.OrdinalIgnoreCase)) ||
                        !entries.Any(e => e.RelativePath.Equals(dataNorm, StringComparison.OrdinalIgnoreCase)))
                        throw new InvalidDataException("模块载荷文件不在包内");
                    module.IndexPath = indexNorm;
                    module.DataPath = dataNorm;
                }
                else
                {
                    if (manifest.Modules.Count is < 1 or > 4)
                        throw new InvalidDataException("seori-mode-unlocker 清单需要 1–4 个模块");
                    var ids = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                    var targets = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                    foreach (var module in manifest.Modules)
                    {
                        if (string.IsNullOrWhiteSpace(module.Id) || !ids.Add(module.Id))
                            throw new InvalidDataException("模块缺失 id 或 id 重复");
                        if (!PathSafety.TryNormalizeRelativeFile(module.TargetPath, out var targetNorm, out var targetError))
                            throw new InvalidDataException("模块目标路径不安全：" + targetError);
                        if (!targets.Add(targetNorm))
                            throw new InvalidDataException("模块目标路径重复：" + targetNorm);
                        if (!PathSafety.TryNormalizeRelativeFile(module.SourcePath, out var sourceNorm, out var sourceError))
                            throw new InvalidDataException("模块来源路径不安全：" + sourceError);
                        if (!entries.Any(e => e.RelativePath.Equals(sourceNorm, StringComparison.OrdinalIgnoreCase)))
                            throw new InvalidDataException("模块载荷文件不在包内：" + sourceNorm);
                        if (!module.BaseModId.Equals("playable-ayane", StringComparison.OrdinalIgnoreCase))
                            throw new InvalidDataException("模块必须声明 baseModId = playable-ayane");
                        if (module.BaseSha256 is not { Length: 64 } || !module.BaseSha256.All(Uri.IsHexDigit))
                            throw new InvalidDataException("模块缺少 64 位十六进制的 baseSha256");
                        if (module.Type.Equals("supersede-file", StringComparison.OrdinalIgnoreCase))
                        {
                            if (!targetNorm.Equals("DINPUT8.dll", StringComparison.OrdinalIgnoreCase))
                                throw new InvalidDataException("supersede-file 当前只允许替换 DINPUT8.dll");
                        }
                        else if (module.Type.Equals("delta-supersede-file", StringComparison.OrdinalIgnoreCase))
                        {
                            if (!targetNorm.Equals("Assets/seori_slot.dat", StringComparison.OrdinalIgnoreCase))
                                throw new InvalidDataException("delta-supersede-file 当前只允许修改 Assets/seori_slot.dat");
                            if (module.ResultSha256 is not { Length: 64 } || !module.ResultSha256.All(Uri.IsHexDigit))
                                throw new InvalidDataException("差分模块缺少 64 位十六进制的 resultSha256");
                            if (module.ResultSize <= 0)
                                throw new InvalidDataException("差分模块缺少 resultSize");
                        }
                        else
                        {
                            throw new InvalidDataException($"不支持的解锁器模块类型：{module.Type}");
                        }
                        module.TargetPath = targetNorm;
                        module.SourcePath = sourceNorm;
                    }
                    if (!manifest.Modules.Any(m => m.Type.Equals("supersede-file", StringComparison.OrdinalIgnoreCase) &&
                                                    m.TargetPath.Equals("DINPUT8.dll", StringComparison.OrdinalIgnoreCase)))
                        throw new InvalidDataException("解锁器至少需要一个替换 DINPUT8.dll 的 supersede-file 模块");
                }
            }
            if (RecipeCatalog.All.Any(r => r.Id.Equals(manifest.Id, StringComparison.OrdinalIgnoreCase)))
                throw new InvalidDataException("mod id 与内置配方冲突");
            if (manifest.SortOrder <= 0) manifest.SortOrder = 50;
            var recipe = new RecipeDefinition
            {
                Id = manifest.Id!,
                Sha256 = sha,
                Name = manifest.Name,
                Author = string.IsNullOrWhiteSpace(manifest.Author) ? "未知作者" : manifest.Author,
                Version = manifest.Version,
                Kind = manifest.Kind,
                Description = manifest.Description ?? "",
                Tags = manifest.Tags.ToArray(),
                SortOrder = manifest.SortOrder,
                SourceUrl = "",
            };
            return (manifest, recipe, "由 mod.json 清单识别（ng4mm-mod/1）");
        }
        catch (Exception ex)
        {
            return (null, null, "mod.json 清单无效：" + ex.Message);
        }
    }

    public static List<ZipEntryInfo> ReadEntries(string zipPath)
    {
        using var archive = ZipFile.OpenRead(zipPath);
        var result = new List<ZipEntryInfo>();
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var entry in archive.Entries)
        {
            if (entry.FullName.EndsWith('/') || entry.FullName.EndsWith('\\')) continue;
            if (!PathSafety.TryNormalizeRelativeFile(entry.FullName, out var normalized, out var error))
                throw new InvalidDataException($"压缩包包含不安全的路径 '{entry.FullName}': {error}");
            if (!seen.Add(normalized))
                throw new InvalidDataException($"压缩包包含重复（忽略大小写）的文件路径: {normalized}");
            result.Add(new ZipEntryInfo
            {
                EntryName = entry.FullName,
                RelativePath = normalized,
                Length = entry.Length,
                CompressedLength = entry.CompressedLength,
            });
        }
        return result.OrderBy(e => e.RelativePath, StringComparer.OrdinalIgnoreCase).ToList();
    }

    public static List<ZipEntryInfo> ReadEntriesFromRecord(ModRecord record, string gameRoot)
    {
        var zip = Path.Combine(gameRoot, record.LibraryRelPath.Replace('/', Path.DirectorySeparatorChar));
        return ReadEntries(zip);
    }
}
