@echo off
setlocal EnableExtensions

set "ROOT=%~dp0"
set "QEMU=%ProgramFiles%\qemu\qemu-system-x86_64.exe"
set "OVMF_SOURCE=%ROOT%Build\OVMF_X64.fd"
set "SOURCE_DRIVE=%ROOT%Build\VirtualDrive"
set "ALT_EFI=%ROOT%Build\AltEFI\Package\EFI\WinOSAlt\BOOTX64.EFI"
set "RUN_ROOT=%ROOT%Build\AltEFI\QemuRun"
set "RUN_DRIVE=%ROOT%Build\AltEFI\VirtualDrive"

if not exist "%QEMU%" (
    for /f "delims=" %%Q in ('where qemu-system-x86_64.exe 2^>nul') do if not defined QEMU_FOUND set "QEMU_FOUND=%%Q"
    if defined QEMU_FOUND set "QEMU=%QEMU_FOUND%"
)
if not exist "%QEMU%" (
    echo ERROR: qemu-system-x86_64.exe was not found in %%ProgramFiles%%\qemu or PATH.
    exit /b 2
)
if not exist "%OVMF_SOURCE%" (
    echo ERROR: Missing firmware: "%OVMF_SOURCE%"
    exit /b 2
)
if not exist "%SOURCE_DRIVE%\KERNEL" (
    echo ERROR: Missing root-level KERNEL in "%SOURCE_DRIVE%".
    exit /b 2
)
if not exist "%ALT_EFI%" (
    echo ERROR: Missing alternate EFI. Run Build-AltEFI.cmd Release first.
    exit /b 2
)

rem Preserve prior run output and disposable drive instead of deleting them.
call :backup_existing "%RUN_ROOT%"
if errorlevel 1 exit /b 1
call :backup_existing "%RUN_DRIVE%"
if errorlevel 1 exit /b 1

mkdir "%RUN_ROOT%"
mkdir "%RUN_DRIVE%"
if errorlevel 1 exit /b 1

copy /y "%OVMF_SOURCE%" "%RUN_ROOT%\OVMF_X64.fd" >nul
if errorlevel 1 exit /b 1

robocopy "%SOURCE_DRIVE%" "%RUN_DRIVE%" /E /COPY:DAT /R:1 /W:1 >nul
if errorlevel 8 (
    echo ERROR: Could not create the disposable QEMU test drive.
    exit /b 1
)

if not exist "%RUN_DRIVE%\EFI\WinOSAlt" mkdir "%RUN_DRIVE%\EFI\WinOSAlt"
copy /y "%ALT_EFI%" "%RUN_DRIVE%\EFI\WinOSAlt\BOOTX64.EFI" >nul
if errorlevel 1 exit /b 1

echo.
echo Separate AltEFI virtual drive: "%RUN_DRIVE%"
echo Default EFI in Build\VirtualDrive is untouched.
echo AltEFI is installed at: EFI\WinOSAlt\BOOTX64.EFI
echo The existing EFI\BOOT\BOOTX64.EFI is preserved.
echo If the UEFI Shell appears, launch: fs0:\EFI\WinOSAlt\BOOTX64.EFI.
echo Post-EBS diagnostic log: "%RUN_ROOT%\kernel-debug.log"
echo Previous run folders are retained as .bak, .bak.1, etc.
echo After the VM halts, close QEMU and inspect that log for WINOS_ALT_EBS_SUCCESS.
echo.

"%QEMU%" -machine q35 -m 1024 -bios "%RUN_ROOT%\OVMF_X64.fd" -drive "format=raw,file=fat:rw:%RUN_DRIVE%" -boot order=c,menu=on -debugcon "file:%RUN_ROOT%\kernel-debug.log" -global isa-debugcon.iobase=0xe9 -serial "file:%RUN_ROOT%\kernel-serial.log"
exit /b %errorlevel%

:backup_existing
if not exist "%~1" exit /b 0
set "BACKUP_PATH=%~1.bak"
set "BACKUP_INDEX=1"
:backup_find_free
if not exist "%BACKUP_PATH%" goto :backup_move
set "BACKUP_PATH=%~1.bak.%BACKUP_INDEX%"
set /a BACKUP_INDEX+=1
goto :backup_find_free
:backup_move
move "%~1" "%BACKUP_PATH%" >nul
if errorlevel 1 (
    echo ERROR: Could not preserve previous directory "%~1".
    exit /b 1
)
echo Preserved previous directory as "%BACKUP_PATH%"
exit /b 0
