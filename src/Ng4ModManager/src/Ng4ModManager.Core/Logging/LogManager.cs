using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace Ng4ModManager.Core.Logging;

/// <summary>
/// Durable, structured logging. Every session gets a JSONL file that can be
/// inspected programmatically and a matching human-readable text file.
/// </summary>
public sealed class LogManager : IDisposable
{
    private readonly object _gate = new();
    private readonly StreamWriter _json;
    private readonly StreamWriter _text;
    private readonly Queue<string> _recent = new();
    private readonly string _component;
    private long _seq;
    private bool _disposed;

    public string SessionId { get; }
    public string LogDirectory { get; }
    public string JsonlPath { get; }
    public string TextPath { get; }
    public DateTimeOffset StartedAt { get; } = DateTimeOffset.Now;

    public event Action<string>? RecentLineWritten;

    public IReadOnlyList<string> GetRecentLines()
    {
        lock (_gate) return _recent.ToArray();
    }

    public LogManager(string logDirectory, string component = "app")
    {
        LogDirectory = Path.GetFullPath(logDirectory);
        Directory.CreateDirectory(LogDirectory);
        _component = component;

        var stamp = DateTime.Now.ToString("yyyyMMdd-HHmmss");
        var suffix = Guid.NewGuid().ToString("N")[..5];
        SessionId = $"{stamp}-{suffix}";
        JsonlPath = Path.Combine(LogDirectory, $"session-{SessionId}.jsonl");
        TextPath = Path.Combine(LogDirectory, $"session-{SessionId}.log");

        var utf8 = new UTF8Encoding(false);
        _json = new StreamWriter(new FileStream(JsonlPath, FileMode.CreateNew, FileAccess.Write, FileShare.ReadWrite), utf8, 65536) { AutoFlush = true };
        _text = new StreamWriter(new FileStream(TextPath, FileMode.CreateNew, FileAccess.Write, FileShare.ReadWrite), utf8, 65536) { AutoFlush = true };

        var pointer = new
        {
            sessionId = SessionId,
            jsonl = Path.GetFileName(JsonlPath),
            text = Path.GetFileName(TextPath),
            startedAt = StartedAt.ToString("O"),
            component,
        };
        try { JsonDefaults.WriteAtomic(Path.Combine(LogDirectory, "latest-session.json"), pointer); } catch { /* logs remain usable */ }

        Info("log.start", "日志会话已开始", new { sessionId = SessionId, component, jsonl = JsonlPath, text = TextPath });
    }

    public void Debug(string evt, string message, object? data = null) => Write("DEBUG", evt, message, data, null);
    public void Info(string evt, string message, object? data = null) => Write("INFO", evt, message, data, null);
    public void Warn(string evt, string message, object? data = null) => Write("WARN", evt, message, data, null);
    public void Error(string evt, string message, Exception? ex = null, object? data = null) => Write("ERROR", evt, message, data, ex);

    private void Write(string level, string evt, string message, object? data, Exception? ex)
    {
        string recent;
        lock (_gate)
        {
            if (_disposed) return;
            var now = DateTimeOffset.Now;
            var seq = ++_seq;
            var exceptionText = ex is null ? null : $"{ex.GetType().FullName}: {ex.Message}\n{ex.StackTrace}";
            var record = new JsonLogRecord
            {
                Time = now.ToString("yyyy-MM-ddTHH:mm:ss.fffzzz"),
                TsUtc = now.UtcDateTime.ToString("yyyy-MM-ddTHH:mm:ss.fffZ"),
                Seq = seq,
                Level = level,
                Component = _component,
                Session = SessionId,
                Event = evt,
                Message = message,
                Data = data is null ? null : SafeJsonValue(data),
                Exception = exceptionText,
            };

            var jsonLine = JsonSerializer.Serialize(record, LogJsonOptions);
            _json.WriteLine(jsonLine);

            var dataText = data is null ? "" : " | " + Truncate(JsonDefaults.CompactJson(data), 2600);
            var textLine = $"{now:yyyy-MM-dd HH:mm:ss.fff zzz} {level,-5} #{seq,-5} {evt,-30} {message}{dataText}";
            if (exceptionText is not null) textLine += Environment.NewLine + exceptionText;
            _text.WriteLine(textLine);

            var levelTag = level == "ERROR" ? "错误  " : level == "WARN" ? "注意  " : "";
            recent = $"{now:HH:mm:ss}  {levelTag}{message}";
            if (recent.Length > 44) recent = recent[..41] + "...";
            _recent.Enqueue(recent);
            while (_recent.Count > 12) _recent.Dequeue();
        }

        try { RecentLineWritten?.Invoke(recent); } catch { /* UI subscriber errors must never break logging */ }
    }

    private static string Truncate(string value, int max) => value.Length <= max ? value : value[..max] + "…";

    private static object? SafeJsonValue(object data)
    {
        try
        {
            using var doc = JsonDocument.Parse(JsonDefaults.CompactJson(data));
            return doc.RootElement.Clone();
        }
        catch (Exception ex)
        {
            return new { serializationError = ex.Message, text = data.ToString() };
        }
    }

    public void WriteSummary(string name, object summary)
    {
        try
        {
            var path = Path.Combine(LogDirectory, $"session-{SessionId}.{name}.json");
            JsonDefaults.WriteAtomic(path, summary);
            Info("log.summary", "会话摘要已写入", new { path });
        }
        catch (Exception ex)
        {
            Error("log.summary.failed", "会话摘要写入失败", ex);
        }
    }

    public void Dispose()
    {
        lock (_gate)
        {
            if (_disposed) return;
            Write("INFO", "log.end", "日志会话结束", new { sessionId = SessionId, uptc = DateTimeOffset.UtcNow.ToString("O") }, null);
            _disposed = true;
            _json.Flush();
            _text.Flush();
            _json.Dispose();
            _text.Dispose();
        }
    }

    private static readonly JsonSerializerOptions LogJsonOptions = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        Encoder = System.Text.Encodings.Web.JavaScriptEncoder.UnsafeRelaxedJsonEscaping,
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
    };

    private sealed class JsonLogRecord
    {
        public string Time { get; set; } = "";
        public string TsUtc { get; set; } = "";
        public long Seq { get; set; }
        public string Level { get; set; } = "";
        public string Component { get; set; } = "";
        public string Session { get; set; } = "";
        public string Event { get; set; } = "";
        public string Message { get; set; } = "";
        public object? Data { get; set; }
        public string? Exception { get; set; }
    }
}
