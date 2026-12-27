@echo off
setlocal EnableExtensions EnableDelayedExpansion
cd /d "%~dp0"

rem ============================================================
rem  Anomaly engine: build + deploy.
rem  Put this file next to engine-vs2022.sln (repo root).
rem  Usage:  build_and_deploy.bat [DX11-AVX ^| DX11] ["C:\Games\Anomaly"] [ALL]
rem  IMPORTANT: renderer (xrRender_R4) is a STATIC lib -> it is linked
rem  into AnomalyDX11AVX.exe / AnomalyDX11.exe. That EXE is what must be replaced.
rem ============================================================

set "CFG=%~1"
if "%CFG%"=="" set "CFG=DX11-AVX"
set "GAME=%~2"
set "ALL=%~3"

set "EXE="
if /I "%CFG%"=="DX11-AVX" set "EXE=AnomalyDX11AVX.exe"
if /I "%CFG%"=="DX11" set "EXE=AnomalyDX11.exe"
if not defined EXE goto :badcfg

if not exist "engine-vs2022.sln" goto :nosln

if "%GAME%"=="" set /p "GAME=Path to Anomaly folder (the one that contains bin\): "
set "GAME=%GAME:"=%"
if not exist "%GAME%\bin\" goto :nogame

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :novs
set "MSB="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -requires Microsoft.Component.MSBuild -find MSBuild\**\Bin\MSBuild.exe`) do set "MSB=%%i"
if not defined MSB goto :novs

echo.
echo [1/4] Building solution: Configuration=%CFG%  Platform=x64
echo       (first build can take 10-30 minutes)
"%MSB%" engine-vs2022.sln /m /nologo /v:minimal /p:Configuration=%CFG% /p:Platform=x64 /flp:logfile=build_errors.log;errorsonly
if errorlevel 1 goto :buildfail

echo.
echo [2/4] Looking for freshly built %EXE%
set "BUILT=%~dp0..\_build\_game\bin_dbg\%EXE%"
for %%F in ("%BUILT%") do set "BUILT=%%~fF"
if not exist "%BUILT%" goto :noexe

echo.
echo [3/4] Checking that the EXE really contains the patch (r__detail_cold_k)
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0check_exe.ps1" -Path "%BUILT%" -MaxAgeMin 180
if errorlevel 1 goto :nostring

echo.
echo [4/4] Deploying to "%GAME%\bin"
if exist "%GAME%\bin\%EXE%" if not exist "%GAME%\bin\%EXE%.bak" copy /y "%GAME%\bin\%EXE%" "%GAME%\bin\%EXE%.bak" >nul
copy /y "%BUILT%" "%GAME%\bin\%EXE%" >nul
if errorlevel 1 goto :copyfail
if /I "%ALL%"=="ALL" copy /y "%~dp0..\_build\_game\bin_dbg\*.dll" "%GAME%\bin\" >nul

echo.
echo Final check of the game folder:
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0check_exe.ps1" -Path "%GAME%\bin\%EXE%"
echo.
echo DONE. Start the game with %EXE% (NOT with another exe!), open console (~) and type:  r__detail_cold_k
echo Expected answer: the current value (20). Backup of the old exe: %EXE%.bak
echo.
pause
exit /b 0

:badcfg
echo Unsupported configuration "%CFG%". Use DX11-AVX or DX11.
goto :fail
:nosln
echo engine-vs2022.sln not found. Put this .bat into the repo root (next to engine-vs2022.sln).
goto :fail
:nogame
echo Folder "%GAME%\bin" not found. Give the path of the Anomaly folder that contains bin\.
goto :fail
:novs
echo Visual Studio 2022 with "Desktop development with C++" (MSBuild) not found.
goto :fail
:buildfail
echo.
echo BUILD FAILED. See build_errors.log in this folder (and the SDK folders ..\sdk, ..\_build next to the repo).
goto :fail
:noexe
echo Built exe not found: %BUILT%
echo Look in ..\_build\_game\bin_dbg\ and in build_errors.log.
goto :fail
:nostring
echo.
echo The EXE does not contain the new command or is too old -> the build did not include your changes.
echo Make sure you build THIS repo folder and the files are saved (Ctrl+Shift+S in VS).
goto :fail
:copyfail
echo Copy failed. Close the game/launcher completely (the exe is locked) and run again.
goto :fail
:fail
echo.
pause
exit /b 1
