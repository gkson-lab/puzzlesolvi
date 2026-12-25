@echo off
rem starts puzzlesolvi. keep this file in the same folder as puzzlesolvi.exe
cd /d "%~dp0"
if not exist "puzzlesolvi.exe" (
  echo puzzlesolvi.exe isn't in this folder. put start.bat next to it and try again.
  pause
  exit /b 1
)
tasklist /fi "imagename eq puzzlesolvi.exe" 2>nul | find /i "puzzlesolvi.exe" >nul
if not errorlevel 1 (
  echo puzzlesolvi is already running.
  timeout /t 3 >nul
  exit /b 0
)
start "" "puzzlesolvi.exe"
