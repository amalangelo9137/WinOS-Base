#include <Uefi.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "PeImage.h"
#include "PeLoader.h"

#define TEST_FILE_SIZE 0x600U
#define TEST_IMAGE_SIZE 0x3000U
#define TEST_NT_OFFSET 0x80U
#define TEST_OPTIONAL_OFFSET 0x98U
#define TEST_SECTION_TABLE_OFFSET 0x188U
#define TEST_PREFERRED_BASE 0x140000000ULL
#define TEST_RELOCATION_DELTA 0x100000ULL
#define TEST_RELOCATION_TARGET_RVA 0x1010U

static UINT8 gFixture[TEST_FILE_SIZE];
static UINT8 gLoadedImage[TEST_IMAGE_SIZE];
static UINT8* gMockAllocation;
static UINTN gMockAllocationPages;
static UINTN gAllocateAddressCalls;
static UINTN gAllocateMaxAddressCalls;
static UINTN gFreePagesCalls;
static UINTN gAssertions;
static UINTN gFailures;

static VOID PutU16(UINT8* Bytes, UINT16 Value)
{
    Bytes[0] = (UINT8)Value;
    Bytes[1] = (UINT8)(Value >> 8);
}

static VOID PutU32(UINT8* Bytes, UINT32 Value)
{
    for (UINTN Index = 0; Index < 4; ++Index)
        Bytes[Index] = (UINT8)(Value >> (Index * 8U));
}

static VOID PutU64(UINT8* Bytes, UINT64 Value)
{
    for (UINTN Index = 0; Index < 8; ++Index)
        Bytes[Index] = (UINT8)(Value >> (Index * 8U));
}

static UINT16 GetU16(const UINT8* Bytes)
{
    return (UINT16)((UINT16)Bytes[0] | ((UINT16)Bytes[1] << 8));
}

static UINT64 GetU64(const UINT8* Bytes)
{
    UINT64 Value = 0;
    for (UINTN Index = 0; Index < 8; ++Index)
        Value |= (UINT64)Bytes[Index] << (Index * 8U);
    return Value;
}

static VOID Check(BOOLEAN Condition, CONST CHAR8* Name)
{
    ++gAssertions;
    if (Condition) {
        printf("PASS: %s\n", Name);
    } else {
        ++gFailures;
        printf("FAIL: %s\n", Name);
    }
}

static VOID BuildFixture(BOOLEAN IncludeRelocations)
{
    ZeroMem:
    memset(gFixture, 0, sizeof(gFixture));

    PutU16(gFixture, 0x5A4D);
    PutU32(gFixture + 0x3C, TEST_NT_OFFSET);
    PutU32(gFixture + TEST_NT_OFFSET, 0x00004550);

    UINT8* FileHeader = gFixture + TEST_NT_OFFSET + 4U;
    PutU16(FileHeader, 0x8664);
    PutU16(FileHeader + 2U, 2U);
    PutU16(FileHeader + 16U, 0xF0U);
    PutU16(FileHeader + 18U, 0x0002U);

    UINT8* Optional = gFixture + TEST_OPTIONAL_OFFSET;
    PutU16(Optional, 0x020B);
    PutU32(Optional + 16U, 0x1000U);
    PutU64(Optional + 24U, TEST_PREFERRED_BASE);
    PutU32(Optional + 32U, 0x1000U);
    PutU32(Optional + 36U, 0x200U);
    PutU32(Optional + 56U, TEST_IMAGE_SIZE);
    PutU32(Optional + 60U, 0x200U);
    PutU32(Optional + 108U, 16U);

    if (IncludeRelocations) {
        PutU32(Optional + 112U + (5U * 8U), 0x2000U);
        PutU32(Optional + 112U + (5U * 8U) + 4U, 12U);
    }

    UINT8* Text = gFixture + TEST_SECTION_TABLE_OFFSET;
    memcpy(Text, ".text", 5U);
    PutU32(Text + 8U, 0x200U);
    PutU32(Text + 12U, 0x1000U);
    PutU32(Text + 16U, 0x200U);
    PutU32(Text + 20U, 0x200U);
    PutU32(Text + 36U, 0x60000020U);

    UINT8* Reloc = Text + 40U;
    memcpy(Reloc, ".reloc", 6U);
    PutU32(Reloc + 8U, 0x200U);
    PutU32(Reloc + 12U, 0x2000U);
    PutU32(Reloc + 16U, 0x200U);
    PutU32(Reloc + 20U, 0x400U);
    PutU32(Reloc + 36U, 0x40000040U);

    PutU64(gFixture + 0x200U + 0x10U, TEST_PREFERRED_BASE + 0x1234U);

    if (IncludeRelocations) {
        PutU32(gFixture + 0x400U, 0x1000U);
        PutU32(gFixture + 0x404U, 12U);
        PutU16(gFixture + 0x408U, 0xA010U);
        PutU16(gFixture + 0x40AU, 0x0000U);
    }
}

