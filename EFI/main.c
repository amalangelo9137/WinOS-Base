#define PROJ L"WinOS-EFI"
#define FILE L"main.c"

// WinOS UEFI loader.
#include <Guid/FileInfo.h>
#include <IndustryStandard/PeImage.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>
#include <intrin.h>

#include "Boot/WinOSBootProtocol.h"
#include <Base.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <ProcessorBind.h>
#include <Uefi/UefiBaseType.h>
#include <Uefi/UefiMultiPhase.h>
#include <Uefi/UefiSpec.h>
#include <stdint.h>

#include "Debug.h"
#include "X64Paging.h"

extern CONST UINT32 _gUefiDriverRevision = 0;
CHAR8* gEfiCallerBaseName = "WinOS";

#define INFO L"i"
#define WARN L"!"
#define ERROR L"X"

/* UEFI specification EFI_MEMORY_DESCRIPTOR_VERSION currently supported. */
#define WINOS_EFI_MEMORY_DESCRIPTOR_VERSION 1U

typedef struct WINOS_PE_BASE_RELOCATION
{
	UINT32 VirtualAddress;
	UINT32 SizeOfBlock;
} WINOS_PE_BASE_RELOCATION;

static BOOLEAN ApplyKernelBaseRelocations(
	UINT8* ImageBase, UINTN ImageSize,
	UINT64 PreferredBase, UINT64 ActualBase,
	UINT32 RelocationRva, UINT32 RelocationSize)
{
	const UINT64 Delta = ActualBase - PreferredBase;
	if (Delta == 0) return TRUE;
	if (RelocationRva == 0 ||
		RelocationSize < sizeof(WINOS_PE_BASE_RELOCATION) ||
		RelocationRva > ImageSize ||
		RelocationSize > ImageSize - RelocationRva)
		return FALSE;

	UINTN Offset = 0;
	while (Offset < RelocationSize)
	{
		if (RelocationSize - Offset < sizeof(WINOS_PE_BASE_RELOCATION))
			return FALSE;

		WINOS_PE_BASE_RELOCATION* Block =
			(WINOS_PE_BASE_RELOCATION*)(ImageBase + RelocationRva + Offset);
		if (Block->SizeOfBlock < sizeof(WINOS_PE_BASE_RELOCATION) ||
			Block->SizeOfBlock > RelocationSize - Offset ||
			(Block->SizeOfBlock - sizeof(WINOS_PE_BASE_RELOCATION)) % sizeof(UINT16) != 0)
			return FALSE;

		const UINTN EntryCount =
			(Block->SizeOfBlock - sizeof(WINOS_PE_BASE_RELOCATION)) / sizeof(UINT16);
		UINT16* Entries = (UINT16*)(Block + 1);
		for (UINTN Index = 0; Index < EntryCount; ++Index)
		{
			const UINT16 Entry = Entries[Index];
			const UINT16 Type = Entry >> 12;
			const UINT16 PageOffset = Entry & 0x0FFF;
			if (Type == 0) continue; /* IMAGE_REL_BASED_ABSOLUTE */
			if (Type != 10) return FALSE; /* IMAGE_REL_BASED_DIR64 */

			if (Block->VirtualAddress > ImageSize ||
				PageOffset > ImageSize - Block->VirtualAddress ||
				sizeof(UINT64) > ImageSize - Block->VirtualAddress - PageOffset)
				return FALSE;

			UINT64* Target =
				(UINT64*)(ImageBase + Block->VirtualAddress + PageOffset);
			*Target += Delta;
		}
		Offset += Block->SizeOfBlock;
	}
	return Offset == RelocationSize;
}

static BOOLEAN CalculateLoaderPageCount(UINTN Size, UINTN* PageCount)
{
	if (Size == 0 || PageCount == NULL ||
		Size > (UINTN)-1 - (EFI_PAGE_SIZE - 1))
		return FALSE;

	*PageCount = (Size + EFI_PAGE_SIZE - 1) / EFI_PAGE_SIZE;
	return *PageCount != 0;
}

static EFI_STATUS AllocateLoaderPages(
	UINTN PageCount,
	EFI_PHYSICAL_ADDRESS* PhysicalAddress)
{
	if (PageCount == 0 || PhysicalAddress == NULL)
		return EFI_INVALID_PARAMETER;

	EFI_PHYSICAL_ADDRESS MaximumAddress = 0x00007FFFFFFFFFFFULL;
	const EFI_STATUS Status = gBS->AllocatePages(
		AllocateMaxAddress,
		EfiLoaderData,
		PageCount,
		&MaximumAddress);
	if (EFI_ERROR(Status))
		return Status;

	*PhysicalAddress = MaximumAddress;
	return EFI_SUCCESS;
}

#define WINOS_EFI_BOOT_RESOURCE_CAPACITY 16U

static BOOLEAN IsCanonicalX64Range(UINT64 Base, UINT64 Size)
{
	if (Size == 0 || Base > UINT64_MAX - (Size - 1))
		return FALSE;
	const UINT64 End = Base + Size - 1;
	const BOOLEAN BaseLow = (Base >> 48) == 0 && (Base & (1ULL << 47)) == 0;
	const BOOLEAN BaseHigh = (Base >> 48) == 0xFFFFULL && (Base & (1ULL << 47)) != 0;
	const BOOLEAN EndLow = (End >> 48) == 0 && (End & (1ULL << 47)) == 0;
	const BOOLEAN EndHigh = (End >> 48) == 0xFFFFULL && (End & (1ULL << 47)) != 0;
	return (BaseLow && EndLow) || (BaseHigh && EndHigh);
}

static BOOLEAN AppendBootResource(
	WINOS_BOOT_RESOURCE* Resources, UINTN Capacity, UINTN* Count,
	UINT64 PhysicalBase, UINT64 VirtualBase, UINT64 Size,
	WINOS_BOOT_RESOURCE_KIND Kind,
	WINOS_BOOT_RESOURCE_OWNERSHIP Ownership,
	WINOS_BOOT_RESOURCE_RELEASE_CONDITION ReleaseCondition)
{
	if (Resources == NULL || Count == NULL || *Count >= Capacity ||
		Size == 0 || (PhysicalBase & (EFI_PAGE_SIZE - 1)) != 0 ||
		(Size & (EFI_PAGE_SIZE - 1)) != 0 ||
		PhysicalBase > UINT64_MAX - Size ||
		PhysicalBase + Size > WinOSX64MaxPhysicalAddressExclusive)
		return FALSE;
	if (VirtualBase != 0 &&
		((VirtualBase & (EFI_PAGE_SIZE - 1)) != 0 ||
		 !IsCanonicalX64Range(VirtualBase, Size)))
		return FALSE;

	WINOS_BOOT_RESOURCE* Resource = &Resources[*Count];
	SetMem(Resource, sizeof(*Resource), 0);
	Resource->PhysicalBase = PhysicalBase;
	Resource->VirtualBase = VirtualBase;
	Resource->Size = Size;
	Resource->Kind = (UINT32)Kind;
	Resource->Ownership = (UINT32)Ownership;
	Resource->ReleaseCondition = (UINT32)ReleaseCondition;
	++(*Count);
	return TRUE;
}

static BOOLEAN ValidateBootResourceMap(
	const WINOS_BOOT_RESOURCE* Resources, UINTN Count)
{
	if (Resources == NULL || Count == 0 ||
		Count > WINOS_EFI_BOOT_RESOURCE_CAPACITY)
		return FALSE;

	for (UINTN Index = 0; Index < Count; ++Index)
	{
		const WINOS_BOOT_RESOURCE* Current = &Resources[Index];
		if (Current->Size == 0 ||
			(Current->PhysicalBase & (EFI_PAGE_SIZE - 1)) != 0 ||
			(Current->Size & (EFI_PAGE_SIZE - 1)) != 0 ||
			Current->PhysicalBase > UINT64_MAX - Current->Size ||
			Current->PhysicalBase + Current->Size > WinOSX64MaxPhysicalAddressExclusive ||
			Current->Kind < WINOS_BOOT_RESOURCE_KERNEL_IMAGE ||
			Current->Kind > WINOS_BOOT_RESOURCE_OTHER ||
			Current->Ownership < WINOS_BOOT_OWNERSHIP_PRODUCER ||
			Current->Ownership > WINOS_BOOT_OWNERSHIP_SHARED_READ_ONLY ||
			Current->ReleaseCondition > WINOS_BOOT_RELEASE_AFTER_EXPLICIT_KERNEL_RELEASE ||
			(Current->Ownership == WINOS_BOOT_OWNERSHIP_KERNEL &&
			 Current->ReleaseCondition != WINOS_BOOT_RELEASE_NEVER_AUTOMATIC) ||
			(Current->Ownership == WINOS_BOOT_OWNERSHIP_SHARED_READ_ONLY &&
			 Current->ReleaseCondition != WINOS_BOOT_RELEASE_NEVER_AUTOMATIC) ||
			Current->Flags != 0 || Current->Reserved != 0)
			return FALSE;
		if (Current->VirtualBase != 0 &&
			((Current->VirtualBase & (EFI_PAGE_SIZE - 1)) != 0 ||
			 !IsCanonicalX64Range(Current->VirtualBase, Current->Size)))
			return FALSE;

		for (UINTN OtherIndex = Index + 1; OtherIndex < Count; ++OtherIndex)
		{
			const WINOS_BOOT_RESOURCE* Other = &Resources[OtherIndex];
			if (Current->PhysicalBase < Other->PhysicalBase + Other->Size &&
				Other->PhysicalBase < Current->PhysicalBase + Current->Size)
				return FALSE;
			if (Current->VirtualBase != 0 && Other->VirtualBase != 0 &&
				Current->VirtualBase < Other->VirtualBase + Other->Size &&
				Other->VirtualBase < Current->VirtualBase + Current->Size)
				return FALSE;
		}
	}
	return TRUE;
}

static BOOLEAN BuildBootResourceMap(
	WINOS_BOOT_RESOURCE* Resources, UINTN Capacity, UINTN* ResourceCount,
	EFI_PHYSICAL_ADDRESS KernelBase, UINTN KernelPages,
	const WINOS_BOOTSTRAP_MEMORY* Arena,
	EFI_PHYSICAL_ADDRESS KernelStackAllocationBase, UINTN KernelStackSize,
	const WINOS_BOOT_X86_64_STATE* State, const WINOS_X64_PAGE_TABLES* Tables,
	EFI_PHYSICAL_ADDRESS BootInfoPhysical, UINTN BootInfoPages,
	EFI_PHYSICAL_ADDRESS MemoryRegionsPhysical, UINTN MemoryRegionsPages,
	EFI_PHYSICAL_ADDRESS ArchitectureStatePhysical, UINTN ArchitectureStatePages,
	EFI_PHYSICAL_ADDRESS ResourceMapPhysical, UINTN ResourceMapPages)
{
	const UINT64 PageSize = EFI_PAGE_SIZE;
	if (Resources == NULL || ResourceCount == NULL || Arena == NULL ||
		State == NULL || Tables == NULL || KernelPages == 0 ||
		KernelStackSize == 0 ||
		(KernelStackSize & (PageSize - 1)) != 0 ||
		Tables->PagesCount == 0 || Arena->Size == 0 ||
		BootInfoPages == 0 || MemoryRegionsPages == 0 ||
		ArchitectureStatePages == 0 || ResourceMapPages == 0 ||
		KernelStackAllocationBase > UINT64_MAX - PageSize ||
		KernelStackAllocationBase + PageSize > UINT64_MAX - KernelStackSize)
		return FALSE;

	const UINT64 KernelStackBase = KernelStackAllocationBase + PageSize;
	const UINT64 KernelStackUpperGuard = KernelStackBase + KernelStackSize;
	const UINT64 KernelImageSize = (UINT64)KernelPages * PageSize;
	const UINT64 PageTableSize = (UINT64)Tables->PagesCount * PageSize;
	const UINT64 BootInfoSize = (UINT64)BootInfoPages * PageSize;
	const UINT64 MemoryRegionsSize = (UINT64)MemoryRegionsPages * PageSize;
	const UINT64 ArchitectureStateSize = (UINT64)ArchitectureStatePages * PageSize;
	const UINT64 ResourceMapSize = (UINT64)ResourceMapPages * PageSize;
	*ResourceCount = 0;

#define WINOS_ADD_RESOURCE(P, V, S, K, O, R) \
	if (!AppendBootResource(Resources, Capacity, ResourceCount, (P), (V), (S), (K), (O), (R))) return FALSE

	WINOS_ADD_RESOURCE(KernelBase, KernelBase, KernelImageSize,
		WINOS_BOOT_RESOURCE_KERNEL_IMAGE, WINOS_BOOT_OWNERSHIP_KERNEL,
		WINOS_BOOT_RELEASE_NEVER_AUTOMATIC);
	WINOS_ADD_RESOURCE(State->StackBase, State->StackBase, State->StackSize,
		WINOS_BOOT_RESOURCE_PRODUCER_STACK, WINOS_BOOT_OWNERSHIP_PRODUCER,
		WINOS_BOOT_RELEASE_AFTER_STACK_TRANSITION);

	/* The two guard pages are physically reserved but unmapped. */
	WINOS_ADD_RESOURCE(KernelStackAllocationBase, 0, PageSize,
		WINOS_BOOT_RESOURCE_OTHER, WINOS_BOOT_OWNERSHIP_KERNEL,
		WINOS_BOOT_RELEASE_NEVER_AUTOMATIC);
	WINOS_ADD_RESOURCE(KernelStackBase, KernelStackBase, KernelStackSize,
		WINOS_BOOT_RESOURCE_OTHER, WINOS_BOOT_OWNERSHIP_KERNEL,
		WINOS_BOOT_RELEASE_NEVER_AUTOMATIC);
	WINOS_ADD_RESOURCE(KernelStackUpperGuard, 0, PageSize,
		WINOS_BOOT_RESOURCE_OTHER, WINOS_BOOT_OWNERSHIP_KERNEL,
		WINOS_BOOT_RELEASE_NEVER_AUTOMATIC);

	WINOS_ADD_RESOURCE(Tables->PagesPhysical, Tables->PagesPhysical, PageTableSize,
		WINOS_BOOT_RESOURCE_PRODUCER_PAGE_TABLES, WINOS_BOOT_OWNERSHIP_PRODUCER,
		WINOS_BOOT_RELEASE_AFTER_ADDRESS_SPACE_TRANSITION);
	WINOS_ADD_RESOURCE(BootInfoPhysical, BootInfoPhysical, BootInfoSize,
		WINOS_BOOT_RESOURCE_BOOT_INFO, WINOS_BOOT_OWNERSHIP_KERNEL,
		WINOS_BOOT_RELEASE_NEVER_AUTOMATIC);
	WINOS_ADD_RESOURCE(MemoryRegionsPhysical, MemoryRegionsPhysical, MemoryRegionsSize,
		WINOS_BOOT_RESOURCE_MEMORY_MAP, WINOS_BOOT_OWNERSHIP_KERNEL,
		WINOS_BOOT_RELEASE_NEVER_AUTOMATIC);
	WINOS_ADD_RESOURCE(ArchitectureStatePhysical, ArchitectureStatePhysical, ArchitectureStateSize,
		WINOS_BOOT_RESOURCE_ARCHITECTURE_STATE, WINOS_BOOT_OWNERSHIP_KERNEL,
		WINOS_BOOT_RELEASE_NEVER_AUTOMATIC);
	WINOS_ADD_RESOURCE(Arena->PhysicalAddress, Arena->VirtualAddress, Arena->Size,
		WINOS_BOOT_RESOURCE_BOOTSTRAP_ARENA, WINOS_BOOT_OWNERSHIP_KERNEL,
		WINOS_BOOT_RELEASE_NEVER_AUTOMATIC);
	/* The resource array describes its own complete backing allocation. */
	WINOS_ADD_RESOURCE(ResourceMapPhysical, ResourceMapPhysical, ResourceMapSize,
		WINOS_BOOT_RESOURCE_PRODUCER_METADATA, WINOS_BOOT_OWNERSHIP_PRODUCER,
		WINOS_BOOT_RELEASE_AFTER_HANDOFF_CONSUMED);

#undef WINOS_ADD_RESOURCE
	return ValidateBootResourceMap(Resources, *ResourceCount);
}

