@echo off
rem Builds WindhawkModManager.exe with MSVC (Visual Studio C++ tools).
setlocal EnableDelayedExpansion
set VSDIR=
cd /d "%~dp0"
set VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe
for /f "usebackq delims=" %%i in (`"!VSWHERE!" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VSDIR=%%i
if not defined VSDIR (
  echo Visual Studio with the C++ tools was not found.
  exit /b 1
)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1 || exit /b 1
if not exist bin mkdir bin
if not exist obj mkdir obj
rc /nologo /fo obj\app.res app.rc || exit /b 1
cl /nologo /std:c++20 /O2 /MT /EHsc /W4 /permissive- /utf-8 /DUNICODE /D_UNICODE ^
  windhawk-mod-manager.cpp obj\app.res /Fo"obj\\" /Fe"bin\WindhawkModManager.exe" ^
  /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED ^
  /MANIFESTUAC:"level='requireAdministrator' uiAccess='false'" ^
  /MANIFESTDEPENDENCY:"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'"
exit /b %ERRORLEVEL%
