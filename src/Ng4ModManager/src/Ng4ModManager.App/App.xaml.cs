using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Principal;
using System.Threading;
using System.Windows;
using System.Windows.Threading;
using Ng4ModManager.Core;
using Ng4ModManager.Core.Logging;
using Ng4ModManager.Core.Services;
using Ng4ModManager.UI;

namespace Ng4ModManager.App;

public partial class App : Application
{
    private Mutex? _mutex;
    private LogManager? _log;
    private ManagerEngine? _engine;
    private MainViewModel? _viewModel;

    protected override void OnStartup(StartupEventArgs e)
    {
        base.OnStartup(e);
        _mutex = new Mutex(true, @"Local\Ng4ModManager.SingleInstance", out var createdNew);
        if (!createdNew)
        {
            _mutex.Dispose();
            _mutex = null;
            MessageBox.Show("忍龙4 MOD 管理器已经在运行。请切换到已打开的窗口。", "忍龙4 MOD 管理器", MessageBoxButton.OK, MessageBoxImage.Information);
            Shutdown(0);
            return;
        }

        try
        {
            var paths = WorkspacePaths.Discover();
            _log = new LogManager(paths.LogsDirectory, "app");
            var version = Assembly.GetExecutingAssembly().GetName().Version?.ToString() ?? "0.1.0";
            bool isAdmin;
            try { isAdmin = new WindowsPrincipal(WindowsIdentity.GetCurrent()).IsInRole(WindowsBuiltInRole.Administrator); }
            catch { isAdmin = false; }
            _log.Info("app.start", "应用启动", new
            {
                version,
                sessionId = _log.SessionId,
                os = RuntimeInformation.OSDescription,
                framework = RuntimeInformation.FrameworkDescription,
                processId = Environment.ProcessId,
                is64BitProcess = Environment.Is64BitProcess,
                isAdministrator = isAdmin,
                commandLine = Environment.GetCommandLineArgs(),
                baseDirectory = AppContext.BaseDirectory,
                currentDirectory = Environment.CurrentDirectory,
                workspaceRoot = paths.RootPath,
                logDirectory = paths.LogsDirectory,
                jsonlPath = _log.JsonlPath,
                textPath = _log.TextPath,
                culture = Thread.CurrentThread.CurrentUICulture.Name,
                machine = Environment.MachineName,
                user = Environment.UserName,
            });

            DispatcherUnhandledException += OnDispatcherUnhandledException;
            AppDomain.CurrentDomain.UnhandledException += (_, args) =>
            {
                var ex = args.ExceptionObject as Exception;
                _log?.Error("exception.appdomain.unhandled", "未处理的 AppDomain 异常", ex, new { args.IsTerminating });
            };
            TaskScheduler.UnobservedTaskException += (_, args) =>
            {
                _log?.Error("exception.task.unobserved", "未观察到的后台任务异常", args.Exception);
                args.SetObserved();
            };

            _engine = new ManagerEngine(paths, _log);
            _viewModel = new MainViewModel(_engine, _log);
            var window = new MainWindow(_viewModel);
            MainWindow = window;
            window.Show();
        }
        catch (Exception ex)
        {
            _log?.Error("app.start.failed", "应用启动失败", ex);
            if (_log is null)
                MessageBox.Show("应用启动失败：" + ex.Message, "忍龙4 MOD 管理器", MessageBoxButton.OK, MessageBoxImage.Error);
            Shutdown(2);
        }
    }

    private void OnDispatcherUnhandledException(object sender, DispatcherUnhandledExceptionEventArgs e)
    {
        _log?.Error("exception.ui.unhandled", "界面线程未处理异常", e.Exception);
        try
        {
            MessageBox.Show("界面发生了异常，已写入日志：\n" + e.Exception.Message + "\n\n可以关闭并重新打开管理器；日志目录已保留。",
                "忍龙4 MOD 管理器", MessageBoxButton.OK, MessageBoxImage.Error);
        }
        catch { /* ignore */ }
        e.Handled = true;
    }

    protected override void OnExit(ExitEventArgs e)
    {
        try
        {
            _viewModel?.Dispose();
            if (_log is not null && _viewModel is not null)
            {
                try { _log.WriteSummary("exit", _viewModel.BuildSummary()); }
                catch (Exception ex) { _log.Error("app.exit.summary.failed", "写入退出摘要失败", ex); }
                _log.Info("app.exit", "应用退出", new { exitCode = e.ApplicationExitCode, uptimeSeconds = (DateTimeOffset.Now - _log.StartedAt).TotalSeconds });
            }
        }
        finally
        {
            try { _log?.Dispose(); } catch { /* ignore */ }
            try { if (_mutex is not null) { _mutex.ReleaseMutex(); _mutex.Dispose(); } } catch { /* ignore */ }
        }
        base.OnExit(e);
    }
}
