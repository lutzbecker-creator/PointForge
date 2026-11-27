@echo off
rem Erzeugt die Visual-Studio-2026-Mappe PointForge.sln und startet Visual Studio (Startbildschirm; die Mappe waehlst du dort aus).
rem Standard: Qt, VTK, SQLite und E57 (libE57Format).
rem Zusaetzlich LAS und PCL: "create_vs_solution.bat full"
rem Ohne E57 (schnellster Bau): "create_vs_solution.bat basic"
rem
rem vcpkg-Ordner: Die Developer Command Prompt setzt VCPKG_ROOT auf die
rem vcpkg-Kopie von Visual Studio (unter Program Files, nicht beschreibbar).
rem Dieses Skript bevorzugt deshalb eine eigene Installation:
rem   1. Umgebungsvariable PF_VCPKG_ROOT, falls gesetzt
rem   2. sonst C:\vcpkg, falls vorhanden
rem   3. sonst VCPKG_ROOT

cd /d "%~dp0"

if defined PF_VCPKG_ROOT set "VCPKG_ROOT=%PF_VCPKG_ROOT%"
if not defined PF_VCPKG_ROOT if exist "C:\vcpkg\vcpkg.exe" set "VCPKG_ROOT=C:\vcpkg"
if "%VCPKG_ROOT%"=="" goto novcpkg
if not exist "%VCPKG_ROOT%\vcpkg.exe" goto novcpkg
echo Verwende vcpkg: %VCPKG_ROOT%

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
rem cmake suchen: erst im PATH, dann in der Visual-Studio-Installation
where cmake >nul 2>nul
if not errorlevel 1 goto havecmake
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto nocmake
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -find Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe`) do set "CMAKE_EXE=%%i"
if not defined CMAKE_EXE goto nocmake
for %%d in ("%CMAKE_EXE%") do set "PATH=%%~dpd;%PATH%"
echo CMake gefunden: %CMAKE_EXE%

:havecmake
rem vcpkg braucht im Manifest eine feste Baseline (einmalig, braucht git im PATH)
findstr /c:"builtin-baseline" vcpkg.json >nul 2>nul
if not errorlevel 1 goto havebaseline
echo Trage vcpkg-Baseline in vcpkg.json ein ...
"%VCPKG_ROOT%\vcpkg.exe" x-update-baseline --add-initial-baseline
if errorlevel 1 goto nobaseline
:havebaseline

set PRESET=vs2026
if /i "%1"=="full" set PRESET=vs2026-full
if /i "%1"=="basic" set PRESET=vs2026-basic

rem Python (optional, Plugin "python"): PF_PYTHON_ROOT = Ordner der Python-Installation, falls CMake sie nicht selbst findet
if defined PF_PYTHON_ROOT set "Python3_ROOT=%PF_PYTHON_ROOT%"
set "PF_PYFOUND="
for /f "usebackq delims=" %%i in (`py -3 -c "import sys;print(sys.base_prefix)" 2^>nul`) do set "PF_PYFOUND=%%i"
if defined PF_PYFOUND (echo Python gefunden: %PF_PYFOUND%) else (echo Hinweis: kein Python gefunden - das Plugin "python" wird dann nicht gebaut. Python von python.org installieren oder PF_PYTHON_ROOT setzen.)
cmake --preset %PRESET% --fresh
if errorlevel 1 goto failed

set "SLN=D:\lb-id\dev\PointForge\pf-build\%PRESET%\PointForge.slnx"
if not exist "%SLN%" set "SLN=D:\lb-id\dev\PointForge\pf-build\%PRESET%\PointForge.sln"
echo Mappe erzeugt: %SLN%

rem Warten, bis alles fertig ist: keine Hintergrundprozesse von vcpkg/CMake/Ninja mehr und die Mappe unveraendert.
rem Hoechstens 180 Sekunden (ein dauerhaft laufender CMake-Prozess von Visual Studio soll nicht ewig blockieren).
echo Warte auf Abschluss aller Aufgaben ...
set /a WAITED=0
set "LASTSIZE="
set /a STABLE=0
:waitloop
set "BUSY="
for %%p in (vcpkg.exe cmake.exe ninja.exe msbuild.exe) do (
    tasklist /fi "imagename eq %%p" /nh 2>nul | find /i "%%p" >nul && set "BUSY=%%p"
)
set "SIZE="
for %%f in ("%SLN%") do set "SIZE=%%~zf"
if not defined SIZE goto notready
if "%SIZE%"=="%LASTSIZE%" (set /a STABLE+=1) else set /a STABLE=0
set "LASTSIZE=%SIZE%"
if not defined BUSY if %STABLE% GEQ 2 goto alldone
:notready
if %WAITED% GEQ 180 goto waittimeout
timeout /t 1 /nobreak >nul
set /a WAITED+=1
goto waitloop
:waittimeout
echo Hinweis: Wartezeit von 180 Sekunden abgelaufen (noch aktiv: %BUSY%). Fahre fort.
:alldone
echo Fertig.
exit /b 0

:novcpkg
echo Kein vcpkg gefunden. Installiere es lokal und starte dieses Skript erneut:
echo   git clone https://github.com/microsoft/vcpkg C:\vcpkg
echo   C:\vcpkg\bootstrap-vcpkg.bat
exit /b 1

:nocmake
echo CMake wurde nicht gefunden.
echo Oeffne den Visual Studio Installer, waehle "Aendern" und aktiviere in der Workload
echo "Desktopentwicklung mit C++" die Komponente "C++-CMake-Tools fuer Windows".
exit /b 1

:nobaseline
echo Die vcpkg-Baseline konnte nicht eingetragen werden.
echo Pruefe, ob git im PATH ist und %VCPKG_ROOT% ein vollstaendiger Git-Klon von vcpkg ist.
exit /b 1

:failed
echo Konfiguration fehlgeschlagen. Die letzten Zeilen oben zeigen die Ursache.
exit /b 1
