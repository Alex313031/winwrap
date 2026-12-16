@echo off
REM This bat is for CI artifacts, to allow running all test binaries together.
REM
REM It sits at the top of an unpacked artifact, beside the x86 and x64
REM directories, and runs every winwrap_test.exe under them: each
REM architecture, the static and the shared form, and the debug builds where
REM the artifact has them. Each is run from its own directory, because the
REM shared form needs the winwrap.dll beside it.
REM
REM   run_all_tests.bat            run everything, then wait for a key
REM   run_all_tests.bat /nopause   the same without waiting, for a script
REM
REM The exit code is the number of test binaries that failed.
REM
REM Nothing in here is newer than Windows XP's cmd.exe.

setlocal
cd /d "%~dp0"

set RAN=0
set FAILED=0
set SKIPPED=0
set FAILEDLIST=

REM The x64 builds need a 64-bit Windows. PROCESSOR_ARCHITEW6432 is how a
REM 32-bit cmd.exe on one says so.
set HAS64=0
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set HAS64=1
if /i "%PROCESSOR_ARCHITEW6432%"=="AMD64" set HAS64=1
if /i "%PROCESSOR_ARCHITECTURE%"=="ARM64" set HAS64=1
if /i "%PROCESSOR_ARCHITEW6432%"=="ARM64" set HAS64=1

for %%A in (x86 x64) do for %%C in (release debug) do for %%F in (static dll) do call :run %%A %%C %%F

echo.
echo ============================================================
echo  %RAN% test binaries run, %FAILED% failed, %SKIPPED% skipped
if not "%FAILEDLIST%"=="" echo  Failed:%FAILEDLIST%
if "%RAN%"=="0" echo  No winwrap_test.exe found under %~dp0
echo ============================================================

if /i not "%~1"=="/nopause" pause
exit /b %FAILED%

REM --- One test binary: architecture, configuration, form -------------------
REM A release build is in <arch>\<form>, a debug one in <arch>\debug\<form>.
:run
set DIR=%1\%2\%3
if "%2"=="release" set DIR=%1\%3
if not exist "%DIR%\winwrap_test.exe" goto :eof
if "%1"=="x64" if "%HAS64%"=="0" goto :skip
echo.
echo ==== %DIR% ====================================
pushd "%DIR%"
winwrap_test.exe
set RESULT=%ERRORLEVEL%
popd
set /a RAN+=1
if "%RESULT%"=="0" goto :eof
echo FAILED: %DIR%
set /a FAILED+=1
set FAILEDLIST=%FAILEDLIST% %DIR%
goto :eof

:skip
echo.
echo ==== %DIR%: skipped, this Windows is 32-bit
set /a SKIPPED+=1
goto :eof
