@echo off
rem Compiles the mod the way Windhawk does, for 64-bit and 32-bit programs, as a check.
rem Without Windhawk there is nothing to check with, and that is not an error.
setlocal
cd /d "%~dp0"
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
