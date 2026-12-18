@echo off
setlocal
set "PROJECT=%~dp0TransitionStackValidation.vcxproj"
set "DEBUG_EXE=%~dp0..\..\Build\TransitionStackValidation\Out\x64\Debug\TransitionStackValidation.exe"
set "RELEASE_EXE=%~dp0..\..\Build\TransitionStackValidation\Out\x64\Release\TransitionStackValidation.exe"

msbuild "%PROJECT%" /m /p:Configuration=Debug /p:Platform=x64
if errorlevel 1 exit /b 1
"%DEBUG_EXE%"
if errorlevel 1 exit /b 1

msbuild "%PROJECT%" /m /p:Configuration=Release /p:Platform=x64
if errorlevel 1 exit /b 1
"%RELEASE_EXE%"
if errorlevel 1 exit /b 1

echo TransitionStackValidation: Debug and Release PASS
exit /b 0
