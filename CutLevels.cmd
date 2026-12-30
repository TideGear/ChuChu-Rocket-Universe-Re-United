@echo off
setlocal
cd /d "%~dp0"
if not exist "work\venv\Scripts\python.exe" if exist "recompdata\port\work\venv\Scripts\python.exe" (
  set "CCR_SAVE_DIR=%~dp0recompdata\saves"
  cd /d "%~dp0recompdata\port"
)
if not exist "work\venv\Scripts\python.exe" (
  echo Please run setup.sh first.
  pause
  exit /b 1
)
rem After an update, ReUnited.exe builds the game again before it opens the list.
if not exist "ReUnited.exe" goto built
"%~dp0ReUnited.exe" --cut %*
if errorlevel 1 pause
exit /b
:built
"work\venv\Scripts\python.exe" -u tools\cut_levels.py %*
if errorlevel 1 pause