static uint32_t TranslateEfiMemoryType(UINT32 Type)
{
	switch (Type)
	{
	case EfiConventionalMemory: return WINOS_MEMORY_USABLE;
	case EfiBootServicesCode:
	case EfiBootServicesData: return WINOS_MEMORY_BOOTLOADER_RECLAIMABLE;
	case EfiACPIReclaimMemory: return WINOS_MEMORY_ACPI_RECLAIMABLE;
	case EfiMemoryMappedIO:
	case EfiMemoryMappedIOPortSpace: return WINOS_MEMORY_MMIO;
	case EfiUnusableMemory: return WINOS_MEMORY_BAD;
	default: return WINOS_MEMORY_RESERVED;
	}
}

#define WINOS_EFI_MEMORY_REGION_CAPACITY_EXTRA \
	(WINOS_EFI_BOOT_RESOURCE_CAPACITY * 2U)

static BOOLEAN CalculateMemoryMapBufferCapacity(
	UINTN RequiredSize, UINTN SafetyBuffer, UINTN* Capacity)
{
	if (RequiredSize == 0 || SafetyBuffer == 0 || Capacity == NULL ||
		RequiredSize > (UINTN)-1 - SafetyBuffer)
		return FALSE;

	*Capacity = RequiredSize + SafetyBuffer;
	return *Capacity > RequiredSize;
}

static BOOLEAN RunMemoryMapCapacityPreflightTests(void)
{
	UINTN Capacity = 0;

	const BOOLEAN ValidAccepted =
		CalculateMemoryMapBufferCapacity(5952, 4096, &Capacity) &&
		Capacity == 10048;
	if (ValidAccepted)
		DEBUG_PRINT(INFO, L"EFI memory-map capacity preflight: PASS valid-capacity");
	else
		DEBUG_PRINT(ERROR, L"EFI memory-map capacity preflight: FAIL valid-capacity");

	const BOOLEAN ZeroRequiredRejected =
		!CalculateMemoryMapBufferCapacity(0, 4096, &Capacity);
	if (ZeroRequiredRejected)
		DEBUG_PRINT(INFO, L"EFI memory-map capacity preflight: PASS zero-required-size");
	else
		DEBUG_PRINT(ERROR, L"EFI memory-map capacity preflight: FAIL zero-required-size");

	const BOOLEAN OverflowRejected =
		!CalculateMemoryMapBufferCapacity((UINTN)-1 - 1024, 4096, &Capacity);
	if (OverflowRejected)
		DEBUG_PRINT(INFO, L"EFI memory-map capacity preflight: PASS addition-overflow");
	else
		DEBUG_PRINT(ERROR, L"EFI memory-map capacity preflight: FAIL addition-overflow");

	const BOOLEAN NullOutputRejected =
		!CalculateMemoryMapBufferCapacity(4096, 4096, NULL);
	if (NullOutputRejected)
		DEBUG_PRINT(INFO, L"EFI memory-map capacity preflight: PASS null-output");
	else
		DEBUG_PRINT(ERROR, L"EFI memory-map capacity preflight: FAIL null-output");

	const BOOLEAN Success = ValidAccepted && ZeroRequiredRejected &&
		OverflowRejected && NullOutputRejected;
	if (Success)
		DEBUG_PRINT(INFO, L"EFI memory-map capacity preflight: COMPLETE");
	return Success;
}

static BOOLEAN CalculateWinOSRegionCapacity(
	UINTN MapCapacity, UINTN DescriptorSize, UINTN* RegionCapacity)
{
	if (MapCapacity == 0 || DescriptorSize < sizeof(EFI_MEMORY_DESCRIPTOR) ||
		RegionCapacity == NULL)
		return FALSE;

	const UINTN DescriptorCapacity = MapCapacity / DescriptorSize;
	const UINTN ExtraCapacity = WINOS_EFI_MEMORY_REGION_CAPACITY_EXTRA;
	if (DescriptorCapacity == 0 ||
		DescriptorCapacity > (UINTN)-1 - ExtraCapacity)
		return FALSE;

	*RegionCapacity = DescriptorCapacity + ExtraCapacity;
	return *RegionCapacity != 0;
}

static BOOLEAN ValidateEfiMemoryMapDescriptor(
	const EFI_MEMORY_DESCRIPTOR* Descriptor,
	UINT64* EndAddress)
{
	if (Descriptor == NULL || EndAddress == NULL ||
		Descriptor->NumberOfPages == 0 ||
		(Descriptor->PhysicalStart & (EFI_PAGE_SIZE - 1)) != 0 ||
		Descriptor->NumberOfPages >
			(UINT64_MAX - Descriptor->PhysicalStart) / EFI_PAGE_SIZE)
		return FALSE;

	const UINT64 End = Descriptor->PhysicalStart +
		Descriptor->NumberOfPages * EFI_PAGE_SIZE;
	if (End > WinOSX64MaxPhysicalAddressExclusive)
		return FALSE;

	*EndAddress = End;
	return TRUE;
}

static BOOLEAN CalculateEfiMemoryMapHighestAddress(
	const EFI_MEMORY_DESCRIPTOR* EfiMap, UINTN EfiMapSize,
	UINTN DescriptorSize, UINT64* HighestAddress)
{
	if (EfiMap == NULL || HighestAddress == NULL ||
		DescriptorSize < sizeof(EFI_MEMORY_DESCRIPTOR) ||
		EfiMapSize == 0 || EfiMapSize % DescriptorSize != 0)
		return FALSE;

	const UINTN DescriptorCount = EfiMapSize / DescriptorSize;
	if (DescriptorCount == 0)
		return FALSE;

	UINT64 Highest = 0;
	for (UINTN Index = 0; Index < DescriptorCount; ++Index)
	{
		const EFI_MEMORY_DESCRIPTOR* Descriptor =
			(const EFI_MEMORY_DESCRIPTOR*)((const UINT8*)EfiMap +
				Index * DescriptorSize);
		UINT64 DescriptorEnd = 0;
		if (!ValidateEfiMemoryMapDescriptor(Descriptor, &DescriptorEnd))
			return FALSE;
		if (DescriptorEnd > Highest)
			Highest = DescriptorEnd;
	}

	if (Highest == 0)
		return FALSE;
	*HighestAddress = Highest;
	return TRUE;
}

static BOOLEAN RunEfiMemoryMapHighestAddressPreflightTests(void)
{
	EFI_MEMORY_DESCRIPTOR Map[2];
	UINT64 HighestAddress = 0;

	SetMem(Map, sizeof(Map), 0);
	Map[0].PhysicalStart = 0x00200000ULL;
	Map[0].NumberOfPages = 2;
	Map[1].PhysicalStart = 0x00800000ULL;
	Map[1].NumberOfPages = 3;
	const BOOLEAN ValidAccepted =
		CalculateEfiMemoryMapHighestAddress(Map, sizeof(Map),
			sizeof(EFI_MEMORY_DESCRIPTOR), &HighestAddress) &&
		HighestAddress == 0x00803000ULL;
	if (ValidAccepted)
		DEBUG_PRINT(INFO, L"EFI map extent preflight: PASS valid-map");
	else
		DEBUG_PRINT(ERROR, L"EFI map extent preflight: FAIL valid-map");

	Map[0].NumberOfPages = 0;
	const BOOLEAN ZeroPagesRejected =
		!CalculateEfiMemoryMapHighestAddress(Map, sizeof(Map),
			sizeof(EFI_MEMORY_DESCRIPTOR), &HighestAddress);
	if (ZeroPagesRejected)
		DEBUG_PRINT(INFO, L"EFI map extent preflight: PASS zero-pages");
	else
		DEBUG_PRINT(ERROR, L"EFI map extent preflight: FAIL zero-pages");

	Map[0].NumberOfPages = 1;
	Map[0].PhysicalStart = 0x00200001ULL;
	const BOOLEAN UnalignedRejected =
		!CalculateEfiMemoryMapHighestAddress(Map, sizeof(Map),
			sizeof(EFI_MEMORY_DESCRIPTOR), &HighestAddress);
	if (UnalignedRejected)
		DEBUG_PRINT(INFO, L"EFI map extent preflight: PASS unaligned-base");
	else
		DEBUG_PRINT(ERROR, L"EFI map extent preflight: FAIL unaligned-base");

	Map[0].PhysicalStart = UINT64_MAX - EFI_PAGE_SIZE + 1;
	Map[0].NumberOfPages = 2;
	const BOOLEAN OverflowRejected =
		!CalculateEfiMemoryMapHighestAddress(Map, sizeof(Map),
			sizeof(EFI_MEMORY_DESCRIPTOR), &HighestAddress);
	if (OverflowRejected)
		DEBUG_PRINT(INFO, L"EFI map extent preflight: PASS overflowing-range");
	else
		DEBUG_PRINT(ERROR, L"EFI map extent preflight: FAIL overflowing-range");

	Map[0].PhysicalStart = WinOSX64MaxPhysicalAddressExclusive;
	Map[0].NumberOfPages = 1;
	const BOOLEAN PhysicalLimitRejected =
		!CalculateEfiMemoryMapHighestAddress(Map, sizeof(Map),
			sizeof(EFI_MEMORY_DESCRIPTOR), &HighestAddress);
	if (PhysicalLimitRejected)
		DEBUG_PRINT(INFO, L"EFI map extent preflight: PASS beyond-physical-limit");
	else
		DEBUG_PRINT(ERROR, L"EFI map extent preflight: FAIL beyond-physical-limit");

	Map[0].PhysicalStart = 0x00200000ULL;
	Map[0].NumberOfPages = 1;
	const BOOLEAN ShortStrideRejected =
		!CalculateEfiMemoryMapHighestAddress(Map, sizeof(Map),
			sizeof(EFI_MEMORY_DESCRIPTOR) - 1, &HighestAddress);
	if (ShortStrideRejected)
		DEBUG_PRINT(INFO, L"EFI map extent preflight: PASS short-descriptor-stride");
	else
		DEBUG_PRINT(ERROR, L"EFI map extent preflight: FAIL short-descriptor-stride");

	const BOOLEAN EmptyMapRejected =
		!CalculateEfiMemoryMapHighestAddress(Map, 0,
			sizeof(EFI_MEMORY_DESCRIPTOR), &HighestAddress);
	if (EmptyMapRejected)
		DEBUG_PRINT(INFO, L"EFI map extent preflight: PASS empty-map");
	else
		DEBUG_PRINT(ERROR, L"EFI map extent preflight: FAIL empty-map");

	const BOOLEAN NullOutputRejected =
		!CalculateEfiMemoryMapHighestAddress(Map, sizeof(EFI_MEMORY_DESCRIPTOR),
			sizeof(EFI_MEMORY_DESCRIPTOR), NULL);
	if (NullOutputRejected)
		DEBUG_PRINT(INFO, L"EFI map extent preflight: PASS null-output");
	else
		DEBUG_PRINT(ERROR, L"EFI map extent preflight: FAIL null-output");

	const BOOLEAN Success = ValidAccepted && ZeroPagesRejected &&
		UnalignedRejected && OverflowRejected && PhysicalLimitRejected &&
		ShortStrideRejected && EmptyMapRejected && NullOutputRejected;
	if (Success)
		DEBUG_PRINT(INFO, L"EFI map extent preflight: COMPLETE");
	else
		DEBUG_PRINT(ERROR, L"EFI map extent preflight: FAILED");
	return Success;
}

