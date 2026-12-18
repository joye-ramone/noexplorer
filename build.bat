@echo off
rem Builds every part with the installed Visual Studio (x64): traypop, taskpop, notepop, volpop, and the file dialog mod's test program.
setlocal
for %%p in (traypop taskpop notepop volpop filedlg) do (
  echo === %%p
  call "%~dp0%%p\build.bat" || exit /b 1
)
echo All built