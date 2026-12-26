using System.Text;
using System.Text.Json;
using Ng4ModManager.Core;
using Ng4ModManager.Core.Logging;
using Ng4ModManager.Core.Models;
using Ng4ModManager.Core.Recipes;
using Ng4ModManager.Core.Services;

namespace Ng4ModManager.SelfTest;

internal static class Program
{
    private static readonly List<string> Passed = new();
    private static int _assertionCount;

    private static async Task<int> Main(string[] args)
    {
        if (args.Contains("--real-preflight", StringComparer.OrdinalIgnoreCase))
            return await RunRealPreflightAsync();
        if (args.Contains("--import-seori-prototype", StringComparer.OrdinalIgnoreCase))
            return await RunImportSeoriUnlockerAsync();

        var realWorkspace = WorkspacePaths.Discover();
        // The three original download archives stay in the workspace's source
        // material folder; the distributable manager itself uses <exe>/mods.
        // The isolated project copy can point at the original source material
        // without copying 2.8 GB of archives into its own tree.
        var testSourceRoot = Environment.GetEnvironmentVariable("NG4MM_TEST_SOURCE_ROOT") ?? realWorkspace.RootPath;
        var realMods = Path.Combine(testSourceRoot, "Mod文件");
        var realZips = Directory.GetFiles(realMods, "*.zip").OrderBy(x => x, StringComparer.OrdinalIgnoreCase).ToList();
        if (realZips.Count != 3) { Console.Error.WriteLine($"Expected 3 provided mod zips in {realMods}, found {realZips.Count}"); return 2; }
        var prototypeZips = Directory.GetFiles(Path.Combine(testSourceRoot, "mods", "seori-mode-unlocker"), "*.zip", SearchOption.AllDirectories);
        if (prototypeZips.Length != 1) { Console.Error.WriteLine($"Expected one built Seori unlocker zip, found {prototypeZips.Length}"); return 2; }
        var prototypeZip = prototypeZips[0];

        var testRoot = Path.Combine(Path.GetTempPath(), "ng4mm-selftest-" + Guid.NewGuid().ToString("N")[..8]);
        var workRoot = Path.Combine(testRoot, "work");
        var gameRoot = Path.Combine(testRoot, "NG4TestGame");
        Directory.CreateDirectory(Path.Combine(workRoot, "mods"));
        Directory.CreateDirectory(gameRoot);
        var paths = new WorkspacePaths(workRoot);
        using var log = new LogManager(paths.LogsDirectory, "selftest");
        Console.WriteLine("SELFTEST ROOT: " + testRoot);
        Console.WriteLine("LOG: " + log.JsonlPath);

        try
        {
            TestPathSafety();
            var originals = await PrepareFakeGameAsync(gameRoot);
            var game = new GameInstallation
            {
                RootPath = gameRoot,
                ExecutablePath = Path.Combine(gameRoot, Ng4GameRules.SteamExecutableName),
                BuildId = Ng4GameRules.SupportedBuildId,
                ExecutableSha256 = Ng4GameRules.SupportedExecutableSha256,
                DetectionSource = "selftest",
            };
            var engine = new ManagerEngine(paths, log, game);
            await engine.InitializeAsync();
            Check(engine.Game?.RootPath == gameRoot, "engine attached to injected game");
            Check(engine.State.Catalog.Count == 0, "fresh fake game starts with empty catalog");
            Check(engine.CurrentPlan.Files.Count == 0 && !engine.CurrentPlan.HasPendingChanges, "empty desired state produces no plan");

            // Import the three real packages into the temporary sandbox. Only
            // the library copies are written; the real game is never touched.
            foreach (var zip in realZips)
            {
                var sw = System.Diagnostics.Stopwatch.StartNew();
                var imp = await engine.ImportArchiveAsync(zip);
                Check(imp.Success && !imp.Duplicate && imp.Record is not null, $"import {Path.GetFileName(zip)} ({sw.ElapsedMilliseconds} ms)");
                Console.WriteLine($"  imported: {imp.Record?.Id} -> {imp.Record?.FileCount} files, {imp.Record?.UnpackedSizeBytes:N0} bytes, sha={imp.Record?.Sha256[..12]}…");
            }
            Check(engine.State.Catalog.Count == 3, "catalog contains exactly three supported mods");
            Check(engine.State.Catalog.Any(m => m.Kind == ModKinds.ReplaceYakumo) &&
                  engine.State.Catalog.Any(m => m.Kind == ModKinds.Voice) &&
                  engine.State.Catalog.Any(m => m.Kind == ModKinds.PlayableOverhaul), "all three recipes recognized");

            var replaceId = engine.State.Catalog.Single(m => m.Kind == ModKinds.ReplaceYakumo).Id;
            var voiceId = engine.State.Catalog.Single(m => m.Kind == ModKinds.Voice).Id;
            var playableId = engine.State.Catalog.Single(m => m.Kind == ModKinds.PlayableOverhaul).Id;

            // Planning matrix.
            engine.SetModDesired(voiceId, true);
            var p = engine.CurrentPlan;
            Check(p.Blockers.Count == 0 && p.Files.Count == 1 && p.EffectiveVoiceProvider == VoiceProviders.Standalone, "voice-only plan: one file, standalone provider");
            engine.SetModDesired(voiceId, false);
            engine.SetModDesired(playableId, true);
            p = engine.CurrentPlan;
            Check(p.Blockers.Count == 0 && p.Files.Count == 104 && p.EffectiveVoiceProvider == VoiceProviders.PlayableBuiltIn, "playable-only plan: 104 files, built-in voice provider");
            Check(p.Patches.Count == 0, "playable-only plan uses no patch slots");

            engine.SetModDesired(replaceId, true);
            engine.SetModDesired(voiceId, true);
            engine.SetVoiceChoice(VoiceChoices.Auto);
            p = engine.CurrentPlan;
            Check(p.Blockers.Count == 0, "all-three plan has no blockers: " + string.Join(" | ", p.Blockers));
            Check(p.Files.Count == 108, $"all-three plan has 108 files (actual {p.Files.Count})");
            Check(p.Patches.Select(x => x.Slot).SequenceEqual(new[] { 2, 3 }), "all-three plan allocates patch slots 2 and 3");
            Check(p.EffectiveVoiceProvider == VoiceProviders.PlayableBuiltIn, "auto voice provider prefers Playable built-in");
            Check(p.Files.Any(f => f.RelativePath == Ng4GameRules.VoiceBankRelativePath && f.OwnerModId == playableId), "auto voice path is supplied by Playable archive");
            Check(p.PendingWrites == 108 && p.PendingRemovals == 0, "all-three plan previews 108 pending writes");
            Check(engine.State.Catalog.All(m => !m.LibraryRelPath.Contains("..")), "library paths normalized");
            Check(!p.Files.Any(f => f.OwnerModId == replaceId && f.RelativePath.Contains("@image0.")), "replace plan never targets @image0.dat/csv");

            engine.SetVoiceChoice(VoiceChoices.PreferStandalone);
            p = engine.CurrentPlan;
            var voicePlanned = p.Files.Single(f => f.RelativePath == Ng4GameRules.VoiceBankRelativePath);
            Check(p.Blockers.Count == 0 && p.Files.Count == 108 && p.EffectiveVoiceProvider == VoiceProviders.Standalone, "standalone voice override still has 108 files and no blockers");
            Check(voicePlanned.OwnerModId == voiceId && voicePlanned.Size == 715165, "standalone override uses the 715165-byte voice bank");
            engine.SetVoiceChoice(VoiceChoices.Auto);

            // Wrong build must block Playable even though the desired combination is otherwise valid.
            var wrongBuild = new GameInstallation
            {
                RootPath = gameRoot, ExecutablePath = game.ExecutablePath, BuildId = "1", ExecutableSha256 = null, DetectionSource = "selftest-wrong-build",
            };
            var blocked = ModPlanner.Build(engine.State, wrongBuild);
            Check(blocked.Blockers.Any(b => b.Contains(Ng4GameRules.SupportedBuildId)), "wrong Steam build blocks Playable plan");

            // Injected failure after 5 file operations must roll back everything.
            var bad = await engine.ApplyCurrentDesiredAsync(debugFailAfterFiles: 5);
            Check(!bad.Success, "fault-injected apply fails");
            Check(bad.Errors.Count > 0, "fault-injected apply reports an error");
            Check(engine.State.Applied is null, "state remains unapplied after rollback");
            Check(!File.Exists(Path.Combine(gameRoot, "DINPUT8.dll")), "rollback removed DINPUT8.dll");
            Check(!File.Exists(Path.Combine(gameRoot, "Assets", "@patch_image2.dat")) && !File.Exists(Path.Combine(gameRoot, "Assets", "@patch_image3.dat")), "rollback removed generated patch packs");
            Check(File.ReadAllBytes(originals.AssetDatabasePath).SequenceEqual(originals.AssetDatabase), "rollback restored original AssetDatabase.dat bytes");
            Check(File.ReadAllBytes(originals.VoicePath).SequenceEqual(originals.Voice), "rollback restored original voice bank bytes");
            Check(!File.Exists(Path.Combine(paths.GameJournalDirectory(gameRoot), "pending.json")), "pending journal removed after successful rollback");
            Check(File.ReadAllBytes(originals.Image0DatPath).SequenceEqual(originals.Image0Dat), "@image0.dat untouched after failed apply");
            Check(engine.CurrentPlan.HasPendingChanges && engine.CurrentPlan.PendingWrites == 108, "plan is dirty again after rollback");
            Check(ReadLogText(log.JsonlPath).Contains("\"event\":\"apply.rollback.done\""), "log records rollback completion");

            // Real apply, all three packages, auto voice = Playable built-in.
            var good = await engine.ApplyCurrentDesiredAsync();
            Check(good.Success && !good.WasNoOp, "all-three apply succeeds: " + good.Message);
            Check(good.WrittenFiles == 108, $"all-three apply wrote 108 files (actual {good.WrittenFiles})");
            Check(engine.State.Applied is not null && engine.State.Applied.Files.Count == 108, "applied ledger has 108 files");
            Check(!engine.CurrentPlan.HasPendingChanges, "plan is clean immediately after apply");
            Check(File.Exists(Path.Combine(gameRoot, "DINPUT8.dll")) && new FileInfo(Path.Combine(gameRoot, "DINPUT8.dll")).Length == 6109184, "Playable DINPUT8.dll materialized");
            Check(File.Exists(Path.Combine(gameRoot, "Assets", "ayane_slot.dat")) && new FileInfo(Path.Combine(gameRoot, "Assets", "ayane_slot.dat")).Length == 1862161285, "Playable ayane_slot.dat materialized");
            Check(new FileInfo(Path.Combine(gameRoot, "Assets", "@patch_image2.dat")).Length == 524957128, "ReplaceYakumo patch slot 2 has expected dat size");
            Check(new FileInfo(Path.Combine(gameRoot, "Assets", "@patch_image3.dat")).Length == 5616, "collision override slot 3 has 5616-byte dat");
            var collisionCsv = File.ReadAllText(Path.Combine(gameRoot, "Assets", "@patch_image3.csv"));
            Check(collisionCsv == CollisionPatchDefinition.CsvText, "collision override CSV exactly matches generated row");
            Check(new FileInfo(Path.Combine(gameRoot, "Assets", "Sounds", "Japanese", "3874080089.bnk")).Length == 6104415, "auto voice bank is Playable's 6,104,415-byte version");
            Check(Md5File(Path.Combine(gameRoot, "Assets", "@patch_image3.dat")) == CollisionPatchDefinition.TargetBlobMd5, "collision override dat MD5 matches approved target blob");
            Check(File.ReadAllBytes(originals.Image0DatPath).SequenceEqual(originals.Image0Dat), "@image0.dat byte-identical after successful apply");
            Check(File.ReadAllBytes(originals.Image0CsvPath).SequenceEqual(originals.Image0Csv), "@image0.csv byte-identical after successful apply");
            Check(File.ReadAllBytes(originals.Patch0CsvPath).SequenceEqual(originals.Patch0Csv) && File.ReadAllBytes(originals.Patch1CsvPath).SequenceEqual(originals.Patch1Csv), "external patch slots 0/1 untouched");
            Check(engine.State.Applied!.EffectiveVoiceProvider == VoiceProviders.PlayableBuiltIn, "applied ledger records built-in voice provider");
            Check(File.Exists(Path.Combine(gameRoot, ".ng4mm", "state.json")), "state.json persisted in fake game");

            // Second apply with only the voice source changed: exactly one file is rewritten.
            engine.SetVoiceChoice(VoiceChoices.PreferStandalone);
            Check(engine.CurrentPlan.PendingWrites == 1 && engine.CurrentPlan.PendingRemovals == 0, "voice switch previews exactly one pending write");
            var voiceSwitch = await engine.ApplyCurrentDesiredAsync();
            Check(voiceSwitch.Success && voiceSwitch.WrittenFiles == 1, $"standalone voice switch wrote one file (actual {voiceSwitch.WrittenFiles})");
            Check(new FileInfo(Path.Combine(gameRoot, "Assets", "Sounds", "Japanese", "3874080089.bnk")).Length == 715165, "standalone override wrote 715,165-byte bank");
            Check(File.Exists(Path.Combine(gameRoot, "DINPUT8.dll")), "voice switch kept Playable files intact");
            Check(File.ReadAllBytes(originals.Image0DatPath).SequenceEqual(originals.Image0Dat), "@image0.dat untouched after voice switch");
            Check(engine.State.Applied!.EffectiveVoiceProvider == VoiceProviders.Standalone, "ledger records standalone voice provider");

            // Disable ReplaceYakumo: its two patch pairs (4 files) go; Playable and voice remain.
            engine.SetModDesired(replaceId, false);
            Check(engine.CurrentPlan.PendingWrites == 0 && engine.CurrentPlan.PendingRemovals == 4, "disabling ReplaceYakumo previews 4 removals");
            var disabled = await engine.ApplyCurrentDesiredAsync();
            Check(disabled.Success && disabled.DeletedFiles == 4, $"disable apply removes four patch files (actual {disabled.DeletedFiles})");
            Check(!File.Exists(Path.Combine(gameRoot, "Assets", "@patch_image2.dat")) && !File.Exists(Path.Combine(gameRoot, "Assets", "@patch_image3.dat")), "managed patch slots removed on disable");
            Check(File.Exists(Path.Combine(gameRoot, "DINPUT8.dll")) && new FileInfo(Path.Combine(gameRoot, "Assets", "Sounds", "Japanese", "3874080089.bnk")).Length == 715165, "remaining mods survived disable");
            Check(engine.State.Applied!.Files.Count == 104, $"remaining ledger has 104 files (actual {engine.State.Applied.Files.Count})");
            Check(File.ReadAllBytes(originals.Image0DatPath).SequenceEqual(originals.Image0Dat), "@image0.dat untouched after disable");

            // Restore all originals from ledger.
            var restored = await engine.RestoreAllAsync();
            Check(restored.Success && !restored.WasNoOp, "restore-all succeeds: " + restored.Message);
            Check(engine.State.Applied is null || engine.State.Applied.Files.Count == 0, "ledger has no files after restore-all");
            Check(engine.State.Desired.EnabledModIds.Count == 0, "desired selection cleared after restore-all");
            Check(!File.Exists(Path.Combine(gameRoot, "DINPUT8.dll")) && !File.Exists(Path.Combine(gameRoot, "Assets", "ayane_slot.dat")), "restore-all removed new mod files");
            Check(File.ReadAllBytes(originals.AssetDatabasePath).SequenceEqual(originals.AssetDatabase), "restore-all restored original AssetDatabase.dat bytes");
            Check(File.ReadAllBytes(originals.VoicePath).SequenceEqual(originals.Voice), "restore-all restored original Japanese voice bank bytes");
            Check(File.ReadAllBytes(originals.MoviePath).SequenceEqual(originals.Movie), "restore-all restored original movie file bytes");
            Check(File.ReadAllBytes(originals.SoundPath).SequenceEqual(originals.Sound), "restore-all restored original sound bank bytes");
            Check(!Directory.Exists(Path.Combine(gameRoot, "Assets", "AyaneExpansion")) || !Directory.EnumerateFiles(Path.Combine(gameRoot, "Assets", "AyaneExpansion"), "*", SearchOption.AllDirectories).Any(), "no AyaneExpansion files remain after restore");
            Check(File.ReadAllBytes(originals.Image0DatPath).SequenceEqual(originals.Image0Dat), "@image0.dat untouched after restore-all");
            Check(!engine.CurrentPlan.HasPendingChanges, "plan clean after restore-all");

            // Drift: external modification blocks normal apply, then a forced restore returns originals.
            engine.SetModDesired(voiceId, true);
            Check(engine.CurrentPlan.EffectiveVoiceProvider == VoiceProviders.Standalone, "voice-only after restore uses standalone provider");
            var smallApply = await engine.ApplyCurrentDesiredAsync();
            Check(smallApply.Success && smallApply.WrittenFiles == 1, "voice-only apply succeeds");
            using (var fs = new FileStream(originals.VoicePath, FileMode.Append, FileAccess.Write, FileShare.None)) fs.WriteByte(0x5A);
            engine.SetModDesired(voiceId, false);
            var blockedByDrift = await engine.ApplyCurrentDesiredAsync();
            Check(!blockedByDrift.Success && blockedByDrift.Message.Contains("外部改动"), "external change blocks normal apply");
            Check(engine.State.Applied!.Files.Count == 1, "blocked drift leaves applied ledger unchanged");
            var forceRestore = await engine.RestoreAllAsync(forceDrift: true);
            Check(forceRestore.Success, "forced restore succeeds after drift: " + forceRestore.Message);
            Check(engine.State.Applied is null || engine.State.Applied.Files.Count == 0, "forced restore empties applied ledger");
            Check(File.ReadAllBytes(originals.VoicePath).SequenceEqual(originals.Voice), "forced restore recovers pristine voice bank from snapshot");
            Check(File.ReadAllBytes(originals.Image0DatPath).SequenceEqual(originals.Image0Dat), "@image0.dat untouched through all tests");

            // ---- Seori multi-mode unlocker: manifest discovery, dependency,
            // supersede-file ownership of DINPUT8.dll, apply and rollback. ----
            var seoriImport = await engine.ImportArchiveAsync(prototypeZip);
            Check(seoriImport.Success && seoriImport.Record is not null && !seoriImport.Duplicate, "manifest Seori unlocker package imports");
            Check(seoriImport.Record is not null && seoriImport.Record.Kind == ModKinds.SeoriModeUnlocker &&
                  seoriImport.Record.Manifest is not null, "mod.json manifest is recognized as Seori mode-unlocker kind");
            Check(engine.State.Catalog.Count == 4, "catalog contains fourth manifest-driven mod");
            var seoriId = seoriImport.Record!.Id;
            Check(seoriImport.Record.Manifest!.Dependencies.Any(d => d.ModId == "playable-ayane" && d.Version == "2.3.2"),
                "Seori unlocker declares Playable Ayane 2.3.2 dependency");
            var unlockModules = seoriImport.Record.Manifest.Modules;
            Check(unlockModules.Count == 2, "Seori unlocker declares two modules (DINPUT8 + MotionList delta)");
            var unlockModule = unlockModules.Single(m => m.Type == "supersede-file");
            var idleModule = unlockModules.Single(m => m.Type == "delta-supersede-file");
            Check(unlockModule.TargetPath == "DINPUT8.dll" && unlockModule.BaseModId == "playable-ayane",
                "Seori unlocker declares supersede-file module for Playable's DINPUT8.dll");
            Check(idleModule.TargetPath == "Assets/seori_slot.dat" && idleModule.BaseModId == "playable-ayane" &&
                  idleModule.BaseSha256 == "e7b16c7f2872217df76f335b27feae77211bca6d9a9fb64057aa5ab23b4789e3" &&
                  idleModule.ResultSha256 == "9cf648ef08f29a6f4b4dd86f96d1ab87f88fff035a822b4dc287dd4d3607b46b" && idleModule.ResultSize == 278145631,
                "Seori unlocker declares the pinned delta-supersede-file module for the idle MotionList");

            engine.SetModDesired(seoriId, true);
            p = engine.CurrentPlan;
            Check(p.Blockers.Any(b => b.Contains("需要先启用前置 MOD")), "Seori unlocker is blocked without Playable Ayane");
            Check(p.Blockers.Count > 0, "blocked Seori plan reports a blocker");
            engine.SetModDesired(playableId, true);
            p = engine.CurrentPlan;
            Check(p.Blockers.Count == 0, "Playable + Seori unlocker plan has no blockers: " + string.Join(" | ", p.Blockers));
            Check(p.Files.Count == 104 && p.Patches.Count == 0, $"Seori unlocker supersedes DINPUT in place; total stays 104 files, no new patch slot (files {p.Files.Count})");
            Check(p.Files.Count(f => f.OwnerModId == playableId) == 102 && p.Files.Count(f => f.OwnerModId == seoriId) == 2,
                "Playable owns the other 102 files; unlocker owns patched DINPUT8.dll and patched seori_slot.dat");
            var dinputPlan = p.Files.Single(f => f.OwnerModId == seoriId && f.RelativePath == "DINPUT8.dll");
            var idlePlan = p.Files.Single(f => f.OwnerModId == seoriId && f.RelativePath == "Assets/seori_slot.dat");
            Check(dinputPlan.SourceKind == "zip" && dinputPlan.Size == 6109184, "DINPUT8 plan uses full supersede payload");
            Check(idlePlan.SourceKind == "zip-patch" && idlePlan.Size == 278145631 && idlePlan.ExpectedResultSha256 == idleModule.ResultSha256 &&
                  !string.IsNullOrEmpty(idlePlan.PatchBaseLibraryRelPath) && idlePlan.PatchBaseZipEntryName == "Assets/seori_slot.dat",
                "seori_slot.dat plan uses a delta over Playable's base archive entry");
            engine.SetModDesired(replaceId, true);
            p = engine.CurrentPlan;
            Check(p.Blockers.Count == 0 && p.Files.Count == 108, "Replace + Playable + Seori unlocker plan has 108 files and no blockers");
            Check(p.Patches.Select(x => x.Slot).SequenceEqual(new[] { 2, 3 }), "Seori unlocker adds no patch slot; Replace still uses 2 and 3");
            var seoriApply = await engine.ApplyCurrentDesiredAsync();
            Check(seoriApply.Success, "Seori unlocker apply succeeds: " + seoriApply.Message);
            var dinputPath = Path.Combine(gameRoot, "DINPUT8.dll");
            var dinputBytes = File.ReadAllBytes(dinputPath);
            Check(dinputBytes.Length == 6109184 && dinputBytes[0x3e5d3] == 0x90 && dinputBytes[0x79b71] == 0x90 &&
                  dinputBytes[0x44e0d] == 0x90 && dinputBytes[0x44e13] == 0x90 && dinputBytes[0x79c89] == 0x90 && dinputBytes[0x79c8e] == 0x90,
                "unlocker patches (selection gates, training g58 preserve, phase1 accept) are present in materialized DINPUT8.dll");
            Check(Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(dinputBytes)).ToLowerInvariant() ==
                  "b93c8df338ed5db72a318d07a1ce80d10043d5b516c946b50500127374d77675", "materialized DINPUT8.dll matches new pinned patched hash");
            Check(System.Text.Encoding.ASCII.GetString(dinputBytes, 0x37ab10, 64) ==
                  "9cf648ef08f29a6f4b4dd86f96d1ab87f88fff035a822b4dc287dd4d3607b46b",
                "DINPUT startup whitelist hash matches the patched seori_slot.dat result SHA");
            var slotPath = Path.Combine(gameRoot, "Assets", "seori_slot.dat");
            var slotBytes = File.ReadAllBytes(slotPath);
            Check(slotBytes.Length == 278145631 &&
                  Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(slotBytes)).ToLowerInvariant() ==
                  "9cf648ef08f29a6f4b4dd86f96d1ab87f88fff035a822b4dc287dd4d3607b46b",
                "seori_slot.dat delta materializes the expected Ayane-idle MotionList hash");
            Check(engine.State.Applied!.Files.Count == 108 &&
                  engine.State.Applied.Files.Any(f => f.RelativePath == "DINPUT8.dll" && f.OwnerModId == seoriId) &&
                  engine.State.Applied.Files.Any(f => f.RelativePath == "Assets/seori_slot.dat" && f.OwnerModId == seoriId),
                "ledger records DINPUT8.dll and seori_slot.dat as owned by the Seori unlocker");
            Check(!File.Exists(Path.Combine(gameRoot, "Assets", "@patch_image4.dat")), "Seori unlocker writes no @patch_image4");

