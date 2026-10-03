#include "edge.h"

#include <objbase.h>
#include <shobjidl.h>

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

const IID kIidPropertyStore = {
    0x886D8EEB, 0x8CF2, 0x4446, {0x8D, 0x02, 0xCD, 0xBA, 0x1D, 0xBD, 0xCF, 0x99}};
const PROPERTYKEY kAppUserModelIdKey = {
    {0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}}, 5};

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

HWND FindEdgeWindowOnMonitor(HMONITOR monitor) {
    if (monitor == nullptr) {
        return nullptr;
    }
    // EnumWindows walks top-to-bottom Z-order, so the first match is the
    // front-most Edge frame on that monitor.
    for (HWND window : CurrentEdgeWindows()) {
        if (MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST) == monitor) {
            return window;
        }
    }
    return nullptr;
}

bool ActivateEdgeWindow(HWND window) {
    if (window == nullptr || !IsWindow(window)) {
        return false;
    }

    if (IsIconic(window)) {
        ShowWindow(window, SW_RESTORE);
    }

    DWORD processId = 0;
    GetWindowThreadProcessId(window, &processId);
    if (processId != 0) {
        AllowSetForegroundWindow(processId);
    }

    const DWORD foreThread = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
    const DWORD ourThread = GetCurrentThreadId();
    if (foreThread != 0 && foreThread != ourThread) {
        AttachThreadInput(ourThread, foreThread, TRUE);
    }
    BringWindowToTop(window);
    SetForegroundWindow(window);
    if (foreThread != 0 && foreThread != ourThread) {
        AttachThreadInput(ourThread, foreThread, FALSE);
    }

    const bool ok = GetForegroundWindow() == window;
    LogF(L"activate frame %p -> %d", window, ok ? 1 : 0);
    return ok;
}

