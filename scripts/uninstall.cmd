@echo off
rem felpa uninstaller wrapper for cmd.exe.
rem All arguments are passed through to uninstall.ps1.
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0uninstall.ps1" %*
exit /b %ERRORLEVEL%
