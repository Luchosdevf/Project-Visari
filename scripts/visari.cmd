@echo off
setlocal DisableDelayedExpansion
if not defined VISARI_DISTRO set "VISARI_DISTRO=Ubuntu-24.04"
set "action=%~1"
if not defined action set "action=run"
wsl.exe --distribution "%VISARI_DISTRO%" --cd ~ --exec bash ./Project-Visari/scripts/wsl.sh "%action%" "%~2"
exit /b %errorlevel%
