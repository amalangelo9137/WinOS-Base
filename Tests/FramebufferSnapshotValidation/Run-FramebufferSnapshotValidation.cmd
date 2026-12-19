@echo off
setlocal
set "CONFIG=%~1"
if "%CONFIG%"=="" set "CONFIG=Debug"
if /I not "%CONFIG%"=="Debug" if /I not "%CONFIG%"=="Release" (
  echo Usage: %~nx0 [Debug^|Release]
  exit /b 2
)
set "ROOT=%~dp0..\.."
set "PROJECT=%~dp0FramebufferSnapshotValidation.vcxproj"
msbuild "%PROJECT%" /m /p:Configuration=%CONFIG% /p:Platform=x64
if errorlevel 1 exit /b %errorlevel%
"%ROOT%\Build\FramebufferSnapshotValidation\Out\x64\%CONFIG%\FramebufferSnapshotValidation.exe"
exit /b %errorlevel%
