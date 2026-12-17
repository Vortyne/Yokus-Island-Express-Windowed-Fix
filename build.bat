@echo off
rem Builds build\XINPUT9_1_0.dll (64-bit) with the Visual Studio C++ tools.
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (echo vswhere.exe not found: install Visual Studio or its Build Tools with the C++ workload. & exit /b 1)
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (echo No Visual Studio install with the C++ x64 tools was found. & exit /b 1)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build
cl /nologo /O2 /W3 /MT /LD src\xinput9_1_0.c /Fobuild\ /Fdbuild\ /link /OUT:build\XINPUT9_1_0.dll /IMPLIB:build\xinput9_1_0.lib user32.lib gdi32.lib dxguid.lib || exit /b 1
echo Built build\XINPUT9_1_0.dll
