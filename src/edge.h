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