static BOOLEAN RunEfiMemoryMapDescriptorPreflightTests(void)
{
	EFI_MEMORY_DESCRIPTOR Descriptor;
	UINT64 EndAddress = 0;
	BOOLEAN Success = TRUE;

	SetMem(&Descriptor, sizeof(Descriptor), 0);
	Descriptor.PhysicalStart = 0x00200000ULL;
	Descriptor.NumberOfPages = 2;
	const BOOLEAN ValidAccepted =
		ValidateEfiMemoryMapDescriptor(&Descriptor, &EndAddress) &&
		EndAddress == 0x00202000ULL;
	if (ValidAccepted)
		DEBUG_PRINT(INFO, L"EFI map descriptor preflight: PASS valid-range");
	else
		DEBUG_PRINT(ERROR, L"EFI map descriptor preflight: FAIL valid-range");
	Success = Success && ValidAccepted;

	Descriptor.NumberOfPages = 0;
	const BOOLEAN ZeroRejected =
		!ValidateEfiMemoryMapDescriptor(&Descriptor, &EndAddress);
	if (ZeroRejected)
		DEBUG_PRINT(INFO, L"EFI map descriptor preflight: PASS zero-pages");
	else
		DEBUG_PRINT(ERROR, L"EFI map descriptor preflight: FAIL zero-pages");
	Success = Success && ZeroRejected;

	Descriptor.NumberOfPages = 1;
	Descriptor.PhysicalStart = 0x00200001ULL;
	const BOOLEAN UnalignedRejected =
		!ValidateEfiMemoryMapDescriptor(&Descriptor, &EndAddress);
	if (UnalignedRejected)
		DEBUG_PRINT(INFO, L"EFI map descriptor preflight: PASS unaligned-base");
	else
		DEBUG_PRINT(ERROR, L"EFI map descriptor preflight: FAIL unaligned-base");
	Success = Success && UnalignedRejected;

	Descriptor.PhysicalStart = UINT64_MAX - EFI_PAGE_SIZE + 1;
	Descriptor.NumberOfPages = 2;
	const BOOLEAN OverflowRejected =
		!ValidateEfiMemoryMapDescriptor(&Descriptor, &EndAddress);
	if (OverflowRejected)
		DEBUG_PRINT(INFO, L"EFI map descriptor preflight: PASS overflowing-range");
	else
		DEBUG_PRINT(ERROR, L"EFI map descriptor preflight: FAIL overflowing-range");
	Success = Success && OverflowRejected;

	Descriptor.PhysicalStart = WinOSX64MaxPhysicalAddressExclusive;
	Descriptor.NumberOfPages = 1;
	const BOOLEAN PhysicalLimitRejected =
		!ValidateEfiMemoryMapDescriptor(&Descriptor, &EndAddress);
	if (PhysicalLimitRejected)
		DEBUG_PRINT(INFO, L"EFI map descriptor preflight: PASS beyond-cpu-physical-limit");
	else
		DEBUG_PRINT(ERROR, L"EFI map descriptor preflight: FAIL beyond-cpu-physical-limit");
	Success = Success && PhysicalLimitRejected;

	if (Success)
		DEBUG_PRINT(INFO, L"EFI map descriptor preflight: COMPLETE");
	else
		DEBUG_PRINT(ERROR, L"EFI map descriptor preflight: FAILED");
	return Success;
}

static BOOLEAN AppendTranslatedMemoryRegion(
	WINOS_MEMORY_REGION* Regions, UINTN Capacity, UINTN* Count,
	UINT64 Base, UINT64 Length, UINT32 Type)
{
	if (Regions == NULL || Count == NULL || *Count >= Capacity ||
		Length == 0 || (Base & (EFI_PAGE_SIZE - 1)) != 0 ||
		(Length & (EFI_PAGE_SIZE - 1)) != 0 ||
		Base > UINT64_MAX - Length ||
		Base + Length > WinOSX64MaxPhysicalAddressExclusive)
		return FALSE;

	WINOS_MEMORY_REGION* Region = &Regions[*Count];
	Region->Base = Base;
	Region->Length = Length;
	Region->Type = Type;
	Region->Reserved = 0;
	Region->Attributes = 0;
	++(*Count);
	return TRUE;
}

static BOOLEAN IsReclaimableProducerResource(
	const WINOS_BOOT_RESOURCE* Resource)
{
	return Resource != NULL &&
		Resource->Ownership == WINOS_BOOT_OWNERSHIP_PRODUCER &&
		Resource->ReleaseCondition != WINOS_BOOT_RELEASE_NEVER_AUTOMATIC;
}

static BOOLEAN ValidateResourceMapCoverage(
	const EFI_MEMORY_DESCRIPTOR* EfiMap, UINTN DescriptorCount,
	UINTN DescriptorSize, const WINOS_BOOT_RESOURCE* Resources,
	UINTN ResourceCount)
{
	for (UINTN ResourceIndex = 0; ResourceIndex < ResourceCount; ++ResourceIndex)
	{
		const WINOS_BOOT_RESOURCE* Resource = &Resources[ResourceIndex];
		const UINT64 ResourceEnd = Resource->PhysicalBase + Resource->Size;
		UINT64 Cursor = Resource->PhysicalBase;

		for (UINTN MapIndex = 0; MapIndex < DescriptorCount && Cursor < ResourceEnd; ++MapIndex)
		{
			const EFI_MEMORY_DESCRIPTOR* Descriptor =
				(const EFI_MEMORY_DESCRIPTOR*)((const UINT8*)EfiMap +
					MapIndex * DescriptorSize);
			const UINT64 DescriptorEnd = Descriptor->PhysicalStart +
				Descriptor->NumberOfPages * EFI_PAGE_SIZE;

			if (DescriptorEnd <= Cursor)
				continue;
			if (Descriptor->PhysicalStart > Cursor)
				return FALSE;

			if (Descriptor->Type != EfiLoaderCode &&
				Descriptor->Type != EfiLoaderData &&
				Descriptor->Type != EfiBootServicesCode &&
				Descriptor->Type != EfiBootServicesData)
				return FALSE;

			Cursor = DescriptorEnd < ResourceEnd ? DescriptorEnd : ResourceEnd;
		}

		if (Cursor != ResourceEnd)
			return FALSE;
	}
	return TRUE;
}

/*
 * v4-only policy: preserve the v3 classifications, but keep EfiLoaderData
 * reserved unless an exact producer-owned resource descriptor supplies a
 * future release gate. Split map entries at resource boundaries so adjacent
 * untracked loader allocations never inherit reclaimable status.
 */
static BOOLEAN TranslateEfiMemoryMapV4(
	const EFI_MEMORY_DESCRIPTOR* EfiMap, UINTN EfiMapSize,
	UINTN DescriptorSize, const WINOS_BOOT_RESOURCE* Resources,
	UINTN ResourceCount, WINOS_MEMORY_REGION* Regions,
	UINTN RegionCapacity, UINTN* RegionCount)
{
	if (EfiMap == NULL || Resources == NULL || Regions == NULL ||
		RegionCount == NULL ||
		DescriptorSize < sizeof(EFI_MEMORY_DESCRIPTOR) ||
		EfiMapSize == 0 || EfiMapSize % DescriptorSize != 0 ||
		!ValidateBootResourceMap(Resources, ResourceCount))
		return FALSE;

	const UINTN DescriptorCount = EfiMapSize / DescriptorSize;
	if (DescriptorCount == 0 ||
		DescriptorCount > (UINTN)-1 - WINOS_EFI_MEMORY_REGION_CAPACITY_EXTRA)
		return FALSE;

	UINT64 PreviousEnd = 0;
	for (UINTN Index = 0; Index < DescriptorCount; ++Index)
	{
		const EFI_MEMORY_DESCRIPTOR* Descriptor =
			(const EFI_MEMORY_DESCRIPTOR*)((const UINT8*)EfiMap +
				Index * DescriptorSize);
		UINT64 DescriptorEnd = 0;
		if (!ValidateEfiMemoryMapDescriptor(Descriptor, &DescriptorEnd) ||
			(Index != 0 && Descriptor->PhysicalStart < PreviousEnd))
			return FALSE;
		PreviousEnd = DescriptorEnd;
	}

	if (!ValidateResourceMapCoverage(EfiMap, DescriptorCount,
		DescriptorSize, Resources, ResourceCount))
		return FALSE;

	UINTN OutputCount = 0;
	for (UINTN Index = 0; Index < DescriptorCount; ++Index)
	{
		const EFI_MEMORY_DESCRIPTOR* Descriptor =
			(const EFI_MEMORY_DESCRIPTOR*)((const UINT8*)EfiMap +
				Index * DescriptorSize);
		const UINT64 Start = Descriptor->PhysicalStart;
		const UINT64 End = Start + Descriptor->NumberOfPages * EFI_PAGE_SIZE;

		UINT64 Cursor = Start;
		while (Cursor < End)
		{
			const WINOS_BOOT_RESOURCE* CoveringResource = NULL;
			UINT64 NextResourceStart = End;

			for (UINTN ResourceIndex = 0;
				ResourceIndex < ResourceCount; ++ResourceIndex)
			{
				const WINOS_BOOT_RESOURCE* Resource = &Resources[ResourceIndex];
				const UINT64 ResourceEnd =
					Resource->PhysicalBase + Resource->Size;
				if (Resource->PhysicalBase <= Cursor && Cursor < ResourceEnd)
				{
					CoveringResource = Resource;
					break;
				}
				if (Resource->PhysicalBase > Cursor &&
					Resource->PhysicalBase < NextResourceStart)
					NextResourceStart = Resource->PhysicalBase;
			}

			if (CoveringResource != NULL)
			{
				const UINT64 ResourceEnd =
					CoveringResource->PhysicalBase + CoveringResource->Size;
				const UINT64 SegmentEnd = ResourceEnd < End ? ResourceEnd : End;
				const BOOLEAN Reclaimable =
					IsReclaimableProducerResource(CoveringResource) &&
					(Descriptor->Type == EfiLoaderData ||
					 Descriptor->Type == EfiBootServicesCode ||
					 Descriptor->Type == EfiBootServicesData);
				const UINT32 RegionType = Reclaimable
					? WINOS_MEMORY_BOOTLOADER_RECLAIMABLE
					: WINOS_MEMORY_RESERVED;
				if (!AppendTranslatedMemoryRegion(Regions, RegionCapacity,
					&OutputCount, Cursor, SegmentEnd - Cursor, RegionType))
					return FALSE;
				Cursor = SegmentEnd;
			}
			else
			{
				const UINT64 SegmentEnd =
					NextResourceStart < End ? NextResourceStart : End;
				if (SegmentEnd <= Cursor ||
					!AppendTranslatedMemoryRegion(Regions, RegionCapacity,
						&OutputCount, Cursor, SegmentEnd - Cursor,
						TranslateEfiMemoryType(Descriptor->Type)))
					return FALSE;
				Cursor = SegmentEnd;
			}
		}
	}

	*RegionCount = OutputCount;
	return TRUE;
}


static void ReportEfiV4PreflightCase(const CHAR16* Name, BOOLEAN Passed)
{
	if (Passed)
		DEBUG_PRINT(INFO, L"EFI v4 translator preflight: PASS %s", Name);
	else
		DEBUG_PRINT(ERROR, L"EFI v4 translator preflight: FAIL %s", Name);
}

static void InitializeSyntheticEfiDescriptor(
	EFI_MEMORY_DESCRIPTOR* Descriptor, UINT32 Type,
	UINT64 PhysicalBase, UINT64 PageCount)
{
	SetMem(Descriptor, sizeof(*Descriptor), 0);
	Descriptor->Type = Type;
	Descriptor->PhysicalStart = PhysicalBase;
	Descriptor->NumberOfPages = PageCount;
}

static void InitializeSyntheticBootResource(
	WINOS_BOOT_RESOURCE* Resource, UINT64 PhysicalBase,
	UINT64 PageCount, UINT32 Ownership, UINT32 ReleaseCondition)
{
	SetMem(Resource, sizeof(*Resource), 0);
	Resource->PhysicalBase = PhysicalBase;
	Resource->Size = PageCount * EFI_PAGE_SIZE;
	Resource->Kind = WINOS_BOOT_RESOURCE_OTHER;
	Resource->Ownership = Ownership;
	Resource->ReleaseCondition = ReleaseCondition;
}

