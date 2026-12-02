@echo off
<<<<<<< HEAD
powershell.exe -NoProfile -ExecutionPolicy Bypass -File ".\install.ps1"
pause
=======
setlocal
cd /d "%~dp0"
set "QUIET_ARGS="
if /i "%~1"=="/q" set "QUIET_ARGS=-Quiet"
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" %QUIET_ARGS%
set "INSTALL_EXIT_CODE=%ERRORLEVEL%"
if not defined CI if not defined QUIET_ARGS pause
exit /b %INSTALL_EXIT_CODE%
>>>>>>> master
