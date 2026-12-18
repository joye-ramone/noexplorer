@echo off
rem Builds dlgtest.exe (the mod's code in a test program) with the installed Visual Studio (x64),
rem and, when Windhawk is installed, compiles the mod itself the way Windhawk does, as a check.
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
if not defined VS (echo Visual Studio not found & exit /b 1)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
cl /nologo /std:c++17 /O2 /W4 /EHsc /DUNICODE /D_UNICODE dlgtest.cpp || exit /b 1
del /q dlgtest.obj 2>nul
echo Build OK

set "WH=%ProgramFiles%\Windhawk"
if not exist "%WH%\Compiler\bin\clang++.exe" (echo Windhawk not found: the mod itself was not compiled & exit /b 0)
for /d %%v in ("%WH%\Engine\*") do set "ENGINE=%%v"
if not defined ENGINE (echo Windhawk's engine folder not found & exit /b 1)
for %%t in (x86_64 i686) do call :mod %%t || exit /b 1
echo Mod OK
exit /b 0

:mod
set "BITS=64"
if "%1"=="i686" set "BITS=32"
"%WH%\Compiler\bin\clang++.exe" -std=c++23 -O2 -shared -s -DUNICODE -D_UNICODE -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 ^
  -D_WIN32_IE=0x0A00 -DNTDDI_VERSION=0x0A000008 -D__USE_MINGW_ANSI_STDIO=0 -DWH_MOD -DWH_MOD_ID=L\"file-dialog-fixed-view\" ^
  -DWH_MOD_VERSION=L\"0.2\" "%ENGINE%\%BITS%\windhawk.lib" -x c++ file-dialog-fixed-view.wh.cpp -include windhawk_api.h ^
  -target %1-w64-mingw32 -Wl,--export-all-symbols -o "%TEMP%\file-dialog-fixed-view_%BITS%.dll" ^
  -lole32 -lshell32 -lpropsys -luuid
set "RESULT=%errorlevel%"
del /q "%TEMP%\file-dialog-fixed-view_%BITS%.dll" 2>nul
exit /b %RESULT%
