@echo off
setlocal
set "ROOT=%~dp0..\\.."
set "PROJECT=%~dp0PageTableBuilderValidation.vcxproj"
msbuild "%PROJECT%" /m /p:Configuration=Debug /p:Platform=x64
if errorlevel 1 exit /b %errorlevel%
"%ROOT%\\Build\\PageTableBuilderValidation\\Out\\x64\\Debug\\PageTableBuilderValidation.exe"
if errorlevel 1 exit /b %errorlevel%
msbuild "%PROJECT%" /m /p:Configuration=Release /p:Platform=x64
if errorlevel 1 exit /b %errorlevel%
"%ROOT%\\Build\\PageTableBuilderValidation\\Out\\x64\\Release\\PageTableBuilderValidation.exe"
exit /b %errorlevel%
