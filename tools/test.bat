@echo off
setlocal
set CONFIG=%1
if "%CONFIG%"=="" set CONFIG=release
call "%~dp0build.bat" %CONFIG% || exit /b 1
cd /d "%~dp0.."
ctest --preset %CONFIG% || exit /b 1
