# edge-on-monitor

A ~290 KB Win32 launcher that makes the pinned Microsoft Edge taskbar button
open a **new window maximized on a monitor you choose** — no matter where the
previous Edge window was, and even if Edge is already running.

Windows you open any other way (Ctrl+N, a link from another app, dragging) are
left alone. The process starts on the click, places the window, and exits. Nothing
runs in the background.

```
install.cmd                  # Edge opens on the primary monitor
install.cmd --monitor=2      # Edge opens on monitor 2 (see --probe)
```

## Why this exists

On a multi-monitor setup Edge often opens new windows on the wrong display.
People usually try one of these and get stuck:

| Approach | Why it fails |
| --- | --- |
| Close Edge on the "right" monitor so it remembers | Only helps the *next cold start*. Once Edge is already running, new windows cascade from the last active frame instead. |
| Add `--window-position` / `--window-size` to the shortcut | Ignored when an Edge instance is already running. Confirmed Chromium bug: [issue 40847839](https://issues.chromium.org/issues/40847839). |
| Separate `--user-data-dir` per window | Works, but means a separate profile, cookies and session. |
| PowerToys FancyZones "move to active monitor" | Different goal (cursor/focus monitor, all apps), experimental, and [unreliable for browsers](https://github.com/microsoft/PowerToys/issues/26914). |

This tool places the window **after** it exists. That is the only approach that
works for both cold start and "Edge already open on the other monitor".

### Related: PowerToys FancyZones

[FancyZones](https://learn.microsoft.com/en-us/windows/powertoys/fancyzones) can
move newly created windows to the monitor under the cursor. That is useful if you
want *every* app to follow focus.

edge-on-monitor is for a different job:

- **only Edge** (not every app)
- a **fixed** monitor you pick once (not wherever the cursor happens to be)
- **~290 KB**, no always-on service

If FancyZones already does what you want, keep using it. If you want the Edge
taskbar button to always open on a specific screen, that is this.

## Features

- Opens Edge maximized on a chosen monitor from the taskbar pin
- Works whether Edge is closed or already open on another display
- Does not touch windows you moved or opened yourself
- Keeps Edge's icon, profile, and taskbar grouping (`AppUserModelID`)
- Forwards other shortcut args (`--profile-directory`, URLs, Chromium switches)
- One-click install / uninstall; original pin is backed up
- Optional `--log` for timing and placement diagnostics
- Zero runtime dependencies (statically linked)

## Install

**Requirements:** Windows 10/11, Microsoft Edge, a mingw-w64 g++ to build
(MSYS2 UCRT64 by default). No Visual Studio, no .NET, no admin rights.

```bat
git clone https://github.com/bozkurto21/edge-on-monitor.git
cd edge-on-monitor
install.cmd
```

`install.cmd` builds, copies the exe to `%LOCALAPPDATA%\edge-on-monitor\`,
replaces the pinned Edge shortcut, and restarts Explorer so the taskbar reloads.

Pick a monitor other than primary:

```bat
build\edge-on-monitor.exe --probe     # list monitors and indices
install.cmd --monitor=2
```

Undo:

```bat
uninstall.cmd
```

### What install changes on your PC

| Path | Role |
| --- | --- |
| `%LOCALAPPDATA%\edge-on-monitor\edge-on-monitor.exe` | Running copy the taskbar calls |
| `%LOCALAPPDATA%\edge-on-monitor\pinned-shortcut-backup.lnk` | Your original Edge pin |
| `%LOCALAPPDATA%\edge-on-monitor\log.txt` | Only if you pass `--log` |
| Taskbar pin `Microsoft Edge.lnk` | Target rewritten to the launcher; icon and AppUserModelID kept |

Nothing under `Program Files`. No services. No registry keys beyond what the
shortcut itself carries. `uninstall.cmd` restores the backed-up pin.

**Side effect of `--restart-explorer`:** some tray icons (Spotify, NVIDIA, …)
may disappear until those apps are restarted or the PC is rebooted. They listen
poorly for Windows' `TaskbarCreated` message. The apps keep running; only the
icons vanish.

## Usage

| Flag | Effect |
| --- | --- |
| *(none)* | New Edge window on the primary monitor |
| `--monitor=primary` | Same as default |
| `--monitor=N` | Monitor N from `--probe` |
| `--monitor=\\.\DISPLAY2` | By device name |
| `--install` / `--uninstall` | Replace / restore the taskbar pin |
| `--install-startmenu` | Shortcut to pin by hand instead |
| `--restart-explorer` | Reload the taskbar |
| `--probe` | List monitors and Edge frames |
| `--log` | Append to `%LOCALAPPDATA%\edge-on-monitor\log.txt` |
| `--quiet` | No install dialog |
| anything else | Forwarded to `msedge.exe` |

## How it works

1. Snapshot the Edge browser frames that already exist.
2. Hook `EVENT_OBJECT_SHOW` (plus a 40 ms poll for frames that appear before they
   have a title).
3. Start `msedge.exe --new-window`, forwarding shortcut arguments.
4. When a *new* Edge frame appears, maximize it on the target monitor.
5. Re-assert for ~800 ms in case Chromium overrides placement, settle for
   ~1.5 s (session restore can spawn several windows), then exit.

Only frames created after the snapshot are touched.

### Placing a maximized window is not one call

`SetWindowPlacement` with `SW_SHOWMAXIMIZED` does nothing useful when the window
is *already* maximized: Windows only re-picks the monitor when the show state
changes. The launcher writes a restored rectangle on the target monitor, then
cycles `SW_RESTORE` / `SW_MAXIMIZE`. DWM transitions are suppressed for that
window via `DWMWA_TRANSITIONS_FORCEDISABLED` so the cycle is an instant jump
instead of a slide.

Measured on the development machine: frame detected ~94 ms after the click,
corrected ~27 ms later.

## Findings (why the "obvious" fixes fail)

### 1. `--window-position` / `--window-size` ignored when Edge is already running

**Status:** open Chromium bug, [issue 40847839](https://issues.chromium.org/issues/40847839)
(P3 / S4 / Status: New / no assignee / no code changes as of 2026). Filed 2022 by
a Microsoft Edge engineer; still reproducible today.

A second `msedge.exe` does not start a browser. It finds the running instance's
hidden `Chrome_MessageWindow`, sends its command line over `WM_COPYDATA`, and
exits. Placement is applied in
[`GetSavedWindowBoundsAndShowState`](https://chromium.googlesource.com/chromium/src/+/refs/heads/main/chrome/browser/ui/browser_window_state.cc),
which reads `base::CommandLine::ForCurrentProcess()` — the *already running*
process — not the relayed command line. So the switches are silently dropped.

Writeup by the reporter: [Chromium Startup (Eric Lawrence)](https://textslashplain.com/2022/06/15/chromium-startup/).
Older reports go back to at least [2013](https://groups.google.com/a/chromium.org/g/chromium-discuss/c/Ki6bp3kwu78).

The only documented escape is `--user-data-dir` (separate profile). Otherwise
you place the window after it exists — which is what this tool does.

### 2. `--window-size` also overrides `window.open()` popup dimensions

Same issue, comment #6. Independently reproduced here in 2026 on Edge:

| | Launched with `--window-size=300,610` | Control (no flag) |
| --- | --- | --- |
| Page asked for | 900 × 300 | 900 × 300 |
| Actual viewport | **300 × 610** | **900 × 300** |

Both runs used the same outer browser size; only the command-line flag differed.
So the flag, not the parent window size, is what stomps the page's
`window.open(..., "width=900,height=300")`.

Minimal repro: [`tools/popup-size-test/`](tools/popup-size-test/).

### 3. `SetWindowPlacement` does not move an already-maximized window

Not a Chromium bug — a Windows behaviour that is easy to miss.
`SetWindowPlacement` with a new `rcNormalPosition` and `SW_SHOWMAXIMIZED` leaves
an already-maximized window where it is. You must change the show state
(restore → maximize) for Windows to re-evaluate which monitor to maximize onto.

## Chrome / Brave / Vivaldi

Not tested. They share the same Chromium placement path, so the command-line bug
almost certainly applies. This tool currently hard-codes `msedge.exe`. Extending
it is a small change; open an issue if you want it.

## Build

```bat
build.cmd
```

Output: `build\edge-on-monitor.exe` (statically linked, no DLL dependencies).

## Layout

```
src/main.cpp      args, watcher, exit conditions
src/edge.cpp      find Edge, identify real frames, launch
src/place.cpp     monitor resolution and maximize-on-target
src/install.cpp   shortcut read/write including AppUserModelID
src/log.cpp       file logging (GUI subsystem, no console)
tools/            probe helpers and the popup-size repro
build.cmd / install.cmd / uninstall.cmd
```




