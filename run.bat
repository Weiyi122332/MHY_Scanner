@echo off
set "MHY_SCANNER_HOME=%~dp0"
if not exist "%~dp0app\MHY_Scanner.exe" (echo Run build.bat first. & pause & exit /b 1)
start "" "%~dp0app\MHY_Scanner.exe" %*