static BOOLEAN RunEfiV4MemoryMapPreflightTests(void)
{
	const UINT64 Base = 0x00200000ULL;
	const UINT64 Page = EFI_PAGE_SIZE;
	EFI_MEMORY_DESCRIPTOR Map[2];
	WINOS_BOOT_RESOURCE Resources[2];
	WINOS_MEMORY_REGION Regions[8];
	UINTN RegionCount = 0;
	BOOLEAN Success = TRUE;

	SetMem(Map, sizeof(Map), 0);
	SetMem(Resources, sizeof(Resources), 0);
	SetMem(Regions, sizeof(Regions), 0);

	InitializeSyntheticEfiDescriptor(
		&Map[0], EfiLoaderData, Base, 8);
	InitializeSyntheticBootResource(
		&Resources[0], Base + 2 * Page, 2,
		WINOS_BOOT_OWNERSHIP_PRODUCER,
		WINOS_BOOT_RELEASE_AFTER_HANDOFF_CONSUMED);
	InitializeSyntheticBootResource(
		&Resources[1], Base + 5 * Page, 2,
		WINOS_BOOT_OWNERSHIP_KERNEL,
		WINOS_BOOT_RELEASE_NEVER_AUTOMATIC);

	const BOOLEAN SplitAndOwnershipValid =
		TranslateEfiMemoryMapV4(
			Map, sizeof(EFI_MEMORY_DESCRIPTOR), sizeof(EFI_MEMORY_DESCRIPTOR),
			Resources, 2, Regions, 8, &RegionCount) &&
		RegionCount == 5 &&
		Regions[0].Base == Base &&
		Regions[0].Length == 2 * Page &&
		Regions[0].Type == WINOS_MEMORY_RESERVED &&
		Regions[1].Base == Base + 2 * Page &&
		Regions[1].Length == 2 * Page &&
		Regions[1].Type == WINOS_MEMORY_BOOTLOADER_RECLAIMABLE &&
		Regions[2].Base == Base + 4 * Page &&
		Regions[2].Length == Page &&
		Regions[2].Type == WINOS_MEMORY_RESERVED &&
		Regions[3].Base == Base + 5 * Page &&
		Regions[3].Length == 2 * Page &&
		Regions[3].Type == WINOS_MEMORY_RESERVED &&
		Regions[4].Base == Base + 7 * Page &&
		Regions[4].Length == Page &&
		Regions[4].Type == WINOS_MEMORY_RESERVED;
	ReportEfiV4PreflightCase(
		L"exact-resource-splitting-and-ownership", SplitAndOwnershipValid);
	Success = Success && SplitAndOwnershipValid;

	Resources[0].ReleaseCondition = WINOS_BOOT_RELEASE_NEVER_AUTOMATIC;
	RegionCount = 0;
	const BOOLEAN NeverAutomaticRemainsReserved =
		TranslateEfiMemoryMapV4(
			Map, sizeof(EFI_MEMORY_DESCRIPTOR), sizeof(EFI_MEMORY_DESCRIPTOR),
			Resources, 2, Regions, 8, &RegionCount) &&
		RegionCount == 5 &&
		Regions[1].Type == WINOS_MEMORY_RESERVED;
	ReportEfiV4PreflightCase(
		L"producer-resource-never-automatic", NeverAutomaticRemainsReserved);
	Success = Success && NeverAutomaticRemainsReserved;

	InitializeSyntheticEfiDescriptor(
		&Map[0], EfiLoaderData, Base, 2);
	InitializeSyntheticEfiDescriptor(
		&Map[1], EfiLoaderData, Base + 3 * Page, 5);
	InitializeSyntheticBootResource(
		&Resources[0], Base + Page, 3,
		WINOS_BOOT_OWNERSHIP_PRODUCER,
		WINOS_BOOT_RELEASE_AFTER_HANDOFF_CONSUMED);
	RegionCount = 0;
	const BOOLEAN GapRejected =
		!TranslateEfiMemoryMapV4(
			Map, 2 * sizeof(EFI_MEMORY_DESCRIPTOR), sizeof(EFI_MEMORY_DESCRIPTOR),
			Resources, 1, Regions, 8, &RegionCount);
	ReportEfiV4PreflightCase(L"resource-crossing-map-gap", GapRejected);
	Success = Success && GapRejected;

	InitializeSyntheticEfiDescriptor(
		&Map[0], EfiLoaderData, Base, 3);
	InitializeSyntheticEfiDescriptor(
		&Map[1], EfiLoaderData, Base + 2 * Page, 3);
	InitializeSyntheticBootResource(
		&Resources[0], Base + Page, 1,
		WINOS_BOOT_OWNERSHIP_PRODUCER,
		WINOS_BOOT_RELEASE_AFTER_HANDOFF_CONSUMED);
	RegionCount = 0;
	const BOOLEAN OverlapRejected =
		!TranslateEfiMemoryMapV4(
			Map, 2 * sizeof(EFI_MEMORY_DESCRIPTOR), sizeof(EFI_MEMORY_DESCRIPTOR),
			Resources, 1, Regions, 8, &RegionCount);
	ReportEfiV4PreflightCase(L"overlapping-map-descriptors", OverlapRejected);
	Success = Success && OverlapRejected;

	InitializeSyntheticEfiDescriptor(
		&Map[0], EfiLoaderData, Base + 3 * Page, 5);
	InitializeSyntheticEfiDescriptor(
		&Map[1], EfiLoaderData, Base, 3);
	RegionCount = 0;
	const BOOLEAN UnsortedRejected =
		!TranslateEfiMemoryMapV4(
			Map, 2 * sizeof(EFI_MEMORY_DESCRIPTOR), sizeof(EFI_MEMORY_DESCRIPTOR),
			Resources, 1, Regions, 8, &RegionCount);
	ReportEfiV4PreflightCase(L"unsorted-map-descriptors", UnsortedRejected);
	Success = Success && UnsortedRejected;

	InitializeSyntheticEfiDescriptor(
		&Map[0], EfiConventionalMemory, Base, 8);
	InitializeSyntheticBootResource(
		&Resources[0], Base + Page, 1,
		WINOS_BOOT_OWNERSHIP_PRODUCER,
		WINOS_BOOT_RELEASE_AFTER_HANDOFF_CONSUMED);
	RegionCount = 0;
	const BOOLEAN IncompatibleTypeRejected =
		!TranslateEfiMemoryMapV4(
			Map, sizeof(EFI_MEMORY_DESCRIPTOR), sizeof(EFI_MEMORY_DESCRIPTOR),
			Resources, 1, Regions, 8, &RegionCount);
	ReportEfiV4PreflightCase(
		L"resource-on-conventional-memory", IncompatibleTypeRejected);
	Success = Success && IncompatibleTypeRejected;

	InitializeSyntheticEfiDescriptor(
		&Map[0], EfiLoaderData, Base, 8);
	InitializeSyntheticBootResource(
		&Resources[0], Base + 2 * Page, 2,
		WINOS_BOOT_OWNERSHIP_PRODUCER,
		WINOS_BOOT_RELEASE_AFTER_HANDOFF_CONSUMED);
	InitializeSyntheticBootResource(
		&Resources[1], Base + 5 * Page, 2,
		WINOS_BOOT_OWNERSHIP_KERNEL,
		WINOS_BOOT_RELEASE_NEVER_AUTOMATIC);
	RegionCount = 0x55;
	const BOOLEAN CapacityRejected =
		!TranslateEfiMemoryMapV4(
			Map, sizeof(EFI_MEMORY_DESCRIPTOR), sizeof(EFI_MEMORY_DESCRIPTOR),
			Resources, 2, Regions, 4, &RegionCount) &&
		RegionCount == 0x55;
	ReportEfiV4PreflightCase(
		L"insufficient-output-capacity", CapacityRejected);
	Success = Success && CapacityRejected;

	Resources[0].Reserved = 1;
	RegionCount = 0;
	const BOOLEAN ReservedFieldRejected =
		!TranslateEfiMemoryMapV4(
			Map, sizeof(EFI_MEMORY_DESCRIPTOR), sizeof(EFI_MEMORY_DESCRIPTOR),
			Resources, 2, Regions, 8, &RegionCount);
	ReportEfiV4PreflightCase(
		L"nonzero-resource-reserved-field", ReservedFieldRejected);
	Success = Success && ReservedFieldRejected;

	if (Success)
		DEBUG_PRINT(INFO, L"EFI v4 translator preflight: COMPLETE");
	else
		DEBUG_PRINT(ERROR, L"EFI v4 translator preflight: FAILED");
	return Success;
}

static BOOLEAN TranslateEfiMemoryMap(
	const EFI_MEMORY_DESCRIPTOR* EfiMap, UINTN EfiMapSize,
	UINTN DescriptorSize, WINOS_MEMORY_REGION* Regions,
	UINTN RegionCapacity, UINTN* RegionCount)
{
	if (EfiMap == NULL || Regions == NULL || RegionCount == NULL ||
		DescriptorSize < sizeof(EFI_MEMORY_DESCRIPTOR) ||
		EfiMapSize == 0 || EfiMapSize % DescriptorSize != 0)
		return FALSE;

	const UINTN Count = EfiMapSize / DescriptorSize;
	if (Count > RegionCapacity) return FALSE;

	for (UINTN Index = 0; Index < Count; ++Index)
	{
		const EFI_MEMORY_DESCRIPTOR* Descriptor =
			(const EFI_MEMORY_DESCRIPTOR*)((const UINT8*)EfiMap + Index * DescriptorSize);
		UINT64 RegionEnd = 0;
		if (!ValidateEfiMemoryMapDescriptor(Descriptor, &RegionEnd))
			return FALSE;

		Regions[Index].Base = Descriptor->PhysicalStart;
		Regions[Index].Length = RegionEnd - Descriptor->PhysicalStart;
		Regions[Index].Type = TranslateEfiMemoryType(Descriptor->Type);
		Regions[Index].Reserved = 0;
		Regions[Index].Attributes = 0;
	}
	*RegionCount = Count;
	return TRUE;
}

/*
 * Reserve the early-kernel arena before the final memory-map query.
 * The bitmap covers the highest physical address described by the current
 * EFI map; the fixed page-table pool is kept separate from the bitmap.
 */
static BOOLEAN AllocateWinOSBootstrapArena(
	const EFI_MEMORY_DESCRIPTOR* EfiMap,
	UINTN EfiMapSize,
	UINTN DescriptorSize,
	WINOS_BOOTSTRAP_MEMORY* Arena)
{
	const UINT64 PageSize = EFI_PAGE_SIZE;
	const UINT64 PageMask = PageSize - 1;
	const UINT64 PageTablePoolPages = 128;

	if (EfiMap == NULL || Arena == NULL ||
		DescriptorSize < sizeof(EFI_MEMORY_DESCRIPTOR) ||
		EfiMapSize == 0 || EfiMapSize % DescriptorSize != 0)
		return FALSE;

	UINT64 HighestAddress = 0;
	if (!CalculateEfiMemoryMapHighestAddress(
		EfiMap, EfiMapSize, DescriptorSize, &HighestAddress) ||
		HighestAddress > (UINT64)-1 - PageMask)
		return FALSE;
	const UINT64 TotalPages = (HighestAddress + PageMask) / PageSize;
	if (TotalPages > (UINT64)-1 - 7)
		return FALSE;

	const UINT64 BitmapSize = (TotalPages + 7) / 8;
	if (BitmapSize > (UINT64)-1 - PageMask)
		return FALSE;

	const UINT64 BitmapStorageSize = (BitmapSize + PageMask) & ~PageMask;
	if (PageTablePoolPages > ((UINT64)-1 - BitmapStorageSize) / PageSize)
		return FALSE;

	const UINT64 PoolOffset = BitmapStorageSize;
	const UINT64 PoolSize = PageTablePoolPages * PageSize;
	const UINT64 ArenaSize = PoolOffset + PoolSize;
	const UINT64 ArenaPages64 = ArenaSize / PageSize;
	if (ArenaPages64 == 0 || ArenaPages64 > (UINTN)-1)
		return FALSE;

	EFI_PHYSICAL_ADDRESS ArenaPhysical = 0x00007FFFFFFFFFFFULL;
	EFI_STATUS Status = gBS->AllocatePages(
		AllocateMaxAddress,
		EfiLoaderData,
		(UINTN)ArenaPages64,
		&ArenaPhysical);
	if (EFI_ERROR(Status))
		return FALSE;

	SetMem((void*)(UINTN)ArenaPhysical, (UINTN)ArenaSize, 0);
	SetMem(Arena, sizeof(*Arena), 0);
	Arena->PhysicalAddress = ArenaPhysical;
	Arena->VirtualAddress = ArenaPhysical;
	Arena->Size = ArenaSize;
	Arena->BitmapOffset = 0;
	Arena->BitmapSize = BitmapSize;
	Arena->PageTablePoolOffset = PoolOffset;
	Arena->PageTablePoolSize = PoolSize;
	return TRUE;
}

static void InitializeWinOSFramebuffer(
	WINOS_FRAMEBUFFER* Framebuffer, EFI_GRAPHICS_OUTPUT_PROTOCOL* GOP)
{
	SetMem(Framebuffer, sizeof(*Framebuffer), 0);
	if (GOP == NULL || GOP->Mode == NULL || GOP->Mode->Info == NULL) return;

	Framebuffer->PhysicalAddress = GOP->Mode->FrameBufferBase;
	Framebuffer->Size = GOP->Mode->FrameBufferSize;
	Framebuffer->Width = GOP->Mode->Info->HorizontalResolution;
	Framebuffer->Height = GOP->Mode->Info->VerticalResolution;
	Framebuffer->PixelsPerScanLine = GOP->Mode->Info->PixelsPerScanLine;
	Framebuffer->Flags = WINOS_FRAMEBUFFER_PRESENT;

	switch (GOP->Mode->Info->PixelFormat)
	{
	case PixelRedGreenBlueReserved8BitPerColor:
		Framebuffer->PixelFormat = WINOS_PIXEL_FORMAT_RGB_RESERVED_8; break;
	case PixelBlueGreenRedReserved8BitPerColor:
		Framebuffer->PixelFormat = WINOS_PIXEL_FORMAT_BGR_RESERVED_8; break;
	case PixelBitMask:
		Framebuffer->PixelFormat = WINOS_PIXEL_FORMAT_BIT_MASK; break;
	default:
		Framebuffer->Flags = 0; return;
	}
	Framebuffer->RedMask = GOP->Mode->Info->PixelInformation.RedMask;
	Framebuffer->GreenMask = GOP->Mode->Info->PixelInformation.GreenMask;
	Framebuffer->BlueMask = GOP->Mode->Info->PixelInformation.BlueMask;
	Framebuffer->ReservedMask = GOP->Mode->Info->PixelInformation.ReservedMask;
}

