#include "edge.h"

#include <dwmapi.h>
#include <strsafe.h>

#include "log.h"

namespace {

constexpr wchar_t kBrowserWindowClass[] = L"Chrome_WidgetWin_1";
constexpr wchar_t kEdgeImageName[] = L"msedge.exe";

// Browser frames are never this small; bubbles and drop shadows are.
constexpr LONG kMinimumFrameSize = 200;

std::wstring ReadRegistryString(HKEY root, const wchar_t* subKey, const wchar_t* value) {
    wchar_t buffer[MAX_PATH * 2] = {};
    DWORD size = sizeof(buffer);
    DWORD type = 0;
    const LSTATUS status = RegGetValueW(root, subKey, value, RRF_RT_REG_SZ, &type, buffer, &size);
    if (status != ERROR_SUCCESS) {
        return std::wstring();
    }
    return std::wstring(buffer);
}

std::wstring ExpandEnvironment(const std::wstring& raw) {
    wchar_t expanded[MAX_PATH * 2] = {};
    const DWORD written = ExpandEnvironmentStringsW(raw.c_str(), expanded, ARRAYSIZE(expanded));
    if (written == 0 || written > ARRAYSIZE(expanded)) {
        return raw;
    }
    return std::wstring(expanded);
}

bool ProcessImageIs(DWORD processId, const wchar_t* imageName) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (process == nullptr) {
        return false;
    }

    wchar_t path[MAX_PATH * 2] = {};
    DWORD length = ARRAYSIZE(path);
    const BOOL ok = QueryFullProcessImageNameW(process, 0, path, &length);
    CloseHandle(process);
    if (!ok) {
        return false;
    }

    const wchar_t* leaf = wcsrchr(path, L'\\');
    leaf = (leaf != nullptr) ? leaf + 1 : path;
    return _wcsicmp(leaf, imageName) == 0;
}

BOOL CALLBACK CollectEdgeWindow(HWND window, LPARAM parameter) {
    auto* windows = reinterpret_cast<std::vector<HWND>*>(parameter);
    if (IsEdgeBrowserWindow(window)) {
        windows->push_back(window);
    }
    return TRUE;
}

std::wstring QuoteIfNeeded(const std::wstring& argument) {
    if (argument.find_first_of(L" \t") == std::wstring::npos) {
        return argument;
    }
    return L"\"" + argument + L"\"";
}

}  // namespace

std::wstring FindEdgeExecutable() {
    constexpr wchar_t kAppPathsKey[] =
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\msedge.exe";

    std::wstring path = ReadRegistryString(HKEY_CURRENT_USER, kAppPathsKey, nullptr);
    if (path.empty()) {
        path = ReadRegistryString(HKEY_LOCAL_MACHINE, kAppPathsKey, nullptr);
    }
    if (!path.empty()) {
        path = ExpandEnvironment(path);
        if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return path;
        }
    }

    const wchar_t* candidates[] = {
        L"%ProgramFiles(x86)%\\Microsoft\\Edge\\Application\\msedge.exe",
        L"%ProgramFiles%\\Microsoft\\Edge\\Application\\msedge.exe",
    };
    for (const wchar_t* candidate : candidates) {
        const std::wstring expanded = ExpandEnvironment(candidate);
        if (GetFileAttributesW(expanded.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return expanded;
        }
    }

    return std::wstring();
}

bool IsEdgeBrowserWindow(HWND window) {
    if (window == nullptr || !IsWindow(window) || !IsWindowVisible(window)) {
        return false;
    }
    if (GetWindow(window, GW_OWNER) != nullptr) {
        return false;
    }
    if ((GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0) {
        return false;
    }

    wchar_t className[64] = {};
    GetClassNameW(window, className, ARRAYSIZE(className));
    if (wcscmp(className, kBrowserWindowClass) != 0) {
        return false;
    }

    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) {
        return false;
    }

    RECT bounds = {};
    if (!GetWindowRect(window, &bounds)) {
        return false;
    }
    if (bounds.right - bounds.left < kMinimumFrameSize ||
        bounds.bottom - bounds.top < kMinimumFrameSize) {
        return false;
    }

    // A frame that has not picked up its title yet is not ready to be moved;
    // the polling pass will revisit it a few milliseconds later.
    if (GetWindowTextLengthW(window) == 0) {
        return false;
    }

    DWORD processId = 0;
    GetWindowThreadProcessId(window, &processId);
    return ProcessImageIs(processId, kEdgeImageName);
}

std::vector<HWND> CurrentEdgeWindows() {
    std::vector<HWND> windows;
    EnumWindows(CollectEdgeWindow, reinterpret_cast<LPARAM>(&windows));
    return windows;
}

bool LaunchEdgeWindow(const std::wstring& executable, const std::wstring& forwardedArguments) {
    std::wstring commandLine = QuoteIfNeeded(executable) + L" --new-window";
    if (!forwardedArguments.empty()) {
        commandLine += L" " + forwardedArguments;
    }

    LogF(L"launching: %s", commandLine.c_str());

    // CreateProcessW may modify the command line buffer, so hand it a copy.
    std::vector<wchar_t> mutableCommandLine(commandLine.begin(), commandLine.end());
    mutableCommandLine.push_back(L'\0');

    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process = {};

    const BOOL created = CreateProcessW(executable.c_str(), mutableCommandLine.data(),
                                        nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                                        &startup, &process);
    if (!created) {
        LogF(L"CreateProcessW failed (error %lu)", GetLastError());
        return false;
    }

    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}