            engine.SetModDesired(seoriId, false);
            p = engine.CurrentPlan;
            Check(p.Blockers.Count == 0 && p.PendingWrites == 2 && p.PendingRemovals == 0,
                "disabling Seori unlocker restores both Playable originals (DINPUT8.dll and seori_slot.dat)");
            var seoriOff = await engine.ApplyCurrentDesiredAsync();
            Check(seoriOff.Success, "Seori unlocker disables cleanly");
            var restoredDinput = File.ReadAllBytes(dinputPath);
            Check(restoredDinput[0x3e5d3] == 0x74 && restoredDinput[0x79b71] == 0x0f, "disable returns DINPUT8.dll to Playable's unmodified bytes");
            Check(restoredDinput[0x44e0d] == 0x44 && restoredDinput[0x44e13] == 0x00 && restoredDinput[0x79c89] == 0x0f && restoredDinput[0x79c8e] == 0x00,
                "disable restores original training g58 xchg and phase1 jcc bytes in DINPUT8.dll");
            Check(System.Text.Encoding.ASCII.GetString(restoredDinput, 0x37ab10, 64) ==
                  "e7b16c7f2872217df76f335b27feae77211bca6d9a9fb64057aa5ab23b4789e3",
                "disable restores DINPUT startup whitelist hash for original seori_slot.dat");
            var restoredSlot = File.ReadAllBytes(slotPath);
            Check(restoredSlot.Length == 278145631 &&
                  Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(restoredSlot)).ToLowerInvariant() == idleModule.BaseSha256,
                "disable restores Playable's unmodified seori_slot.dat base bytes");
            Check(engine.State.Applied!.Files.Any(f => f.RelativePath == "Assets/seori_slot.dat" && f.OwnerModId == playableId) &&
                  engine.State.Applied.Files.Any(f => f.RelativePath == "DINPUT8.dll" && f.OwnerModId == playableId),
                "after disable both restored files are owned by Playable again");
            Check(File.Exists(Path.Combine(gameRoot, "Assets", "@patch_image2.dat")) && File.Exists(Path.Combine(gameRoot, "Assets", "@patch_image3.dat")), "existing ReplaceYakumo patches survive Seori disable");

            // ---- A gate: managed ng4-steam-coop / native-proxy WINMM entry ----
            var coopZipPath = Environment.GetEnvironmentVariable("NG4MM_COOP_PACKAGE") ??
                              Path.Combine(testSourceRoot, "多人联机项目", "dist", "Ng4Coop-0.1.0-ABC.zip");
            Check(File.Exists(coopZipPath), "coop validation package exists: " + coopZipPath);
            var coopImport = await engine.ImportArchiveAsync(coopZipPath);
            Check(coopImport.Success && coopImport.Record is not null, "coop manifest package imports: " + coopImport.Message);
            var coopRecord = coopImport.Record!;
            Check(coopRecord.Kind == ModKinds.SteamCoop && coopRecord.Manifest is not null &&
                  coopRecord.Manifest.Modules.Count == 1 &&
                  coopRecord.Manifest.Modules[0].Type.Equals("native-proxy", StringComparison.OrdinalIgnoreCase) &&
                  coopRecord.Manifest.Modules[0].TargetPath.Equals("WINMM.dll", StringComparison.OrdinalIgnoreCase),
                "coop manifest is recognized as ng4-steam-coop / native-proxy -> WINMM.dll");
            Check(!engine.CurrentPlan.Files.Any(f => f.RelativePath.Equals("WINMM.dll", StringComparison.OrdinalIgnoreCase)),
                "imported but disabled coop contributes no WINMM file to the plan");
            var winmmPath = Path.Combine(gameRoot, "WINMM.dll");
            var coopPayload = coopRecord.Manifest!.Modules[0].SourcePath;
            using (var coopArchive = System.IO.Compression.ZipFile.OpenRead(coopZipPath))
            {
                var entry = coopArchive.Entries.FirstOrDefault(e => e.FullName.Replace('\\', '/').Equals(coopPayload, StringComparison.OrdinalIgnoreCase))!;
                Check(entry is not null && entry.Length > 0, "coop native proxy payload is present in the manifest ZIP");
                using var entryStream = entry!.Open();
                using var expectedFile = File.Create(Path.Combine(testRoot, "expected-WINMM.dll"));
                entryStream.CopyTo(expectedFile);
            }
            var expectedWinmm = File.ReadAllBytes(Path.Combine(testRoot, "expected-WINMM.dll"));
            var dinputBeforeCoop = System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(dinputPath));
            var slotBeforeCoop = System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(slotPath));

            engine.SetModDesired(coopRecord.Id, true);
            var coopPlan = engine.CurrentPlan;
            Check(coopPlan.Blockers.Count == 0, "enabled coop on current 3-mod baseline has no blockers: " + string.Join(" | ", coopPlan.Blockers));
            Check(coopPlan.Files.Count == 109 && coopPlan.PendingWrites == 1 && coopPlan.PendingRemovals == 0,
                "enabling coop adds exactly one managed file to the 108-file plan");
            Check(coopPlan.Files.Single(f => f.RelativePath.Equals("WINMM.dll", StringComparison.OrdinalIgnoreCase)).OwnerModId == coopRecord.Id,
                "WINMM.dll is owned by the coop mod");
            var coopApply = await engine.ApplyCurrentDesiredAsync();
            Check(coopApply.Success, "coop WINMM entry applies cleanly: " + coopApply.Message);
            Check(File.Exists(winmmPath) && File.ReadAllBytes(winmmPath).SequenceEqual(expectedWinmm),
                "materialized WINMM.dll equals the package payload");
            Check(engine.State.Applied!.Files.Count == 109 &&
                  engine.State.Applied.Files.Any(f => f.RelativePath.Equals("WINMM.dll", StringComparison.OrdinalIgnoreCase) && f.OwnerModId == coopRecord.Id),
                "ledger has 109 files including coop-owned WINMM.dll");
            Check(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(dinputPath)).SequenceEqual(dinputBeforeCoop) &&
                  System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(slotPath)).SequenceEqual(slotBeforeCoop),
                "enabling coop leaves DINPUT8.dll and seori_slot.dat byte-identical");
            // The preceding toggle disabled Seori, so Playable owns both files again.
            Check(engine.State.Applied.Files.Any(f => f.RelativePath.Equals("DINPUT8.dll", StringComparison.OrdinalIgnoreCase) && f.OwnerModId == playableId) &&
                  engine.State.Applied.Files.Any(f => f.RelativePath.Equals("Assets/seori_slot.dat", StringComparison.OrdinalIgnoreCase) && f.OwnerModId == playableId),
                "existing Playable ownership of DINPUT8.dll and seori_slot.dat is preserved when coop is enabled");

            engine.SetModDesired(coopRecord.Id, false);
            coopPlan = engine.CurrentPlan;
            Check(coopPlan.Blockers.Count == 0 && coopPlan.PendingWrites == 0 && coopPlan.PendingRemovals == 1,
                "disabling coop plans removal of only WINMM.dll");
            var coopOff = await engine.ApplyCurrentDesiredAsync();
            Check(coopOff.Success, "disabling coop removes WINMM.dll cleanly: " + coopOff.Message);
            Check(!File.Exists(winmmPath) && engine.State.Applied!.Files.Count == 108,
                "after coop disable: WINMM.dll removed and 108 original files remain");
            Check(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(dinputPath)).SequenceEqual(dinputBeforeCoop) &&
                  System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(slotPath)).SequenceEqual(slotBeforeCoop),
                "disabling coop leaves DINPUT8.dll and seori_slot.dat unchanged");

            // An unmanaged file at the same target must block both planning and apply, never be overwritten.
            var externalWinmm = System.Text.Encoding.UTF8.GetBytes("external winmm must survive");
            File.WriteAllBytes(winmmPath, externalWinmm);
            engine.SetModDesired(coopRecord.Id, true);
            coopPlan = engine.CurrentPlan;
            Check(coopPlan.Blockers.Any(x => x.Contains("WINMM.dll", StringComparison.OrdinalIgnoreCase) || x.Contains("占用", StringComparison.Ordinal)),
                "external unmanaged WINMM.dll produces a plan blocker");
            var blockedCoopApply = await engine.ApplyCurrentDesiredAsync();
            Check(!blockedCoopApply.Success, "apply refuses to overwrite an external unmanaged WINMM.dll");
            Check(File.ReadAllBytes(winmmPath).SequenceEqual(externalWinmm), "external WINMM.dll contents remain untouched after blocked apply");
            File.Delete(winmmPath);
            var coopReapply = await engine.ApplyCurrentDesiredAsync();
            Check(coopReapply.Success, "removing the external WINMM.dll allows coop apply again");
            engine.SetModDesired(coopRecord.Id, false);
            var coopCleanup = await engine.ApplyCurrentDesiredAsync();
            Check(coopCleanup.Success && !File.Exists(winmmPath) && engine.State.Applied!.Files.Count == 108,
                "coop test leaves the baseline applied state at 108 files without WINMM.dll");

            var finalRestore = await engine.RestoreAllAsync();
            Check(finalRestore.Success && (engine.State.Applied is null || engine.State.Applied.Files.Count == 0), "restore after Seori unlocker test is clean");
            Check(File.ReadAllBytes(originals.Image0DatPath).SequenceEqual(originals.Image0Dat), "@image0.dat untouched by Seori unlocker");

            // Validate JSONL log shape and key events.
            log.Dispose();
            var logLines = File.ReadAllLines(log.JsonlPath);
            Check(logLines.Length > 30, $"JSONL log has substantial entries ({logLines.Length})");
            var events = new HashSet<string>();
            foreach (var line in logLines)
            {
                using var doc = JsonDocument.Parse(line);
                var root = doc.RootElement;
                var hasTs = root.TryGetProperty("tsUtc", out _);
                var hasSeq = root.TryGetProperty("seq", out _);
                var hasEvent = root.TryGetProperty("event", out var ev);
                Check(hasTs && hasSeq && hasEvent, "each log line has tsUtc/seq/event", record: false);
                if (!hasEvent) throw new InvalidOperationException("log record missing event");
                events.Add(ev.GetString() ?? "");
            }
            foreach (var ev in new[] { "log.start", "package.imported", "plan.computed", "apply.begin", "apply.file.staged", "apply.journal.prepared", "apply.rollback.begin", "apply.rollback.done", "apply.commit", "drift.file", "restore.requested", "log.end" })
                Check(events.Contains(ev), "log contains event " + ev);
            var badLines = logLines.Count(l => { try { using var _ = JsonDocument.Parse(l); return false; } catch { return true; } });
            Check(badLines == 0, "every JSONL line parses as JSON");
            Check(events.Count >= 20, $"log has broad event coverage ({events.Count} distinct events)");

            Console.WriteLine();
            Console.WriteLine($"ALL SELFTESTS PASSED: {_assertionCount} assertions, {Passed.Count} recorded checks");
            foreach (var s in Passed) Console.WriteLine("  PASS " + s);
            try { Directory.Delete(testRoot, true); Console.WriteLine("temporary sandbox cleaned: " + testRoot); } catch (Exception ex) { Console.WriteLine("cleanup warning: " + ex.Message); }
            return 0;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine("SELFTEST FAILED: " + ex);
            try { log.Error("selftest.failed", ex.Message, ex); log.Dispose(); } catch { }
            Console.Error.WriteLine("Sandbox kept for inspection: " + testRoot);
            Console.Error.WriteLine("Log: " + log.JsonlPath);
            return 1;
        }
    }

    private static async Task<int> RunRealPreflightAsync()
    {
        var workspace = WorkspacePaths.Discover();
        using var log = new LogManager(workspace.LogsDirectory, "preflight");
        var engine = new ManagerEngine(workspace, log);
        Console.WriteLine("REAL PREFLIGHT — read/initialize only; no mod files will be installed");
        Console.WriteLine("workspace: " + workspace.RootPath);
        Console.WriteLine("log: " + log.JsonlPath);
        try
        {
            await engine.InitializeAsync();
            Console.WriteLine("game: " + (engine.Game?.RootPath ?? "<not found>"));
            Console.WriteLine("build: " + (engine.Game?.BuildId ?? "<unknown>"));
            Console.WriteLine("exe sha256: " + (engine.Game?.ExecutableSha256 ?? "<unknown>"));
            Console.WriteLine("catalog: " + engine.State.Catalog.Count);
            foreach (var m in engine.State.Catalog) Console.WriteLine($"  {m.Id}: {m.Name} v{m.Version}, {m.FileCount} files, sha={m.Sha256[..12]}…");
            Console.WriteLine("desired enabled: " + string.Join(", ", engine.State.Desired.EnabledModIds));
            Console.WriteLine("applied files: " + (engine.State.Applied?.Files.Count ?? 0));
            Console.WriteLine("plan: " + engine.CurrentPlan.SummaryShort());
            Console.WriteLine("blockers: " + string.Join(" | ", engine.CurrentPlan.Blockers));
            log.WriteSummary("preflight", new
            {
                ok = engine.Game is not null && engine.State.Catalog.Count == 3,
                game = engine.Game, catalog = engine.State.Catalog.Count, desired = engine.State.Desired,
                appliedFiles = engine.State.Applied?.Files.Count ?? 0, plan = engine.CurrentPlan.SummaryShort(), blockers = engine.CurrentPlan.Blockers,
            });
            return engine.Game is not null && engine.State.Catalog.Count >= 3 ? 0 : 1;
        }
        catch (Exception ex)
        {
            log.Error("preflight.failed", "真实环境预检失败", ex);
            Console.Error.WriteLine(ex);
            return 1;
        }
    }

    private static async Task<int> RunImportSeoriUnlockerAsync()
    {
        var workspace = WorkspacePaths.Discover();
        using var log = new LogManager(workspace.LogsDirectory, "unlocker-import");
        var engine = new ManagerEngine(workspace, log);
        Console.WriteLine("IMPORT SEORI UNLOCKER — writes the manager library/state only, does not apply to the game");
        Console.WriteLine("workspace: " + workspace.RootPath);
        Console.WriteLine("log: " + log.JsonlPath);
        try
        {
            await engine.InitializeAsync();
            if (engine.Game is null) { Console.Error.WriteLine("game not found"); return 1; }
            if (!engine.State.Catalog.Any(m => m.Kind == ModKinds.PlayableOverhaul && m.Version == "2.3.2"))
            {
                Console.Error.WriteLine("Playable Ayane 2.3.2 is not in the catalog; import it first."); return 1;
            }
            // Drop the superseded DDX1 costume prototype (if still in the catalog);
            // its source package is no longer part of the mod library.
            var stale = engine.State.Catalog.Where(m => m.Kind == ModKinds.SeoriCostume).ToList();
            foreach (var old in stale)
            {
                engine.State.Catalog.Remove(old);
                engine.State.Desired.EnabledModIds.RemoveAll(id => id.Equals(old.Id, StringComparison.OrdinalIgnoreCase));
                Console.WriteLine("removed obsolete catalog entry: " + old.Id);
            }
            // Updating an already-imported manifest package: drop the old catalog record
            // (same id) before importing this rebuilt unlocker. Desired stays unchanged.
            var previousUnlockers = engine.State.Catalog.Where(m => m.Kind == ModKinds.SeoriModeUnlocker).ToList();
            foreach (var old in previousUnlockers)
            {
                engine.State.Catalog.Remove(old);
                Console.WriteLine("removed previous unlocker catalog record for update: " + old.Id + " " + old.Version);
            }
            var zip = Path.Combine(workspace.RootPath, "mods", "seori-mode-unlocker", "dist", "Seori Mode Unlocker 0.1.0 proto.zip");
            if (!File.Exists(zip)) { Console.Error.WriteLine("unlocker zip missing: " + zip); return 1; }
            var outcome = await engine.ImportArchiveAsync(zip);
            Console.WriteLine("import: success=" + outcome.Success + ", duplicate=" + outcome.Duplicate + ", message=" + outcome.Message);
            if (!outcome.Success || outcome.Record is null) return 1;
            var rec = engine.State.Catalog.First(m => m.Kind == ModKinds.SeoriModeUnlocker);
            var playable = engine.State.Catalog.First(m => m.Kind == ModKinds.PlayableOverhaul);
            engine.SetModDesired(playable.Id, true);
            engine.SetModDesired(rec.Id, true);
            var plan = engine.CurrentPlan;
            Console.WriteLine("catalog: " + engine.State.Catalog.Count + "; kinds: " + string.Join(", ", engine.State.Catalog.Select(m => m.Kind + "/" + m.Version)));
            Console.WriteLine("desired enabled: " + string.Join(", ", engine.State.Desired.EnabledModIds));
            Console.WriteLine("applied files: " + (engine.State.Applied?.Files.Count ?? 0));
            Console.WriteLine("plan: " + plan.SummaryShort());
            Console.WriteLine("patches: " + string.Join(", ", plan.Patches.Select(x => $"slot{x.Slot}:{x.ModId}")));
            Console.WriteLine("blockers: " + (plan.Blockers.Count == 0 ? "<none>" : string.Join(" | ", plan.Blockers)));
            Console.WriteLine("warnings: " + (plan.Warnings.Count == 0 ? "<none>" : string.Join(" | ", plan.Warnings)));
            Console.WriteLine("pending writes/removals: " + plan.PendingWrites + "/" + plan.PendingRemovals);
            var modulePathsOk = plan.Files.Any(f => f.OwnerModId == rec.Id && f.RelativePath == "DINPUT8.dll") &&
                                plan.Files.Any(f => f.OwnerModId == rec.Id && f.RelativePath == "Assets/seori_slot.dat" && f.SourceKind == "zip-patch");
            // On a fresh 4-file Replace-only game the two modules account for their share of a
            // 104-file pending plan; when the previous 108-file unlocker state is already
            // applied only the two newly patched files are pending.
            var expectedPending = (plan.PendingWrites == 104 || plan.PendingWrites == 2) && plan.PendingRemovals == 0;
            log.WriteSummary("seori.unlocker.import", new
            {
                ok = plan.Blockers.Count == 0 && expectedPending && plan.Patches.Count == 2 && modulePathsOk,
                record = new { rec.Id, rec.Version, rec.Kind, rec.FileCount, rec.Manifest }, plan = plan.SummaryShort(),
                patches = plan.Patches, blockers = plan.Blockers, warnings = plan.Warnings,
                pendingWrites = plan.PendingWrites, pendingRemovals = plan.PendingRemovals,
            });
            return plan.Blockers.Count == 0 && expectedPending && plan.Patches.Count == 2 && modulePathsOk ? 0 : 1;
        }
        catch (Exception ex)
        {
            log.Error("seori.unlocker.import.failed", ex.Message, ex);
            Console.Error.WriteLine(ex);
            return 1;
        }
    }

    private static void TestPathSafety()
    {
        Check(PathSafety.TryNormalizeRelativeFile("Assets/Sounds/Japanese/3874080089.bnk", out var norm, out _) && norm == "Assets/Sounds/Japanese/3874080089.bnk", "safe path normalizes");
        Check(!PathSafety.TryNormalizeRelativeFile("../evil.txt", out _, out _), "rejects .. parent traversal");
        Check(!PathSafety.TryNormalizeRelativeFile("/absolute.txt", out _, out _), "rejects rooted path");
        Check(!PathSafety.TryNormalizeRelativeFile("C:\\evil.txt", out _, out _), "rejects drive path");
        Check(!PathSafety.TryNormalizeRelativeFile("Assets/NUL.txt", out _, out _), "rejects reserved device name");
        Check(!PathSafety.TryNormalizeRelativeFile("Assets/bad:stream", out _, out _), "rejects ADS colon");
        Check(CollisionPatchDefinition.Blob.Length == 5616 && HashUtil.Md5Hex(CollisionPatchDefinition.Blob) == CollisionPatchDefinition.TargetBlobMd5, "embedded collision blob length/MD5 verified");
    }

    private static string Md5File(string path) => Convert.ToHexString(System.Security.Cryptography.MD5.HashData(File.ReadAllBytes(path))).ToLowerInvariant();

    private static string ReadLogText(string path)
    {
        using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        using var sr = new StreamReader(fs, Encoding.UTF8, true);
        return sr.ReadToEnd();
    }

    private sealed class FakeOriginals
    {
        public string AssetDatabasePath { get; set; } = "";
        public string VoicePath { get; set; } = "";
        public string MoviePath { get; set; } = "";
        public string SoundPath { get; set; } = "";
        public string Image0DatPath { get; set; } = "";
        public string Image0CsvPath { get; set; } = "";
        public string Patch0CsvPath { get; set; } = "";
        public string Patch1CsvPath { get; set; } = "";
        public byte[] AssetDatabase { get; set; } = Array.Empty<byte>();
        public byte[] Voice { get; set; } = Array.Empty<byte>();
        public byte[] Movie { get; set; } = Array.Empty<byte>();
        public byte[] Sound { get; set; } = Array.Empty<byte>();
        public byte[] Image0Dat { get; set; } = Array.Empty<byte>();
        public byte[] Image0Csv { get; set; } = Array.Empty<byte>();
        public byte[] Patch0Csv { get; set; } = Array.Empty<byte>();
        public byte[] Patch1Csv { get; set; } = Array.Empty<byte>();
    }

    private static async Task<FakeOriginals> PrepareFakeGameAsync(string gameRoot)
    {
        var assets = Path.Combine(gameRoot, "Assets");
        var jp = Path.Combine(assets, "Sounds", "Japanese");
        var movies = Path.Combine(assets, "Movies");
        Directory.CreateDirectory(jp);
        Directory.CreateDirectory(movies);
        var rng = new Random(20261224);
        byte[] Rand(int n) { var b = new byte[n]; rng.NextBytes(b); return b; }
        async Task<byte[]> WriteAsync(string path, byte[] bytes)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            await File.WriteAllBytesAsync(path, bytes);
            return bytes;
        }
        var o = new FakeOriginals();
        o.AssetDatabasePath = Path.Combine(assets, "AssetDatabase.dat");
        o.AssetDatabase = await WriteAsync(o.AssetDatabasePath, Rand(96 * 1024));
        o.VoicePath = Path.Combine(jp, "3874080089.bnk");
        o.Voice = await WriteAsync(o.VoicePath, Rand(64 * 1024));
        o.MoviePath = Path.Combine(movies, "49989ea7-482b82d8-18a6f38d-bdc2eeea.msd");
        o.Movie = await WriteAsync(o.MoviePath, Rand(80 * 1024));
        o.SoundPath = Path.Combine(jp, "1887787492.bnk");
        o.Sound = await WriteAsync(o.SoundPath, Rand(48 * 1024));

        o.Image0CsvPath = Path.Combine(assets, "@image0.csv");
        var csv = "header,2,0,\r\n" +
                  CollisionPatchDefinition.TargetStoragePath + ",23668810112,58588,58588,5364,1,25/1/22/,dynajoint.bin/0/34/58554/0/,\r\n" +
                  "Assets/Files/a/a/a/aaaaaaaa-aaaaaaaa-aaaaaaaa-aaaaaaaa/asset.bin,100,20,20,8,1,1/1/10/,dummy.bin/0/10/10/0/,\r\n";
        o.Image0Csv = await WriteAsync(o.Image0CsvPath, Encoding.UTF8.GetBytes(csv));
        o.Image0DatPath = Path.Combine(assets, "@image0.dat");
        o.Image0Dat = await WriteAsync(o.Image0DatPath, Rand(4096));

        o.Patch0CsvPath = Path.Combine(assets, "@patch_image0.csv");
        o.Patch1CsvPath = Path.Combine(assets, "@patch_image1.csv");
        o.Patch0Csv = await WriteAsync(o.Patch0CsvPath, Encoding.UTF8.GetBytes("header,2,0,\r\n"));
        o.Patch1Csv = await WriteAsync(o.Patch1CsvPath, Encoding.UTF8.GetBytes("header,2,0,\r\n"));
        await WriteAsync(Path.Combine(assets, "@patch_image0.dat"), new byte[] { 1, 2, 3, 4 });
        await WriteAsync(Path.Combine(assets, "@patch_image1.dat"), new byte[] { 5, 6, 7, 8 });
        return o;
    }

    private static void Check(bool condition, string description, bool record = true)
    {
        _assertionCount++;
        if (!condition)
        {
            Passed.Add("FAILED: " + description);
            throw new InvalidOperationException("CHECK FAILED: " + description);
        }
        if (record) Passed.Add(description);
    }
}
