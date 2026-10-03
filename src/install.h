#pragma once

#include <string>

// Replaces the pinned taskbar shortcut for Edge with one that points at this
// launcher, keeping the original icon, display name and AppUserModelID so the
// taskbar still treats it as Edge. The original is backed up first.
//
// Also registers HKCU overrides so http(s) and PDF opens (Spotify, desktop
// files, etc.) go through this launcher — otherwise those launches never see
// us, Edge restores a blank New Tab next to the URL, and tabs land in the
// last-focused window even when it sits on the wrong monitor.
//
// launcherArguments are this program's own switches to bake into the shortcut
// (currently only --monitor=...); the browser switches found on the shortcut
// being replaced are preserved after them.
bool InstallOverTaskbarPin(const std::wstring& launcherArguments, std::wstring* message);

// AppUserModelID currently stored on the pinned Edge shortcut, or empty.
std::wstring TaskbarPinAppUserModelId();

// Restores the backed up shortcut and removes the URL/PDF handler overrides.
bool RestoreTaskbarPin(std::wstring* message);

// Writes a shortcut into the Start Menu instead, for the case where the taskbar
// pin has to be re-pinned by hand.
bool InstallStartMenuShortcut(const std::wstring& launcherArguments, std::wstring* message);

void RestartExplorer();