static VOID BuildLoadedFixture(VOID)
{
    memset(gLoadedImage, 0, sizeof(gLoadedImage));
    memcpy(gLoadedImage, gFixture, 0x200U);
    memcpy(gLoadedImage + 0x1000U, gFixture + 0x200U, 0x200U);
    memcpy(gLoadedImage + 0x2000U, gFixture + 0x400U, 0x200U);
}

static VOID TestInspectionNegatives(VOID)
{
    WINOS_ALT_PE_IMAGE_PLAN Plan;
    UINT8 Copy[TEST_FILE_SIZE];

    BuildFixture(TRUE);
    Check(WinOSAltPeInspectFile(gFixture, sizeof(gFixture), &Plan) == WINOS_ALT_PE_OK,
        "synthetic-valid-pe32-plus-amd64");

    Check(WinOSAltPeInspectFile(gFixture, 0x3FU, &Plan) ==
        WINOS_ALT_PE_TRUNCATED_DOS_HEADER, "reject-truncated-dos-header");

    memcpy(Copy, gFixture, sizeof(Copy));
    PutU16(Copy, 0x1234U);
    Check(WinOSAltPeInspectFile(Copy, sizeof(Copy), &Plan) ==
        WINOS_ALT_PE_BAD_DOS_SIGNATURE, "reject-bad-dos-signature");

    Check(WinOSAltPeInspectFile(gFixture, 0x90U, &Plan) ==
        WINOS_ALT_PE_INVALID_NT_OFFSET, "reject-truncated-nt-header");

    memcpy(Copy, gFixture, sizeof(Copy));
    PutU32(Copy + TEST_NT_OFFSET, 0x12345678U);
    Check(WinOSAltPeInspectFile(Copy, sizeof(Copy), &Plan) ==
        WINOS_ALT_PE_BAD_NT_SIGNATURE, "reject-bad-nt-signature");

    memcpy(Copy, gFixture, sizeof(Copy));
    PutU16(Copy + TEST_NT_OFFSET + 4U, 0x014CU);
    Check(WinOSAltPeInspectFile(Copy, sizeof(Copy), &Plan) ==
        WINOS_ALT_PE_UNSUPPORTED_MACHINE, "reject-wrong-machine");

    memcpy(Copy, gFixture, sizeof(Copy));
    PutU16(Copy + TEST_OPTIONAL_OFFSET, 0x010BU);
    Check(WinOSAltPeInspectFile(Copy, sizeof(Copy), &Plan) ==
        WINOS_ALT_PE_INVALID_OPTIONAL_HEADER, "reject-pe32-not-pe32-plus");

    memcpy(Copy, gFixture, sizeof(Copy));
    PutU32(Copy + TEST_SECTION_TABLE_OFFSET + 20U, 0x800U);
    Check(WinOSAltPeInspectFile(Copy, sizeof(Copy), &Plan) ==
        WINOS_ALT_PE_INVALID_SECTION, "reject-section-raw-data-outside-file");

    memcpy(Copy, gFixture, sizeof(Copy));
    PutU32(Copy + TEST_SECTION_TABLE_OFFSET + 8U, 0x3000U);
    Check(WinOSAltPeInspectFile(Copy, sizeof(Copy), &Plan) ==
        WINOS_ALT_PE_INVALID_SECTION, "reject-section-virtual-extent-outside-image");

    memcpy(Copy, gFixture, sizeof(Copy));
    PutU32(Copy + TEST_SECTION_TABLE_OFFSET + 36U, 0xE0000020U);
    Check(WinOSAltPeInspectFile(Copy, sizeof(Copy), &Plan) ==
        WINOS_ALT_PE_INVALID_SECTION, "reject-writable-executable-section");

    memcpy(Copy, gFixture, sizeof(Copy));
    PutU32(Copy + TEST_OPTIONAL_OFFSET + 16U, 0x2000U);
    Check(WinOSAltPeInspectFile(Copy, sizeof(Copy), &Plan) ==
        WINOS_ALT_PE_INVALID_ENTRY_POINT, "reject-entry-outside-executable-section");

    memcpy(Copy, gFixture, sizeof(Copy));
    PutU32(Copy + TEST_OPTIONAL_OFFSET + 112U + (5U * 8U), 0U);
    Check(WinOSAltPeInspectFile(Copy, sizeof(Copy), &Plan) ==
        WINOS_ALT_PE_INVALID_RELOCATION_DIRECTORY,
        "reject-inconsistent-relocation-directory");

    memcpy(Copy, gFixture, sizeof(Copy));
    PutU32(Copy + TEST_OPTIONAL_OFFSET + 112U + (5U * 8U), 0x2FF0U);
    PutU32(Copy + TEST_OPTIONAL_OFFSET + 112U + (5U * 8U) + 4U, 0x20U);
    Check(WinOSAltPeInspectFile(Copy, sizeof(Copy), &Plan) ==
        WINOS_ALT_PE_INVALID_RELOCATION_DIRECTORY,
        "reject-relocation-directory-outside-image");
}