bool LaunchEdgeWindow(const std::wstring& executable, const std::wstring& forwardedArguments,
                      bool forceNewWindow) {
    std::wstring commandLine = QuoteIfNeeded(executable);
    if (forceNewWindow) {
        commandLine += L" --new-window";
    }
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

void StampWindowAppUserModelId(HWND window, const wchar_t* appId) {
    if (window == nullptr || appId == nullptr || appId[0] == L'\0' || !IsWindow(window)) {
        return;
    }

    IPropertyStore* store = nullptr;
    const HRESULT opened = SHGetPropertyStoreForWindow(window, kIidPropertyStore,
                                                       reinterpret_cast<void**>(&store));
    if (FAILED(opened) || store == nullptr) {
        LogF(L"SHGetPropertyStoreForWindow failed for %p (hr %08lx)", window,
             static_cast<unsigned long>(opened));
        return;
    }

    PROPVARIANT current = {};
    PropVariantInit(&current);
    bool already = false;
    if (SUCCEEDED(store->GetValue(kAppUserModelIdKey, &current)) && current.vt == VT_LPWSTR &&
        current.pwszVal != nullptr) {
        already = wcscmp(current.pwszVal, appId) == 0;
    }
    PropVariantClear(&current);
    if (already) {
        store->Release();
        return;
    }

    const size_t bytes = (wcslen(appId) + 1) * sizeof(wchar_t);
    PROPVARIANT value = {};
    PropVariantInit(&value);
    value.vt = VT_LPWSTR;
    value.pwszVal = static_cast<LPWSTR>(CoTaskMemAlloc(bytes));
    if (value.pwszVal != nullptr) {
        memcpy(value.pwszVal, appId, bytes);
        HRESULT hr = store->SetValue(kAppUserModelIdKey, value);
        if (SUCCEEDED(hr)) {
            hr = store->Commit();
        }
        LogF(L"stamped AUMID %s on %p (hr %08lx)", appId, window, static_cast<unsigned long>(hr));
    }
    PropVariantClear(&value);
    store->Release();
}

bool LooksLikeUrl(const std::wstring& argument) {
    if (argument.rfind(L"http://", 0) == 0 || argument.rfind(L"https://", 0) == 0) {
        return true;
    }
    if (argument.rfind(L"microsoft-edge:", 0) == 0) {
        return true;
    }
    return false;
}

bool LooksLikeOpenable(const std::wstring& argument) {
    if (argument.empty()) {
        return false;
    }
    if (LooksLikeUrl(argument) || argument.rfind(L"file:", 0) == 0) {
        return true;
    }
    // Local path: C:\... or C:/...
    if (argument.size() >= 3 && ((argument[0] >= L'A' && argument[0] <= L'Z') ||
                                 (argument[0] >= L'a' && argument[0] <= L'z')) &&
        argument[1] == L':' && (argument[2] == L'\\' || argument[2] == L'/')) {
        return true;
    }
    // UNC path: \\server\share\...
    if (argument.rfind(L"\\\\", 0) == 0) {
        return true;
    }
    return false;
}

namespace {

bool TitleHasExtraPages(const wchar_t* title) {
    return wcsstr(title, L" more page") != nullptr || wcsstr(title, L" sayfa daha") != nullptr;
}

bool ActiveTabIsNewTab(const wchar_t* title) {
    static const wchar_t* const kPrefixes[] = {
        L"New tab",
        L"Yeni sekme",
        L"Nueva pestaña",
        L"Nouvel onglet",
        L"Neue Registerkarte",
    };
    for (const wchar_t* prefix : kPrefixes) {
        const size_t len = wcslen(prefix);
        if (_wcsnicmp(title, prefix, len) != 0) {
            continue;
        }
        const wchar_t next = title[len];
        if (next == L'\0' || next == L' ' || next == L'-') {
            return true;
        }
    }
    return false;
}

void SendCtrlKey(WORD vk, bool withShift) {
    INPUT inputs[6] = {};
    int count = 0;

    inputs[count].type = INPUT_KEYBOARD;
    inputs[count].ki.wVk = VK_CONTROL;
    ++count;
    if (withShift) {
        inputs[count].type = INPUT_KEYBOARD;
        inputs[count].ki.wVk = VK_SHIFT;
        ++count;
    }
    inputs[count].type = INPUT_KEYBOARD;
    inputs[count].ki.wVk = vk;
    ++count;

    inputs[count].type = INPUT_KEYBOARD;
    inputs[count].ki.wVk = vk;
    inputs[count].ki.dwFlags = KEYEVENTF_KEYUP;
    ++count;
    if (withShift) {
        inputs[count].type = INPUT_KEYBOARD;
        inputs[count].ki.wVk = VK_SHIFT;
        inputs[count].ki.dwFlags = KEYEVENTF_KEYUP;
        ++count;
    }
    inputs[count].type = INPUT_KEYBOARD;
    inputs[count].ki.wVk = VK_CONTROL;
    inputs[count].ki.dwFlags = KEYEVENTF_KEYUP;
    ++count;

    SendInput(static_cast<UINT>(count), inputs, sizeof(INPUT));
}

}  // namespace

void CloseCompanionNewTabs(HWND window) {
    if (window == nullptr || !IsWindow(window)) {
        return;
    }

    // Polling calls this often; don't spam Ctrl+Tab while the title is still settling.
    static ULONGLONG lastAttemptTick = 0;
    const ULONGLONG now = GetTickCount64();
    if (now - lastAttemptTick < 350) {
        return;
    }

    wchar_t title[512] = {};
    GetWindowTextW(window, title, ARRAYSIZE(title));
    if (!TitleHasExtraPages(title)) {
        return;
    }
    lastAttemptTick = now;

    const DWORD foreThread = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
    const DWORD ourThread = GetCurrentThreadId();
    if (foreThread != 0 && foreThread != ourThread) {
        AttachThreadInput(ourThread, foreThread, TRUE);
    }
    SetForegroundWindow(window);
    if (foreThread != 0 && foreThread != ourThread) {
        AttachThreadInput(ourThread, foreThread, FALSE);
    }

    // One pass over the sibling tabs; only NTP companions are closed.
    for (int i = 0; i < 8; ++i) {
        GetWindowTextW(window, title, ARRAYSIZE(title));
        if (!TitleHasExtraPages(title)) {
            return;
        }

        SendCtrlKey(VK_TAB, false);
        Sleep(120);
        GetWindowTextW(window, title, ARRAYSIZE(title));
        if (ActiveTabIsNewTab(title)) {
            LogF(L"closing companion New Tab in frame %p", window);
            SendCtrlKey('W', false);
            Sleep(120);
        }
    }
}
