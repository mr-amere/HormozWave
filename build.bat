@echo off
setlocal
set VCVARS=
set VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe
if exist "%VSWHERE%" (
  for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
    if exist "%%i\VC\Auxiliary\Build\vcvars64.bat" set VCVARS=%%i\VC\Auxiliary\Build\vcvars64.bat
  )
)
if not defined VCVARS if exist "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" (
  set VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat
)
if not defined VCVARS (
  echo MSVC vcvars64.bat not found! Install Visual Studio 2022 C++ Build Tools.
  exit /b 1
)
call "%VCVARS%" >nul
if errorlevel 1 exit /b 1

set ROOT=%~dp0
cd /d "%ROOT%"

echo === Compiling HormozWave.asi (x64 Release) ===
cl /nologo /LD /O2 /EHsc /std:c++17 /MT /DUNICODE /D_UNICODE /Isrc /Fe:HormozWave.asi src\main.cpp /link ole32.lib windowscodecs.lib mfplat.lib mfreadwrite.lib mfuuid.lib user32.lib gdi32.lib shell32.lib uuid.lib
if errorlevel 1 exit /b 1

echo === Compiling test_cli.exe ===
cl /nologo /O2 /EHsc /std:c++17 /MT /DUNICODE /D_UNICODE /Isrc /Fe:test_cli.exe src\test_cli.cpp /link ole32.lib windowscodecs.lib mfplat.lib mfreadwrite.lib mfuuid.lib
if errorlevel 1 exit /b 1

echo === Build succeeded! ===
dir /b HormozWave.asi test_cli.exe