static VOID TestRelocationValidation(VOID)
{
    WINOS_ALT_PE_IMAGE_PLAN Plan;
    UINT64 Original;
    UINT64 Relocated;

    BuildFixture(TRUE);
    Check(WinOSAltPeInspectFile(gFixture, sizeof(gFixture), &Plan) == WINOS_ALT_PE_OK,
        "relocation-fixture-inspects");

    BuildLoadedFixture();
    Original = GetU64(gLoadedImage + TEST_RELOCATION_TARGET_RVA);
    Check(WinOSAltPeApplyRelocations(
        gLoadedImage, sizeof(gLoadedImage), &Plan,
        TEST_PREFERRED_BASE + TEST_RELOCATION_DELTA) == WINOS_ALT_PE_OK,
        "apply-valid-dir64-relocation");
    Relocated = GetU64(gLoadedImage + TEST_RELOCATION_TARGET_RVA);
    Check(Relocated == Original + TEST_RELOCATION_DELTA,
        "dir64-relocation-applies-exact-delta");

    BuildLoadedFixture();
    Original = GetU64(gLoadedImage + TEST_RELOCATION_TARGET_RVA);
    PutU16(gLoadedImage + 0x2000U + 10U, 0x3010U);
    Check(WinOSAltPeApplyRelocations(
        gLoadedImage, sizeof(gLoadedImage), &Plan,
        TEST_PREFERRED_BASE + TEST_RELOCATION_DELTA) ==
        WINOS_ALT_PE_UNSUPPORTED_RELOCATION,
        "reject-unsupported-relocation-type");
    Check(GetU64(gLoadedImage + TEST_RELOCATION_TARGET_RVA) == Original,
        "malformed-relocation-stream-does-not-partially-modify-image");

    BuildLoadedFixture();
    PutU32(gLoadedImage + 0x2000U, 0x2000U);
    PutU16(gLoadedImage + 0x2000U + 8U, 0xAFFFU);
    Check(WinOSAltPeApplyRelocations(
        gLoadedImage, sizeof(gLoadedImage), &Plan,
        TEST_PREFERRED_BASE + TEST_RELOCATION_DELTA) ==
        WINOS_ALT_PE_INVALID_RELOCATION_BLOCK,
        "reject-relocation-target-crossing-image-end");

    BuildLoadedFixture();
    PutU32(gLoadedImage + 0x2000U + 4U, 7U);
    Check(WinOSAltPeApplyRelocations(
        gLoadedImage, sizeof(gLoadedImage), &Plan,
        TEST_PREFERRED_BASE + TEST_RELOCATION_DELTA) ==
        WINOS_ALT_PE_INVALID_RELOCATION_BLOCK,
        "reject-malformed-relocation-block-size");

    BuildLoadedFixture();
    PutU16(gLoadedImage + 0x2000U + 10U, 0xA010U);
    Check(WinOSAltPeApplyRelocations(
        gLoadedImage, sizeof(gLoadedImage), &Plan,
        TEST_PREFERRED_BASE + TEST_RELOCATION_DELTA) ==
        WINOS_ALT_PE_INVALID_RELOCATION_BLOCK,
        "reject-duplicate-relocation-target");

    BuildLoadedFixture();
    PutU64(gLoadedImage + TEST_RELOCATION_TARGET_RVA, ~(UINT64)0 - 0x10U);
    Original = GetU64(gLoadedImage + TEST_RELOCATION_TARGET_RVA);
    Check(WinOSAltPeApplyRelocations(
        gLoadedImage, sizeof(gLoadedImage), &Plan,
        TEST_PREFERRED_BASE + TEST_RELOCATION_DELTA) ==
        WINOS_ALT_PE_RELOCATION_OVERFLOW,
        "reject-relocation-addition-overflow");
    Check(GetU64(gLoadedImage + TEST_RELOCATION_TARGET_RVA) == Original,
        "relocation-overflow-leaves-image-unchanged");
}

