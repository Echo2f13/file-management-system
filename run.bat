@echo off
rem run.bat - starts File Manager Pro. Build it first with setup.bat.
if exist "%~dp0build\dist\filemanager.exe" (
    start "" "%~dp0build\dist\filemanager.exe" %*
) else (
    echo The app is not built yet. Run setup.bat first.
    pause
)
