@echo off
setlocal
set "PROJECT=%~dp0CPUStateValidation.vcxproj"
set "DEBUG_EXE=%~dp0..\..\Build\CPUStateValidation\Out\x64\Debug\CPUStateValidation.exe"
set "RELEASE_EXE=%~dp0..\..\Build\CPUStateValidation\Out\x64\Release\CPUStateValidation.exe"

msbuild "%PROJECT%" /m /p:Configuration=Debug /p:Platform=x64
if errorlevel 1 exit /b %errorlevel%
"%DEBUG_EXE%"
if errorlevel 1 exit /b %errorlevel%

msbuild "%PROJECT%" /m /p:Configuration=Release /p:Platform=x64
if errorlevel 1 exit /b %errorlevel%
"%RELEASE_EXE%"
exit /b %errorlevel%
