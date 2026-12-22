@echo off
rem Tapecut local build (Release). Usage: scripts\build.cmd [x64^|arm64]
rem Result: build-x64 or build-arm64. The ARM64 version is built on Windows ARM64.
setlocal
set "ARCH=%~1"
if "%ARCH%"=="" set "ARCH=x64"
if /i "%ARCH%"=="x64" (
  set "VCVARS=vcvars64.bat"
  set "VCTOOLS=Microsoft.VisualStudio.Component.VC.Tools.x86.x64"
  set "QTDEFAULT=C:\Qt-oss\6.8.3\msvc2022_64"
) else if /i "%ARCH%"=="arm64" (
  set "VCVARS=vcvarsarm64.bat"
  set "VCTOOLS=Microsoft.VisualStudio.Component.VC.Tools.ARM64"
  set "QTDEFAULT=C:\Qt-oss\6.8.3\msvc2022_arm64"
) else (
  echo usage: scripts\build.cmd [x64^|arm64]
  exit /b 1
)
set "VSDIR="
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires %VCTOOLS% -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (
  echo Visual Studio with the C++ tools for %ARCH% was not found
  exit /b 1
)
call "%VSDIR%\VC\Auxiliary\Build\%VCVARS%" >nul || exit /b 1
rem UTF-8 console so the Japanese cl's /showIncludes matches ninja's deps prefix.
chcp 65001 >nul

if "%QT_ROOT%"=="" set "QT_ROOT=%QTDEFAULT%"
cd /d "%~dp0.." || exit /b 1
if not exist build-%ARCH%\build.ninja (
  cmake -S . -B build-%ARCH% -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="%QT_ROOT%" || exit /b 1
)
cmake --build build-%ARCH% --parallel 8 || exit /b 1
