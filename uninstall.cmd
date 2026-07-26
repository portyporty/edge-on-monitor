@echo off
setlocal

set "DEST=%LOCALAPPDATA%\edge-on-monitor"

if not exist "%DEST%\edge-on-monitor.exe" (
    echo Nothing installed at %DEST%.
    exit /b 1
)

"%DEST%\edge-on-monitor.exe" --uninstall --quiet --log
if errorlevel 1 (
    echo Restore failed. See %DEST%\log.txt
    exit /b 1
)

"%DEST%\edge-on-monitor.exe" --restart-explorer
echo Original Edge shortcut restored.
