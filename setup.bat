@echo off
rem One-time setup: creates a virtual environment and installs the requirements.
cd /d "%~dp0"

where python >nul 2>nul
if errorlevel 1 (
    echo Python was not found. Install Python 3.10 or newer from https://www.python.org/downloads/
    echo and tick "Add python.exe to PATH" during installation, then run this file again.
    pause
    exit /b 1
)

if not exist .venv (
    echo Creating virtual environment...
    python -m venv .venv || goto :error
)

echo Installing requirements...
.venv\Scripts\python -m pip install --upgrade pip >nul
.venv\Scripts\python -m pip install -r requirements.txt || goto :error

echo.
echo Setup complete. Double-click run.bat to start the File Manager.
pause
exit /b 0

:error
echo.
echo Setup failed. See the messages above.
pause
exit /b 1
