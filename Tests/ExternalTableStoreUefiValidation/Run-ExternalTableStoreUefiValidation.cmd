@echo off
setlocal
set "CONFIG=%~1"
if "%CONFIG%"=="" set "CONFIG=Debug"
if /I not "%CONFIG%"=="Debug" if /I not "%CONFIG%"=="Release" (
  echo Usage: %~nx0 [Debug^|Release]
  exit /b 2
)
msbuild "%~dp0ExternalTableStoreUefiValidation.vcxproj" /m /p:Configuration=%CONFIG% /p:Platform=x64
if errorlevel 1 exit /b %errorlevel%
"%~dp0..\..\Build\ExternalTableStoreUefiValidation\Out\x64\%CONFIG%\ExternalTableStoreUefiValidation.exe"
exit /b %errorlevel%
