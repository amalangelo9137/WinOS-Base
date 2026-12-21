@echo off
setlocal EnableExtensions

set "ROOT=%~dp0"
set "PROJECT=%ROOT%EFI-Alt\WinOS-AltEFI.vcxproj"
set "DEFAULT_EFI=%ROOT%Build\VirtualDrive\EFI\BOOT\BOOTX64.EFI"
set "CONFIG=%~1"
if "%CONFIG%"=="" set "CONFIG=Debug"
set "TEST_MODE=%~2"
set "TEST_PROPERTY="

if /I not "%CONFIG%"=="Debug" if /I not "%CONFIG%"=="Release" (
    echo Usage: Build-AltEFI.cmd [Debug^|Release] [GrowthTest^|EbsRetryTest]
    exit /b 2
)
if not "%TEST_MODE%"=="" if /I not "%TEST_MODE%"=="GrowthTest" if /I not "%TEST_MODE%"=="EbsRetryTest" (
    echo Usage: Build-AltEFI.cmd [Debug^|Release] [GrowthTest^|EbsRetryTest]
    exit /b 2
)
if /I "%TEST_MODE%"=="GrowthTest" set "TEST_PROPERTY=/p:WinOSAltForceMemoryMapGrowth=true"
if /I "%TEST_MODE%"=="EbsRetryTest" set "TEST_PROPERTY=/p:WinOSAltForceEbsStaleKey=true"

if not exist "%PROJECT%" (
    echo ERROR: EFI-Alt project not found: "%PROJECT%"
    exit /b 2
)
if not exist "%DEFAULT_EFI%" (
    echo ERROR: Default EFI baseline is missing: "%DEFAULT_EFI%"
    echo Build or restore the existing WinOS-EFI artifact before running this isolation check.
    exit /b 2
)

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo ERROR: vswhere.exe was not found.
    exit /b 2
)

for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.Component.MSBuild -property installationPath`) do set "VSINSTALL=%%i"
if not defined VSINSTALL (
    echo ERROR: No Visual Studio installation with MSBuild was found.
    exit /b 2
)

set "MSBUILD=%VSINSTALL%\MSBuild\Current\Bin\MSBuild.exe"
if not exist "%MSBUILD%" (
    echo ERROR: MSBuild not found: "%MSBUILD%"
    exit /b 2
)

for /f "usebackq tokens=*" %%i in (`powershell -NoProfile -Command "(Get-FileHash -Algorithm SHA256 -LiteralPath '%DEFAULT_EFI%').Hash"`) do set "EFI_HASH_BEFORE=%%i"
if not defined EFI_HASH_BEFORE (
    echo ERROR: Could not calculate the default EFI SHA-256 before build.
    exit /b 2
)

echo Building isolated WinOS-AltEFI - %CONFIG%^|x64
"%MSBUILD%" "%PROJECT%" /m /t:Build /p:Configuration=%CONFIG% /p:Platform=x64 /p:BuildProjectReferences=false %TEST_PROPERTY%
if errorlevel 1 exit /b %errorlevel%

set "ALT_OUTPUT=%ROOT%Build\AltEFI\Out\x64\%CONFIG%\WinOS-AltEFI.efi"
set "ALT_PACKAGE_DIR=%ROOT%Build\AltEFI\Package\EFI\WinOSAlt"
set "ALT_PACKAGE=%ALT_PACKAGE_DIR%\BOOTX64.EFI"
if not exist "%ALT_OUTPUT%" (
    echo ERROR: Expected alternate EFI output was not produced: "%ALT_OUTPUT%"
    exit /b 1
)

if not exist "%ALT_PACKAGE_DIR%" mkdir "%ALT_PACKAGE_DIR%"
copy /Y "%ALT_OUTPUT%" "%ALT_PACKAGE%" >nul
if errorlevel 1 exit /b %errorlevel%

for /f "usebackq tokens=*" %%i in (`powershell -NoProfile -Command "(Get-FileHash -Algorithm SHA256 -LiteralPath '%DEFAULT_EFI%').Hash"`) do set "EFI_HASH_AFTER=%%i"
if not defined EFI_HASH_AFTER (
    echo ERROR: Could not calculate the default EFI SHA-256 after build.
    exit /b 2
)
if /I not "%EFI_HASH_BEFORE%"=="%EFI_HASH_AFTER%" (
    echo ERROR: Default EFI artifact changed during the alternate build.
    echo Before: %EFI_HASH_BEFORE%
    echo After:  %EFI_HASH_AFTER%
    exit /b 1
)

for /f "usebackq tokens=*" %%i in (`powershell -NoProfile -Command "(Get-FileHash -Algorithm SHA256 -LiteralPath '%ALT_PACKAGE%').Hash"`) do set "ALT_HASH=%%i"

echo.
echo Alternate EFI build: PASS
echo Default EFI SHA-256 unchanged: %EFI_HASH_AFTER%
echo Alternate EFI SHA-256: %ALT_HASH%
echo Package: %ALT_PACKAGE%
if /I "%TEST_MODE%"=="GrowthTest" (
    echo EFI-Alt forced memory-map growth test: ENABLED
    echo QEMU/OVMF must show both:
    echo WINOS_ALT_TEST_MEMORY_MAP_GROWTH: INJECTED
    echo WINOS_ALT_TEST_MEMORY_MAP_GROWTH: FRESH_MAP_CONFIRMED
)
if /I "%TEST_MODE%"=="EbsRetryTest" (
    echo EFI-Alt forced stale ExitBootServices key test: ENABLED
    echo QEMU/OVMF must show both:
    echo WINOS_ALT_TEST_EBS_STALE_KEY: REAL_FIRMWARE_REJECTED
    echo WINOS_ALT_TEST_EBS_STALE_KEY: FRESH_KEY_RETRY_SUCCEEDED
)
if "%TEST_MODE%"=="" (
    echo NOTE: Build success alone is not runtime validation.
    echo This does not reopen the completed Phase 1 QEMU acceptance.
    echo Validate any new or changed build in QEMU/OVMF before relying on it.
)
exit /b 0
