@echo off
setlocal
cd /d "%~dp0"

rem build-windows.bat — configure + build the Windows test-bed client (WASAPI exclusive).
rem Usage:
rem   build-windows.bat        configure if needed, build
rem   build-windows.bat test   build + run the full ctest suite
rem   build-windows.bat ui     build + launch the seven-tab UI shell

set "VCVARS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
set "CMAKE=C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
set "CTEST=C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe"
set "EXE=%~dp0build\shells\windows\grid-controller-windows.exe"

if not exist "%VCVARS%" echo [build-windows] VS dev prompt not found: "%VCVARS%" & exit /b 1
if not exist "%CMAKE%"  echo [build-windows] cmake not found: "%CMAKE%" & exit /b 1

call "%VCVARS%" >nul 2>&1
if errorlevel 1 echo [build-windows] vcvars64 failed & exit /b 1

if not exist "build\CMakeCache.txt" (
    echo [build-windows] configuring Ninja Release...
    "%CMAKE%" -G Ninja -B build -S . -DCMAKE_BUILD_TYPE=Release
    if errorlevel 1 echo [build-windows] configure FAILED & exit /b 1
)

echo [build-windows] building...
"%CMAKE%" --build build
if errorlevel 1 echo [build-windows] build FAILED & exit /b 1

if /i "%~1"=="test" (
    echo [build-windows] running ctest...
    "%CTEST%" --test-dir build --output-on-failure
    if errorlevel 1 echo [build-windows] tests FAILED & exit /b 1
)

if /i "%~1"=="ui" (
    echo [build-windows] launching the UI shell...
    rem `ui latency-leg` opts into the 60 s automated latency measurement
    rem (16th notes at 180 BPM from the app's own touch entry point); the
    rem default launch is silent.
    if /i "%~2"=="latency-leg" (
        "%EXE%" --ui --latency-leg
    ) else (
        "%EXE%" --ui
    )
    exit /b %errorlevel%
)

echo [build-windows] OK: %EXE%
exit /b 0
