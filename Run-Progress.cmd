@echo off
setlocal
pushd "%~dp0" || (
    echo Could not open the project folder.
    pause
    exit /b 1
)
set "report=%CD%\build\progress\SASR-Progress.xlsx"
set "lcs=%CD%\build\progress\lcs\SASR-LCS-Progress.xlsx"
if not exist "build\disc\lcs\main.scm" if not exist "build\sandbox\update\gtalcs\data\main.scm" set "lcs="
echo Refreshing SASR story progress...
ninja progress
if errorlevel 1 goto failed
if not exist "%report%" goto failed
if defined lcs if not exist "%lcs%" goto failed
if /i "%~1"=="--no-open" goto done
for %%R in ("%report%" "%lcs%") do if not "%%~R"=="" (
    start "" "%%~R"
    if errorlevel 1 (
        echo Could not open "%%~R". Check your default app for .xlsx files.
        goto error
    )
)
:done
popd
exit /b 0

:failed
echo Progress refresh failed. Close any open progress workbooks and try again.
:error
popd
pause
exit /b 1
