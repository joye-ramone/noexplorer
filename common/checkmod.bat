@echo off
rem Compiles a Windhawk mod the way Windhawk does, as a check that Windhawk will accept it.
rem Usage: checkmod.bat MODFILE TARGET...      TARGET: x86_64 (64-bit programs), i686 (32-bit)
rem The mod's id, version and compiler options are read from its header.
rem Without Windhawk there is nothing to check with, and that is not an error.
setlocal
set "MOD=%~f1"
set "WH=%ProgramFiles%\Windhawk"
if not exist "%WH%\Compiler\bin\clang++.exe" (echo Windhawk not found: %~nx1 was not compiled & exit /b 0)
for /d %%v in ("%WH%\Engine\*") do set "ENGINE=%%v"
if not defined ENGINE (echo Windhawk's engine folder not found & exit /b 1)
for /f "tokens=3" %%a in ('findstr /b /c:"// @id " "%MOD%"') do set "ID=%%a"
for /f "tokens=3" %%a in ('findstr /b /c:"// @version " "%MOD%"') do set "VERSION=%%a"
for /f "tokens=2,*" %%a in ('findstr /b /c:"// @compilerOptions " "%MOD%"') do set "OPTIONS=%%b"
if not defined ID (echo %~nx1: no @id in its header & exit /b 1)
shift
:next
if "%~1"=="" (echo Mod OK: %ID% & exit /b 0)
call :mod %1 || exit /b 1
shift
goto next

:mod
set "BITS=64"
if "%1"=="i686" set "BITS=32"
set "OUT=%TEMP%\%ID%_%BITS%.dll"
"%WH%\Compiler\bin\clang++.exe" -std=c++23 -O2 -shared -s -DUNICODE -D_UNICODE -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 ^
  -D_WIN32_IE=0x0A00 -DNTDDI_VERSION=0x0A000008 -D__USE_MINGW_ANSI_STDIO=0 -DWH_MOD -DWH_MOD_ID=L\"%ID%\" ^
  -DWH_MOD_VERSION=L\"%VERSION%\" "%ENGINE%\%BITS%\windhawk.lib" -x c++ "%MOD%" -include windhawk_api.h ^
  -target %1-w64-mingw32 -Wl,--export-all-symbols -o "%OUT%" %OPTIONS%
set "RESULT=%errorlevel%"
del /q "%OUT%" 2>nul
exit /b %RESULT%
