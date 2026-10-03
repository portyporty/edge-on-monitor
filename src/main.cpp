// edge-on-monitor - opens Microsoft Edge windows on a monitor you choose.
//
// Edge decides where a new window goes in two different ways. When no instance
// is running it reads browser.window_placement out of the profile Preferences
// file; when an instance is already running the new frame is cascaded from the
// last active window instead. The command line switches --window-position and
// --window-size cannot fix the second case: a second msedge.exe invocation only
// relays its command line to the running process, and the placement code reads
// the command line of the *original* process. See README.md for the details.
//
// So the only reliable approach is to place the frame after it exists. This
// launcher stands in for the pinned taskbar shortcut: it starts a new Edge
// window, watches for the frame to appear, and maximizes it on the target
// monitor. Windows opened any other way are untouched.

#include <windows.h>

#include <objbase.h>
#include <shellapi.h>

#include <string>
#include <unordered_set>
#include <vector>

#include "edge.h"
#include "install.h"
#include "log.h"
#include "place.h"

namespace {

constexpr UINT kPollIntervalMs = 40;

// A cold start with no running Edge instance can take a few seconds.
constexpr ULONGLONG kGiveUpMs = 20000;

// Keep watching after the first window is placed: restoring a session can bring
// up several frames.
constexpr ULONGLONG kSettleMs = 1500;

// Chromium occasionally re-applies its own placement right after showing the
// frame. Correct it during this window, then stop so we never fight the user.
constexpr ULONGLONG kReassertMs = 800;

constexpr wchar_t kMonitorSwitch[] = L"--monitor=";

std::unordered_set<HWND> g_known;
std::vector<HWND> g_placed;
// AppUserModelID of the pinned shortcut. Stamped onto each new frame so the
// taskbar groups it with that pin instead of opening a second Edge button.
std::wstring g_windowAppId;
HMONITOR g_target = nullptr;
ULONGLONG g_startTick = 0;
ULONGLONG g_firstPlacedTick = 0;
// True when at least one Edge frame existed before we launched. In that case
// --new-window should produce a single frame; Chromium sometimes emits a
// blank companion as well (e.g. racing an external https open from Spotify).
bool g_hadExistingFrames = false;
// External http(s)/file open (Spotify, desktop PDF, …) — not a bare taskbar click.
bool g_openedWithDocument = false;

// Milliseconds from an arbitrary origin, used only to report how long a
// correction takes. GetTickCount64 is too coarse for that.
double Now() {
    LARGE_INTEGER frequency = {};
    LARGE_INTEGER counter = {};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    return (1000.0 * static_cast<double>(counter.QuadPart)) /
           static_cast<double>(frequency.QuadPart);
}

void EnablePerMonitorDpiAwareness() {
    using SetContextFn = BOOL(WINAPI*)(HANDLE);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 == nullptr) {
        return;
    }
    auto setContext = reinterpret_cast<SetContextFn>(
        reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")));
    if (setContext != nullptr) {
        // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2, so monitor rectangles and
        // window coordinates are real pixels rather than virtualized ones.
        setContext(reinterpret_cast<HANDLE>(static_cast<INT_PTR>(-4)));
    }
}

bool IsEmptyNewTabTitle(HWND window) {
    wchar_t title[256] = {};
    if (GetWindowTextW(window, title, ARRAYSIZE(title)) <= 0) {
        return true;
    }
    // Edge / Chromium NTP titles across the locales we care about.
    static const wchar_t* const kEmptyTitles[] = {
        L"New tab",
        L"Yeni sekme",
        L"Nueva pestaña",
        L"Nouvel onglet",
        L"Neue Registerkarte",
    };
    for (const wchar_t* candidate : kEmptyTitles) {
        if (_wcsicmp(title, candidate) == 0) {
            return true;
        }
    }
    return false;
}

void CloseSurplusFrame(HWND window) {
    LogF(L"closing surplus Edge frame %p", window);
    g_known.insert(window);
    PostMessageW(window, WM_CLOSE, 0, 0);
}

void DropBlankCompanions() {
    if (g_placed.size() <= 1) {
        return;
    }

    std::vector<HWND> blanks;
    std::vector<HWND> kept;
    blanks.reserve(g_placed.size());
    kept.reserve(g_placed.size());
    for (HWND window : g_placed) {
        if (!IsWindow(window)) {
            continue;
        }
        if (IsEmptyNewTabTitle(window)) {
            blanks.push_back(window);
        } else {
            kept.push_back(window);
        }
    }

    // Real page + blank New Tab companion(s): keep the page(s), drop blanks.
    if (!kept.empty() && !blanks.empty()) {
        for (HWND blank : blanks) {
            CloseSurplusFrame(blank);
        }
        g_placed.swap(kept);
        return;
    }

    // Warm start: --new-window means one frame. Keep the first, drop the rest.
    if (g_hadExistingFrames && g_placed.size() > 1) {
        kept.clear();
        kept.push_back(g_placed.front());
        for (size_t i = 1; i < g_placed.size(); ++i) {
            if (IsWindow(g_placed[i])) {
                CloseSurplusFrame(g_placed[i]);
            }
        }
        g_placed.swap(kept);
    }
}

void ConsiderWindow(HWND window) {
    if (g_known.count(window) != 0 || !IsEdgeBrowserWindow(window)) {
        return;
    }

    // Fast path: warm start already got its one frame — anything else is surplus.
    if (g_hadExistingFrames && !g_placed.empty()) {
        CloseSurplusFrame(window);
        return;
    }

    // Blank New Tab arriving after a real page in this same launch: drop it.
    if (!g_placed.empty() && IsEmptyNewTabTitle(window)) {
        bool haveRealPage = false;
        for (HWND placed : g_placed) {
            if (IsWindow(placed) && !IsEmptyNewTabTitle(placed)) {
                haveRealPage = true;
                break;
            }
        }
        if (haveRealPage) {
            CloseSurplusFrame(window);
            return;
        }
    }

    g_known.insert(window);
    g_placed.push_back(window);
    if (g_firstPlacedTick == 0) {
        g_firstPlacedTick = GetTickCount64();
    }

    // Before the restore/maximize cycle, so that show-state change re-registers
    // the taskbar button under the pin's id instead of as a second Edge icon.
    if (!g_windowAppId.empty()) {
        StampWindowAppUserModelId(window, g_windowAppId.c_str());
    }

    const bool alreadyCorrect = IsOnMonitor(window, g_target) && IsZoomed(window);
    LogF(L"new Edge frame %p after %llu ms (on target: %d, maximized: %d)", window,
         GetTickCount64() - g_startTick, IsOnMonitor(window, g_target) ? 1 : 0,
         IsZoomed(window) ? 1 : 0);
    if (!alreadyCorrect) {
        const double before = Now();
        PlaceMaximizedOn(window, g_target);
        LogF(L"corrected in %.2f ms", Now() - before);
    }

    // Blank may have arrived first; a titled page just landed — drop companions.
    DropBlankCompanions();

    if (g_openedWithDocument) {
        CloseCompanionNewTabs(window);
    }
}

BOOL CALLBACK ScanWindow(HWND window, LPARAM) {
    ConsiderWindow(window);
    return TRUE;
}

void CALLBACK OnWindowShown(HWINEVENTHOOK, DWORD, HWND window, LONG object, LONG child, DWORD,
                            DWORD) {
    if (object != OBJID_WINDOW || child != CHILDID_SELF) {
        return;
    }
    ConsiderWindow(window);
}

void OnPoll() {
    EnumWindows(ScanWindow, 0);

    const ULONGLONG now = GetTickCount64();

    if (g_firstPlacedTick != 0 && now - g_firstPlacedTick <= kSettleMs && !g_windowAppId.empty()) {
        for (HWND window : g_placed) {
            if (IsWindow(window)) {
                StampWindowAppUserModelId(window, g_windowAppId.c_str());
            }
        }
    }

    if (g_firstPlacedTick != 0 && now - g_firstPlacedTick <= kReassertMs) {
        for (HWND window : g_placed) {
            if (!IsWindow(window)) {
                continue;
            }
            if (!IsOnMonitor(window, g_target) || !IsZoomed(window)) {
                LogF(L"frame %p drifted, re-applying placement", window);
                PlaceMaximizedOn(window, g_target);
            }
        }
    }

    // Title becomes "X and N more pages" only after tabs finish loading, so keep
    // trying through the settle window when we opened from an external URL.
    if (g_openedWithDocument && g_firstPlacedTick != 0 && now - g_firstPlacedTick <= kSettleMs) {
        for (HWND window : g_placed) {
            if (IsWindow(window)) {
                CloseCompanionNewTabs(window);
            }
        }
    }

    const bool settled = g_firstPlacedTick != 0 && now - g_firstPlacedTick > kSettleMs;
    const bool timedOut = now - g_startTick > kGiveUpMs;
    if (settled || timedOut) {
        if (timedOut && g_firstPlacedTick == 0) {
            LogF(L"gave up waiting for an Edge frame");
        }
        PostQuitMessage(0);
    }
}

int RunLauncher(const MonitorTarget& target, const std::wstring& forwardedArguments) {
    EnablePerMonitorDpiAwareness();
    g_windowAppId = TaskbarPinAppUserModelId();
    LogF(L"taskbar pin AUMID: %s", g_windowAppId.empty() ? L"(none)" : g_windowAppId.c_str());

    bool usedFallback = false;
    g_target = ResolveMonitor(target, &usedFallback);

    const std::wstring executable = FindEdgeExecutable();
    if (executable.empty()) {
        MessageBoxW(nullptr, L"Could not find msedge.exe.", L"edge-on-monitor",
                    MB_ICONERROR | MB_OK);
        return 1;
    }

    // Link / PDF / file: prefer a tab in an existing frame on the target monitor
    // so the last-focused secondary window does not steal the open.
    if (g_openedWithDocument) {
        HWND existing = FindEdgeWindowOnMonitor(g_target);
        if (existing != nullptr) {
            LogF(L"document open: reusing frame %p on target (fallback monitor: %d)", existing,
                 usedFallback ? 1 : 0);
            ActivateEdgeWindow(existing);
            // Give Chromium a beat to treat this frame as last-active.
            Sleep(80);
            return LaunchEdgeWindow(executable, forwardedArguments, false) ? 0 : 1;
        }
        LogF(L"document open: no frame on target, forcing new window");
    }

    for (HWND window : CurrentEdgeWindows()) {
        g_known.insert(window);
    }
    g_hadExistingFrames = !g_known.empty();
    LogF(L"%zu Edge frame(s) already open, fallback monitor: %d, document: %d", g_known.size(),
         usedFallback ? 1 : 0, g_openedWithDocument ? 1 : 0);

    HWINEVENTHOOK hook =
        SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, OnWindowShown, 0, 0,
                        WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    g_startTick = GetTickCount64();
    if (!LaunchEdgeWindow(executable, forwardedArguments, true)) {
        if (hook != nullptr) {
            UnhookWinEvent(hook);
        }
        return 1;
    }

    const UINT_PTR timer = SetTimer(nullptr, 0, kPollIntervalMs, nullptr);

    MSG message = {};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (message.message == WM_TIMER && message.hwnd == nullptr) {
            OnPoll();
            continue;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    if (timer != 0) {
        KillTimer(nullptr, timer);
    }
    if (hook != nullptr) {
        UnhookWinEvent(hook);
    }
    return 0;
}

int RunProbe() {
    EnablePerMonitorDpiAwareness();

    std::wstring report = L"Monitors (use the index with --monitor=N):\n\n";
    wchar_t line[512] = {};

    for (const MonitorDescription& monitor : EnumerateMonitors()) {
        wsprintfW(line, L"  %d  %s  %s  bounds %ld,%ld %ldx%ld  work %ldx%ld\n", monitor.index,
                  monitor.primary ? L"primary  " : L"secondary", monitor.device.c_str(),
                  monitor.bounds.left, monitor.bounds.top, monitor.bounds.right - monitor.bounds.left,
                  monitor.bounds.bottom - monitor.bounds.top,
                  monitor.workArea.right - monitor.workArea.left,
                  monitor.workArea.bottom - monitor.workArea.top);
        report += line;
        LogF(L"monitor %s", line);
    }

    report += L"\nEdge frames:\n\n";
    const std::vector<HWND> windows = CurrentEdgeWindows();
    if (windows.empty()) {
        report += L"  (none)\n";
    }
    for (HWND window : windows) {
        wchar_t title[200] = {};
        GetWindowTextW(window, title, ARRAYSIZE(title));
        RECT bounds = {};
        GetWindowRect(window, &bounds);
        wsprintfW(line, L"  %p  %ld,%ld %ldx%ld  %s\n", window, bounds.left, bounds.top,
                  bounds.right - bounds.left, bounds.bottom - bounds.top, title);
        report += line;
        LogF(L"frame %s", line);
    }

    MessageBoxW(nullptr, report.c_str(), L"edge-on-monitor - probe", MB_OK);
    return 0;
}

void ShowUsage() {
    MessageBoxW(nullptr,
                L"edge-on-monitor\n\n"
                L"With no arguments it opens a new Edge window, maximized on the\n"
                L"primary monitor. Any unrecognised argument is forwarded to\n"
                L"msedge.exe, so a URL or a Chromium switch works too.\n\n"
                L"  --monitor=primary     target the main display (default)\n"
                L"  --monitor=N           target monitor N, as listed by --probe\n"
                L"  --monitor=\\\\.\\DISPLAY2  target a monitor by device name\n\n"
                L"  --install             replace the pinned taskbar shortcut\n"
                L"  --uninstall           restore the original pinned shortcut\n"
                L"  --install-startmenu   create a shortcut to pin by hand\n"
                L"  --restart-explorer    reload the taskbar\n"
                L"  --probe               list monitors and Edge windows\n"
                L"  --log                 write to %LOCALAPPDATA%\\edge-on-monitor\\log.txt\n"
                L"  --quiet               suppress the install/uninstall dialog",
                L"edge-on-monitor", MB_OK);
}

bool IsLauncherFlag(const std::wstring& argument) {
    if (argument.rfind(kMonitorSwitch, 0) == 0) {
        return true;
    }
    return argument == L"--install" || argument == L"--uninstall" ||
           argument == L"--install-startmenu" || argument == L"--restart-explorer" ||
           argument == L"--probe" || argument == L"--log" || argument == L"--quiet" ||
           argument == L"--help" || argument == L"-h" || argument == L"/?";
}

std::wstring QuoteIfNeeded(const std::wstring& argument) {
    if (argument.find_first_of(L" \t") == std::wstring::npos) {
        return argument;
    }
    return L"\"" + argument + L"\"";
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int count = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &count);

    std::vector<std::wstring> flags;
    std::wstring forwarded;
    std::wstring monitorSpec;
    for (int i = 1; i < count; ++i) {
        const std::wstring argument = argv[i];
        if (argument.rfind(kMonitorSwitch, 0) == 0) {
            monitorSpec = argument.substr(wcslen(kMonitorSwitch));
            flags.push_back(argument);
            continue;
        }
        if (IsLauncherFlag(argument)) {
            flags.push_back(argument);
            continue;
        }
        if (LooksLikeOpenable(argument)) {
            g_openedWithDocument = true;
        }
        if (!forwarded.empty()) {
            forwarded += L" ";
        }
        forwarded += QuoteIfNeeded(argument);
    }
    if (argv != nullptr) {
        LocalFree(argv);
    }

    const auto hasFlag = [&flags](const wchar_t* name) {
        for (const std::wstring& flag : flags) {
            if (flag == name) {
                return true;
            }
        }
        return false;
    };

    if (hasFlag(L"--log")) {
        LogEnable();
    }

    if (hasFlag(L"--help") || hasFlag(L"-h") || hasFlag(L"/?")) {
        ShowUsage();
        return 0;
    }

    MonitorTarget target;
    if (!ParseMonitorTarget(monitorSpec, &target)) {
        MessageBoxW(nullptr,
                    L"--monitor expects \"primary\", a 1-based index such as 2,\n"
                    L"or a device name such as \\\\.\\DISPLAY2.\n\n"
                    L"Run with --probe to list the monitors.",
                    L"edge-on-monitor", MB_ICONERROR | MB_OK);
        LogShutdown();
        return 1;
    }

    const bool needsCom =
        hasFlag(L"--install") || hasFlag(L"--uninstall") || hasFlag(L"--install-startmenu");
    if (needsCom) {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

        // Whatever monitor was requested at install time gets baked into the
        // shortcut, so the taskbar button carries it.
        std::wstring launcherArguments;
        if (!monitorSpec.empty()) {
            launcherArguments = std::wstring(kMonitorSwitch) + QuoteIfNeeded(monitorSpec);
        }

        std::wstring message;
        bool ok = false;
        if (hasFlag(L"--install")) {
            ok = InstallOverTaskbarPin(launcherArguments, &message);
        } else if (hasFlag(L"--uninstall")) {
            ok = RestoreTaskbarPin(&message);
        } else {
            ok = InstallStartMenuShortcut(launcherArguments, &message);
        }

        CoUninitialize();
        LogF(L"%s", message.c_str());
        if (!hasFlag(L"--quiet")) {
            MessageBoxW(nullptr, message.c_str(), L"edge-on-monitor",
                        ok ? MB_ICONINFORMATION : MB_ICONERROR);
        }
        LogShutdown();
        return ok ? 0 : 1;
    }

    if (hasFlag(L"--restart-explorer")) {
        RestartExplorer();
        LogShutdown();
        return 0;
    }

    if (hasFlag(L"--probe")) {
        const int result = RunProbe();
        LogShutdown();
        return result;
    }

    const int result = RunLauncher(target, forwarded);
    LogShutdown();
    return result;
}
