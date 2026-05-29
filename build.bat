@echo off
REM =====================================================================
REM  build.bat -- one-shot build + install for foo_input_gzwav
REM
REM  Reproduces the exact working flow:
REM    1. Load the x64 MSVC environment (auto-located via vswhere).
REM    2. Verify the foobar2000 SDK is present (run fetch-sdk.bat if not).
REM    3. Configure with CMake (NMake Makefiles, Release).
REM    4. Build the component DLL.
REM    5. Install it into the foobar2000 user-components folder.
REM
REM  Just double-click it, or run from any prompt. No arguments needed.
REM =====================================================================
setlocal EnableExtensions
cd /d "%~dp0"

REM --- 1. Ensure the x64 MSVC compiler is on PATH ----------------------
where cl >nul 2>&1
if errorlevel 1 (
    echo [build] Locating Visual Studio x64 toolchain via vswhere...
    set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
    if not exist "%VSWHERE%" (
        echo [build] ERROR: vswhere.exe not found. Is Visual Studio installed?
        exit /b 1
    )
    for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
        call "%%i\VC\Auxiliary\Build\vcvars64.bat"
    )
)
where cl >nul 2>&1
if errorlevel 1 (
    echo [build] ERROR: MSVC x64 compiler ^(cl.exe^) not found.
    echo [build] Install the "Desktop development with C++" workload in Visual Studio.
    exit /b 1
)

REM --- 2. Ensure the SDK is present ------------------------------------
if not exist "src\foobar2000_SDK\foobar2000\SDK\foobar2000.h" (
    echo [build] ERROR: foobar2000 SDK not found at src\foobar2000_SDK
    echo [build] Run fetch-sdk.bat first ^(or place the SDK there manually^).
    exit /b 1
)

REM --- 3. Configure ----------------------------------------------------
echo [build] Configuring...
cmake -S . -B build -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release
if errorlevel 1 ( echo [build] ERROR: CMake configure failed. & exit /b 1 )

REM --- 4. Build --------------------------------------------------------
echo [build] Building...
cmake --build build
if errorlevel 1 ( echo [build] ERROR: build failed. & exit /b 1 )

if not exist "build\foo_input_gzwav.dll" (
    echo [build] ERROR: expected build\foo_input_gzwav.dll was not produced.
    exit /b 1
)

REM --- 5. Install ------------------------------------------------------
set "DEST=%APPDATA%\foobar2000-v2\user-components-x64\foo_input_gzwav"
if not exist "%DEST%" mkdir "%DEST%"
copy /Y "build\foo_input_gzwav.dll" "%DEST%\" >nul
if errorlevel 1 ( echo [build] ERROR: install copy failed. & exit /b 1 )

echo.
echo [build] SUCCESS
echo [build]   built:     %CD%\build\foo_input_gzwav.dll
echo [build]   installed: %DEST%\foo_input_gzwav.dll
echo [build] Restart foobar2000 to load the component.
endlocal
