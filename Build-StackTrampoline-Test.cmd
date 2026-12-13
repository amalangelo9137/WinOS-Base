@echo off
setlocal

rem Build only the isolated UEFI Shell stack-trampoline test.
rem This project does not import WinOS.props and never writes the default EFI path.
set "ROOT=%~dp0"
set "PROJECT=%ROOT%Tests\UEFIStackTrampoline\UEFIStackTrampolineTest.vcxproj"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "EDK_HEADERS=%ROOT%..\edk2\MdePkg\Include\Uefi.h"
set "EDK_LIBS=%ROOT%..\EDK-II\x64\Release"
set "DEFAULT_EFI=%ROOT%Build\VirtualDrive\EFI\BOOT\BOOTX64.EFI"
set "EFI_HASH_BEFORE="
set "MSBUILD="

if not exist "%PROJECT%" (
    echo [ERROR] Trampoline test project was not found:
    echo "%PROJECT%"
    pause
    exit /b 1
)

if not exist "%DEFAULT_EFI%" (
    echo [ERROR] Existing default EFI artifact was not found:
    echo "%DEFAULT_EFI%"
    pause
    exit /b 1
)

for /f "usebackq delims=" %%H in (`powershell -NoProfile -Command "(Get-FileHash -Algorithm SHA256 -LiteralPath '%DEFAULT_EFI%').Hash"`) do (
    set "EFI_HASH_BEFORE=%%H"
)
if not defined EFI_HASH_BEFORE (
    echo [ERROR] Could not calculate the default EFI artifact SHA-256.
    pause
    exit /b 1
)
echo Default EFI SHA-256 before build: %EFI_HASH_BEFORE%

if not exist "%EDK_HEADERS%" (
    echo [ERROR] EDK-II headers were not found:
    echo "%EDK_HEADERS%"
    echo.
    echo The project expects the EDK-II source tree beside the WinOS-Base folder.
    pause
    exit /b 1
)

if not exist "%EDK_LIBS%\UefiApplicationEntryPoint.lib" (
    echo [ERROR] UefiApplicationEntryPoint.lib was not found:
    echo "%EDK_LIBS%"
    pause
    exit /b 1
)
if not exist "%EDK_LIBS%\BaseLib.lib" (
    echo [ERROR] BaseLib.lib was not found:
    echo "%EDK_LIBS%"
    pause
    exit /b 1
)
if not exist "%EDK_LIBS%\UefiBootServicesTableLib.lib" (
    echo [ERROR] UefiBootServicesTableLib.lib was not found:
    echo "%EDK_LIBS%"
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
    echo Install the Visual Studio C++ build tools or run from a VS Developer Command Prompt.
    pause
    exit /b 1
)

echo.
echo Building isolated UEFI stack-trampoline test - Release x64
echo Output: Build\StackTrampolineTest
echo Default EFI boot artifact: NOT MODIFIED
echo.
call "%MSBUILD%" "%PROJECT%" /m /t:Build /p:Configuration=Release /p:Platform=x64 "/p:SolutionDir=%ROOT%"
set "BUILD_EXIT=%ERRORLEVEL%"

echo.
if not "%BUILD_EXIT%"=="0" (
    echo [FAILED] Stack-trampoline test build failed.
    pause
    exit /b %BUILD_EXIT%
)

set "EFI_HASH_AFTER="
for /f "usebackq delims=" %%H in (`powershell -NoProfile -Command "(Get-FileHash -Algorithm SHA256 -LiteralPath '%DEFAULT_EFI%').Hash"`) do (
    set "EFI_HASH_AFTER=%%H"
)
if not defined EFI_HASH_AFTER (
    echo [ERROR] Could not calculate the default EFI artifact SHA-256 after build.
    pause
    exit /b 1
)

if /I not "%EFI_HASH_BEFORE%"=="%EFI_HASH_AFTER%" (
    echo [FAILED] Default EFI artifact hash changed during the isolated build.
    echo Before: %EFI_HASH_BEFORE%
    echo After:  %EFI_HASH_AFTER%
    pause
    exit /b 1
)

if not exist "%ROOT%Build\StackTrampolineTest" mkdir "%ROOT%Build\StackTrampolineTest"
(
    echo Default EFI SHA-256 before build: %EFI_HASH_BEFORE%
    echo Default EFI SHA-256 after build:  %EFI_HASH_AFTER%
) > "%ROOT%Build\StackTrampolineTest\default-efi-hash.txt"
echo [PASS] Default EFI artifact hash unchanged.

echo [BUILT] Build\StackTrampolineTest\EFI\StackTest\STACKTEST.EFI
echo.

set "DUMPBIN="
for /f "delims=" %%I in ('where dumpbin 2^>nul') do (
    set "DUMPBIN=%%I"
    goto :found_dumpbin
)
:found_dumpbin
if defined DUMPBIN (
    "%DUMPBIN%" /DISASM "%ROOT%Build\StackTrampolineTest\Out\x64\Release\StackTrampolineTest.efi" > "%ROOT%Build\StackTrampolineTest\Out\x64\Release\StackTrampolineTest.disasm.txt"
    if errorlevel 1 (
        echo [WARN] DUMPBIN disassembly failed; inspect the MASM source and generated C listing manually.
    ) else (
        echo [DISASM] Build\StackTrampolineTest\Out\x64\Release\StackTrampolineTest.disasm.txt
    )
) else (
    echo [WARN] dumpbin was not found on PATH.
    echo Run from a VS Developer Command Prompt or disassemble the EFI image manually.
)

echo.
echo Copy this test tree to a separate FAT test disk and launch from UEFI Shell:
echo   fs0:\EFI\StackTest\STACKTEST.EFI
echo.
echo Keep OVMF variable storage disposable. Do not change BootOrder.
pause
exit /b 0
