@echo off
rem Starts the File Manager. Run setup.bat once before the first start.
cd /d "%~dp0"

if not exist .venv\Scripts\pythonw.exe (
    echo The app is not set up yet. Running setup first...
    call setup.bat || exit /b 1
)

start "" .venv\Scripts\pythonw.exe main.py %*
