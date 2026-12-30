@echo off
setlocal
cd /d "%~dp0"
if not exist "work\game\ChuChu Rocket Universe.exe" if exist "recompdata\port\work\game\ChuChu Rocket Universe.exe" (
  set "CCR_SAVE_DIR=%~dp0recompdata\saves"
  cd /d "%~dp0recompdata\port"
)
if not exist "work\game\ChuChu Rocket Universe.exe" (
  echo The game has not been built yet. Run ReUnited.exe, or follow README.md.
  pause
  exit /b 1
)
rem After an update, ReUnited.exe builds the game again before it starts it.
if not exist "ReUnited.exe" goto built
"%~dp0ReUnited.exe" %*
if errorlevel 1 pause
exit /b
:built
cd work\game
start "" "%CD%\ChuChu Rocket Universe.exe" %*
