@echo off
setlocal

set "CXX=C:\msys64\ucrt64\bin\g++.exe"
if not exist "%CXX%" (
    echo Could not find g++ at %CXX%
    echo Install the MSYS2 UCRT64 toolchain, or point CXX at another mingw-w64 g++.
    exit /b 1
)

if not exist "%~dp0build" mkdir "%~dp0build"

"%CXX%" ^
    -std=c++17 -O2 -s ^
    -municode -mwindows ^
    -static -static-libgcc -static-libstdc++ ^
    -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 ^
    -Wall -Wextra ^
    -o "%~dp0build\edge-on-monitor.exe" ^
    "%~dp0src\main.cpp" ^
    "%~dp0src\edge.cpp" ^
    "%~dp0src\place.cpp" ^
    "%~dp0src\install.cpp" ^
    "%~dp0src\log.cpp" ^
    -lole32 -loleaut32 -luuid -ldwmapi -lshell32 -luser32 -ladvapi32

if errorlevel 1 (
    echo Build failed.
    exit /b 1
)

echo Built %~dp0build\edge-on-monitor.exe
