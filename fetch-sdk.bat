@echo off
REM =====================================================================
REM  fetch-sdk.bat -- download the foobar2000 SDK into src\foobar2000_SDK
REM
REM  The SDK is not redistributed in this repository. This pulls an
REM  unmodified public mirror of Peter Pawlowski's foobar2000 SDK. You may
REM  instead download the official SDK from https://www.foobar2000.org/SDK
REM  and unzip it to src\foobar2000_SDK (so that
REM  src\foobar2000_SDK\foobar2000\SDK\foobar2000.h exists).
REM =====================================================================
setlocal EnableExtensions
cd /d "%~dp0"

if exist "src\foobar2000_SDK\foobar2000\SDK\foobar2000.h" (
    echo [fetch-sdk] SDK already present at src\foobar2000_SDK -- nothing to do.
    exit /b 0
)

where git >nul 2>&1
if errorlevel 1 (
    echo [fetch-sdk] ERROR: git not found on PATH.
    exit /b 1
)

echo [fetch-sdk] Cloning foobar2000 SDK into src\foobar2000_SDK ...
git clone --depth 1 https://github.com/reupen/foobar2000-sdk-unmodified.git "src\foobar2000_SDK"
if errorlevel 1 ( echo [fetch-sdk] ERROR: clone failed. & exit /b 1 )

rmdir /s /q "src\foobar2000_SDK\.git" 2>nul

if exist "src\foobar2000_SDK\foobar2000\SDK\foobar2000.h" (
    echo [fetch-sdk] OK: SDK ready at src\foobar2000_SDK
) else (
    echo [fetch-sdk] ERROR: clone completed but SDK layout is unexpected.
    exit /b 1
)
endlocal
