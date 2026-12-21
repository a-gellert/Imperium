@echo off
rem Build and test Imperium with MSVC x64 (Build Tools 2022) + Ninja from ..\_tools.
setlocal
cd /d "%~dp0.."
set "TOOLS=%~dp0..\..\_tools"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
set "PATH=%TOOLS%\cmake\bin;%TOOLS%\ninja;%PATH%"
set "CC="
set "CXX="
cmake --preset dev-msvc
if errorlevel 1 exit /b 1
cmake --build --preset dev-msvc
if errorlevel 1 exit /b 1
ctest --preset dev-msvc --output-on-failure
exit /b %errorlevel%