static BOOLEAN PrepareWinOSX64Handoff(
	const EFI_MEMORY_DESCRIPTOR* EfiMap,
	UINTN EfiMapSize,
	UINTN DescriptorSize,
	EFI_PHYSICAL_ADDRESS KernelBase,
	UINTN KernelImageSize,
	UINTN KernelHeadersSize,
	const EFI_IMAGE_SECTION_HEADER* KernelSections,
	UINTN KernelSectionCount,
	WINOS_BOOT_INFO* BootInfo,
	WINOS_MEMORY_REGION* Regions,
	UINTN RegionCapacity,
	const WINOS_BOOTSTRAP_MEMORY* Arena,
	EFI_PHYSICAL_ADDRESS KernelStackBase,
	UINTN KernelStackSize,
	WINOS_BOOT_X86_64_STATE* State,
	WINOS_X64_PAGE_TABLES* Tables,
	EFI_GRAPHICS_OUTPUT_PROTOCOL* GOP)
{
	if (EfiMap == NULL || BootInfo == NULL || Regions == NULL ||
		Arena == NULL || KernelStackSize == 0 ||
		(KernelStackBase & WINOS_X64_PAGE_MASK) != 0 ||
		(KernelStackSize & WINOS_X64_PAGE_MASK) != 0 ||
		KernelStackBase > UINT64_MAX - KernelStackSize ||
		KernelStackBase + KernelStackSize > WinOSX64MaxPhysicalAddressExclusive ||
		State == NULL || Tables == NULL ||
		DescriptorSize < sizeof(EFI_MEMORY_DESCRIPTOR) ||
		EfiMapSize == 0 || EfiMapSize % DescriptorSize != 0 ||
		RegionCapacity == 0 || KernelImageSize == 0)
		return FALSE;

	/* The current VMM uses four-level paging and does not manage PCIDs. */
	const UINT64 Cr4 = __readcr4();
	if ((Cr4 & ((1ULL << 12) | (1ULL << 17))) != 0)
		return FALSE;

	/* NX must be supported and enabled before setting PTE bit 63. */
	INT32 CpuInfo[4] = { 0, 0, 0, 0 };
	__cpuid(CpuInfo, (INT32)0x80000000);
	if ((UINT32)CpuInfo[0] < 0x80000001U)
		return FALSE;
	__cpuid(CpuInfo, (INT32)0x80000001);
	if (((UINT32)CpuInfo[3] & (1U << 20)) == 0)
		return FALSE;
	const UINT32 EferMsr = 0xC0000080U;
	const UINT64 Efer = __readmsr(EferMsr);
	if ((Efer & (1ULL << 11)) == 0)
		__writemsr(EferMsr, Efer | (1ULL << 11));

	/* CR0.WP makes supervisor-mode writes respect read-only PTEs. */
	const UINT64 Cr0 = __readcr0();
	if ((Cr0 & (1ULL << 16)) == 0)
		__writecr0(Cr0 | (1ULL << 16));

	if (!WinOSX64InitializePageTables(Tables, Arena))
		return FALSE;

	/* Keep the active firmware stack mapped across the CR3 transition. */
	const UINT64 StackPointer =
		(UINT64)(UINTN)_AddressOfReturnAddress();
	const EFI_MEMORY_DESCRIPTOR* StackDescriptor = NULL;
	const UINTN DescriptorCount = EfiMapSize / DescriptorSize;

	for (UINTN Index = 0; Index < DescriptorCount; ++Index)
	{
		const EFI_MEMORY_DESCRIPTOR* Descriptor =
			(const EFI_MEMORY_DESCRIPTOR*)((const UINT8*)EfiMap +
				Index * DescriptorSize);
		if (Descriptor->NumberOfPages == 0 ||
			Descriptor->Type == EfiConventionalMemory ||
			Descriptor->Type == EfiUnusableMemory ||
			Descriptor->Type == EfiMemoryMappedIO ||
			Descriptor->Type == EfiMemoryMappedIOPortSpace ||
			Descriptor->NumberOfPages >
				((UINT64)-1 - Descriptor->PhysicalStart) / EFI_PAGE_SIZE)
			continue;

		const UINT64 DescriptorEnd = Descriptor->PhysicalStart +
			Descriptor->NumberOfPages * EFI_PAGE_SIZE;
		if (StackPointer >= Descriptor->PhysicalStart &&
			StackPointer < DescriptorEnd)
		{
			StackDescriptor = Descriptor;
			break;
		}
	}

	if (StackDescriptor == NULL ||
		StackPointer > (UINT64)-1 - 0x20000ULL - WINOS_X64_PAGE_MASK)
		return FALSE;

	const UINT64 StackDescriptorEnd = StackDescriptor->PhysicalStart +
		StackDescriptor->NumberOfPages * EFI_PAGE_SIZE;
	UINT64 StackBase = StackPointer > 0x20000ULL
		? (StackPointer - 0x20000ULL) & ~WINOS_X64_PAGE_MASK
		: StackDescriptor->PhysicalStart;
	UINT64 StackEnd =
		(StackPointer + 0x20000ULL + WINOS_X64_PAGE_MASK) &
		~WINOS_X64_PAGE_MASK;

	if (StackBase < StackDescriptor->PhysicalStart)
		StackBase = StackDescriptor->PhysicalStart;
	if (StackEnd > StackDescriptorEnd)
		StackEnd = StackDescriptorEnd;
	if (StackBase >= StackEnd ||
		StackEnd - StackBase < 0x10000ULL ||
		StackPointer < StackBase || StackPointer >= StackEnd)
		return FALSE;

	SetMem(State, sizeof(*State), 0);
	State->PageTableRootPhysicalAddress = Tables->RootPhysical;
	State->PageTableRootVirtualAddress =
		Arena->VirtualAddress + Arena->PageTablePoolOffset;
	State->StackBase = StackBase;
	State->StackSize = StackEnd - StackBase;
	State->KernelStackBase = KernelStackBase;
	State->KernelStackSize = KernelStackSize;
	State->RecursiveMappingIndex = WINOS_X64_RECURSIVE_INDEX;

	const UINT64 ReadWrite = 0x3ULL | (1ULL << 63);
	if (!WinOSX64MapKernelImage(
		Tables, KernelBase, KernelImageSize, KernelHeadersSize,
		KernelSections, KernelSectionCount) ||
		!WinOSX64MapRange(Tables, Arena->VirtualAddress,
			Arena->PhysicalAddress, Arena->Size, ReadWrite) ||
		!WinOSX64MapRange(Tables, (UINT64)(UINTN)BootInfo,
			(UINT64)(UINTN)BootInfo, sizeof(*BootInfo), ReadWrite) ||
		!WinOSX64MapRange(Tables, (UINT64)(UINTN)State,
			(UINT64)(UINTN)State, sizeof(*State), ReadWrite) ||
		!WinOSX64MapRange(Tables, (UINT64)(UINTN)Regions,
			(UINT64)(UINTN)Regions,
			RegionCapacity * sizeof(WINOS_MEMORY_REGION), ReadWrite) ||
		!WinOSX64MapRange(Tables, StackBase, StackBase,
			StackEnd - StackBase, ReadWrite) ||
		!WinOSX64MapRange(Tables, KernelStackBase, KernelStackBase,
			KernelStackSize, ReadWrite | (1ULL << 63)) ||
		!WinOSX64MapRange(Tables, Tables->PagesPhysical,
			Tables->PagesPhysical,
			Tables->PagesCount * WINOS_X64_PAGE_SIZE, ReadWrite))
		return FALSE;

	InitializeWinOSFramebuffer(&BootInfo->Framebuffer, GOP);
	if ((BootInfo->Framebuffer.Flags & WINOS_FRAMEBUFFER_PRESENT) == 0)
		return FALSE;

	BootInfo->Framebuffer.VirtualAddress =
		BootInfo->Framebuffer.PhysicalAddress;
	if (!WinOSX64MapRange(Tables,
		BootInfo->Framebuffer.VirtualAddress,
		BootInfo->Framebuffer.PhysicalAddress,
		BootInfo->Framebuffer.Size,
		ReadWrite | (1ULL << 4)))
		return FALSE;

	/*
	 * Verify the leaf permissions in the completed tables. This checks the
	 * actual mappings for image sections and every writable handoff range.
	 */
	if (!WinOSX64VerifyKernelImagePermissions(
			Tables, KernelBase, KernelHeadersSize,
			KernelSections, KernelSectionCount) ||
		!WinOSX64VerifyRangePermissions(
			Tables, Arena->VirtualAddress, Arena->Size, TRUE, TRUE, FALSE) ||
		!WinOSX64VerifyRangePermissions(
			Tables, (UINT64)(UINTN)BootInfo, sizeof(*BootInfo),
			TRUE, TRUE, FALSE) ||
		!WinOSX64VerifyRangePermissions(
			Tables, (UINT64)(UINTN)State, sizeof(*State),
			TRUE, TRUE, FALSE) ||
		!WinOSX64VerifyRangePermissions(
			Tables, (UINT64)(UINTN)Regions,
			RegionCapacity * sizeof(WINOS_MEMORY_REGION),
			TRUE, TRUE, FALSE) ||
		!WinOSX64VerifyRangePermissions(
			Tables, StackBase, StackEnd - StackBase, TRUE, TRUE, FALSE) ||
		!WinOSX64VerifyRangePermissions(
			Tables, KernelStackBase, KernelStackSize, TRUE, TRUE, FALSE) ||
		!WinOSX64VerifyRangeUnmapped(
			Tables, KernelStackBase - WINOS_X64_PAGE_SIZE,
			WINOS_X64_PAGE_SIZE) ||
		!WinOSX64VerifyRangeUnmapped(
			Tables, KernelStackBase + KernelStackSize,
			WINOS_X64_PAGE_SIZE) ||
		!WinOSX64VerifyRangePermissions(
			Tables, Tables->PagesPhysical,
			Tables->PagesCount * WINOS_X64_PAGE_SIZE, TRUE, TRUE, FALSE) ||
		!WinOSX64VerifyRangePermissions(
			Tables, BootInfo->Framebuffer.VirtualAddress,
			BootInfo->Framebuffer.Size, TRUE, TRUE, TRUE))
		return FALSE;

	BootInfo->Framebuffer.Flags =
		WINOS_FRAMEBUFFER_PRESENT |
		WINOS_FRAMEBUFFER_MAPPED |
		WINOS_FRAMEBUFFER_WRITABLE;
	return TRUE;
}

/// <summary>
/// Get a file from the loaded file system.
/// </summary>
/// <param name="Directory">Pointer to the root dir (normally)</param>
/// <param name="Path">File path</param>
/// <param name="LoadedSize">Size of obtained file (use & to write to variable, eg. &LoadedSize)</param>
/// <returns>The file location where it is loaded to RAM</returns>
static void* LoadFileIntoRAM(EFI_FILE* Directory, CHAR16* Path, UINTN* LoadedSize)
{
	EFI_STATUS Status;
	EFI_FILE* LoadedFile;

	//
	// Open file
	//
	Status = Directory->Open(
		Directory,
		&LoadedFile,
		Path,
		EFI_FILE_MODE_READ,
		0
	);

	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to open file @ %s! %r", Path, Status);
		return NULL;
	}

	DEBUG_PRINT(INFO, L"Opened file @ %s.", Path);

	//
	// Allocate buffer for EFI_FILE_INFO
	//
	UINTN FileInfoSize = sizeof(EFI_FILE_INFO) + 1024;
	EFI_FILE_INFO* FileInfo;

	Status = gBS->AllocatePool(
		EfiLoaderData,
		FileInfoSize,
		(void**)&FileInfo
	);

	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to allocate file info buffer @ %s and requested size: %u bytes! %r",
			Path, FileInfoSize, Status);

		Status = LoadedFile->Close(LoadedFile);

		if (EFI_ERROR(Status))
			DEBUG_PRINT(WARN, L"Failed to close file (after error). %r", Status);

		return NULL;
	}

	//
	// Get file information
	//
	Status = LoadedFile->GetInfo(
		LoadedFile,
		&gEfiFileInfoGuid,
		&FileInfoSize,
		(void**)FileInfo
	);

	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to get file information @ %s with buffer size %u bytes! %r",
			Path, FileInfoSize, Status);

		Status = LoadedFile->Close(LoadedFile);

		if (EFI_ERROR(Status))
			DEBUG_PRINT(WARN, L"Failed to close file (after error). %r", Status);

		Status = gBS->FreePool(FileInfo);

		if (EFI_ERROR(Status))
			DEBUG_PRINT(WARN, L"Failed to free file info buffer. %r", Status);

		return NULL;
	}

	UINTN FileSize = FileInfo->FileSize;

	//
	// FileInfo is no longer needed.
	//
	Status = gBS->FreePool(FileInfo);

	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(WARN, L"Failed to free file info buffer @ %s. %r", Path, Status);

		Status = LoadedFile->Close(LoadedFile);

		if (EFI_ERROR(Status))
			DEBUG_PRINT(WARN, L"Failed to close file. %r", Status);

		return NULL;
	}

	DEBUG_PRINT(INFO, L"File information retrieved @ %s, %u bytes :D", Path, FileSize);

	//
	// Empty files are not useful to the caller.
	//
	if (FileSize == 0)
	{
		DEBUG_PRINT(WARN, L"%s is empty.", Path);

		Status = LoadedFile->Close(LoadedFile);

		if (EFI_ERROR(Status))
			DEBUG_PRINT(WARN, L"Failed to close empty file. %r", Status);

		return NULL;
	}

	//
	// Calculate required number of pages.
	//
	UINTN NumPages = (FileSize + 4095) / 4096;

	DEBUG_PRINT(INFO, L"Calculated memory requirements - File size: %u bytes, Page size: 4096 bytes (hardcoded), Pages required: %u",
		FileSize, NumPages);

	//
	// Allocate pages for file contents.
	//
	EFI_PHYSICAL_ADDRESS FileBufferAddr;

	Status = gBS->AllocatePages(
		AllocateAnyPages,
		EfiLoaderData,
		NumPages,
		&FileBufferAddr
	);

	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to allocate file pages @ %s, size %u bytes and %u requested pages. %r",
			Path, FileSize, NumPages, Status);

		Status = LoadedFile->Close(LoadedFile);

		if (EFI_ERROR(Status))
			DEBUG_PRINT(WARN, L"Failed to close file (after error). %r", Status);

		return NULL;
	}

	void* FileBuffer = (void*)FileBufferAddr;

	DEBUG_PRINT(INFO, L"Allocated file buffer @ %p, %u pages and %u bytes capacity.",
		FileBuffer, NumPages, NumPages * 4096);

	//
	// Preserve the requested size because Read() modifies FileSize.
	//
	UINTN ExpectedFileSize = FileSize;

	//
	// Read file into allocated memory.
	//
	Status = LoadedFile->Read(
		LoadedFile,
		&FileSize,
		FileBuffer
	);

	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to read file @ %s, buffer @ %p, %u bytes expected, %u bytes read and %u pages allocated! %r",
			Path, FileBuffer, ExpectedFileSize, FileSize, NumPages, Status);

		Status = LoadedFile->Close(LoadedFile);

		if (EFI_ERROR(Status))
			DEBUG_PRINT(ERROR, L"Failed to close file (after read error). %r", Status);

		//
		// IMPORTANT:
		// FileBuffer was allocated with AllocatePages().
		// This allocation must be released here on failure.
		//
		Status = gBS->FreePages(FileBufferAddr, NumPages);

		if (EFI_ERROR(Status))
			DEBUG_PRINT(ERROR, L"Failed to free file buffer @ %p, %u pages! %r", FileBuffer, NumPages, Status);

		return NULL;
	}

	//
	// File is no longer needed.
	//
	Status = LoadedFile->Close(LoadedFile);

	if (EFI_ERROR(Status))
		DEBUG_PRINT(ERROR, L"%s loaded, but closing it failed! %r", Path, Status);

	//
	// The file contents were successfully loaded, so the buffer
	// still belongs to the caller.
	//

	//
	// Report actual loaded size to caller.
	//
	if (LoadedSize != NULL)
	{
		*LoadedSize = FileSize;
	}

	DEBUG_PRINT(INFO, L"File loaded successfully @ %s, buffer @ %p, %u bytes expected, %u bytes loaded and %u pages used.",
		Path, FileBuffer, ExpectedFileSize, FileSize, NumPages);

	if (LoadedSize != NULL)
	{
		DEBUG_PRINT(INFO, L"LoadedSize output: %u", *LoadedSize);
	}
	else
	{
		DEBUG_PRINT(INFO, L"LoadedSize output: NULL");
	}

	return FileBuffer;
}

