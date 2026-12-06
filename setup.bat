@echo off
rem setup.bat - gets everything the app needs, then builds it.
rem
rem  1. Looks for MSYS2 in C:\msys64. If it is not there, installs it with winget.
rem  2. Checks the C compiler (gcc), make, pkg-config and GTK 4 (version 4.20 or newer).
rem     Anything missing or too old is installed / updated with pacman.
rem  3. Builds the app (build\filemanager.exe) and a copy that runs anywhere (build\dist).
rem
rem Run it once. Needs internet the first time.

setlocal
set MSYS_ROOT=C:\msys64
set BASH=%MSYS_ROOT%\usr\bin\bash.exe
set MSYSTEM=UCRT64
set CHERE_INVOKING=1
set GTK_MIN=4.20
set PACKAGES=mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-gtk4 mingw-w64-ucrt-x86_64-pkgconf make

echo === Step 1 of 3: MSYS2 ===
if exist "%BASH%" (
    echo MSYS2 found in %MSYS_ROOT%.
    goto check
)

echo MSYS2 is not installed. Installing it now with winget...
where winget >nul 2>nul
if errorlevel 1 goto no_winget
winget install --id MSYS2.MSYS2 -e --accept-source-agreements --accept-package-agreements
if not exist "%BASH%" goto no_msys

rem The first start of MSYS2 sets up its home folder and keys.
"%BASH%" -lc "exit 0"
echo Updating MSYS2 itself (it can ask to run twice, so it runs twice)...
"%BASH%" -lc "pacman -Syu --noconfirm"
"%BASH%" -lc "pacman -Syu --noconfirm"

:check
echo.
echo === Step 2 of 3: C compiler and GTK 4 ===
call :find_missing
if "%MISSING%"=="" goto have_all

echo Missing or too old:%MISSING%
echo Installing gcc, make, pkg-config and GTK 4 (the first time takes a few minutes)...
"%BASH%" -lc "pacman -Syu --needed --noconfirm %PACKAGES%"
if errorlevel 1 goto failed
call :find_missing
if not "%MISSING%"=="" goto still_missing

:have_all
"%BASH%" -lc "echo GCC version: $(gcc -dumpfullversion); echo GTK version: $(pkg-config --modversion gtk4); echo make version: $(make --version | head -n1)"

echo.
echo === Step 3 of 3: building the app ===
"%BASH%" -lc "cd \"$(cygpath '%~dp0.')\" && make && make dist"
if errorlevel 1 goto failed

echo.
echo Done. Start the app with run.bat, or copy the build\dist folder anywhere and run filemanager.exe.
pause
exit /b 0


rem ---- find_missing: puts the names of missing tools in MISSING (empty = all good) ----
:find_missing
set MISSING=
"%BASH%" -lc "test -x /ucrt64/bin/gcc.exe" || set MISSING=%MISSING% gcc
"%BASH%" -lc "test -x /usr/bin/make.exe" || set MISSING=%MISSING% make
"%BASH%" -lc "command -v pkg-config >/dev/null" || set MISSING=%MISSING% pkg-config
"%BASH%" -lc "pkg-config --atleast-version=%GTK_MIN% gtk4 2>/dev/null" || set MISSING=%MISSING% GTK-%GTK_MIN%-or-newer
exit /b 0


:no_winget
echo.
echo winget is not available on this PC, so MSYS2 cannot be installed automatically.
echo Install MSYS2 from https://www.msys2.org to %MSYS_ROOT%, then run setup.bat again.
pause
exit /b 1

:no_msys
echo.
echo MSYS2 did not end up in %MSYS_ROOT%.
echo Install it from https://www.msys2.org to %MSYS_ROOT% (the default folder), then run setup.bat again.
pause
exit /b 1

:still_missing
echo.
echo These are still missing after installing:%MISSING%
echo Open "MSYS2 UCRT64" from the Start menu and run:
echo     pacman -Syu
echo then run setup.bat again.
pause
exit /b 1

:failed
echo.
echo Something went wrong, see the messages above.
pause
exit /b 1
