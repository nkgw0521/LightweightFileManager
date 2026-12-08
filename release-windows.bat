@echo off
setlocal

rem Build a Windows release and update the release folder.
rem
rem   release-windows.bat            bump the patch version (x.y.Z -> x.y.Z+1), then build
rem   release-windows.bat 0.8.1      set the version to 0.8.1 instead of bumping it
rem   release-windows.bat keep       build without changing the version
rem
rem   set SKIP_SMOKE=1               skip the 5 second start-up test of the packaged exe
rem
rem release\ is only updated after the build, the ZIP check and the start-up test all pass.

cd /d "%~dp0"

rem Make sure this is the repository root, not an install/extract folder.
set "MISSING="
for %%F in (CMakeLists.txt Cargo.toml crates\fm-core\Cargo.toml crates\fm-core\src\lib.rs src\main.cpp src\app.rc src\app.ico src\app-icon.svg release\LightweightFileManager-windows-x64.zip) do if not exist "%~dp0%%F" set "MISSING=%%F"
if defined MISSING goto not_repo

set "NEWVER=%~1"
set "BUMPARG="
if "%NEWVER%"=="" set "BUMPARG=-Bump"
if /i "%NEWVER%"=="keep" set "NEWVER="
set "VSDEVCMD=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\VsDevCmd.bat"
set "CMAKE=C:\Program Files\CMake\bin\cmake.exe"
set "QT_PREFIX=C:/Qt/6.12.0/msvc2022_64"
set "BUILD_DIR=%~dp0build-windows-x64"
set "SMOKE="
if "%SKIP_SMOKE%"=="1" set "SMOKE=-SkipSmokeTest"

if "%NEWVER%"=="" if not defined BUMPARG goto have_version
if defined BUMPARG (echo [1/4] Bumping the patch version) else (echo [1/4] Setting version to %NEWVER%)
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0release-windows.ps1" -Step version -Version "%NEWVER%" %BUMPARG%
if errorlevel 1 goto failed

:have_version
if exist "%VSDEVCMD%" goto have_vsdev
echo Visual Studio 2022 Build Tools was not found:
echo %VSDEVCMD%
goto failed

:have_vsdev
echo [2/4] Initializing the x64 MSVC environment
call "%VSDEVCMD%" -arch=amd64 -host_arch=amd64
if errorlevel 1 goto failed

if exist "%BUILD_DIR%\CMakeCache.txt" goto build
echo Configuring (first build)
"%CMAKE%" -S "%~dp0." -B "%BUILD_DIR%" -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="%QT_PREFIX%"
if errorlevel 1 goto failed

:build
echo [3/4] Building
"%CMAKE%" --build "%BUILD_DIR%"
if errorlevel 1 goto failed

echo [4/4] Updating release\
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0release-windows.ps1" -Step package %SMOKE%
if errorlevel 1 goto failed

echo.
echo Release succeeded. Review and commit:
echo   git add CMakeLists.txt src release
echo   git commit
pause
exit /b 0

:not_repo
echo Required file not found: %MISSING%
echo Run this script from the repository root (the folder that has CMakeLists.txt, src\ and crates\).
echo Do not run it from the extracted distribution folder.
goto failed

:failed
echo.
echo Release FAILED. release\ was not changed after the failing step.
pause
exit /b 1
