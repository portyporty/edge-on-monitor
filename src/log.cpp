#include "log.h"

#include <stdarg.h>
#include <strsafe.h>

namespace {

HANDLE g_file = INVALID_HANDLE_VALUE;

HANDLE OpenLogFile() {
    wchar_t base[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", base, ARRAYSIZE(base)) == 0) {
        return INVALID_HANDLE_VALUE;
    }

    wchar_t dir[MAX_PATH] = {};
    if (FAILED(StringCchPrintfW(dir, ARRAYSIZE(dir), L"%s\\edge-on-monitor", base))) {
        return INVALID_HANDLE_VALUE;
    }
    CreateDirectoryW(dir, nullptr);

    wchar_t path[MAX_PATH] = {};
    if (FAILED(StringCchPrintfW(path, ARRAYSIZE(path), L"%s\\log.txt", dir))) {
        return INVALID_HANDLE_VALUE;
    }

    HANDLE file = CreateFileW(path, FILE_APPEND_DATA,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    return file;
}

void WriteUtf8(const wchar_t* text) {
    int bytes = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (bytes <= 1) {
        return;
    }
    char* buffer = static_cast<char*>(HeapAlloc(GetProcessHeap(), 0, bytes));
    if (buffer == nullptr) {
        return;
    }
    WideCharToMultiByte(CP_UTF8, 0, text, -1, buffer, bytes, nullptr, nullptr);
    DWORD written = 0;
    WriteFile(g_file, buffer, static_cast<DWORD>(bytes - 1), &written, nullptr);
    HeapFree(GetProcessHeap(), 0, buffer);
}

}  // namespace

void LogEnable() {
    if (g_file != INVALID_HANDLE_VALUE) {
        return;
    }
    g_file = OpenLogFile();
    LogF(L"---- session start (pid %lu) ----", GetCurrentProcessId());
}

void LogF(const wchar_t* format, ...) {
    if (g_file == INVALID_HANDLE_VALUE) {
        return;
    }

    wchar_t message[1024] = {};
    va_list args;
    va_start(args, format);
    StringCchVPrintfW(message, ARRAYSIZE(message), format, args);
    va_end(args);

    SYSTEMTIME now = {};
    GetLocalTime(&now);

    wchar_t line[1200] = {};
    StringCchPrintfW(line, ARRAYSIZE(line), L"%02u:%02u:%02u.%03u  %s\r\n",
                     now.wHour, now.wMinute, now.wSecond, now.wMilliseconds, message);
    WriteUtf8(line);
}

void LogShutdown() {
    if (g_file != INVALID_HANDLE_VALUE) {
        CloseHandle(g_file);
        g_file = INVALID_HANDLE_VALUE;
    }
}
