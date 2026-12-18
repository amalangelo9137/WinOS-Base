#include "KernelFile.h"

#include <Guid/FileInfo.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>

#define WINOS_ALT_FILE_INFO_MAX_SIZE (64ULL * 1024ULL)

/*
 * Local copies of standard UEFI protocol GUID values keep this isolated
 * application independent of GUID-library link composition.
 */
static EFI_GUID gWinOSAltLoadedImageProtocolGuid = {
    0x5B1B31A1, 0x9562, 0x11D2,
    { 0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B }
};

static EFI_GUID gWinOSAltSimpleFileSystemProtocolGuid = {
    0x964E5B22, 0x6459, 0x11D2,
    { 0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B }
};

static EFI_GUID gWinOSAltFileInfoGuid = {
    0x09576E92, 0x6D3F, 0x11D2,
    { 0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B }
};

static VOID WinOSAltClearFileOutputs(UINT8** FileBytes, UINTN* FileSize)
{
    if (FileBytes != NULL)
        *FileBytes = NULL;
    if (FileSize != NULL)
        *FileSize = 0;
}

EFI_STATUS EFIAPI WinOSAltReadKernelFile(
    EFI_BOOT_SERVICES* BootServices,
    EFI_HANDLE ImageHandle,
    UINT8** FileBytes,
    UINTN* FileSize)
{
    EFI_STATUS status;
    EFI_STATUS close_status;
    EFI_LOADED_IMAGE_PROTOCOL* loaded_image = NULL;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL* file_system = NULL;
    EFI_FILE_PROTOCOL* root = NULL;
    EFI_FILE_PROTOCOL* file = NULL;
    EFI_FILE_INFO* file_info = NULL;
    UINTN file_info_size = 0;
    UINTN file_info_capacity = 0;
    UINT8* bytes = NULL;
    UINTN bytes_size = 0;
    UINTN offset = 0;

    if (FileBytes == NULL || FileSize == NULL)
        return EFI_INVALID_PARAMETER;

    WinOSAltClearFileOutputs(FileBytes, FileSize);

    if (BootServices == NULL || ImageHandle == NULL ||
        BootServices->HandleProtocol == NULL ||
        BootServices->AllocatePool == NULL ||
        BootServices->FreePool == NULL)
        return EFI_INVALID_PARAMETER;

    status = BootServices->HandleProtocol(
        ImageHandle,
        &gWinOSAltLoadedImageProtocolGuid,
        (VOID**)&loaded_image);
    if (EFI_ERROR(status))
        goto Cleanup;
    if (loaded_image == NULL || loaded_image->DeviceHandle == NULL) {
        status = EFI_NOT_FOUND;
        goto Cleanup;
    }

    status = BootServices->HandleProtocol(
        loaded_image->DeviceHandle,
        &gWinOSAltSimpleFileSystemProtocolGuid,
        (VOID**)&file_system);
    if (EFI_ERROR(status))
        goto Cleanup;
    if (file_system == NULL || file_system->OpenVolume == NULL) {
        status = EFI_UNSUPPORTED;
        goto Cleanup;
    }

    status = file_system->OpenVolume(file_system, &root);
    if (EFI_ERROR(status))
        goto Cleanup;
    if (root == NULL || root->Open == NULL || root->Close == NULL) {
        status = EFI_COMPROMISED_DATA;
        goto Cleanup;
    }

    status = root->Open(
        root,
        &file,
        WINOS_ALT_KERNEL_FILE_NAME,
        EFI_FILE_MODE_READ,
        0);
    if (EFI_ERROR(status))
        goto Cleanup;
    if (file == NULL || file->GetInfo == NULL ||
        file->Read == NULL || file->Close == NULL) {
        status = EFI_COMPROMISED_DATA;
        goto Cleanup;
    }

    status = file->GetInfo(
        file, &gWinOSAltFileInfoGuid, &file_info_size, NULL);
    if (status != EFI_BUFFER_TOO_SMALL ||
        file_info_size < OFFSET_OF(EFI_FILE_INFO, FileName) + sizeof(CHAR16)) {
        if (!EFI_ERROR(status))
            status = EFI_COMPROMISED_DATA;
        goto Cleanup;
    }

    if (file_info_size > WINOS_ALT_FILE_INFO_MAX_SIZE) {
        status = EFI_BAD_BUFFER_SIZE;
        goto Cleanup;
    }

    file_info_capacity = file_info_size;
    status = BootServices->AllocatePool(
        EfiLoaderData, file_info_capacity, (VOID**)&file_info);
    if (EFI_ERROR(status))
        goto Cleanup;
    if (file_info == NULL) {
        status = EFI_OUT_OF_RESOURCES;
        goto Cleanup;
    }

    status = file->GetInfo(
        file, &gWinOSAltFileInfoGuid, &file_info_size, file_info);
    if (EFI_ERROR(status))
        goto Cleanup;

    if (file_info_size > file_info_capacity ||
        file_info_size < OFFSET_OF(EFI_FILE_INFO, FileName) + sizeof(CHAR16) ||
        file_info->Size < OFFSET_OF(EFI_FILE_INFO, FileName) + sizeof(CHAR16) ||
        file_info->Size > file_info_size ||
        (file_info->Attribute & EFI_FILE_DIRECTORY) != 0) {
        status = EFI_COMPROMISED_DATA;
        goto Cleanup;
    }

    if (file_info->FileSize == 0) {
        status = EFI_LOAD_ERROR;
        goto Cleanup;
    }
    if (file_info->FileSize > WINOS_ALT_KERNEL_FILE_MAX_SIZE ||
        file_info->FileSize > (UINT64)(~(UINTN)0)) {
        status = EFI_BAD_BUFFER_SIZE;
        goto Cleanup;
    }

    bytes_size = (UINTN)file_info->FileSize;
    status = BootServices->AllocatePool(
        EfiLoaderData, bytes_size, (VOID**)&bytes);
    if (EFI_ERROR(status))
        goto Cleanup;
    if (bytes == NULL) {
        status = EFI_OUT_OF_RESOURCES;
        goto Cleanup;
    }

    while (offset < bytes_size) {
        UINTN requested = bytes_size - offset;
        UINTN received = requested;

        status = file->Read(file, &received, bytes + offset);
        if (EFI_ERROR(status))
            goto Cleanup;
        if (received == 0 || received > requested) {
            status = EFI_COMPROMISED_DATA;
            goto Cleanup;
        }
        offset += received;
    }

    status = EFI_SUCCESS;

Cleanup:
    if (file_info != NULL) {
        close_status = BootServices->FreePool(file_info);
        if (!EFI_ERROR(status) && EFI_ERROR(close_status))
            status = close_status;
    }

    if (file != NULL && file->Close != NULL) {
        close_status = file->Close(file);
        if (!EFI_ERROR(status) && EFI_ERROR(close_status))
            status = close_status;
    }

    if (root != NULL && root->Close != NULL) {
        close_status = root->Close(root);
        if (!EFI_ERROR(status) && EFI_ERROR(close_status))
            status = close_status;
    }

    if (EFI_ERROR(status)) {
        if (bytes != NULL)
            (VOID)BootServices->FreePool(bytes);
        return status;
    }

    *FileBytes = bytes;
    *FileSize = bytes_size;
    return EFI_SUCCESS;
}

EFI_STATUS EFIAPI WinOSAltReleaseKernelFile(
    EFI_BOOT_SERVICES* BootServices,
    UINT8** FileBytes,
    UINTN* FileSize)
{
    EFI_STATUS status;

    if (BootServices == NULL || BootServices->FreePool == NULL ||
        FileBytes == NULL || FileSize == NULL || *FileBytes == NULL ||
        *FileSize == 0)
        return EFI_INVALID_PARAMETER;

    status = BootServices->FreePool(*FileBytes);
    if (!EFI_ERROR(status))
        WinOSAltClearFileOutputs(FileBytes, FileSize);
    return status;
}
