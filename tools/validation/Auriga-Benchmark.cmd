@echo off
setlocal
cd /d "%~dp0"
if not exist "AurigaProfile" mkdir "AurigaProfile"
if not exist "Reports" mkdir "Reports"
set "mode=%~1"
if not defined mode set "mode=standard"
set "run=Reports\%RANDOM%-%RANDOM%"
set "zone=--auriga"
set "variant="
set "capture="
set "passes=1"
if /i "%mode%"=="stress" set "zone=--auriga-stress"
if /i "%mode%"=="study" set "zone=--auriga-study"
if /i "%mode%"=="short" set "zone=--auriga-corridor"
if /i "%mode%"=="blast" set "zone=--auriga-incident"
if /i "%mode%"=="ambush" set "zone=--auriga-ambush"
if /i "%mode%"=="dive" set "zone=--auriga-dive"
if /i "%mode%"=="hall" set "zone=--auriga-hall"
if /i "%mode%"=="displays" set "zone=--auriga-displays"
if /i "%mode%"=="fixed" set "variant=--auriga-hold"
if /i "%mode%"=="sweep" set "variant=--auriga-sweep"
if /i "%mode%"=="software" set "variant=--rt-backend software"
if /i "%mode%"=="reference" set "variant=--auriga-reference"
if /i "%mode%"=="repeat" set "passes=2"
if /i "%mode%"=="extended" set "passes=3"
if /i "%mode%"=="endurance" set "passes=10"
if /i "%mode%"=="capture" set "capture=1"
if /i "%mode%"=="comparison" set "capture=1"
if /i "%mode%"=="comparison" set "passes=2"
if /i "%mode%"=="gpu" set "REBORN_RQ_TIMING=1"
mkdir "%run%" || exit /b 1
for /L %%i in (1,1,%passes%) do (
  call :play %%i
  if errorlevel 1 goto failed
)
if exist "check_auriga.py" if /i "%mode%"=="comparison" (
  where python.exe >nul 2>&1
  if not errorlevel 1 python.exe -B "check_auriga.py" "%run%\pass-1" --compare "%run%\pass-2" --html "%run%\compare.html"
)
echo.
echo Results in "%CD%\%run%"
if "%~1"=="" pause
exit /b 0
:play
set "action=--fullscreen --auriga-benchmark"
if defined capture set "action=--headless --auriga-capture"
if /i "%mode%"=="comparison" if "%1"=="2" set "variant=--auriga-reference"
set "profile=%CD%\AurigaProfile"
set "disc=%CD%\..\ISO"
pushd "%run%" || exit /b 1
start "" /wait "%~dp0AlienResurrectionReborn.exe" %zone% %action% pass-%1 --renderer hw --gpu-driver vulkan --loc ru --save-dir "%profile%" --disc "%disc%" %variant% > pass-%1.log 2>&1
set "rc=%errorlevel%"
if not exist "pass-%1\report.json" set "rc=1"
if exist "pass-%1\summary.txt" type "pass-%1\summary.txt"
if exist "pass-%1\report.json" (
  findstr /R /C:"complete.*:false" "pass-%1\report.json" >nul
  if not errorlevel 1 set "rc=2"
)
popd
exit /b %rc%
:failed
echo Run interrupted or failed. See %run%
if "%~1"=="" pause
exit /b 1
