@echo off
setlocal
pushd "%~dp0" || (
    echo Could not open the project folder.
    pause
    exit /b 1
)
set "report=%CD%\build\progress\SALF-STORIES-Progress.xlsx"
echo Refreshing SALF VCS progress...
ninja progress
if errorlevel 1 goto failed
if not exist "%report%" goto failed
if /i "%~1"=="--no-open" goto done
start "" "%report%"
if errorlevel 1 (
    echo Could not open "%report%". Check your default app for .xlsx files.
    goto error
)
:done
popd
exit /b 0

:failed
echo Progress refresh failed. If the workbook is open, close it and try again.
:error
popd
pause
exit /b 1
