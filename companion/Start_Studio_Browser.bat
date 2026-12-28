@echo off
rem Browser-mode launcher for AI Passport Studio.
rem Reason: pywebview cannot create CoreWebView2 on this machine, so the
rem native window stays blank. Browser mode serves the same UI over
rem http://127.0.0.1:8642 and opens it in the default browser.
rem Fixed port so the URL is bookmarkable. A system-tray icon is available
rem in this mode: click it to reopen Studio, right-click to mute or quit.
rem 3D desktop pet stays disabled (WebView2 is unavailable on this machine).
pushd "%~dp0.."
if not exist "companion\.venv\Scripts\pythonw.exe" (
    echo companion\.venv not found. Run: python -m venv companion\.venv
    pause
    popd
    exit /b 1
)
start "" "companion\.venv\Scripts\pythonw.exe" "companion\studio_app.py" --browser --port 8642
popd
