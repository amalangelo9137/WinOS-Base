#ifndef WINOS_ALT_KERNEL_FILE_H
#define WINOS_ALT_KERNEL_FILE_H

#include <Uefi.h>

/*
 * The independent producer loads the fixed kernel artifact from the root of
 * the same filesystem volume from which this EFI application was started.
 * The caller owns the returned EfiLoaderData pool buffer until it is released.
 */
#define WINOS_ALT_KERNEL_FILE_NAME L"KERNEL"
#define WINOS_ALT_KERNEL_FILE_MAX_SIZE (64ULL * 1024ULL * 1024ULL)

EFI_STATUS EFIAPI WinOSAltReadKernelFile(
    EFI_BOOT_SERVICES* BootServices,
    EFI_HANDLE ImageHandle,
    UINT8** FileBytes,
    UINTN* FileSize);

/* Release the file buffer before the first ExitBootServices attempt. */
EFI_STATUS EFIAPI WinOSAltReleaseKernelFile(
    EFI_BOOT_SERVICES* BootServices,
    UINT8** FileBytes,
    UINTN* FileSize);

#endif
