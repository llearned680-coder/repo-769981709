@echo off
setlocal
cd /d "%~dp0"
rem Usage: verify_game_exe.bat "C:\Games\Anomaly"
set "GAME=%~1"
if "%GAME%"=="" set /p "GAME=Path to Anomaly folder (contains bin\): "
set "GAME=%GAME:"=%"
echo.
echo Which exe in "%GAME%\bin" contains the patch?
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0check_exe.ps1" -Path "%GAME%\bin"
echo.
echo Only the exe you actually START matters (AnomalyDX11AVX.exe or AnomalyDX11.exe).
echo If it says "NO (old build)" - the game still runs the old engine: r__detail_cold_k will be "Unknown command".
pause