static VOID TestPreferredBaseOnlyImage(VOID)
{
    WINOS_ALT_PE_IMAGE_PLAN Plan;

    BuildFixture(FALSE);
    Check(WinOSAltPeInspectFile(gFixture, sizeof(gFixture), &Plan) == WINOS_ALT_PE_OK,
        "accept-image-without-relocation-directory");

    BuildLoadedFixture();
    Check(WinOSAltPeApplyRelocations(
        gLoadedImage, sizeof(gLoadedImage), &Plan, TEST_PREFERRED_BASE) ==
        WINOS_ALT_PE_OK, "preferred-base-only-image-loads-at-preferred-base");

    Check(WinOSAltPeApplyRelocations(
        gLoadedImage, sizeof(gLoadedImage), &Plan,
        TEST_PREFERRED_BASE + TEST_RELOCATION_DELTA) ==
        WINOS_ALT_PE_INVALID_RELOCATION_DIRECTORY,
        "preferred-base-only-image-rejects-rebasing");
}

static EFI_STATUS EFIAPI MockAllocatePages(
    EFI_ALLOCATE_TYPE Type,
    EFI_MEMORY_TYPE MemoryType,
    UINTN Pages,
    EFI_PHYSICAL_ADDRESS* Memory)
{
    UINT64 MaximumAddress;
    UINT64 AllocationBytes;
    UINT8* Allocation;

    (void)MemoryType;
    if (Memory == NULL || Pages == 0)
        return EFI_INVALID_PARAMETER;

    if (Type == AllocateAddress) {
        ++gAllocateAddressCalls;
        return EFI_NOT_FOUND; /* Deliberately force the bounded fallback path. */
    }

    if (Type != AllocateMaxAddress)
        return EFI_UNSUPPORTED;

    ++gAllocateMaxAddressCalls;
    MaximumAddress = *Memory;
    AllocationBytes = (UINT64)Pages * EFI_PAGE_SIZE;
    Allocation = (UINT8*)_aligned_malloc((size_t)AllocationBytes, EFI_PAGE_SIZE);
    if (Allocation == NULL)
        return EFI_OUT_OF_RESOURCES;

    if ((UINT64)(UINTN)Allocation > MaximumAddress ||
        AllocationBytes - 1U > MaximumAddress - (UINT64)(UINTN)Allocation) {
        _aligned_free(Allocation);
        return EFI_OUT_OF_RESOURCES;
    }

    gMockAllocation = Allocation;
    gMockAllocationPages = Pages;
    *Memory = (EFI_PHYSICAL_ADDRESS)(UINTN)Allocation;
    return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI MockFreePages(
    EFI_PHYSICAL_ADDRESS Memory,
    UINTN Pages)
{
    ++gFreePagesCalls;
    if (gMockAllocation == NULL ||
        Memory != (EFI_PHYSICAL_ADDRESS)(UINTN)gMockAllocation ||
        Pages != gMockAllocationPages)
        return EFI_INVALID_PARAMETER;

    _aligned_free(gMockAllocation);
    gMockAllocation = NULL;
    gMockAllocationPages = 0;
    return EFI_SUCCESS;
}

static VOID ResetMockBootServices(EFI_BOOT_SERVICES* BootServices)
{
    memset(BootServices, 0, sizeof(*BootServices));
    BootServices->AllocatePages = MockAllocatePages;
    BootServices->FreePages = MockFreePages;
    gMockAllocation = NULL;
    gMockAllocationPages = 0;
    gAllocateAddressCalls = 0;
    gAllocateMaxAddressCalls = 0;
    gFreePagesCalls = 0;
}

static VOID TestForcedFallbackOnSyntheticImage(VOID)
{
    EFI_BOOT_SERVICES BootServices;
    WINOS_ALT_PE_LOADED_IMAGE LoadedImage;
    UINT64 Original;
    UINT64 Relocated;
    EFI_STATUS Status;

    BuildFixture(TRUE);
    ResetMockBootServices(&BootServices);
    memset(&LoadedImage, 0, sizeof(LoadedImage));

    Status = WinOSAltPeLoadImage(
        &BootServices, gFixture, sizeof(gFixture), 52U, &LoadedImage);

    Check(Status == EFI_SUCCESS, "loader-synthetic-image-fallback-succeeds");
    Check(gAllocateAddressCalls == 1U && gAllocateMaxAddressCalls == 1U,
        "loader-attempts-preferred-base-then-bounded-fallback");

    if (Status == EFI_SUCCESS && gMockAllocation != NULL) {
        Check(LoadedImage.AllocationBase != LoadedImage.PreferredImageBase,
            "loader-fallback-uses-nonpreferred-base");
        Check(LoadedImage.EntryPoint ==
            LoadedImage.AllocationBase + 0x1000U,
            "loader-entrypoint-is-loaded-image-base-plus-rva");

        Original = TEST_PREFERRED_BASE + 0x1234U;
        Relocated = GetU64(gMockAllocation + TEST_RELOCATION_TARGET_RVA);
        Check(Relocated == Original +
            (LoadedImage.AllocationBase - TEST_PREFERRED_BASE),
            "loader-applies-fallback-relocation-delta");

        Check(gMockAllocation[0x1200U] == 0U,
            "loader-zero-fills-section-tail-and-image-gap");

        Check(WinOSAltPeReleaseImage(&BootServices, &LoadedImage) == EFI_SUCCESS,
            "loader-releases-image-before-exit-boot-services");
        Check(gMockAllocation == NULL, "loader-release-frees-fallback-allocation");
    } else {
        Check(FALSE, "loader-fallback-result-inspection-skipped-after-failure");
    }
}

static BOOLEAN ReadWholeFile(CONST CHAR8* Path, UINT8** Bytes, UINTN* Size)
{
    FILE* File = NULL;
    long FileLength;
    UINT8* Buffer;

    if (Path == NULL || Bytes == NULL || Size == NULL ||
        fopen_s(&File, Path, "rb") != 0 || File == NULL)
        return FALSE;

    if (fseek(File, 0, SEEK_END) != 0 ||
        (FileLength = ftell(File)) <= 0 ||
        fseek(File, 0, SEEK_SET) != 0) {
        fclose(File);
        return FALSE;
    }

    Buffer = (UINT8*)malloc((size_t)FileLength);
    if (Buffer == NULL) {
        fclose(File);
        return FALSE;
    }

    if (fread(Buffer, 1U, (size_t)FileLength, File) != (size_t)FileLength) {
        free(Buffer);
        fclose(File);
        return FALSE;
    }

    fclose(File);
    *Bytes = Buffer;
    *Size = (UINTN)FileLength;
    return TRUE;
}

static VOID TestRepositoryKernelImage(CONST CHAR8* KernelPath)
{
    UINT8* FileBytes = NULL;
    UINTN FileSize = 0;
    WINOS_ALT_PE_IMAGE_PLAN Plan;
    EFI_BOOT_SERVICES BootServices;
    WINOS_ALT_PE_LOADED_IMAGE LoadedImage;
    EFI_STATUS Status;

    if (!ReadWholeFile(KernelPath, &FileBytes, &FileSize)) {
        Check(FALSE, "read-repository-kernel-pe");
        return;
    }

    Check(WinOSAltPeInspectFile(FileBytes, FileSize, &Plan) == WINOS_ALT_PE_OK,
        "inspect-actual-repository-kernel-pe");

    ResetMockBootServices(&BootServices);
    memset(&LoadedImage, 0, sizeof(LoadedImage));
    Status = WinOSAltPeLoadImage(
        &BootServices, FileBytes, FileSize, 52U, &LoadedImage);

    Check(Status == EFI_SUCCESS, "load-actual-kernel-pe-through-forced-fallback");
    if (Status == EFI_SUCCESS && gMockAllocation != NULL) {
        Check(LoadedImage.AllocationBase != LoadedImage.PreferredImageBase,
            "actual-kernel-forced-off-preferred-base");
        Check(gAllocateAddressCalls == 1U && gAllocateMaxAddressCalls == 1U,
            "actual-kernel-took-bounded-fallback-allocation");
        Check(LoadedImage.EntryPoint ==
            LoadedImage.AllocationBase + Plan.EntryPointRva,
            "actual-kernel-entrypoint-resolves-correctly");
        Check(WinOSAltPeReleaseImage(&BootServices, &LoadedImage) == EFI_SUCCESS,
            "release-actual-kernel-test-allocation");
    } else {
        Check(FALSE, "actual-kernel-fallback-path-details-unavailable");
    }

    free(FileBytes);
}

int main(int argc, char** argv)
{
    if (argc < 2) {
        printf("Usage: PEImageValidation.exe <path-to-Build/VirtualDrive/KERNEL>\n");
        return 2;
    }

    TestInspectionNegatives();
    TestRelocationValidation();
    TestPreferredBaseOnlyImage();
    TestForcedFallbackOnSyntheticImage();
    TestRepositoryKernelImage(argv[1]);

    printf("\nAssertions: %llu  Failures: %llu\n",
        (unsigned long long)gAssertions,
        (unsigned long long)gFailures);

    return gFailures == 0 ? 0 : 1;
}
