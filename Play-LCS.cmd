@echo off
setlocal
powershell.exe -NoLogo -NoProfile -NonInteractive -File "%~dp0run.ps1" -Play LCS
if errorlevel 1 pause
