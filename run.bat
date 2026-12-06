@echo off
rem run.bat - starts File Manager Pro. Build it first with setup.bat.
rem
rem If the app does not open, look at %LOCALAPPDATA%\FileManagerC\app.log
rem (the app writes every problem there).

if not exist "%~dp0build\dist\filemanager.exe" (
    echo The app is not built yet. Run setup.bat first.
    pause
    exit /b 1
)
start "" "%~dp0build\dist\filemanager.exe" %*
