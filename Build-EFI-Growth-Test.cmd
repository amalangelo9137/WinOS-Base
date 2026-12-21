@echo off
setlocal

rem Build only WinOS-EFI with the one-shot memory-map growth test enabled.
rem The existing Release x64 kernel image is intentionally left untouched.
set "ROOT=%~dp0"
set "PROJECT=%ROOT%\EFI\WinOS-EFI.vcxproj"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "EDK_HACKS=%ROOT%..\EDK-II\BaseLib\vshacks.h"
set "MSBUILD="

if not exist "%PROJECT%" (
    echo [ERROR] EFI project was not found:
    echo "%PROJECT%"
    pause
    exit /b 1
)

if not exist "%EDK_HACKS%" (
    echo [ERROR] VisualUefi EDK-II dependency is missing:
    echo "%EDK_HACKS%"
    echo.
    echo WinOS.props force-includes this file. Restore/configure the EDK-II
    echo dependency at the sibling path expected by the VisualUefi setup,
    echo then run this shortcut again.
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
echo WARNING: This builds the original WinOS-EFI project, not EFI-Alt.
echo Its post-build step overwrites:
echo Build\VirtualDrive\EFI\BOOT\BOOTX64.EFI
echo Back up the current default EFI artifact first if you need to preserve it.
echo.
echo Building WinOS-EFI.vcxproj - Debug x64
echo EFI memory-map growth test: ENABLED
echo Kernel build: SKIPPED (existing Release image will be reused)
echo.

call "%MSBUILD%" "%PROJECT%" /m /t:Build /p:Configuration=Debug /p:Platform=x64 /p:WinOSDebugEfiForceMemoryMapGrowth=true "/p:SolutionDir=%ROOT%"
set "BUILD_EXIT=%ERRORLEVEL%"

echo.
if not "%BUILD_EXIT%"=="0" (
    echo [FAILED] EFI build failed with exit code %BUILD_EXIT%.
    pause
    exit /b %BUILD_EXIT%
)

echo [SUCCESS] EFI growth-test build completed.
echo The EFI post-build step copied the loader into Build\VirtualDrive.
echo Boot QEMU/OVMF and check for:
echo TEST: EFI memory-map growth cycle completed.
echo.
pause
exit /b 0