EFI_STATUS EFIAPI UefiMain(IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE* SystemTable)
{
	EFI_STATUS Status;

	if (!WinOSX64DetectPhysicalAddressLimit(
		&WinOSX64MaxPhysicalAddressExclusive))
		while (TRUE) __halt();

#if defined(WINOS_DEBUG_RUN_STARTUP_PREFLIGHT_TESTS)
	if (!RunEfiMemoryMapDescriptorPreflightTests())
		while (TRUE) __halt();

	if (!RunEfiMemoryMapHighestAddressPreflightTests())
		while (TRUE) __halt();

	if (!RunMemoryMapCapacityPreflightTests())
		while (TRUE) __halt();

	if (!RunEfiV4MemoryMapPreflightTests())
		while (TRUE) __halt();
#endif

	gST->ConOut->ClearScreen(gST->ConOut);
	DEBUG_PRINT(INFO, L"Detected x86-64 physical address limit: 0x%llx.",
		WinOSX64MaxPhysicalAddressExclusive);

	DEBUG_PRINT(INFO, L"==> WinOS UEFI Loader v1.4.2 <==");

	// 1. Locate Graphics Output Protocol
	EFI_GRAPHICS_OUTPUT_PROTOCOL* GOP = NULL;

	Status = gBS->LocateProtocol(
		&gEfiGraphicsOutputProtocolGuid,
		NULL,
		(void**)&GOP
	);

	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to locate Graphics Output Protocol! %r", Status);

		while (TRUE)
			__halt();
	}

	DEBUG_PRINT(INFO, L"GOP located at %p, Framebuffer at %p. EFI reported resolution [%u × %u], Pixels per scan line = %u.",
		GOP, (void*)GOP->Mode->FrameBufferBase,
		GOP->Mode->Info->HorizontalResolution, GOP->Mode->Info->VerticalResolution,
		GOP->Mode->Info->PixelsPerScanLine);

	// 2. Get Loaded Image Protocol
	EFI_LOADED_IMAGE_PROTOCOL* LoadedImage = NULL;

	Status = gBS->HandleProtocol(
		ImageHandle,
		&gEfiLoadedImageProtocolGuid,
		(void**)&LoadedImage
	);

	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to get Loaded Image Protocol (imageHandle: %p)! %r.",
			ImageHandle, Status);

		while (TRUE)
			__halt();
	}

	DEBUG_PRINT(INFO, L"Loaded Image Protocol located. Loaded Image: %p, Device Handle: %p.",
		LoadedImage, LoadedImage->DeviceHandle);

	// 3. Get Simple File System Protocol
	EFI_SIMPLE_FILE_SYSTEM_PROTOCOL* FileSystem = NULL;

	Status = gBS->HandleProtocol(
		LoadedImage->DeviceHandle,
		&gEfiSimpleFileSystemProtocolGuid,
		(void**)&FileSystem
	);

	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to get Simple File System Protocol! %r",
			Status);

		while (TRUE)
			__halt();
	}

	DEBUG_PRINT(INFO, L"Simple File System Protocol located @ %p", FileSystem);

	// 4. Open filesystem volume
	EFI_FILE* RootDir = NULL;

	Status = FileSystem->OpenVolume(
		FileSystem,
		&RootDir
	);

	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to open filesystem volume! %r", Status);

		while (TRUE)
			__halt();
	}

	DEBUG_PRINT(INFO, L"Filesystem volume opened. Root @ %p", RootDir);

	// 5. Reset root directory position
	Status = RootDir->SetPosition(
		RootDir,
		0
	);

	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(INFO, L"Failed to reset root directory position! %r", Status);

		RootDir->Close(RootDir);

		while (TRUE)
			__halt();
	}

	DEBUG_PRINT(INFO, L"Root directory position reset!");

	//
	// ------------------------------------------------------------
	// 12. Load kernel
	// ------------------------------------------------------------
	//

	DEBUG_PRINT(INFO, L"Loading kernel @ \\KERNEL");

	UINTN KernelFileSize = 0;

	void* KernelRaw = LoadFileIntoRAM(
		RootDir,
		L"\\KERNEL",
		&KernelFileSize
	);

	if (KernelRaw == NULL)
	{
		DEBUG_PRINT(ERROR, L"Failed to load kernel @ \\KERNEL!");

		RootDir->Close(RootDir);

		while (TRUE)
			__halt();
	}

	DEBUG_PRINT(INFO, L"Kernel loaded @ %p, %u bytes large.", KernelRaw, KernelFileSize);

	//
	// ------------------------------------------------------------
	// 13. Validate DOS header
	// ------------------------------------------------------------
	//

	if (KernelFileSize < sizeof(EFI_IMAGE_DOS_HEADER))
	{
		DEBUG_PRINT(ERROR, L"Kernel is too small for a DOS header! expected more than %u bytes, found size %u bytes.",
			sizeof(EFI_IMAGE_DOS_HEADER), KernelFileSize);

		while (TRUE)
			__halt();
	}

	EFI_IMAGE_DOS_HEADER* DOSHeader =
		(EFI_IMAGE_DOS_HEADER*)KernelRaw;

	DEBUG_PRINT(INFO, L"Checking DOS headers...");

	if (DOSHeader->e_magic != EFI_IMAGE_DOS_SIGNATURE)
	{
		DEBUG_PRINT(ERROR, L"Invalid DOS header signature! expected 0x%x but got 0x%x.",
			EFI_IMAGE_DOS_SIGNATURE, DOSHeader->e_magic);

		while (TRUE)
			__halt();
	}

	//
	// ------------------------------------------------------------
	// 14. Validate NT header location
	// ------------------------------------------------------------
	//

	if (DOSHeader->e_lfanew < 0)
	{
		DEBUG_PRINT(ERROR, L"Invalid negative e_lfanew %d", DOSHeader->e_lfanew);

		while (TRUE)
			__halt();
	}

	UINTN NTHeaderOffset =
		(UINTN)DOSHeader->e_lfanew;

	if (KernelFileSize < sizeof(EFI_IMAGE_NT_HEADERS64) ||
		NTHeaderOffset > KernelFileSize - sizeof(EFI_IMAGE_NT_HEADERS64))
	{
		DEBUG_PRINT(ERROR, L"NT header exceeds kernel file bounds! kernel size is %u bytes, NT header offset: %u and NT header size: %u bytes.",
			KernelFileSize, NTHeaderOffset, sizeof(EFI_IMAGE_NT_HEADERS64));

		while (TRUE)
			__halt();
	}

	EFI_IMAGE_NT_HEADERS64* NTHeaders =
		(EFI_IMAGE_NT_HEADERS64*)
		((UINT8*)KernelRaw + NTHeaderOffset);

	DEBUG_PRINT(INFO, L"NT header located @ %p, offsetted &u, signature: 0x%x.",
		NTHeaders, NTHeaderOffset, NTHeaders->Signature);

	//
	// ------------------------------------------------------------
	// 15. Validate NT signature
	// ------------------------------------------------------------
	//

	if (NTHeaders->Signature != EFI_IMAGE_NT_SIGNATURE)
	{
		DEBUG_PRINT(ERROR, L"Invalid NT header signature! expected 0x%x but got 0x%x.",
			EFI_IMAGE_NT_SIGNATURE, NTHeaders->Signature);

		while (TRUE)
			__halt();
	}

	if (NTHeaders->FileHeader.Machine != 0x8664 ||
		NTHeaders->FileHeader.SizeOfOptionalHeader < sizeof(NTHeaders->OptionalHeader) ||
		NTHeaders->OptionalHeader.Magic != 0x20B)
	{
		DEBUG_PRINT(ERROR, L"Kernel is not a valid PE32+ x86-64 image!");

		while (TRUE)
			__halt();
	}

	UINTN OptionalHeaderOffset =
		NTHeaderOffset + sizeof(UINT32) + sizeof(NTHeaders->FileHeader);
	if (OptionalHeaderOffset > KernelFileSize ||
		NTHeaders->FileHeader.SizeOfOptionalHeader > KernelFileSize - OptionalHeaderOffset)
	{
		DEBUG_PRINT(ERROR, L"Kernel optional header exceeds file bounds!");

		while (TRUE)
			__halt();
	}

	DEBUG_PRINT(INFO, L"PE headers look valid :)");

	//
	// ------------------------------------------------------------
	// 16. Calculate kernel memory requirements
	// ------------------------------------------------------------
	//

	EFI_PHYSICAL_ADDRESS KernelBase =
		NTHeaders->OptionalHeader.ImageBase;

	UINTN KernelImageSize =
		NTHeaders->OptionalHeader.SizeOfImage;

	if (KernelImageSize == 0 || KernelImageSize > (UINTN)-1 - 4095)
	{
		DEBUG_PRINT(ERROR, L"Invalid kernel image size!");

		while (TRUE)
			__halt();
	}
	UINTN KernelPages = (KernelImageSize + 4095) / 4096;

	UINTN NumberOfSections =
		NTHeaders->FileHeader.NumberOfSections;

	UINTN EntryPointOffset = NTHeaders->OptionalHeader.AddressOfEntryPoint;
	if (EntryPointOffset >= KernelImageSize)
	{
		DEBUG_PRINT(ERROR, L"Kernel entry point is outside the image!");

		while (TRUE)
			__halt();
	}

	CONOUT_PRINT(L"\n> Kernel memory requirements <\n");
	CONOUT_PRINT(L"			Preferred ImageBase: %p", (void*)KernelBase);
	CONOUT_PRINT(L"			SizeOfImage: %u bytes", KernelImageSize);
	CONOUT_PRINT(L"			Pages required: %u", KernelPages);
	CONOUT_PRINT(L"			Sections : % u", NumberOfSections);
	CONOUT_PRINT(L"EntryPoint RVA : 0x%x\n", EntryPointOffset);

	//
	// ------------------------------------------------------------
	// 17. Allocate kernel at preferred address
	// ------------------------------------------------------------
	//

	if (KernelBase >= 0x0000800000000000ULL ||
		KernelImageSize > 0x0000800000000000ULL - KernelBase)
		Status = EFI_INVALID_PARAMETER;
	else
		Status = gBS->AllocatePages(
			AllocateAddress,
			EfiLoaderCode,
			KernelPages,
			&KernelBase
		);

	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(WARN, L"Preferred kernel address unavailable (%p, %u pages requested)! %r",
			(void*)NTHeaders->OptionalHeader.ImageBase, KernelPages, Status);

		//
		// Retry anywhere.
		//
		KernelBase = 0x00007FFFFFFFFFFFULL;

		Status = gBS->AllocatePages(
			AllocateMaxAddress,
			EfiLoaderCode,
			KernelPages,
			&KernelBase
		);

		if (EFI_ERROR(Status))
		{
			DEBUG_PRINT(ERROR, L"Failed to allocate kernel memory (%u pages requested)! %r",
				KernelPages, Status);

			while (TRUE)
				__halt();
		}

		DEBUG_PRINT(INFO, L"Kernel allocated at fallback address.");
	}
	else
	{
		DEBUG_PRINT(INFO, L"Kernel allocated at preferred address.");
	}

	DEBUG_PRINT(INFO, L"Kernel base @ %p, %u pages.", (void*)KernelBase, KernelPages);

	//
	// ------------------------------------------------------------
	// 18. Copy PE sections into kernel memory
	// ------------------------------------------------------------
	//

	UINTN SectionTableOffset =
		OptionalHeaderOffset + NTHeaders->FileHeader.SizeOfOptionalHeader;
	if (NumberOfSections > (UINTN)-1 / sizeof(EFI_IMAGE_SECTION_HEADER))
	{
		DEBUG_PRINT(ERROR, L"Kernel section count overflows section table size!");

		while (TRUE)
			__halt();
	}
	UINTN SectionTableSize =
		NumberOfSections * sizeof(EFI_IMAGE_SECTION_HEADER);
	if (SectionTableOffset > KernelFileSize ||
		SectionTableSize > KernelFileSize - SectionTableOffset)
	{
		DEBUG_PRINT(ERROR, L"Kernel section table exceeds file bounds!");

		while (TRUE)
			__halt();
	}

	EFI_IMAGE_SECTION_HEADER* Section =
		(EFI_IMAGE_SECTION_HEADER*)((UINT8*)KernelRaw + SectionTableOffset);
	for (UINTN i = 0; i < NumberOfSections; ++i)
	{
		UINTN SectionVirtualSize = Section[i].Misc.VirtualSize;
		UINTN SectionSpan = SectionVirtualSize;
		if (Section[i].SizeOfRawData > SectionSpan)
			SectionSpan = Section[i].SizeOfRawData;
		if (Section[i].PointerToRawData > KernelFileSize ||
			Section[i].SizeOfRawData > KernelFileSize - Section[i].PointerToRawData ||
			Section[i].VirtualAddress > KernelImageSize ||
			SectionSpan > KernelImageSize - Section[i].VirtualAddress)
		{
			DEBUG_PRINT(ERROR, L"Kernel section %u exceeds image/file bounds!", i);

			while (TRUE)
				__halt();
		}
	}

	DEBUG_PRINT(INFO, L"Copying kernel sections...");
	for (UINTN i = 0; i < NumberOfSections; ++i)
	{
		UINTN SectionVirtualSize = Section[i].Misc.VirtualSize;
		DEBUG_PRINT(INFO, L"Section %u - Virtual address @ 0x%x, raw offset 0x%x and raw size %u bytes",
			i, Section[i].VirtualAddress, Section[i].PointerToRawData, Section[i].SizeOfRawData);

		UINT8* Destination = (UINT8*)KernelBase + Section[i].VirtualAddress;
		gBS->CopyMem(Destination,
			(UINT8*)KernelRaw + Section[i].PointerToRawData,
			Section[i].SizeOfRawData);
		if (SectionVirtualSize > Section[i].SizeOfRawData)
			SetMem(Destination + Section[i].SizeOfRawData,
				SectionVirtualSize - Section[i].SizeOfRawData, 0);
	}

	DEBUG_PRINT(INFO, L"Kernel sections copied!");
	UINT32 RelocationRva = 0;
	UINT32 RelocationSize = 0;
	if (NTHeaders->OptionalHeader.NumberOfRvaAndSizes > 5)
	{
		RelocationRva = NTHeaders->OptionalHeader.DataDirectory[5].VirtualAddress;
		RelocationSize = NTHeaders->OptionalHeader.DataDirectory[5].Size;
	}
	CONOUT_PRINT(L"\n> PE relocation diagnostics <\n");
	CONOUT_PRINT(L"			Preferred ImageBase: %p", (void*)NTHeaders->OptionalHeader.ImageBase);
	CONOUT_PRINT(L"			Actual KernelBase: %p", (void*)KernelBase);
	CONOUT_PRINT(L"			Relocation delta: 0x%lx", (UINT64)KernelBase - (UINT64)NTHeaders->OptionalHeader.ImageBase);
	CONOUT_PRINT(L"			NumberOfRvaAndSizes: %u", NTHeaders->OptionalHeader.NumberOfRvaAndSizes);
	CONOUT_PRINT(L"			Relocation RVA: 0x%x", RelocationRva);
	CONOUT_PRINT(L"			Relocation size: %u", RelocationSize);
	CONOUT_PRINT(L"			COFF characteristics: 0x%x", NTHeaders->FileHeader.Characteristics);
	CONOUT_PRINT(L"			DLL characteristics: 0x%x\n", NTHeaders->OptionalHeader.DllCharacteristics);

	if (!ApplyKernelBaseRelocations((UINT8*)KernelBase, KernelImageSize,
		NTHeaders->OptionalHeader.ImageBase, KernelBase,
		RelocationRva, RelocationSize))
	{
		DEBUG_PRINT(ERROR, L"Kernel base relocations are missing or invalid!");

		while (TRUE)
			__halt();
	}
	DEBUG_PRINT(INFO, L"Kernel relocations applied.");

	//
	// ------------------------------------------------------------
	// 19. Calculate kernel entry point
	// ------------------------------------------------------------
	//

	typedef void (*KERNEL_ENTRY)(
	void* BootInfo,
	UINT64 PageTableRootPhysical,
	UINT64 KernelStackTop,
	UINT64 RecursiveMappingIndex);

	KERNEL_ENTRY KernelStart =
		(KERNEL_ENTRY)
		(KernelBase +
			NTHeaders->OptionalHeader.AddressOfEntryPoint);

	DEBUG_PRINT(INFO, L"Kernel entry point prepared. Kernel base @ %p, entry point rva @ 0x%x and kernel init %p.",
		(void*)KernelBase, NTHeaders->OptionalHeader.AddressOfEntryPoint, (void*)KernelStart);

	/*
	 * Allocate a 64 KiB kernel stack with one unmapped guard page on each
	 * side. The allocation remains contiguous so the firmware memory map
	 * reserves both guard pages from the physical memory manager.
	 */
	const UINTN KernelStackPages = 16;
	const UINTN KernelStackGuardPages = 2;
	const UINTN KernelStackAllocationPages =
		KernelStackPages + KernelStackGuardPages;
	const UINTN KernelStackSize = KernelStackPages * EFI_PAGE_SIZE;
	EFI_PHYSICAL_ADDRESS KernelStackAllocationBase =
		0x00007FFFFFFFFFFFULL;
	Status = gBS->AllocatePages(AllocateMaxAddress, EfiLoaderData,
		KernelStackAllocationPages, &KernelStackAllocationBase);
	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to allocate the dedicated kernel stack and guard pages: %r", Status);
		while (TRUE) __halt();
	}

	/* The usable stack starts after the lower guard page. */
	const EFI_PHYSICAL_ADDRESS KernelStackBase =
		KernelStackAllocationBase + EFI_PAGE_SIZE;

	//
	// ------------------------------------------------------------
	// 20. Get memory map size
	// ------------------------------------------------------------
	//

	UINTN MMapSize = 0;
	UINTN MMapKey = 0;
	UINTN DSize = 0;
	UINT32 DVer = 0;
	EFI_MEMORY_DESCRIPTOR* MMap = NULL;

	DEBUG_PRINT(INFO, L"Querying memory map size...");

	Status = gBS->GetMemoryMap(
		&MMapSize,
		NULL,
		&MMapKey,
		&DSize,
		&DVer
	);

	//
	// EFI_BUFFER_TOO_SMALL is expected here.
	//
	if (Status != EFI_BUFFER_TOO_SMALL)
	{
		DEBUG_PRINT(ERROR, L"Initial GetMemoryMap() failed unexpectedly (descriptor size %u, reported size %u)! %r",
			DSize, MMapSize, Status);

		while (TRUE)
			__halt();
	}
	if (DVer != WINOS_EFI_MEMORY_DESCRIPTOR_VERSION ||
		DSize < sizeof(EFI_MEMORY_DESCRIPTOR))
	{
		DEBUG_PRINT(ERROR, L"Unsupported EFI memory-map descriptor version or size (version 0x%x, size %u)! ",
			DVer, DSize);
		while (TRUE) __halt();
	}

	DEBUG_PRINT(INFO, L"Memory map size obtained - required size %u bytes, descriptor size %u bytes and descriptor version 0x%x.",
		MMapSize, DSize, DVer);

	//
	// ------------------------------------------------------------
	// 21. Add safety space and allocate memory map
	// ------------------------------------------------------------
	//

	UINTN MMapSafetyBuffer = 4096;
	UINTN MMapCapacity = 0;
	if (!CalculateMemoryMapBufferCapacity(
		MMapSize, MMapSafetyBuffer, &MMapCapacity))
	{
		DEBUG_PRINT(ERROR, L"Initial memory-map capacity calculation overflowed or was invalid!");
		while (TRUE) __halt();
	}

	MMapSize = MMapCapacity;

	DEBUG_PRINT(INFO, L"Allocating memory map buffer - buffer size %u bytes and safety buffer %u bytes.",
		MMapSize, MMapSafetyBuffer);

	Status = gBS->AllocatePool(
		EfiLoaderData,
		MMapSize,
		(void**)&MMap
	);
	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to allocate memory map buffer (%u bytes requested)! %r",
			MMapSize, Status);
		while (TRUE)
			__halt();
	}


	/* Allocate protocol storage before the final memory-map query. */
	if (DSize < sizeof(EFI_MEMORY_DESCRIPTOR) || MMapCapacity / DSize == 0)
	{
		DEBUG_PRINT(ERROR, L"Invalid EFI memory descriptor size!");

		while (TRUE)
			__halt();
	}
	UINTN WinOSRegionCapacity = 0;
	if (!CalculateWinOSRegionCapacity(MMapCapacity, DSize,
		&WinOSRegionCapacity) ||
		WinOSRegionCapacity > (UINTN)-1 / sizeof(WINOS_MEMORY_REGION))
	{
		DEBUG_PRINT(ERROR, L"WinOS memory-region capacity overflow!");
		while (TRUE) __halt();
	}

	/*
	 * Page-backed protocol storage gives the v4 producer exact allocation
	 * extents. The current v3 structure and memory-map policy are unchanged.
	 */
	EFI_PHYSICAL_ADDRESS WinOSBootInfoPhysical = 0;
	EFI_PHYSICAL_ADDRESS WinOSMemoryRegionsPhysical = 0;
	UINTN WinOSBootInfoPages = 0;
	UINTN WinOSRegionPages = 0;
	WINOS_BOOT_INFO* WinOSBootInfo = NULL;
	WINOS_MEMORY_REGION* WinOSMemoryRegions = NULL;

	if (!CalculateLoaderPageCount(sizeof(WINOS_BOOT_INFO),
		&WinOSBootInfoPages))
		while (TRUE) __halt();

	Status = AllocateLoaderPages(WinOSBootInfoPages,
		&WinOSBootInfoPhysical);
	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to allocate page-backed WinOS boot information: %r", Status);
		while (TRUE) __halt();
	}
	WinOSBootInfo = (WINOS_BOOT_INFO*)(UINTN)WinOSBootInfoPhysical;

	UINTN WinOSRegionBytes =
		WinOSRegionCapacity * sizeof(WINOS_MEMORY_REGION);
	if (!CalculateLoaderPageCount(WinOSRegionBytes, &WinOSRegionPages))
		while (TRUE) __halt();

	Status = AllocateLoaderPages(WinOSRegionPages,
		&WinOSMemoryRegionsPhysical);
	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to allocate page-backed WinOS memory-region array: %r", Status);
		while (TRUE) __halt();
	}
	WinOSMemoryRegions =
		(WINOS_MEMORY_REGION*)(UINTN)WinOSMemoryRegionsPhysical;


	DEBUG_PRINT(INFO, L"Memory map buffer allocated @ %p, capacity %u bytes.",
		MMap, MMapSize);

	//
	// ------------------------------------------------------------
	// 22. Get actual memory map
	// ------------------------------------------------------------
	//

	Status = gBS->GetMemoryMap(
		&MMapSize,
		MMap,
		&MMapKey,
		&DSize,
		&DVer
	);

	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to retrieve memory map! buffer %p, %u bytes capacity. %r",
			MMap, MMapSize, Status);

		gBS->FreePool(MMap);

		while (TRUE)
			__halt();
	}
	if (DVer != WINOS_EFI_MEMORY_DESCRIPTOR_VERSION ||
		DSize < sizeof(EFI_MEMORY_DESCRIPTOR))
	{
		DEBUG_PRINT(ERROR, L"Unsupported EFI memory-map descriptor version or size (version 0x%x, size %u)! ",
			DVer, DSize);
		while (TRUE) __halt();
	}

	DEBUG_PRINT(INFO, L"Memory map retrieved @ %p, %u bytes used, descriptor size %u bytes, descriptor version 0x%x and map key %u.",
		MMap, MMapSize, DSize, DVer, MMapKey);

	/* Reserve the kernel's bitmap and page-table arena while Boot Services
	 * are still available. The final map query below will include this range. */
	WINOS_BOOTSTRAP_MEMORY BootstrapMemory;
	if (!AllocateWinOSBootstrapArena(MMap, MMapSize, DSize, &BootstrapMemory))
	{
		DEBUG_PRINT(ERROR, L"Failed to allocate the WinOS bootstrap memory arena!");
		while (TRUE)
			__halt();
	}

	EFI_PHYSICAL_ADDRESS X64StatePhysical = 0;
	UINTN X64StatePages = 0;
	WINOS_BOOT_X86_64_STATE* X64State = NULL;
	if (!CalculateLoaderPageCount(sizeof(WINOS_BOOT_X86_64_STATE),
		&X64StatePages))
		while (TRUE) __halt();

	Status = AllocateLoaderPages(X64StatePages, &X64StatePhysical);
	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to allocate page-backed x86-64 boot state: %r", Status);
		while (TRUE) __halt();
	}
	X64State = (WINOS_BOOT_X86_64_STATE*)(UINTN)X64StatePhysical;

	WINOS_X64_PAGE_TABLES X64PageTables;
	if (!PrepareWinOSX64Handoff(MMap, MMapSize, DSize,
		KernelBase, KernelImageSize, NTHeaders->OptionalHeader.SizeOfHeaders,
		Section, NumberOfSections, WinOSBootInfo, WinOSMemoryRegions,
		WinOSRegionCapacity, &BootstrapMemory, KernelStackBase,
		KernelStackSize, X64State, &X64PageTables, GOP))
	{
		DEBUG_PRINT(ERROR, L"Failed to prepare the x86-64 kernel handoff!");
		while (TRUE)
			__halt();
	}

	/* PE staging data is no longer referenced after handoff preparation. */
	UINTN KernelRawPages = 0;
	if (!CalculateLoaderPageCount(KernelFileSize, &KernelRawPages))
		while (TRUE) __halt();

	Status = gBS->FreePages(
		(EFI_PHYSICAL_ADDRESS)(UINTN)KernelRaw, KernelRawPages);
	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to release consumed kernel staging pages: %r", Status);
		while (TRUE) __halt();
	}
	KernelRaw = NULL;
	DEBUG_PRINT(INFO, L"Released consumed kernel PE staging allocation (%u pages).", KernelRawPages);

	/*
	 * Construct and validate the v4 resource inventory in parallel with
	 * the existing v3 handoff. The v3-only kernel remains the active target.
	 */
	EFI_PHYSICAL_ADDRESS ResourceMapPhysical = 0;
	UINTN ResourceMapPages = 0;
	const UINTN ResourceMapBytes =
		WINOS_EFI_BOOT_RESOURCE_CAPACITY * sizeof(WINOS_BOOT_RESOURCE);
	if (!CalculateLoaderPageCount(ResourceMapBytes, &ResourceMapPages))
		while (TRUE) __halt();

	Status = AllocateLoaderPages(ResourceMapPages, &ResourceMapPhysical);
	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to allocate page-backed boot resource map: %r", Status);
		while (TRUE) __halt();
	}

	WINOS_BOOT_RESOURCE* BootResources =
		(WINOS_BOOT_RESOURCE*)(UINTN)ResourceMapPhysical;
	const UINTN ResourceMapAllocationSize = ResourceMapPages * EFI_PAGE_SIZE;
	SetMem(BootResources, ResourceMapAllocationSize, 0);

	const UINT64 ResourceMapReadWrite = 0x3ULL | (1ULL << 63);
	if (!WinOSX64MapRange(&X64PageTables,
		ResourceMapPhysical, ResourceMapPhysical,
		ResourceMapAllocationSize, ResourceMapReadWrite) ||
		!WinOSX64VerifyRangePermissions(&X64PageTables,
			ResourceMapPhysical, ResourceMapAllocationSize,
			TRUE, TRUE, FALSE))
	{
		DEBUG_PRINT(ERROR, L"Failed to map or verify the boot resource map!");
		while (TRUE) __halt();
	}

	UINTN BootResourceCount = 0;
	if (!BuildBootResourceMap(
		BootResources, WINOS_EFI_BOOT_RESOURCE_CAPACITY, &BootResourceCount,
		KernelBase, KernelPages,
		&BootstrapMemory, KernelStackAllocationBase, KernelStackSize,
		X64State, &X64PageTables,
		WinOSBootInfoPhysical, WinOSBootInfoPages,
		WinOSMemoryRegionsPhysical, WinOSRegionPages,
		X64StatePhysical, X64StatePages,
		ResourceMapPhysical, ResourceMapPages))
	{
		DEBUG_PRINT(ERROR, L"Boot resource inventory failed validation!");
		while (TRUE) __halt();
	}

	DEBUG_PRINT(INFO, L"Validated %u boot resource descriptors; protocol v3 remains active.",
		BootResourceCount);

	//
	// ------------------------------------------------------------
	// 24. Exit UEFI Boot Services
	// ------------------------------------------------------------
	//

	DEBUG_PRINT(INFO, L"Preparing to exit Boot Services...");

	/*
	 * Retry with a fresh map key when ExitBootServices reports that the
	 * memory map changed. The map buffer is reused; no allocation or logging
	 * occurs between a successful GetMemoryMap and ExitBootServices.
	 */

	/* Snapshot GOP-owned data before the first ExitBootServices call. */
	WINOS_FRAMEBUFFER HandoffFramebuffer;
	InitializeWinOSFramebuffer(&HandoffFramebuffer, GOP);
	HandoffFramebuffer.VirtualAddress = HandoffFramebuffer.PhysicalAddress;
	if ((HandoffFramebuffer.Flags & WINOS_FRAMEBUFFER_PRESENT) != 0)
		HandoffFramebuffer.Flags |= WINOS_FRAMEBUFFER_MAPPED |
			WINOS_FRAMEBUFFER_WRITABLE;
	else
		HandoffFramebuffer.Flags = 0;

	BOOLEAN BootServicesExited = FALSE;
	BOOLEAN ExitBootServicesAttempted = FALSE;
