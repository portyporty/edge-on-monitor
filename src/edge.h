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

// Starts a new browser window. Returns false if the process could not be
// created at all; a successful call says nothing about whether a window will
// actually appear.
bool LaunchEdgeWindow(const std::wstring& executable, const std::wstring& forwardedArguments);

// True if the argument looks like a URL Edge should open (http(s) or
// microsoft-edge:). Used to decide whether to strip companion New Tab pages.
bool LooksLikeUrl(const std::wstring& argument);

// When Edge cold-starts from an external URL it often restores a blank New Tab
// next to the requested page ("Instagram and 1 more page"). Close those NTP
// companions; leave any real restored tabs alone.
void CloseCompanionNewTabs(HWND window);
