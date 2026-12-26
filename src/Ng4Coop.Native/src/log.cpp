#include "ng4coop/log.hpp"

#include <filesystem>
#include <mutex>
#include <sstream>
#include <vector>

namespace ng4coop {

namespace {
std::mutex g_logMutex;
HANDLE g_logHandle = INVALID_HANDLE_VALUE;
std::string g_component = "native";

std::wstring EnvValue(const wchar_t* name) {
    DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) return {};
    std::wstring value(needed, L'\0');
    DWORD written = GetEnvironmentVariableW(name, value.data(), needed);
    if (written == 0) return {};
    value.resize(written);
    return value;
}
} // namespace

std::wstring Utf8ToWide(const std::string& value) {
    if (value.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(needed, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), out.data(), needed);
    return out;
}

std::string WideToUtf8(const std::wstring& value) {
    if (value.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(needed, '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring GetModuleDirectory(HMODULE module) {
    std::wstring path(4096, L'\0');
    DWORD size = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    path.resize(size);
    std::filesystem::path p(path);
    return p.parent_path().wstring();
}

std::wstring ResolveDataDirectory(HMODULE module) {
    std::wstring fromEnv = EnvValue(L"NG4COOP_DATA_DIR");
    if (!fromEnv.empty()) return fromEnv;
    std::filesystem::path p = std::filesystem::path(GetModuleDirectory(module)) / L"Ng4Coop";
    std::error_code ec;
    std::filesystem::create_directories(p, ec);
    return p.wstring();
}

std::wstring ResolveLogFile(HMODULE module, const std::wstring& stem) {
    std::filesystem::path p = std::filesystem::path(ResolveDataDirectory(module)) / (stem + L".log");
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
    return p.wstring();
}

std::string LocalTimestamp() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char buf[64]{};
    snprintf(buf, sizeof(buf), "%04u-%02u-%02u %02u:%02u:%02u.%03u", st.wYear, st.wMonth, st.wDay,
             st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    return buf;
}

void LogOpen(const std::wstring& dataDirectory, const std::wstring& stem, const std::wstring& component) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (g_logHandle != INVALID_HANDLE_VALUE) {
        CloseHandle(g_logHandle);
        g_logHandle = INVALID_HANDLE_VALUE;
    }
    std::error_code ec;
    std::filesystem::create_directories(dataDirectory, ec);
    std::filesystem::path logPath = std::filesystem::path(dataDirectory) / (stem + L".log");
    g_logHandle = CreateFileW(logPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_logHandle == INVALID_HANDLE_VALUE) return;
    SetFilePointer(g_logHandle, 0, nullptr, FILE_END);
    g_component = WideToUtf8(component);
    const std::string line = "[" + LocalTimestamp() + "] [" + g_component + "] LOG_OPEN path=" + WideToUtf8(logPath) + "\r\n";
    DWORD written = 0;
    WriteFile(g_logHandle, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
}

void LogLine(const std::string& message) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (g_logHandle == INVALID_HANDLE_VALUE) return;
    // Write the raw UTF-8 message (callers may use Chinese); keep one line per call.
    std::string line = "[" + LocalTimestamp() + "] [" + g_component + "] " + message + "\r\n";
    DWORD written = 0;
    WriteFile(g_logHandle, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    FlushFileBuffers(g_logHandle);
}

void LogInfo(const std::string& message) { LogLine("INFO " + message); }
void LogWarn(const std::string& message) { LogLine("WARN " + message); }
void LogError(const std::string& message) { LogLine("ERROR " + message); }

void LogClose() {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (g_logHandle != INVALID_HANDLE_VALUE) {
        CloseHandle(g_logHandle);
        g_logHandle = INVALID_HANDLE_VALUE;
    }
}

} // namespace ng4coop
