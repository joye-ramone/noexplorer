@echo off
rem Builds all programs into out\ with CMake, Ninja and the clang-cl of the installed
rem Visual Studio (x64), then checks the Windhawk mods with Windhawk's compiler.
rem Usage: build.bat [CMake options]     for example: build.bat -DNOEXPLORER_VERSION=1.2.3
setlocal
set "INSTALLER=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
for /f "usebackq delims=" %%i in (`"%INSTALLER%\vswhere.exe" -latest -products * -property installationPath`) do set "VS=%%i"
if not defined VS (echo Visual Studio not found & exit /b 1)
rem vcvars64.bat looks for vswhere.exe in the PATH.
set "PATH=%PATH%;%INSTALLER%"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist "%llvmX64%\clang-cl.exe" (echo clang-cl not found: add "C++ Clang Compiler for Windows" in the Visual Studio Installer & exit /b 1)
set "MISSING="
for %%t in (cmake ninja) do where /q %%t || set "MISSING=1"
if defined MISSING (echo CMake or Ninja not found: add "C++ CMake tools for Windows" in the Visual Studio Installer & exit /b 1)

rem -U: a version given to an earlier build does not stay.
cmake -S "%~dp0." -B "%~dp0build" -G Ninja ^
  -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_CXX_COMPILER="%llvmX64%\clang-cl.exe" ^
  -DCMAKE_LINKER="%llvmX64%\lld-link.exe" ^
  -U NOEXPLORER_VERSION %*
if errorlevel 1 exit /b 1

cmake --build "%~dp0build"
if errorlevel 1 exit /b 1

rem The Windhawk mods, for 64-bit and 32-bit programs. traycore-tap is for 64-bit Explorer only, but a
rem mod without "@architecture" is compiled for both, and an error only in the 32-bit one was missed once.
call "%~dp0common\checkmod.bat" "%~dp0filedlg\file-dialog-fixed-view.wh.cpp" x86_64 i686 || exit /b 1
call "%~dp0common\checkmod.bat" "%~dp0traypop\traycore-tap.wh.cpp" x86_64 i686 || exit /b 1
echo Build OK
