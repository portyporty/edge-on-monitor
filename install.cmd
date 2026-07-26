@echo off
setlocal

REM Builds, copies the executable somewhere stable, points the pinned taskbar
REM shortcut at it and reloads the taskbar. The copy matters: pinning straight
REM at build\ would break the shortcut the moment the build output is cleaned.
REM
REM Pass a monitor to target, e.g.  install.cmd --monitor=2
REM Run  build\edge-on-monitor.exe --probe  to see the monitor indices.

set "DEST=%LOCALAPPDATA%\edge-on-monitor"

call "%~dp0build.cmd"
if errorlevel 1 exit /b 1

if not exist "%DEST%" mkdir "%DEST%"
copy /y "%~dp0build\edge-on-monitor.exe" "%DEST%\edge-on-monitor.exe" >nul
if errorlevel 1 (
    echo Could not copy the executable to %DEST%.
    exit /b 1
)

"%DEST%\edge-on-monitor.exe" --install --quiet --log %*
if errorlevel 1 (
    echo Install failed. See %DEST%\log.txt
    exit /b 1
)

"%DEST%\edge-on-monitor.exe" --restart-explorer
echo Installed %DEST%\edge-on-monitor.exe and updated the taskbar pin.
