@echo off
setlocal
pushd "%~dp0.."
if errorlevel 1 (
    echo Failed to switch to project directory.
    pause
    exit /b 1
)

if exist "companion\.venv\Scripts\pythonw.exe" (
    if "%~1"=="" (
        start "" "companion\.venv\Scripts\pythonw.exe" "companion\studio_app.py"
        popd
        exit /b 0
    ) else (
        rem Delayed expansion: a plain RC reference here is expanded when the block is parsed.
        setlocal EnableDelayedExpansion
        "companion\.venv\Scripts\python.exe" "companion\studio_app.py" %*
        set "RC=!ERRORLEVEL!"
        popd
        exit /b !RC!
    )
)

where python >nul 2>nul
if errorlevel 1 (
    echo Python 3.11+ was not found and companion\.venv is missing.
    pause
    popd
    exit /b 1
)

python "companion\studio_app.py" %*
set "RC=%ERRORLEVEL%"
popd
exit /b %RC%
