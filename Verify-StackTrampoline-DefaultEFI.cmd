@echo off
setlocal

rem Run after the UEFI Shell trampoline test to prove the default EFI artifact
rem still matches the exact pre-build local baseline captured by the build script.
set "ROOT=%~dp0"
set "DEFAULT_EFI=%ROOT%Build\VirtualDrive\EFI\BOOT\BOOTX64.EFI"
set "BASELINE_FILE=%ROOT%Build\StackTrampolineTest\default-efi-hash.txt"
set "EXPECTED_HASH="
set "ACTUAL_HASH="

if not exist "%BASELINE_FILE%" (
    echo [ERROR] Baseline hash file not found. Build the test first.
    pause
    exit /b 1
)
if not exist "%DEFAULT_EFI%" (
    echo [ERROR] Default EFI artifact not found:
    echo "%DEFAULT_EFI%"
    pause
    exit /b 1
)

for /f "tokens=6" %%H in ('findstr /B /C:"Default EFI SHA-256 before build:" "%BASELINE_FILE%"') do (
    set "EXPECTED_HASH=%%H"
)
for /f "usebackq delims=" %%H in (`powershell -NoProfile -Command "(Get-FileHash -Algorithm SHA256 -LiteralPath '%DEFAULT_EFI%').Hash"`) do (
    set "ACTUAL_HASH=%%H"
)

if not defined EXPECTED_HASH (
    echo [ERROR] Baseline hash could not be read.
    pause
    exit /b 1
)
if not defined ACTUAL_HASH (
    echo [ERROR] Current hash could not be calculated.
    pause
    exit /b 1
)

if /I not "%EXPECTED_HASH%"=="%ACTUAL_HASH%" (
    echo [FAILED] Default EFI artifact differs from the pre-build baseline.
    echo Expected: %EXPECTED_HASH%
    echo Actual:   %ACTUAL_HASH%
    pause
    exit /b 1
)

echo [PASS] Default EFI artifact still matches the pre-build SHA-256:
echo %ACTUAL_HASH%
pause
exit /b 0
