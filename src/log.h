#pragma once

#include <windows.h>

// Diagnostics go to %LOCALAPPDATA%\edge-on-monitor\log.txt. The launcher is a
// GUI-subsystem process with no console, so this is the only way to see what it
// decided to do. Enabled with --log.
void LogEnable();
void LogF(const wchar_t* format, ...);
void LogShutdown();
