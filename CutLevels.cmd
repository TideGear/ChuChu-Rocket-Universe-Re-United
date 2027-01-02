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
if exist "work\edition.txt" findstr /x /l "1.3.0" "work\edition.txt" >nul && goto imported
"work\venv\Scripts\python.exe" -u tools\cut_levels.py %*
if errorlevel 1 pause
exit /b
:imported
for /f "usebackq delims=" %%i in ("work\source.txt") do "work\venv\Scripts\python.exe" -X utf8 tools\cut_import.py --windows "%%i\.." "work\game\ChuChu Rocket Universe_Data\StreamingAssets\AssetBundles\osx"
if errorlevel 1 (
  pause
  exit /b 1
)
pushd work\game
"ChuChu Rocket Universe.exe" %*
popd
