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
"work\venv\Scripts\python.exe" -u tools\multiplayer.py %*
if errorlevel 1 pause
