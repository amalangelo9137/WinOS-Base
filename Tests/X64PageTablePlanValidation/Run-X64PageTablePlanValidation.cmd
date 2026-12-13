@echo off
setlocal
set "PROJECT=%~dp0X64PageTablePlanValidation.vcxproj"
set "DEBUG_EXE=%~dp0..\..\Build\X64PageTablePlanValidation\Out\x64\Debug\X64PageTablePlanValidation.exe"
set "RELEASE_EXE=%~dp0..\..\Build\X64PageTablePlanValidation\Out\x64\Release\X64PageTablePlanValidation.exe"

msbuild "%PROJECT%" /m /p:Configuration=Debug /p:Platform=x64
if errorlevel 1 exit /b %errorlevel%
"%DEBUG_EXE%"
if errorlevel 1 exit /b %errorlevel%

msbuild "%PROJECT%" /m /p:Configuration=Release /p:Platform=x64
if errorlevel 1 exit /b %errorlevel%
"%RELEASE_EXE%"
exit /b %errorlevel%
