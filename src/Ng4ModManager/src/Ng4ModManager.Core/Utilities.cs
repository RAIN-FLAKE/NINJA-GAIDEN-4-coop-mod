using System.Buffers;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Encodings.Web;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace Ng4ModManager.Core;

public static class JsonDefaults
{
    public static readonly JsonSerializerOptions Compact = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        PropertyNameCaseInsensitive = true,
        WriteIndented = false,
        Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping,
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
    };

    public static readonly JsonSerializerOptions Pretty = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        PropertyNameCaseInsensitive = true,
        WriteIndented = true,
        Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping,
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
    };

    public static string CompactJson(object? value)
    {
        try { return JsonSerializer.Serialize(value, Compact); }
        catch (Exception ex) { return JsonSerializer.Serialize(new { serializationError = ex.Message, value = value?.ToString() }); }
    }

    public static async Task<T?> ReadAsync<T>(string path, CancellationToken ct = default)
    {
        await using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite, 65536, FileOptions.Asynchronous | FileOptions.SequentialScan);
        return await JsonSerializer.DeserializeAsync<T>(fs, Pretty, ct).ConfigureAwait(false);
    }

    public static T? Read<T>(string path) where T : class
    {
        using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
        return JsonSerializer.Deserialize<T>(fs, Pretty);
    }

    public static void WriteAtomic<T>(string path, T value)
    {
        var dir = Path.GetDirectoryName(path)!;
        Directory.CreateDirectory(dir);
        var tmp = Path.Combine(dir, "." + Path.GetFileName(path) + ".tmp-" + Guid.NewGuid().ToString("N"));
        try
        {
            var bytes = JsonSerializer.SerializeToUtf8Bytes(value, Pretty);
            using (var fs = new FileStream(tmp, FileMode.CreateNew, FileAccess.Write, FileShare.None, 65536, FileOptions.WriteThrough))
            {
                fs.Write(bytes);
                fs.Flush(flushToDisk: true);
            }
            File.Move(tmp, path, overwrite: true);
        }
        finally
        {
            try { if (File.Exists(tmp)) File.Delete(tmp); } catch { /* best effort */ }
        }
    }
}

public static class HashUtil
{
    public static async Task<string> Sha256FileAsync(string path, CancellationToken ct = default)
    {
        await using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, 1 << 20, FileOptions.Asynchronous | FileOptions.SequentialScan);
        using var sha = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        var buffer = ArrayPool<byte>.Shared.Rent(1 << 20);
        try
        {
            int read;
            while ((read = await fs.ReadAsync(buffer.AsMemory(0, buffer.Length), ct).ConfigureAwait(false)) > 0)
                sha.AppendData(buffer, 0, read);
            return Convert.ToHexString(sha.GetHashAndReset()).ToLowerInvariant();
        }
        finally { ArrayPool<byte>.Shared.Return(buffer); }
    }

    public static string Sha256File(string path) => Sha256FileAsync(path).GetAwaiter().GetResult();

    public static string Sha256Bytes(ReadOnlySpan<byte> bytes) => Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant();
    public static string Md5Hex(ReadOnlySpan<byte> bytes) => Convert.ToHexString(MD5.HashData(bytes)).ToLowerInvariant();
}

public static partial class PathSafety
{
    private static readonly HashSet<string> ReservedNames = new(StringComparer.OrdinalIgnoreCase)
    {
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9",
    };

    /// <summary>
    /// Normalizes an archive path to a safe game-relative path (forward slashes).
    /// </summary>
    public static bool TryNormalizeRelativeFile(string? raw, out string normalized, out string? error)
    {
        normalized = "";
        error = null;
        if (string.IsNullOrWhiteSpace(raw)) { error = "空路径"; return false; }
        if (raw.Contains('\0')) { error = "路径包含 NUL"; return false; }
        var p = raw.Replace('\\', '/');
        if (p.StartsWith('/') || Path.IsPathRooted(p) || p.Contains(':')) { error = "绝对路径或盘符路径"; return false; }
        if (p.IndexOfAny(new[] { '<', '>', '"', '|', '?', '*' }) >= 0) { error = "包含 Windows 非法文件名字符"; return false; }
        if (p.Any(c => c < 32)) { error = "包含控制字符"; return false; }
        var parts = p.Split('/');
        if (parts.Length == 0) { error = "空路径"; return false; }
        foreach (var part in parts)
        {
            if (part.Length == 0 || part == "." || part == "..") { error = "包含空路径段、. 或 .."; return false; }
            if (part.EndsWith('.') || part.EndsWith(' ')) { error = "路径段以点或空格结尾"; return false; }
            if (part.Length > 255) { error = "路径段过长"; return false; }
            var stem = part.Split('.')[0];
            if (ReservedNames.Contains(stem)) { error = "使用了 Windows 保留设备名"; return false; }
        }
        normalized = string.Join('/', parts);
        if (normalized.Length > 1024) { error = "路径总长过长"; return false; }
        return true;
    }

    public static string ToFullPath(string root, string relative)
    {
        if (!TryNormalizeRelativeFile(relative, out var norm, out var err))
            throw new InvalidOperationException("非法相对路径: " + err);
        var fullRoot = Path.GetFullPath(root);
        var full = Path.GetFullPath(Path.Combine(fullRoot, norm.Replace('/', Path.DirectorySeparatorChar)));
        var prefix = fullRoot.EndsWith(Path.DirectorySeparatorChar) ? fullRoot : fullRoot + Path.DirectorySeparatorChar;
        if (!full.StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
            throw new InvalidOperationException("路径逃出游戏根目录: " + relative);
        return full;
    }

    public static string RelativeToRoot(string root, string fullPath)
    {
        var fullRoot = Path.GetFullPath(root);
        var full = Path.GetFullPath(fullPath);
        if (!full.StartsWith(fullRoot + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
            throw new InvalidOperationException("路径不在根目录下: " + fullPath);
        return full[(fullRoot.Length + 1)..].Replace('\\', '/');
    }

    public static string NormalizeForCompare(string relative) => relative.Replace('\\', '/').TrimStart('/').ToLowerInvariant();
}

public static class NativeFile
{
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CreateHardLinkW(string lpFileName, string lpExistingFileName, IntPtr lpSecurityAttributes);

    public static bool TryCreateHardLink(string existingFile, string newLink, out string? error)
    {
        error = null;
        if (!OperatingSystem.IsWindows()) { error = "not Windows"; return false; }
        if (!CreateHardLinkW(newLink, existingFile, IntPtr.Zero))
        {
            error = Marshal.GetLastWin32Error().ToString();
            return false;
        }
        return true;
    }
}

public static class CollectionExtensions
{
    public static void AddRange<T>(this ICollection<T> target, IEnumerable<T> items)
    {
        foreach (var item in items) target.Add(item);
    }
}
