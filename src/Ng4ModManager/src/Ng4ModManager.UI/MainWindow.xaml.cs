using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Threading;
using Microsoft.Win32;

namespace Ng4ModManager.UI;

public partial class MainWindow : Window
{
    private MainViewModel? _vm;
    private readonly DispatcherTimer _timer;
    private bool _syncingVoice;
    private bool _loaded;

    public MainWindow(MainViewModel viewModel)
    {
        InitializeComponent();
        _vm = viewModel;
        DataContext = viewModel;
        viewModel.AlertRequested += OnAlertRequested;
        viewModel.PropertyChanged += OnViewModelPropertyChanged;
        _timer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(2) };
        _timer.Tick += (_, _) => _vm?.PollGameState();
    }

    protected override void OnSourceInitialized(EventArgs e)
    {
        base.OnSourceInitialized(e);
        try
        {
            var hwnd = new WindowInteropHelper(this).Handle;
            var enabled = 1;
            DwmSetWindowAttribute(hwnd, 20, ref enabled, sizeof(int));
            DwmSetWindowAttribute(hwnd, 19, ref enabled, sizeof(int));
        }
        catch { /* dark title bar is cosmetic */ }
    }

    [DllImport("dwmapi.dll")]
    private static extern int DwmSetWindowAttribute(IntPtr hwnd, int attribute, ref int value, int size);

    private async void Window_Loaded(object sender, RoutedEventArgs e)
    {
        if (_vm is null) return;
        _loaded = true;
        _vm.LogUiEvent("ui.window.loaded", "主窗口已显示", new { screenWidth = SystemParameters.PrimaryScreenWidth, screenHeight = SystemParameters.PrimaryScreenHeight, dpi = VisualTreeHelper.GetDpi(this).PixelsPerDip });
        UpdateVoiceRadios();
        _timer.Start();
        await _vm.InitializeAsync();
        UpdateVoiceRadios();
    }

    private void Window_Closed(object? sender, EventArgs e)
    {
        _timer.Stop();
        if (_vm is not null)
        {
            _vm.LogUiEvent("ui.window.closed", "主窗口已关闭");
            _vm.AlertRequested -= OnAlertRequested;
            _vm.PropertyChanged -= OnViewModelPropertyChanged;
        }
    }

    private void Window_Closing(object? sender, CancelEventArgs e)
    {
        if (_vm?.IsBusy == true)
        {
            e.Cancel = true;
            MessageBox.Show(this, "正在处理文件，请等待本次应用、恢复或导入完成后再关闭窗口。\n\n如果在写入过程中强行结束进程，下次打开管理器时会根据事务日志恢复或续作。",
                "正在处理中", MessageBoxButton.OK, MessageBoxImage.Information);
        }
    }

    private void OnAlertRequested(string title, string message, bool isError)
    {
        try
        {
            MessageBox.Show(this, message, title, MessageBoxButton.OK, isError ? MessageBoxImage.Warning : MessageBoxImage.Information);
        }
        catch { /* if the window is going away, the log still has the result */ }
    }

    private void OnViewModelPropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(MainViewModel.VoiceChoiceIndex)) UpdateVoiceRadios();
    }

    private void UpdateVoiceRadios()
    {
        if (_vm is null) return;
        _syncingVoice = true;
        try
        {
            VoiceAutoRadio.IsChecked = _vm.VoiceChoiceIndex == 0;
            VoicePlayableRadio.IsChecked = _vm.VoiceChoiceIndex == 1;
            VoiceStandaloneRadio.IsChecked = _vm.VoiceChoiceIndex == 2;
        }
        finally { _syncingVoice = false; }
    }

    private void VoiceRadio_Checked(object sender, RoutedEventArgs e)
    {
        if (_syncingVoice || !_loaded || _vm is null) return;
        var index = ReferenceEquals(sender, VoicePlayableRadio) ? 1 : ReferenceEquals(sender, VoiceStandaloneRadio) ? 2 : 0;
        _vm.SetVoiceChoiceFromUi(index);
    }

    private void ModCheckBox_Click(object sender, RoutedEventArgs e)
    {
        if (_vm is null) return;
        if (sender is CheckBox { DataContext: ModItemVm item } cb)
            _vm.OnModDesiredChanged(item.Id, cb.IsChecked == true);
    }

    private async void ApplyButton_Click(object sender, RoutedEventArgs e)
    {
        if (_vm is not null) await _vm.ApplyAsync();
    }

    private async void ImportButton_Click(object sender, RoutedEventArgs e)
    {
        if (_vm is null || _vm.IsBusy) return;
        var dialog = new OpenFileDialog
        {
            Title = "导入已适配的 MOD 压缩包",
            Filter = "MOD 压缩包 (*.zip)|*.zip|所有文件 (*.*)|*.*",
            Multiselect = true,
            CheckFileExists = true,
        };
        if (dialog.ShowDialog(this) == true) await _vm.ImportFilesAsync(dialog.FileNames);
    }

    private async void LaunchButton_Click(object sender, RoutedEventArgs e)
    {
        if (_vm is not null) await _vm.LaunchAsync();
    }

    private void OpenGameFolderButton_Click(object sender, RoutedEventArgs e) => _vm?.OpenGameFolder();
    private void OpenLogButton_Click(object sender, RoutedEventArgs e) => _vm?.OpenLogFolder();
    private void RefreshButton_Click(object sender, RoutedEventArgs e) => _vm?.RefreshFromUi();

    private async void ChooseGameButton_Click(object sender, RoutedEventArgs e)
    {
        if (_vm is null || _vm.IsBusy) return;
        var dialog = new OpenFolderDialog
        {
            Title = "选择忍者龙剑传4的游戏文件夹（含 NINJAGAIDEN4-Steam.exe）",
            Multiselect = false,
        };
        if (dialog.ShowDialog(this) == true) await _vm.SwitchGameAsync(dialog.FolderName);
    }

    private async void RestoreButton_Click(object sender, RoutedEventArgs e)
    {
        if (_vm is null || _vm.IsBusy) return;
        var answer = MessageBox.Show(this,
            "恢复原始文件会把所有由管理器写入或覆盖的文件还原，并清空当前勾选。\n\n" +
            "只使用管理器账本和快照；如果发现文件被外部改动，会用快照强制恢复。\n" +
            "如果另有 MOD 改过同一文件，也会被还原成添加本管理器之前的状态。\n\n" +
            "确定要继续吗？",
            "恢复原始文件", MessageBoxButton.YesNo, MessageBoxImage.Warning, MessageBoxResult.No);
        if (answer == MessageBoxResult.Yes) await _vm.RestoreAllConfirmedAsync();
    }

    private void Window_DragOver(object sender, DragEventArgs e)
    {
        e.Effects = e.Data.GetDataPresent(DataFormats.FileDrop) ? DragDropEffects.Copy : DragDropEffects.None;
        e.Handled = true;
    }

    private async void Window_Drop(object sender, DragEventArgs e)
    {
        if (_vm is null || _vm.IsBusy) return;
        if (e.Data.GetData(DataFormats.FileDrop) is not string[] paths) return;
        var files = new List<string>();
        foreach (var p in paths)
        {
            try
            {
                if (File.Exists(p) && p.EndsWith(".zip", StringComparison.OrdinalIgnoreCase)) files.Add(p);
                else if (Directory.Exists(p)) files.AddRange(Directory.GetFiles(p, "*.zip", SearchOption.TopDirectoryOnly));
            }
            catch { /* ignore unreadable dropped paths */ }
        }
        if (files.Count == 0)
        {
            _vm.LogUiEvent("ui.drop.unsupported", "拖入的内容没有 ZIP 文件", new { paths });
            MessageBox.Show(this, "请拖入已适配的 ZIP 文件（或包含 ZIP 的文件夹）。基础版仅支持已核实的三个安装包。", "没有可导入的 ZIP", MessageBoxButton.OK, MessageBoxImage.Information);
            return;
        }
        _vm.LogUiEvent("ui.drop", "用户把 ZIP 拖入窗口", new { files });
        await _vm.ImportFilesAsync(files);
    }
}
