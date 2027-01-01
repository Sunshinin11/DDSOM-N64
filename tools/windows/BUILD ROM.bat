@echo off
title DDSOM 64 - ROM Builder
cd /d "%~dp0"
if not exist "bin\python\python.exe" goto zip
"bin\python\python.exe" -B "bin\scripts\builder.py" %*
exit /b
:zip
echo.
echo  Extract the whole ZIP to a folder before running this file.
echo.
pause
