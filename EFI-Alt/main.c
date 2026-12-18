#include <Uefi.h>

/* EDK-II application-entry glue metadata. */
extern CONST UINT32 _gUefiDriverRevision = 0;

/* EDK-II glue symbols referenced by the application entry/library set. */
CHAR8* gEfiCallerBaseName = "WinOS-AltEFI";

EFI_STATUS EFIAPI UefiUnload(void)
{
    return EFI_SUCCESS;
}

/*
 * EFI-Alt application scaffold.
 *
 * This entry point intentionally does not perform boot work yet. The
 * independently validated producer components will be integrated in staged
 * tasks after the isolated application build boundary is owner-validated.
 *
 * Returning EFI_UNSUPPORTED makes accidental launch fail closed rather than
 * presenting this scaffold as a functioning boot producer.
 */
EFI_STATUS EFIAPI UefiMain(
    IN EFI_HANDLE ImageHandle,
    IN EFI_SYSTEM_TABLE* SystemTable)
{
    (VOID)ImageHandle;
    (VOID)SystemTable;
    return EFI_UNSUPPORTED;
}
