@echo off
setlocal
set SCRIPT_DIR=%~dp0
set REPO_ROOT=%SCRIPT_DIR%..\..
set PROJECT=%SCRIPT_DIR%PEImageValidation.vcxproj
set KERNEL=%REPO_ROOT%\Build\VirtualDrive\KERNEL

if not exist "%KERNEL%" (
  echo ERROR: kernel PE not found: "%KERNEL%"
  exit /b 2
)

msbuild "%PROJECT%" /m /p:Configuration=Release /p:Platform=x64
if errorlevel 1 exit /b %errorlevel%

"%REPO_ROOT%\Build\PEImageValidation\Out\x64\Release\PEImageValidation.exe" "%KERNEL%"
exit /b %errorlevel%
