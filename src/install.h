#pragma once

#include <string>

// Replaces the pinned taskbar shortcut for Edge with one that points at this
// launcher, keeping the original icon, display name and AppUserModelID so the
// taskbar still treats it as Edge. The original is backed up first.
//
// launcherArguments are this program's own switches to bake into the shortcut
// (currently only --monitor=...); the browser switches found on the shortcut
// being replaced are preserved after them.
bool InstallOverTaskbarPin(const std::wstring& launcherArguments, std::wstring* message);

// Restores the backed up shortcut.
bool RestoreTaskbarPin(std::wstring* message);

// Writes a shortcut into the Start Menu instead, for the case where the taskbar
// pin has to be re-pinned by hand.
bool InstallStartMenuShortcut(const std::wstring& launcherArguments, std::wstring* message);

void RestartExplorer();
