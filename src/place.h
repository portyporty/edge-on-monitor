#pragma once

#include <windows.h>

#include <string>
#include <vector>

// Which monitor a new window should be sent to.
struct MonitorTarget {
    enum class Kind {
        Primary,  // whatever Windows currently calls the main display
        Index,    // 1-based position in enumeration order, as shown by --probe
        Device,   // device name, e.g. \\.\DISPLAY2
    };

    Kind kind = Kind::Primary;
    int index = 0;
    std::wstring device;
};

struct MonitorDescription {
    int index = 0;
    std::wstring device;
    bool primary = false;
    RECT bounds = {};
    RECT workArea = {};
};

// Accepts "primary", a 1-based index such as "2", or a device name such as
// "\\.\DISPLAY2". Returns false if the spec is not one of those.
bool ParseMonitorTarget(const std::wstring& spec, MonitorTarget* target);

std::vector<MonitorDescription> EnumerateMonitors();

// Falls back to the primary monitor when the requested one is not connected, so
// a shortcut pinned for a docked setup still works when undocked.
HMONITOR ResolveMonitor(const MonitorTarget& target, bool* usedFallback);

RECT WorkAreaOf(HMONITOR monitor);
bool IsOnMonitor(HWND window, HMONITOR monitor);

// Puts the window maximized on the given monitor. Also picks a sane restored
// size, so that un-maximizing later does not drop the window back onto whatever
// monitor the browser originally chose.
bool PlaceMaximizedOn(HWND window, HMONITOR monitor);
