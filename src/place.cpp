#include "place.h"

#include <dwmapi.h>

#include "log.h"

namespace {

// Fraction of the work area used for the restored (un-maximized) size.
constexpr LONG kRestoredNumerator = 4;
constexpr LONG kRestoredDenominator = 5;

// Moving a maximized frame means cycling it through the restored state, and DWM
// animates both transitions. Suppressing transitions for this one window turns
// a visible slide into an instant jump.
class ScopedTransitionsDisabled {
public:
    explicit ScopedTransitionsDisabled(HWND window) : window_(window) {
        BOOL disabled = TRUE;
        applied_ = SUCCEEDED(DwmSetWindowAttribute(window_, DWMWA_TRANSITIONS_FORCEDISABLED,
                                                   &disabled, sizeof(disabled)));
    }

    ~ScopedTransitionsDisabled() {
        if (!applied_) {
            return;
        }
        BOOL disabled = FALSE;
        DwmSetWindowAttribute(window_, DWMWA_TRANSITIONS_FORCEDISABLED, &disabled,
                              sizeof(disabled));
    }

    ScopedTransitionsDisabled(const ScopedTransitionsDisabled&) = delete;
    ScopedTransitionsDisabled& operator=(const ScopedTransitionsDisabled&) = delete;

private:
    HWND window_;
    bool applied_ = false;
};

HMONITOR PrimaryMonitor() {
    const POINT origin = {0, 0};
    return MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
}

BOOL CALLBACK CollectMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM parameter) {
    auto* monitors = reinterpret_cast<std::vector<MonitorDescription>*>(parameter);

    MONITORINFOEXW info = {};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) {
        return TRUE;
    }

    MonitorDescription description;
    description.index = static_cast<int>(monitors->size()) + 1;
    description.device = info.szDevice;
    description.primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
    description.bounds = info.rcMonitor;
    description.workArea = info.rcWork;
    monitors->push_back(description);
    return TRUE;
}

HMONITOR MonitorFromDescription(const MonitorDescription& description) {
    const POINT point = {description.bounds.left, description.bounds.top};
    return MonitorFromPoint(point, MONITOR_DEFAULTTONULL);
}

}  // namespace

bool ParseMonitorTarget(const std::wstring& spec, MonitorTarget* target) {
    if (spec.empty() || _wcsicmp(spec.c_str(), L"primary") == 0) {
        target->kind = MonitorTarget::Kind::Primary;
        return true;
    }

    if (spec.find(L"\\\\") == 0) {
        target->kind = MonitorTarget::Kind::Device;
        target->device = spec;
        return true;
    }

    wchar_t* end = nullptr;
    const long value = wcstol(spec.c_str(), &end, 10);
    if (end != nullptr && *end == L'\0' && value >= 1) {
        target->kind = MonitorTarget::Kind::Index;
        target->index = static_cast<int>(value);
        return true;
    }

    return false;
}

std::vector<MonitorDescription> EnumerateMonitors() {
    std::vector<MonitorDescription> monitors;
    EnumDisplayMonitors(nullptr, nullptr, CollectMonitor, reinterpret_cast<LPARAM>(&monitors));
    return monitors;
}

HMONITOR ResolveMonitor(const MonitorTarget& target, bool* usedFallback) {
    *usedFallback = false;

    if (target.kind == MonitorTarget::Kind::Primary) {
        return PrimaryMonitor();
    }

    for (const MonitorDescription& description : EnumerateMonitors()) {
        const bool matches = (target.kind == MonitorTarget::Kind::Index)
                                 ? description.index == target.index
                                 : _wcsicmp(description.device.c_str(), target.device.c_str()) == 0;
        if (!matches) {
            continue;
        }
        HMONITOR monitor = MonitorFromDescription(description);
        if (monitor != nullptr) {
            return monitor;
        }
        break;
    }

    LogF(L"requested monitor not found, falling back to primary");
    *usedFallback = true;
    return PrimaryMonitor();
}

RECT WorkAreaOf(HMONITOR monitor) {
    MONITORINFO info = {};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) {
        RECT fallback = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        return fallback;
    }
    return info.rcWork;
}

bool IsOnMonitor(HWND window, HMONITOR monitor) {
    return MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST) == monitor;
}

bool PlaceMaximizedOn(HWND window, HMONITOR monitor) {
    const RECT target = WorkAreaOf(monitor);
    const LONG targetWidth = target.right - target.left;
    const LONG targetHeight = target.bottom - target.top;

    const LONG width = targetWidth * kRestoredNumerator / kRestoredDenominator;
    const LONG height = targetHeight * kRestoredNumerator / kRestoredDenominator;
    const LONG left = target.left + (targetWidth - width) / 2;
    const LONG top = target.top + (targetHeight - height) / 2;

    const ScopedTransitionsDisabled noTransitions(window);

    WINDOWPLACEMENT placement = {};
    placement.length = sizeof(placement);
    if (!GetWindowPlacement(window, &placement)) {
        LogF(L"GetWindowPlacement failed for %p (error %lu)", window, GetLastError());
        return false;
    }

    // rcNormalPosition is in workspace coordinates: screen coordinates shifted
    // by the origin of the *primary* monitor's work area, whichever monitor we
    // are actually targeting. On a setup with the taskbar on the top or left
    // edge that origin is not (0,0), so the shift matters.
    const RECT primary = WorkAreaOf(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY));

    placement.flags = 0;
    placement.showCmd = SW_SHOWMAXIMIZED;
    placement.rcNormalPosition.left = left - primary.left;
    placement.rcNormalPosition.top = top - primary.top;
    placement.rcNormalPosition.right = placement.rcNormalPosition.left + width;
    placement.rcNormalPosition.bottom = placement.rcNormalPosition.top + height;

    if (!SetWindowPlacement(window, &placement)) {
        LogF(L"SetWindowPlacement failed for %p (error %lu)", window, GetLastError());
        return false;
    }

    if (IsOnMonitor(window, monitor)) {
        return true;
    }

    // Windows only re-picks the monitor for a maximized window when its show
    // state changes, so the placement above moved nothing. Cycle through the
    // restored state to force the re-evaluation. The restored rectangle is
    // already on the target monitor at this point, so the intermediate frame
    // does not flash on the old one.
    ShowWindow(window, SW_RESTORE);
    ShowWindow(window, SW_MAXIMIZE);

    if (IsOnMonitor(window, monitor)) {
        return true;
    }

    LogF(L"frame %p still off target, forcing explicit bounds", window);
    ShowWindow(window, SW_RESTORE);
    SetWindowPos(window, nullptr, left, top, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(window, SW_MAXIMIZE);
    return IsOnMonitor(window, monitor);
}
