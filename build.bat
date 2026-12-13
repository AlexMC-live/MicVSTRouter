@echo off
setlocal EnableExtensions
title MicVSTRouter build

rem --- 1. Admin rights are needed once, to install tools. Re-launch elevated if needed.
net session >nul 2>&1
if %errorlevel% neq 0 (
    echo Requesting administrator rights, confirm the Windows prompt...
    powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    exit /b
)

cd /d "%~dp0"

echo ==============================================
echo   MicVSTRouter - build (CMake + Visual Studio)
echo ==============================================
echo.

rem --- 2. winget is required to auto-install missing tools
set "HAVE_WINGET=1"
where winget >nul 2>nul
if errorlevel 1 set "HAVE_WINGET=0"

rem --- 3. CMake
set "PATH=%PATH%;%ProgramFiles%\CMake\bin"
where cmake >nul 2>nul
if not errorlevel 1 goto :cmake_ok
if "%HAVE_WINGET%"=="0" goto :nowinget
echo [setup] Installing CMake...
winget install -e --id Kitware.CMake --accept-package-agreements --accept-source-agreements --silent
set "PATH=%PATH%;%ProgramFiles%\CMake\bin"
where cmake >nul 2>nul
if errorlevel 1 goto :cmake_fail
:cmake_ok

rem --- 4. Git (CMake uses it to download JUCE)
set "PATH=%PATH%;%ProgramFiles%\Git\cmd"
where git >nul 2>nul
if not errorlevel 1 goto :git_ok
if "%HAVE_WINGET%"=="0" goto :nowinget
echo [setup] Installing Git...
winget install -e --id Git.Git --accept-package-agreements --accept-source-agreements --silent
set "PATH=%PATH%;%ProgramFiles%\Git\cmd"
where git >nul 2>nul
if errorlevel 1 goto :git_fail
:git_ok

rem --- 5. Visual Studio C++ build tools
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
call :find_vs
if not "%VSPATH%"=="" goto :vs_ok
if "%HAVE_WINGET%"=="0" goto :nowinget
echo [setup] Installing Visual Studio Build Tools (3-6 GB, 10-30 min, wait for it)...
winget install -e --id Microsoft.VisualStudio.2022.BuildTools --accept-package-agreements --accept-source-agreements --override "--wait --passive --norestart --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
call :find_vs
if "%VSPATH%"=="" goto :vs_fail
:vs_ok

echo.
echo [1/3] Configuring (first run downloads JUCE, needs internet, 2-5 min)...
cmake -S . -B build -A x64
if errorlevel 1 goto :fail

echo.
echo [2/3] Building Release...
cmake --build build --config Release --parallel
if errorlevel 1 goto :fail

echo.
echo [3/3] Collecting files into dist\ ...
if not exist dist mkdir dist
copy /y "build\MicVSTRouter_artefacts\Release\MicVSTRouter.exe" "dist\" >nul
if errorlevel 1 goto :fail
copy /y "build\VST3Scanner_artefacts\Release\VST3Scanner.exe" "dist\" >nul
if errorlevel 1 goto :fail

echo.
echo DONE. Run: dist\MicVSTRouter.exe
echo Keep MicVSTRouter.exe and VST3Scanner.exe in the same folder.
start "" "dist"
pause
exit /b 0

:find_vs
set "VSPATH="
if not exist "%VSWHERE%" exit /b 0
"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath > "%TEMP%\mvr_vs.txt" 2>nul
set /p VSPATH=<"%TEMP%\mvr_vs.txt"
exit /b 0

:nowinget
echo [ERROR] winget is not available on this Windows.
echo Install "App Installer" from Microsoft Store, or install manually:
echo   CMake: https://cmake.org/download/  (tick "Add to PATH")
echo   Git:   https://git-scm.com/download/win
echo   Visual Studio Build Tools: https://visualstudio.microsoft.com/downloads/  (workload "Desktop development with C++")
goto :fail

:cmake_fail
echo [ERROR] CMake install did not finish. Install manually: https://cmake.org/download/
goto :fail

:git_fail
echo [ERROR] Git install did not finish. Install manually: https://git-scm.com/download/win
goto :fail

:vs_fail
echo [ERROR] Visual Studio Build Tools install did not finish.
echo Install manually: https://visualstudio.microsoft.com/downloads/  (Build Tools, workload "Desktop development with C++")
goto :fail

:fail
echo.
echo Build was not completed. If the error is a compiler error,
echo copy the last 30 lines of this window and send them back.
pause
exit /b 1
