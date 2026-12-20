@echo off
setlocal
cd /d "%~dp0"

if not exist ".venv\Scripts\python.exe" (
    python -m venv .venv
    if errorlevel 1 goto :error
)

".venv\Scripts\python.exe" -c "import numpy, customtkinter, pyaudiowpatch" >nul 2>nul
if errorlevel 1 (
    ".venv\Scripts\python.exe" -m pip install -r requirements.txt
    if errorlevel 1 goto :error
)

start "" ".venv\Scripts\pythonw.exe" "%~dp0gui.py"
if errorlevel 1 goto :error
exit

:error
echo Startup failed. Check the message above and try again.
pause
exit /b 1
