using System.Diagnostics;
using System.Text.RegularExpressions;
using Microsoft.Win32;
using Ng4ModManager.Core.Logging;
using Ng4ModManager.Core.Models;
using Ng4ModManager.Core.Recipes;

namespace Ng4ModManager.Core.Services;

public sealed class GameDetectionResult
{
    public GameInstallation? Installation { get; set; }
    public List<object> Probes { get; set; } = new();
    public string? Error { get; set; }
}

public sealed class RunningGameInfo
{
    public string Name { get; set; } = "";
    public int ProcessId { get; set; }
    public string? Path { get; set; }
}

public static class GameLocator
{
    public static async Task<GameDetectionResult> DetectAsync(string? preferredPath, LogManager log, CancellationToken ct = default)
    {
        var result = new GameDetectionResult();
        var candidates = new List<(string Path, string Source)>();
        void Add(string? path, string source)
        {
            if (string.IsNullOrWhiteSpace(path)) return;
            try
            {
                var full = Path.GetFullPath(path.Trim().Trim('"'));
                if (!candidates.Any(c => string.Equals(c.Path, full, StringComparison.OrdinalIgnoreCase)))
                    candidates.Add((full, source));
            }
            catch { /* invalid candidate is ignored */ }
        }

        Add(preferredPath, "settings");
        Add(Environment.GetEnvironmentVariable("NG4MM_GAME_DIR"), "environment");
        foreach (var c in SteamCandidates()) Add(c.Path, c.Source);
        Add(@"J:\SteamLibrary\steamapps\common\NINJAGAIDEN4", "known-path-fallback");

        log.Info("game.detect.begin", "开始探测忍者龙剑传4安装", new { candidateCount = candidates.Count });
        foreach (var (path, source) in candidates)
        {
            ct.ThrowIfCancellationRequested();
            var exe = Path.Combine(path, Ng4GameRules.SteamExecutableName);
            if (!Directory.Exists(path) || !File.Exists(exe))
            {
                log.Info("game.probe", "候选目录无效或缺少游戏主程序", new { path, source, exists = Directory.Exists(path), exeExists = File.Exists(exe) });
                continue;
            }

            string? manifest = FindManifest(path);
            string? buildId = null;
            if (manifest is not null)
            {
                var text = await File.ReadAllTextAsync(manifest, ct).ConfigureAwait(false);
                var m = Regex.Match(text, "\"buildid\"\\s+\"(\\d+)\"");
                if (m.Success) buildId = m.Groups[1].Value;
            }

            string sha;
            try { sha = await HashUtil.Sha256FileAsync(exe, ct).ConfigureAwait(false); }
            catch (Exception ex)
            {
                log.Warn("game.probe", "读取主程序失败", new { path, error = ex.Message });
                continue;
            }

            var probe = new
            {
                path,
                source,
                exe,
                exeSha256 = sha,
                buildId,
                manifest,
                supportedBuild = buildId == Ng4GameRules.SupportedBuildId,
                supportedExe = sha == Ng4GameRules.SupportedExecutableSha256,
                valid = true,
            };
            result.Probes.Add(probe);
            log.Info("game.probe", "找到可用的游戏主目录", probe);

            if (result.Installation is null)
            {
                result.Installation = new GameInstallation
                {
                    RootPath = path,
                    ExecutablePath = exe,
                    BuildId = buildId,
                    ExecutableSha256 = sha,
                    ManifestPath = manifest,
                    DetectionSource = source,
                };
            }
        }

        if (result.Installation is null)
        {
            result.Error = "没有找到同时包含 NINJAGAIDEN4-Steam.exe 与 Assets 的 Steam 安装目录。";
            log.Warn("game.detect.failed", result.Error, new { candidates = candidates.Select(c => new { c.Path, c.Source }) });
        }
        else
        {
            var i = result.Installation;
            log.Info("game.detect.result", "已选定游戏目录", new { i.RootPath, i.BuildId, i.ExecutableSha256, i.DetectionSource, buildSupported = i.BuildId == Ng4GameRules.SupportedBuildId });
        }

        return result;
    }

    public static string? FindManifest(string gameRoot)
    {
        try
        {
            var dir = new DirectoryInfo(Path.GetFullPath(gameRoot));
            for (var i = 0; i < 4 && dir is not null; i++, dir = dir.Parent)
            {
                if (string.Equals(dir.Name, "steamapps", StringComparison.OrdinalIgnoreCase))
                {
                    var p = Path.Combine(dir.FullName, $"appmanifest_{Ng4GameRules.SteamAppId}.acf");
                    if (File.Exists(p)) return p;
                }
            }
            // ...\steamapps\common\NINJAGAIDEN4 -> ...\steamapps\appmanifest_2627260.acf
            var parent = Directory.GetParent(Path.GetFullPath(gameRoot))?.Parent;
            if (parent is not null)
            {
                var p = Path.Combine(parent.FullName, $"appmanifest_{Ng4GameRules.SteamAppId}.acf");
                if (File.Exists(p)) return p;
            }
        }
        catch { /* non-Steam location */ }
        return null;
    }

    private static IEnumerable<(string Path, string Source)> SteamCandidates()
    {
        var steamRoots = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        try
        {
            using var key = Registry.CurrentUser.OpenSubKey(@"Software\Valve\Steam");
            if (key?.GetValue("SteamPath") is string steamPath && !string.IsNullOrWhiteSpace(steamPath))
                steamRoots.Add(Path.GetFullPath(steamPath));
        }
        catch { /* registry access is optional */ }
        foreach (var p in new[] { @"C:\Program Files (x86)\Steam", @"C:\Program Files\Steam" })
            if (Directory.Exists(p)) steamRoots.Add(p);

        var libraries = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var steam in steamRoots)
        {
            libraries.Add(steam);
            var vdf = Path.Combine(steam, "steamapps", "libraryfolders.vdf");
            if (!File.Exists(vdf)) continue;
            try
            {
                var text = File.ReadAllText(vdf);
                foreach (Match m in Regex.Matches(text, "\"path\"\\s+\"([^\"]+)\""))
                {
                    var path = m.Groups[1].Value.Replace(@"\\", @"\");
                    if (Directory.Exists(path)) libraries.Add(path);
                }
            }
            catch { /* ignore malformed vdf */ }
        }

        foreach (var lib in libraries)
        {
            var manifest = Path.Combine(lib, "steamapps", $"appmanifest_{Ng4GameRules.SteamAppId}.acf");
            string? installDir = null;
            try
            {
                if (File.Exists(manifest))
                {
                    var m = Regex.Match(File.ReadAllText(manifest), "\"installdir\"\\s+\"([^\"]+)\"");
                    if (m.Success) installDir = m.Groups[1].Value;
                }
            }
            catch { /* ignore */ }
            installDir ??= Ng4GameRules.SteamFolderName;
            yield return (Path.Combine(lib, "steamapps", "common", installDir), "steam-library");
        }
    }

    public static List<RunningGameInfo> GetRunningGames()
    {
        var found = new List<RunningGameInfo>();
        foreach (var name in Ng4GameRules.GameProcessNames)
        {
            Process[] processes;
            try { processes = Process.GetProcessesByName(name); }
            catch { continue; }
            foreach (var p in processes)
            {
                try
                {
                    string? path = null;
                    try { path = p.MainModule?.FileName; } catch { /* protected process */ }
                    found.Add(new RunningGameInfo { Name = name, ProcessId = p.Id, Path = path });
                }
                finally { p.Dispose(); }
            }
        }
        return found;
    }

    public static bool IsGameRunning() => GetRunningGames().Count > 0;
}
