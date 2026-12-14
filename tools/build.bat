@echo off
setlocal
cd /d "%~dp0.."
set CONFIG=%1
if "%CONFIG%"=="" set CONFIG=release
where cmake >nul 2>&1 || (echo CMake 3.25+ not found. Install: winget install Kitware.CMake & exit /b 1)
where git >nul 2>&1 || (echo Git not found. Install: winget install Git.Git & exit /b 1)
set VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe
if not exist "%VSWHERE%" (echo Visual Studio not found. Install it with "Desktop development with C++". & exit /b 1)
cmake --preset default || exit /b 1
cmake --build --preset %CONFIG% || exit /b 1
