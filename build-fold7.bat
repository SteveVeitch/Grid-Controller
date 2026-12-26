@echo off
setlocal
cd /d "%~dp0shells\android"

rem build-fold7.bat — build the Fold7 (Android arm64) APK via Gradle + CMake.
rem Runs from a VS dev environment: juceaide's host bootstrap needs a compiler on PATH.
rem Usage:
rem   build-fold7.bat               build the debug APK
rem   build-fold7.bat install       build + install the debug APK on the connected Fold7 and launch
rem   build-fold7.bat release       build the release APK (the only build whose pacing numbers are meaningful)
rem   build-fold7.bat spike         story 41: build + install + launch the host-spike card (debug)
rem   build-fold7.bat spike-release story 41: build the host-spike release APK (install with adb)

set "VCVARS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
set "JAVA_HOME=C:\Program Files\Android\Android Studio\jbr"
set "ADB=%LOCALAPPDATA%\Android\Sdk\platform-tools\adb.exe"

if not exist "%VCVARS%" echo [build-fold7] VS dev prompt not found: "%VCVARS%" & exit /b 1
if not exist "%JAVA_HOME%\bin\java.exe" echo [build-fold7] Android Studio JBR not found: "%JAVA_HOME%" & exit /b 1

call "%VCVARS%" >nul 2>&1
if errorlevel 1 echo [build-fold7] vcvars64 failed & exit /b 1

set "TASK=assembleDebug"
set "APK=app\build\outputs\apk\debug\app-debug.apk"
set "SPIKE_ARG="
if /i "%~1"=="release" (
    set "TASK=assembleRelease"
    set "APK=app\build\outputs\apk\release\app-release.apk"
)
if /i "%~1"=="spike" (
    set "TASK=installDebug"
    set "APK=app\build\outputs\apk\debug\app-debug.apk"
    set "SPIKE_ARG=-Pgc.hostSpike=true"
)
if /i "%~1"=="spike-release" (
    set "TASK=assembleRelease"
    set "APK=app\build\outputs\apk\release\app-release.apk"
    set "SPIKE_ARG=-Pgc.hostSpike=true"
)

echo [build-fold7] building %TASK%...
call gradlew.bat %TASK% --no-daemon %SPIKE_ARG%
if errorlevel 1 echo [build-fold7] build FAILED & exit /b 1

if /i "%~1"=="spike" (
    echo [build-fold7] launching the host-spike card...
    "%ADB%" shell am force-stop uk.steveveitch.gridcontroller
    "%ADB%" shell am start -n uk.steveveitch.gridcontroller/.MainActivity
)

if /i "%~1"=="install" (
    echo [build-fold7] installing on the connected device...
    call gradlew.bat installDebug --no-daemon
    if errorlevel 1 echo [build-fold7] install FAILED - is the Fold7 connected with USB debugging? & exit /b 1
    echo [build-fold7] launching uk.steveveitch.gridcontroller/.MainActivity
    "%ADB%" shell am start -n uk.steveveitch.gridcontroller/.MainActivity
)

echo [build-fold7] OK: %~dp0shells\android\%APK%
exit /b 0
