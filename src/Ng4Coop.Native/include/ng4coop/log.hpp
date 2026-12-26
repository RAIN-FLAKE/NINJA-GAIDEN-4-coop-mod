#pragma once

#include <string>
#include <windows.h>

namespace ng4coop {

// The prototype component always writes under an explicit directory. The
// caller chooses it (normally <dll-dir>\Ng4Coop or NG4COOP_DATA_DIR for tests).
std::wstring Utf8ToWide(const std::string& value);
std::string WideToUtf8(const std::wstring& value);
std::wstring GetModuleDirectory(HMODULE module);
std::wstring ResolveDataDirectory(HMODULE module);
std::wstring ResolveLogFile(HMODULE module, const std::wstring& stem = L"ng4coop");
std::string LocalTimestamp();

void LogOpen(const std::wstring& dataDirectory, const std::wstring& stem, const std::wstring& component);
void LogLine(const std::string& line);
void LogInfo(const std::string& message);
void LogWarn(const std::string& message);
void LogError(const std::string& message);
void LogClose();

class LogScope {
public:
    LogScope(const std::wstring& dataDirectory, const std::wstring& stem, const std::wstring& component) {
        LogOpen(dataDirectory, stem, component);
    }
    ~LogScope() { LogClose(); }
    LogScope(const LogScope&) = delete;
    LogScope& operator=(const LogScope&) = delete;
};

} // namespace ng4coop
