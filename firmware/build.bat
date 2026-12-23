@echo off
rem ============================================================
rem  PianoPad firmware build script (Windows)
rem  Prerequisite: the project path should contain ASCII characters only
rem  (keep the whole path ASCII-only, e.g. D:\piano-pad\firmware).
rem  Outputs: build\piano_pad.uf2 (+ .elf / .bin / .hex / .map)
rem ============================================================
setlocal EnableExtensions
set "FW_DIR=%~dp0"
if "%FW_DIR:~-1%"=="\" set "FW_DIR=%FW_DIR:~0,-1%"
set "BUILD_DIR=%FW_DIR%\build"

set "PICO_SDK_PATH=%USERPROFILE%\.pico-sdk\sdk\2.2.0"
set "TOOLCHAIN=%USERPROFILE%\.pico-sdk\toolchain\14_2_Rel1"
set "CMAKE=%USERPROFILE%\.pico-sdk\cmake\v3.31.5\bin\cmake.exe"
set "NINJA=%USERPROFILE%\.pico-sdk\ninja\v1.12.1\ninja.exe"
set "PICOTOOL_DIR=%USERPROFILE%\.pico-sdk\picotool\2.2.0-a4\picotool"
set "PATH=%TOOLCHAIN%\bin;%PATH%"

if not exist "%CMAKE%" (
  echo [ERROR] cmake not found at "%CMAKE%"
  echo         Please install the Raspberry Pi Pico VS Code extension first.
  exit /b 1
)

echo [1/2] CMake configure -^> "%BUILD_DIR%"
"%CMAKE%" -S "%FW_DIR%" -B "%BUILD_DIR%" -G Ninja ^
  -DCMAKE_MAKE_PROGRAM="%NINJA%" ^
  -DPICO_SDK_PATH="%PICO_SDK_PATH%" ^
  -Dpicotool_DIR="%PICOTOOL_DIR%"
if errorlevel 1 exit /b 1

echo [2/2] Build
"%NINJA%" -C "%BUILD_DIR%"
if errorlevel 1 exit /b 1

echo.
echo Build OK -^> "%BUILD_DIR%\piano_pad.uf2"
echo Hold BOOTSEL while plugging the board into USB, then drag the .uf2 onto the RP2350 drive.
endlocal
