@echo off
setlocal
powershell.exe -NoLogo -NoProfile -NonInteractive -File "%~dp0run.ps1" -Build -LcsStoryTest
if errorlevel 1 pause
