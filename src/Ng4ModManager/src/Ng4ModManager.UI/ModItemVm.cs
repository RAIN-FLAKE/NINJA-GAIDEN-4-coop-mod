using System.ComponentModel;
using System.Runtime.CompilerServices;
using System.Windows;
using System.Windows.Media;
using Ng4ModManager.Core.Models;

namespace Ng4ModManager.UI;

public abstract class BindableBase : INotifyPropertyChanged
{
    public event PropertyChangedEventHandler? PropertyChanged;

    protected bool Set<T>(ref T field, T value, [CallerMemberName] string? propertyName = null)
    {
        if (EqualityComparer<T>.Default.Equals(field, value)) return false;
        field = value;
        OnPropertyChanged(propertyName);
        return true;
    }

    protected void OnPropertyChanged([CallerMemberName] string? propertyName = null) =>
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(propertyName));
}

public static class UiBrushes
{
    public static Brush Hex(string hex)
    {
        var c = (Color)ColorConverter.ConvertFromString(hex)!;
        var b = new SolidColorBrush(c);
        b.Freeze();
        return b;
    }
}

public sealed class ModItemVm : BindableBase
{
    private bool _desired;
    private bool _canToggle = true;
    private string _statusText = "未启用";
    private string _note = "";
    private Brush _statusBackground = UiBrushes.Hex("#141C27");
    private Brush _statusForeground = UiBrushes.Hex("#9CAEC3");
    private Brush _statusBorder = UiBrushes.Hex("#273548");

    public string Id { get; }
    public string Name { get; }
    public string Author { get; }
    public string Version { get; }
    public string Kind { get; }
    public string Subtitle { get; }
    public string Summary { get; }
    public string DetailDescription { get; }
    public string TypeLabel { get; }
    public string TagsLabel { get; }
    public string FileFacts { get; }
    public string SourceUrl { get; }

    public bool Desired { get => _desired; set => Set(ref _desired, value); }
    public bool CanToggle { get => _canToggle; set => Set(ref _canToggle, value); }
    public string StatusText { get => _statusText; private set => Set(ref _statusText, value); }
    public string Note
    {
        get => _note;
        private set { if (Set(ref _note, value)) OnPropertyChanged(nameof(NoteVisibility)); }
    }
    public Visibility NoteVisibility => string.IsNullOrWhiteSpace(Note) ? Visibility.Collapsed : Visibility.Visible;
    public Brush StatusBackground { get => _statusBackground; private set => Set(ref _statusBackground, value); }
    public Brush StatusForeground { get => _statusForeground; private set => Set(ref _statusForeground, value); }
    public Brush StatusBorder { get => _statusBorder; private set => Set(ref _statusBorder, value); }

    public ModItemVm(ModRecord rec)
    {
        Id = rec.Id;
        Name = rec.Name;
        Author = rec.Author;
        Version = rec.Version;
        Kind = rec.Kind;
        Subtitle = $"{rec.Author}  ·  v{rec.Version}  ·  {rec.FileCount} 个文件";
        Summary = rec.Kind switch
        {
            ModKinds.ReplaceYakumo => "用绫音替换八云的模型、动作和过场；附碰撞覆盖，不改写 @image0.dat。",
            ModKinds.Voice => "把八云的日语语音银行换成绫音语音；与 Playable 同目标时只写入一份。",
            ModKinds.PlayableOverhaul => "新增独立可玩的绫音槽位，以及 Rouge Ninja、Boss 与完整音画内容。",
            ModKinds.SeoriCostume => "把八云“黑龙后裔”（DDX1）白色和服的外形绑定换成 Seori；必须搭配 Playable Ayane 2.3.2。",
            ModKinds.SeoriModeUnlocker => "给 DINPUT8.dll 打补丁放开 Seori 全模式选人并修训练场确认；再把 14 个待机键改指向 Ayane 逐武器待机动作。",
            ModKinds.SteamCoop => "联机基础验证入口：独立 WINMM 代理 + Insert 界面/流程原型；不接管 DINPUT8，暂未接入游戏菜单或战斗同步。",
            _ => rec.Description,
        };
        DetailDescription = rec.Description;
        TypeLabel = rec.Kind switch
        {
            ModKinds.ReplaceYakumo => "外观替换 · 补丁 + 碰撞覆盖",
            ModKinds.Voice => "语音银行 · 仅日语",
            ModKinds.PlayableOverhaul => "独立角色 · 完整 Overhaul",
            ModKinds.SeoriCostume => "服装替换 · 依赖 Playable Ayane",
            ModKinds.SeoriModeUnlocker => "多模式解锁器 · 依赖 Playable Ayane",
            ModKinds.SteamCoop => "联机基础验证 · 独立 WINMM 入口",
            _ => "未适配",
        };
        TagsLabel = string.Join("   /   ", rec.Tags ?? new List<string>());
        FileFacts = $"压缩包 {PlanResult.FormatBytes(rec.ArchiveSizeBytes)}  ·  展开 {PlanResult.FormatBytes(rec.UnpackedSizeBytes)}";
        SourceUrl = rec.SourcePath;
    }

    public void SetStatus(string text, string background, string foreground, string border)
    {
        StatusText = text;
        StatusBackground = UiBrushes.Hex(background);
        StatusForeground = UiBrushes.Hex(foreground);
        StatusBorder = UiBrushes.Hex(border);
    }

    public void SetNote(string note)
    {
        Note = note ?? "";
    }
}
