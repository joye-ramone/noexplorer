@echo off
rem Builds traycore.exe, trayhost.exe and traytest.exe with the installed Visual Studio (x64).
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
if not defined VS (echo Visual Studio not found & exit /b 1)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
cl /nologo /std:c++17 /O2 /W4 /EHsc /DUNICODE /D_UNICODE traycore.cpp /link /SUBSYSTEM:WINDOWS || exit /b 1
cl /nologo /std:c++17 /O2 /W4 /EHsc /DUNICODE /D_UNICODE trayhost.cpp /link /SUBSYSTEM:WINDOWS || exit /b 1
cl /nologo /std:c++17 /O2 /W4 /EHsc /DUNICODE /D_UNICODE traytest.cpp || exit /b 1
del /q traycore.obj trayhost.obj traytest.obj 2>nul
echo Build OK
