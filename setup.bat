@echo off
rem setup.bat - installs the C compiler and GTK 4 (through MSYS2) and builds the app.
rem Run it once. Needs MSYS2 installed in C:\msys64 (see README.md) and internet.

set MSYS_ROOT=C:\msys64
if not exist "%MSYS_ROOT%\usr\bin\bash.exe" (
    echo MSYS2 was not found in %MSYS_ROOT%.
    echo Install it from https://www.msys2.org first, then run this again.
    pause
    exit /b 1
)

set MSYSTEM=UCRT64
echo Installing gcc, make and GTK 4 (only the first time takes a while)...
"%MSYS_ROOT%\usr\bin\bash.exe" -lc "pacman -S --needed --noconfirm mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-gtk4 mingw-w64-ucrt-x86_64-pkgconf make"
if errorlevel 1 goto failed

echo Building...
"%MSYS_ROOT%\usr\bin\bash.exe" -lc "cd \"$(cygpath '%~dp0.')\" && make && make dist"
if errorlevel 1 goto failed

echo.
echo Done. Start the app with run.bat, or copy the build\dist folder anywhere and run filemanager.exe.
pause
exit /b 0

:failed
echo.
echo Something went wrong, see the messages above.
pause
exit /b 1
