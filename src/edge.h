#pragma once

#include <windows.h>

#include <string>
#include <vector>

// Full path to msedge.exe, or an empty string if Edge cannot be located.
std::wstring FindEdgeExecutable();

// True for a real top-level browser frame belonging to msedge.exe. Chromium
// creates a lot of Chrome_WidgetWin_1 windows (bubbles, shadows, hidden
// helpers); this filters those out.
bool IsEdgeBrowserWindow(HWND window);

std::vector<HWND> CurrentEdgeWindows();

// Highest-Z Edge browser frame already sitting on the given monitor, or null.
HWND FindEdgeWindowOnMonitor(HMONITOR monitor);

// Brings an Edge frame to the foreground so a subsequent launch without
// --new-window opens a tab there instead of in whichever window last had focus.
bool ActivateEdgeWindow(HWND window);

// Starts Edge. forceNewWindow adds --new-window (taskbar / no existing frame on
// the target monitor). Without it, Chromium opens the URL/file in the last
// active frame — call ActivateEdgeWindow on the target first.
bool LaunchEdgeWindow(const std::wstring& executable, const std::wstring& forwardedArguments,
                      bool forceNewWindow);

// True if the argument looks like a URL Edge should open (http(s) or
// microsoft-edge:). Used to decide whether to strip companion New Tab pages.
bool LooksLikeUrl(const std::wstring& argument);

// True for URLs, file:// links, and local/UNC paths (desktop PDFs, etc.).
bool LooksLikeOpenable(const std::wstring& argument);

// When Edge cold-starts from an external URL it often restores a blank New Tab
// next to the requested page ("Instagram and 1 more page"). Close those NTP
// companions; leave any real restored tabs alone.
void CloseCompanionNewTabs(HWND window);

// Writes an AppUserModelID onto an Edge window. Edge's own process publishes
// bare "MSEdge", while an existing taskbar pin keeps the id it was created
// with (often "MSEdge.<profile hash>"). The window has to carry the pin's id
// or the taskbar shows a second button.
void StampWindowAppUserModelId(HWND window, const wchar_t* appId);
