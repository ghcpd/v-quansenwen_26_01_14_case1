@echo off
REM run.bat - Stress test runner for refcount race condition demo (Windows)
REM
REM This script builds and runs the test multiple times to trigger
REM the intermittent race condition.

setlocal enabledelayedexpansion

REM Configuration - can be overridden via environment
if "%ITERATIONS%"=="" set ITERATIONS=50000
if "%READERS%"=="" set READERS=8
if "%RUNS%"=="" set RUNS=5

echo ==============================================
echo   Refcount Race Condition Test Runner
echo ==============================================
echo.
echo Configuration:
echo   Iterations per run: %ITERATIONS%
echo   Reader threads:     %READERS%
echo   Number of runs:     %RUNS%
echo.

REM Navigate to project directory
cd /d "%~dp0\.."

REM Build
echo Building project...
where gcc >nul 2>&1
if %errorlevel% neq 0 (
    echo ERROR: gcc not found. Please install MinGW-w64 or use MSYS2.
    echo.
    echo Installation options:
    echo   1. MSYS2: https://www.msys2.org/
    echo      Then: pacman -S mingw-w64-x86_64-gcc
    echo   2. MinGW-w64: https://www.mingw-w64.org/
    exit /b 1
)

gcc -std=c11 -Wall -Wextra -D_WIN32_WINNT=0x0600 -O1 -o refcount_race.exe src\refobj.c src\main.c
if %errorlevel% neq 0 (
    echo Build failed!
    exit /b 1
)
echo Build successful.
echo.

REM Track results
set total_runs=0
set failures=0
set successes=0

echo ==============================================
echo   Running Stress Tests
echo ==============================================
echo.

for /L %%r in (1,1,%RUNS%) do (
    set /a total_runs+=1
    echo|set /p="Run %%r/%RUNS%: "

    REM Run the test
    refcount_race.exe %ITERATIONS% %READERS% >nul 2>&1
    set exit_code=!errorlevel!

    if !exit_code! neq 0 (
        echo FAILURE ^(UAF detected^)
        set /a failures+=1
    ) else (
        echo PASS ^(no UAF in this run^)
        set /a successes+=1
    )
)

echo.
echo ==============================================
echo   Summary
echo ==============================================
echo Total runs:  %total_runs%
echo Failures:    %failures%
echo Successes:   %successes%
echo.

if %failures% gtr 0 (
    echo Race condition reproduced in %failures%/%total_runs% runs
    echo.
    echo The test correctly demonstrated the check-then-use
    echo race condition bug in the refcount handling.
    exit /b 1
) else (
    echo Race not triggered in %total_runs% runs
    echo.
    echo The race is timing-dependent. To increase probability:
    echo   set ITERATIONS=200000
    echo   set READERS=16
    echo   set RUNS=10
    echo   tests\run.bat
    exit /b 0
)
