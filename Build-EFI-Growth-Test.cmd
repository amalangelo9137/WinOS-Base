@echo off
setlocal

rem Build the WinOS solution with the one-shot EFI memory-map growth test enabled.
set "ROOT=%~dp0"
set "SOLUTION=%ROOT%WinOS.sln"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "MSBUILD="

if not exist "%SOLUTION%" (
    echo [ERROR] WinOS.sln was not found beside this script.
    pause
    exit /b 1
)

if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.Component.MSBuild -find MSBuild\Current\Bin\MSBuild.exe`) do (
        set "MSBUILD=%%I"
    )
)

if not defined MSBUILD (
    for /f "delims=" %%I in ('where msbuild 2^>nul') do (
        set "MSBUILD=%%I"
        goto :found_msbuild
    )
)

:found_msbuild
if not defined MSBUILD (
    echo [ERROR] MSBuild was not found.
    echo Install the Visual Studio C++ build tools or run this from a VS Developer Command Prompt.
    pause
    exit /b 1
)

echo.
echo Building WinOS.sln - Release x64
echo EFI memory-map growth test: ENABLED
echo.

call "%MSBUILD%" "%SOLUTION%" /m /t:Build /p:Configuration=Release /p:Platform=x64 /p:WinOSEfiForceMemoryMapGrowth=true "/p:SolutionDir=%ROOT%"
set "BUILD_EXIT=%ERRORLEVEL%"

echo.
if not "%BUILD_EXIT%"=="0" (
    echo [FAILED] Build failed with exit code %BUILD_EXIT%.
    pause
    exit /b %BUILD_EXIT%
)

echo [SUCCESS] Growth-test build completed.
echo Check the QEMU/OVMF serial log for:
echo TEST: EFI memory-map growth cycle completed.
echo.
pause
exit /b 0
