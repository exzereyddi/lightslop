@echo off
setlocal enabledelayedexpansion
set "ROOT=%~dp0"
set "SRC=%ROOT%src\main.cpp"
set "RC=%ROOT%src\app.rc"
set "OUT=%ROOT%build\lightslop.exe"

rem --- locate MSVC environment (vcvars64.bat) ---
set "VCVARS="
if defined VCVARS64 set "VCVARS=%VCVARS64%"
if defined VCVARS goto :have_vcvars

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" set "VSWHERE=%ProgramFiles%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :try_paths
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"
if defined VSINSTALL if exist "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat"
if defined VCVARS goto :have_vcvars

:try_paths
for %%e in (Enterprise Professional Community BuildTools) do (
  if not defined VCVARS if exist "%ProgramFiles%\Microsoft Visual Studio\2022\%%e\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%ProgramFiles%\Microsoft Visual Studio\2022\%%e\VC\Auxiliary\Build\vcvars64.bat"
)
for %%e in (Enterprise Professional Community BuildTools) do (
  if not defined VCVARS if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\2019\%%e\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\2019\%%e\VC\Auxiliary\Build\vcvars64.bat"
)
if defined VCVARS goto :have_vcvars

where cl >nul 2>&1
if errorlevel 1 (
  echo vcvars64.bat not found. Install Visual Studio with C++ x64 tools or set VCVARS64.
  exit /b 1
)
goto :build

:have_vcvars
call "%VCVARS%" >nul 2>&1
if errorlevel 1 (
  echo Failed to call vcvars64.bat
  exit /b 1
)

:build
if not exist "%ROOT%build" mkdir "%ROOT%build"

rc /nologo /fo "%ROOT%build\app.res" "%RC%"
if errorlevel 1 (
  echo RESOURCE FAILED
  exit /b 1
)

cl /nologo /O2 /MT /EHsc /W3 /utf-8 /DUNICODE /D_UNICODE ^
  "%SRC%" ^
  "%ROOT%build\app.res" ^
  /Fo"%ROOT%build\\" ^
  /Fe"%OUT%" ^
  /link /SUBSYSTEM:WINDOWS ^
  user32.lib gdi32.lib shell32.lib ole32.lib advapi32.lib comctl32.lib comdlg32.lib msimg32.lib

if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)
echo BUILD OK: %OUT%
