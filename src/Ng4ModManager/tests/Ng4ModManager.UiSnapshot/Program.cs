using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using Ng4ModManager.UI;
using Ng4ModManager.Core;
using Ng4ModManager.Core.Logging;
using Ng4ModManager.Core.Models;
using Ng4ModManager.Core.Services;

namespace Ng4ModManager.UiSnapshot;

internal static class Program
{
    [STAThread]
    private static int Main(string[] args)
    {
        var workspace = WorkspacePaths.Discover();
        var output = args.Length > 0 ? Path.GetFullPath(args[0]) : Path.Combine(workspace.RootPath, "artifacts", "ui-main.png");
        Directory.CreateDirectory(Path.GetDirectoryName(output)!);
        using var log = new LogManager(workspace.LogsDirectory, "ui-snapshot");
        Exception? failure = null;
        var app = new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
        SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(Dispatcher.CurrentDispatcher));
        var frame = new DispatcherFrame();
        Dispatcher.CurrentDispatcher.InvokeAsync(async () =>
        {
            try
            {
                var engine = new ManagerEngine(workspace, log);
                var vm = new MainViewModel(engine, log);
                var window = new MainWindow(vm);
                await vm.InitializeAsync();

                // Read-only snapshot: reflect the current desired state from the
                // workspace and show the new manifest-driven Seori prototype.
                vm.SelectedMod = vm.Mods.FirstOrDefault(m => m.Kind == ModKinds.SeoriModeUnlocker) ?? vm.Mods.FirstOrDefault();
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);

                var root = (FrameworkElement)window.Content;
                window.Content = null;
                root.DataContext = vm;
                var host = new Border
                {
                    Width = 1240, Height = 900, Background = UiBrushes.Hex("#070A0F"), Child = root,
                };
                host.Measure(new Size(1240, 900));
                host.Arrange(new Rect(0, 0, 1240, 900));
                host.UpdateLayout();
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);

                var bitmap = new RenderTargetBitmap(1240, 900, 96, 96, PixelFormats.Pbgra32);
                bitmap.Render(host);
                var encoder = new PngBitmapEncoder();
                encoder.Frames.Add(BitmapFrame.Create(bitmap));
                using (var fs = new FileStream(output, FileMode.Create, FileAccess.Write, FileShare.None)) encoder.Save(fs);
                log.Info("ui.snapshot.saved", "界面快照已保存", new
                {
                    output, width = 1240, height = 900, mods = vm.Mods.Count, selected = vm.SelectedMod?.Id,
                    applyLabel = vm.ApplyLabel, planSummary = vm.PlanSummary, planDetail = vm.PlanDetail, voiceSummary = vm.VoiceSummary,
                    blockers = engine.CurrentPlan.Blockers, desired = engine.State.Desired,
                });
                log.WriteSummary("snapshot", vm.BuildSummary());
                vm.Dispose();
                Console.WriteLine("UI SNAPSHOT: " + output);
                Console.WriteLine("ApplyLabel: " + vm.ApplyLabel);
                Console.WriteLine("PlanSummary: " + vm.PlanSummary);
                Console.WriteLine("Selected: " + vm.SelectedMod?.Name);
            }
            catch (Exception ex)
            {
                failure = ex;
                log.Error("ui.snapshot.failed", "界面快照失败", ex);
            }
            finally { frame.Continue = false; }
        }, DispatcherPriority.Normal);
        Dispatcher.PushFrame(frame);
        if (failure is not null)
        {
            Console.Error.WriteLine(failure);
            return 1;
        }
        return 0;
    }
}