#if defined(WINOS_EFI_TEST_FORCE_MEMORY_MAP_GROWTH)
	/* One-shot fault injection: exercise growth before the first ExitBootServices call. */
	BOOLEAN ForceMemoryMapGrowthPending = TRUE;
#endif
	/* v4 translation is diagnostic-only while the active handoff remains v3. */
	volatile BOOLEAN V4ValidationFailed = FALSE;

	for (UINTN Attempt = 0; Attempt < 16; ++Attempt)
	{
		UINTN CurrentMapSize = MMapCapacity;

		Status = gBS->GetMemoryMap(
			&CurrentMapSize,
			MMap,
			&MMapKey,
			&DSize,
			&DVer
		);

#if defined(WINOS_EFI_TEST_FORCE_MEMORY_MAP_GROWTH)
		/*
		 * Simulate firmware reporting a larger required map once. The successful
		 * query's key is deliberately discarded; the next loop iteration obtains
		 * a fresh map and key after the growth allocations have completed.
		 */
		if (ForceMemoryMapGrowthPending && !EFI_ERROR(Status))
		{
			if (DSize == 0 || MMapCapacity > (UINTN)-1 - DSize)
				while (TRUE) __halt();
			CurrentMapSize = MMapCapacity + DSize;
			Status = EFI_BUFFER_TOO_SMALL;
			ForceMemoryMapGrowthPending = FALSE;
		}
#endif

		if (Status == EFI_BUFFER_TOO_SMALL)
		{
			if (DVer != WINOS_EFI_MEMORY_DESCRIPTOR_VERSION ||
				DSize < sizeof(EFI_MEMORY_DESCRIPTOR))
				while (TRUE) __halt();

			/*
			 * After the first ExitBootServices attempt, firmware may have
			 * partially shut down Boot Services. Only GetMemoryMap and
			 * ExitBootServices may be called from that point onward, so
			 * buffer growth is no longer a legal recovery path.
			 */
			if (ExitBootServicesAttempted)
				while (TRUE) __halt();

			if (CurrentMapSize > (UINTN)-1 - 4096)
			{
				DEBUG_PRINT(ERROR, L"Memory map capacity overflow!");

				while (TRUE)
					__halt();
			}

			UINTN NewCapacity = CurrentMapSize + 4096;
			if (DSize < sizeof(EFI_MEMORY_DESCRIPTOR) || DSize == 0)
			{
				DEBUG_PRINT(ERROR, L"Invalid memory-map growth requirements!");

				while (TRUE)
					__halt();
			}
			UINTN NewRegionCapacity = 0;
			if (!CalculateWinOSRegionCapacity(NewCapacity, DSize,
				&NewRegionCapacity) ||
				NewRegionCapacity > (UINTN)-1 / sizeof(WINOS_MEMORY_REGION))
			{
				DEBUG_PRINT(ERROR, L"WinOS memory-region growth capacity overflow!");
				while (TRUE) __halt();
			}
			UINTN NewRegionBytes =
				NewRegionCapacity * sizeof(WINOS_MEMORY_REGION);
			UINTN NewRegionPages = 0;
			if (!CalculateLoaderPageCount(NewRegionBytes, &NewRegionPages))
				while (TRUE) __halt();

			EFI_MEMORY_DESCRIPTOR* NewMap = NULL;
			WINOS_MEMORY_REGION* NewRegions = NULL;
			EFI_PHYSICAL_ADDRESS NewRegionsPhysical = 0;

			Status = gBS->AllocatePool(
				EfiLoaderData,
				NewCapacity,
				(void**)&NewMap
			);
			if (EFI_ERROR(Status))
			{
				DEBUG_PRINT(ERROR, L"Failed to grow memory map buffer! %r", Status);
				while (TRUE) __halt();
			}

			Status = AllocateLoaderPages(NewRegionPages, &NewRegionsPhysical);
			if (EFI_ERROR(Status))
			{
				DEBUG_PRINT(ERROR, L"Failed to grow page-backed WinOS memory-region array! %r", Status);
				while (TRUE) __halt();
			}
			NewRegions = (WINOS_MEMORY_REGION*)(UINTN)NewRegionsPhysical;

			/*
			 * Install and verify the replacement mapping while the old array
			 * is still mapped and allocated. If this fails, the original
			 * handoff metadata remains intact (the loader then halts).
			 */
			if (!WinOSX64MapRange(&X64PageTables,
				(UINT64)(UINTN)NewRegions,
				(UINT64)(UINTN)NewRegions,
				(UINT64)NewRegionPages * EFI_PAGE_SIZE,
				0x3ULL | (1ULL << 63)) ||
				!WinOSX64VerifyRangePermissions(&X64PageTables,
					(UINT64)(UINTN)NewRegions,
					(UINT64)NewRegionPages * EFI_PAGE_SIZE,
					TRUE, TRUE, FALSE))
			{
				DEBUG_PRINT(ERROR, L"Failed to map or verify the expanded WinOS memory-region array!");
				while (TRUE) __halt();
			}

			/*
			 * The provider page tables are not active yet, so their leaf
			 * mappings can be edited directly without a TLB shootdown.
			 * Only after the replacement is verified do we remove the old
			 * identity mapping and return its pages to firmware.
			 */
			const UINT64 OldRegionsVirtual =
				(UINT64)(UINTN)WinOSMemoryRegions;
			const UINT64 OldRegionsSize =
				(UINT64)WinOSRegionPages * EFI_PAGE_SIZE;
			if (OldRegionsVirtual != WinOSMemoryRegionsPhysical ||
				!WinOSX64UnmapIdentityRange(
					&X64PageTables, OldRegionsVirtual, OldRegionsSize))
			{
				DEBUG_PRINT(ERROR, L"Failed to verify and unmap the old WinOS memory-region array!");
				while (TRUE) __halt();
			}

			Status = gBS->FreePages(
				WinOSMemoryRegionsPhysical, WinOSRegionPages);
			if (EFI_ERROR(Status))
			{
				DEBUG_PRINT(ERROR, L"Failed to release old page-backed WinOS memory-region array! %r", Status);
				while (TRUE) __halt();
			}

			Status = gBS->FreePool(MMap);
			if (EFI_ERROR(Status))
			{
				DEBUG_PRINT(ERROR, L"Failed to release old memory map buffer! %r", Status);
				while (TRUE) __halt();
			}

			MMap = NewMap;
			WinOSMemoryRegions = NewRegions;
			WinOSMemoryRegionsPhysical = NewRegionsPhysical;
			WinOSRegionPages = NewRegionPages;
			WinOSRegionCapacity = NewRegionCapacity;
			MMapCapacity = NewCapacity;

			/* Refresh the descriptor for the replacement region-array pages. */
			if (!BuildBootResourceMap(
				BootResources, WINOS_EFI_BOOT_RESOURCE_CAPACITY, &BootResourceCount,
				KernelBase, KernelPages,
				&BootstrapMemory, KernelStackAllocationBase, KernelStackSize,
				X64State, &X64PageTables,
				WinOSBootInfoPhysical, WinOSBootInfoPages,
				WinOSMemoryRegionsPhysical, WinOSRegionPages,
				X64StatePhysical, X64StatePages,
				ResourceMapPhysical, ResourceMapPages))
				while (TRUE) __halt();
#if defined(WINOS_EFI_TEST_FORCE_MEMORY_MAP_GROWTH)
			DEBUG_PRINT(INFO, L"TEST: EFI memory-map growth cycle completed.");
#endif
			continue;
		}

		if (EFI_ERROR(Status))
		{
			if (!ExitBootServicesAttempted)
				DEBUG_PRINT(ERROR, L"GetMemoryMap failed before ExitBootServices! %r", Status);
			while (TRUE) __halt();
		}
		if (DVer != WINOS_EFI_MEMORY_DESCRIPTOR_VERSION ||
			DSize < sizeof(EFI_MEMORY_DESCRIPTOR))
		{
			if (!ExitBootServicesAttempted)
				DEBUG_PRINT(ERROR, L"Unsupported EFI memory-map descriptor version or size!");
			while (TRUE) __halt();
		}

		/*
		 * After GetMemoryMap, use only local memory operations and assignments
		 * before ExitBootServices. Do not print or call other Boot Services.
		 */

		/*
		 * Exercise the v4 split/classification policy against this exact map.
		 * The v3 translation immediately below overwrites this temporary
		 * result, preserving the active v3 handoff byte-for-byte.
		 */
		UINTN V4ValidationRegionCount = 0;
		if (!TranslateEfiMemoryMapV4(MMap, CurrentMapSize, DSize,
			BootResources, BootResourceCount,
			WinOSMemoryRegions, WinOSRegionCapacity,
			&V4ValidationRegionCount))
		{
			/*
			 * v4 is not the active handoff. Preserve the diagnostic state,
			 * but never let this validation-only pass block a valid v3 boot.
			 * Do not print here: GetMemoryMap has supplied the key for the
			 * immediately following ExitBootServices call.
			 */
			V4ValidationFailed = TRUE;
		}

		UINTN WinOSRegionCount = 0;
		if (!TranslateEfiMemoryMap(MMap, CurrentMapSize, DSize,
			WinOSMemoryRegions, WinOSRegionCapacity, &WinOSRegionCount))
		{
			if (!ExitBootServicesAttempted)
				DEBUG_PRINT(ERROR, L"Failed to translate EFI memory map to WinOS regions!");

			while (TRUE)
				__halt();
		}
		SetMem(WinOSBootInfo, sizeof(*WinOSBootInfo), 0);
		WinOSBootInfo->Magic = WINOS_BOOT_PROTOCOL_MAGIC;
		WinOSBootInfo->Version = WINOS_BOOT_PROTOCOL_VERSION;
		WinOSBootInfo->HeaderSize = sizeof(WINOS_BOOT_INFO);
		WinOSBootInfo->Architecture = WINOS_BOOT_ARCH_X86_64;
		WinOSBootInfo->MemoryMapAddress = (uint64_t)(UINTN)WinOSMemoryRegions;
		WinOSBootInfo->MemoryMapCount = WinOSRegionCount;
		WinOSBootInfo->MemoryMapEntrySize = sizeof(WINOS_MEMORY_REGION);
		WinOSBootInfo->BootstrapMemory = BootstrapMemory;
		WinOSBootInfo->ArchitectureDataAddress = (UINT64)(UINTN)X64State;
		WinOSBootInfo->ArchitectureDataSize = sizeof(WINOS_BOOT_X86_64_STATE);
		WinOSBootInfo->Framebuffer = HandoffFramebuffer;

		ExitBootServicesAttempted = TRUE;
		Status = gBS->ExitBootServices(ImageHandle, MMapKey);

		if (!EFI_ERROR(Status))
		{
			BootServicesExited = TRUE;
			break;
		}

		if (Status != EFI_INVALID_PARAMETER)
		{
			/* Boot Services may be partially shut down; do not log here. */
			while (TRUE)
				__halt();
		}
	}

	if (!BootServicesExited)
	{
		/* At least one ExitBootServices attempt has occurred; no firmware logging. */
		while (TRUE)
			__halt();
	}

	//
	// Boot Services are now gone.
	// DO NOT use gBS from this point onward.
	//

	/*
	 * Private EFI-to-kernel transition envelope. These values come from
	 * producer-owned locals, not by asking the kernel to dereference metadata
	 * before it has installed and inspected the producer page tables.
	 */
	const UINT64 KernelPageTableRootPhysical = X64PageTables.RootPhysical;
	const UINT64 KernelStackTop =
		(UINT64)KernelStackBase + (UINT64)KernelStackSize;
	const UINT64 KernelRecursiveMappingIndex =
		(UINT64)WINOS_X64_RECURSIVE_INDEX;

	KernelStart(
		WinOSBootInfo,
		KernelPageTableRootPhysical,
		KernelStackTop,
		KernelRecursiveMappingIndex);

	while (TRUE)
		__halt();

	return EFI_SUCCESS;
}

EFI_STATUS EFIAPI UefiUnload()
{
	return EFI_SUCCESS;
}