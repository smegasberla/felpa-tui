@echo off
rem felpa installer wrapper for cmd.exe.
rem All arguments are passed through to install.ps1.
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" %*
exit /b %ERRORLEVEL%
