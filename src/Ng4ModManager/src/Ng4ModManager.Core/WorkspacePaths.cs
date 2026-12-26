namespace Ng4ModManager.Core;

/// <summary>
/// Locations owned by the portable manager shell. Per-install state is kept in
/// &lt;game&gt;\.ng4mm so it can never get separated from the files it describes.
/// </summary>
public sealed class WorkspacePaths
{
    public string RootPath { get; }
    public string LogsDirectory => Path.Combine(RootPath, "logs");
    public string ConfigDirectory => Path.Combine(RootPath, "manager-data");
    public string SettingsFile => Path.Combine(ConfigDirectory, "settings.json");
    /// <summary>
    /// The portable manager keeps its importable MOD packages in a `mods`
    /// folder right beside Ng4ModManager.exe (same level as the EXE).
    /// </summary>
    public string ModFilesDirectory => Path.Combine(RootPath, "mods");

    public WorkspacePaths(string rootPath)
    {
        RootPath = Path.GetFullPath(rootPath);
    }

    public static WorkspacePaths Discover()
    {
        var env = Environment.GetEnvironmentVariable("NG4MM_WORKSPACE");
        if (!string.IsNullOrWhiteSpace(env) && File.Exists(Path.Combine(env, "ng4mm.root")))
            return new WorkspacePaths(env);

        foreach (var start in new[] { AppContext.BaseDirectory, Environment.CurrentDirectory })
        {
            var dir = new DirectoryInfo(Path.GetFullPath(start));
            for (var i = 0; i < 10 && dir is not null; i++, dir = dir.Parent)
            {
                if (File.Exists(Path.Combine(dir.FullName, "ng4mm.root")))
                    return new WorkspacePaths(dir.FullName);
            }
        }

        return new WorkspacePaths(AppContext.BaseDirectory);
    }

    public string GameStateDirectory(string gameRoot) => Path.Combine(gameRoot, ".ng4mm");
    public string GameStateFile(string gameRoot) => Path.Combine(GameStateDirectory(gameRoot), "state.json");
    public string GameLibraryDirectory(string gameRoot) => Path.Combine(GameStateDirectory(gameRoot), "library", "packages");
    public string GameSnapshotDirectory(string gameRoot) => Path.Combine(GameStateDirectory(gameRoot), "snapshots");
    public string GameJournalDirectory(string gameRoot) => Path.Combine(GameStateDirectory(gameRoot), "journal");
}
