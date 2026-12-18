@echo off
rem Builds every part with the installed Visual Studio (x64): tray, taskpop, notepop, and the file dialog mod's test program.
setlocal
for %%p in (tray taskpop notepop filedlg) do (
  echo === %%p
  call "%~dp0%%p\build.bat" || exit /b 1
)
echo All built