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

#include "Boot/LegacyBootConfig.h"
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

BOOT_CONFIG BootConfig;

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
		if (Descriptor->NumberOfPages >
			((UINT64)-1 - Descriptor->PhysicalStart) / EFI_PAGE_SIZE)
			return FALSE;

		const UINT64 RegionEnd = Descriptor->PhysicalStart +
			Descriptor->NumberOfPages * EFI_PAGE_SIZE;
		if (RegionEnd > WinOSX64MaxPhysicalAddressExclusive)
			return FALSE;

		Regions[Index].Base = Descriptor->PhysicalStart;
		Regions[Index].Length = Descriptor->NumberOfPages * EFI_PAGE_SIZE;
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
	const UINTN DescriptorCount = EfiMapSize / DescriptorSize;
	for (UINTN Index = 0; Index < DescriptorCount; ++Index)
	{
		const EFI_MEMORY_DESCRIPTOR* Descriptor =
			(const EFI_MEMORY_DESCRIPTOR*)((const UINT8*)EfiMap + Index * DescriptorSize);
		if (Descriptor->NumberOfPages == 0)
			continue;
		if (Descriptor->NumberOfPages >
			((UINT64)-1 - Descriptor->PhysicalStart) / PageSize)
			return FALSE;

		const UINT64 End = Descriptor->PhysicalStart +
			Descriptor->NumberOfPages * PageSize;
		if (End > HighestAddress)
			HighestAddress = End;
	}

	if (HighestAddress == 0 || HighestAddress > WinOSX64MaxPhysicalAddressExclusive ||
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

/// <summary>
/// Build boot configurations (init).
/// </summary>
static void BuildBootConfig(EFI_GRAPHICS_OUTPUT_PROTOCOL* GOP) {
	DEBUG_PRINT(INFO, L"Building BootConfig...");

	BootConfig.GOPExports.FBAddress = GOP->Mode->FrameBufferBase;
	DEBUG_PRINT(INFO, L"Framebuffer Address: 0x%lx", BootConfig.GOPExports.FBAddress);
	BootConfig.GOPExports.FBSize = GOP->Mode->FrameBufferSize;
	DEBUG_PRINT(INFO, L"Framebuffer Size: %lu bytes", BootConfig.GOPExports.FBSize);

	BootConfig.GOPExports.HorizontalResolution = GOP->Mode->Info->HorizontalResolution;
	DEBUG_PRINT(INFO, L"Horizontal Resolution: %u px", BootConfig.GOPExports.HorizontalResolution);
	BootConfig.GOPExports.VerticalResolution = GOP->Mode->Info->VerticalResolution;
	DEBUG_PRINT(INFO, L"Vertical Resolution: %u px", BootConfig.GOPExports.VerticalResolution);
	BootConfig.GOPExports.PixelsPerScanLine = GOP->Mode->Info->PixelsPerScanLine;
	DEBUG_PRINT(INFO, L"Pixels Per Scan Line: %u px", BootConfig.GOPExports.PixelsPerScanLine);

	BootConfig.GOPExports.PixelBitmask.RMask =
		GOP->Mode->Info->PixelInformation.RedMask;

	BootConfig.GOPExports.PixelBitmask.GMask =
		GOP->Mode->Info->PixelInformation.GreenMask;

	BootConfig.GOPExports.PixelBitmask.BMask =
		GOP->Mode->Info->PixelInformation.BlueMask;

	BootConfig.GOPExports.PixelBitmask.ResMask =
		GOP->Mode->Info->PixelInformation.ReservedMask;

	switch (GOP->Mode->Info->PixelFormat) {
	case PixelRedGreenBlueReserved8BitPerColor:
		BootConfig.GOPExports.PixelFormat = RGB8Bit;
		break;

	case PixelBlueGreenRedReserved8BitPerColor:
		BootConfig.GOPExports.PixelFormat = BGR8Bit;
		break;

	case PixelBitMask:
		BootConfig.GOPExports.PixelFormat = BitMask;
		break;

	case PixelBltOnly:
		BootConfig.GOPExports.PixelFormat = BltOnly;
		break;

	default:
		BootConfig.GOPExports.PixelFormat = FormatMax;
		break;
	}

	DEBUG_PRINT(INFO, L"Succesfully built BootConfig!");
}

EFI_STATUS EFIAPI UefiMain(IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE* SystemTable)
{
	EFI_STATUS Status;

	if (!WinOSX64DetectPhysicalAddressLimit(
		&WinOSX64MaxPhysicalAddressExclusive))
		while (TRUE) __halt();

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
	// Build BootConfig
	// ------------------------------------------------------------
	//

	BuildBootConfig(GOP);

	//
	// ------------------------------------------------------------
	// 11. Load font
	// ------------------------------------------------------------
	//

	DEBUG_PRINT(INFO, L"Loading font @ \\font.psf (deprecated)");

	void* FontFileBuffer = LoadFileIntoRAM(
		RootDir,
		L"font.psf",
		NULL
	);

	if (FontFileBuffer == NULL)
	{
		DEBUG_PRINT(INFO, L"Failed to load font @ \\font.psf");

		RootDir->Close(RootDir);

		// no return coz deprecated
	}

	BootConfig.Font = (PSF1_HEADER*)FontFileBuffer;

	DEBUG_PRINT(INFO, L"Font loaded @ %p", FontFileBuffer);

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

	typedef void (*KERNEL_ENTRY)(void*);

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

	MMapSize += MMapSafetyBuffer;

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

	UINTN MMapCapacity = MMapSize;

	/* Allocate protocol storage before the final memory-map query. */
	if (DSize < sizeof(EFI_MEMORY_DESCRIPTOR) || MMapCapacity / DSize == 0)
	{
		DEBUG_PRINT(ERROR, L"Invalid EFI memory descriptor size!");

		while (TRUE)
			__halt();
	}
	UINTN WinOSRegionCapacity = MMapCapacity / DSize;
	if (WinOSRegionCapacity > (UINTN)-1 / sizeof(WINOS_MEMORY_REGION))
	{
		DEBUG_PRINT(ERROR, L"WinOS memory-region capacity overflow!");

		while (TRUE)
			__halt();
	}
	WINOS_BOOT_INFO* WinOSBootInfo = NULL;
	WINOS_MEMORY_REGION* WinOSMemoryRegions = NULL;
	Status = gBS->AllocatePool(EfiLoaderData, sizeof(WINOS_BOOT_INFO),
		(void**)&WinOSBootInfo);
	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to allocate WinOS boot information: %r", Status);

		while (TRUE)
			__halt();
	}
	Status = gBS->AllocatePool(EfiLoaderData,
		WinOSRegionCapacity * sizeof(WINOS_MEMORY_REGION),
		(void**)&WinOSMemoryRegions);
	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to allocate WinOS memory-region array: %r", Status);

		while (TRUE)
			__halt();
	}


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

	WINOS_BOOT_X86_64_STATE* X64State = NULL;
	Status = gBS->AllocatePool(EfiLoaderData, sizeof(WINOS_BOOT_X86_64_STATE),
		(void**)&X64State);
	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to allocate x86-64 boot state: %r", Status);
		while (TRUE)
			__halt();
	}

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

	//
	// ------------------------------------------------------------
	// 23. Store memory map in BootConfig
	// ------------------------------------------------------------
	//

	BootConfig.MemMap = (void*)MMap;
	BootConfig.MemMapSize = (uint64_t)MMapSize;
	BootConfig.MemMapDescriptorSize = (uint64_t)DSize;

	DEBUG_PRINT(INFO, L"BootConfig memory map configured! memory map %p, memory map size %llu and descriptor size %llu.",
		BootConfig.MemMap, BootConfig.MemMapSize, BootConfig.MemMapDescriptorSize);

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
			UINTN NewRegionCapacity = NewCapacity / DSize;
			if (NewRegionCapacity > (UINTN)-1 / sizeof(WINOS_MEMORY_REGION))
			{
				DEBUG_PRINT(ERROR, L"WinOS memory-region growth capacity overflow!");

				while (TRUE)
					__halt();
			}
			EFI_MEMORY_DESCRIPTOR* NewMap = NULL;
			WINOS_MEMORY_REGION* NewRegions = NULL;

			Status = gBS->AllocatePool(
				EfiLoaderData,
				NewCapacity,
				(void**)&NewMap
			);

			if (EFI_ERROR(Status))
			{
				DEBUG_PRINT(ERROR, L"Failed to grow memory map buffer! %r", Status);

				while (TRUE)
					__halt();
			}

			Status = gBS->AllocatePool(EfiLoaderData,
				NewRegionCapacity * sizeof(WINOS_MEMORY_REGION),
				(void**)&NewRegions);
			if (EFI_ERROR(Status))
			{
				DEBUG_PRINT(ERROR, L"Failed to grow WinOS memory-region array! %r", Status);

				while (TRUE)
					__halt();
			}
			Status = gBS->FreePool(WinOSMemoryRegions);
			if (EFI_ERROR(Status))
			{
				DEBUG_PRINT(ERROR, L"Failed to release old WinOS memory-region array! %r", Status);

				while (TRUE)
					__halt();
			}

			Status = gBS->FreePool(MMap);
			if (EFI_ERROR(Status))
			{
				DEBUG_PRINT(ERROR, L"Failed to release old memory map buffer! %r", Status);

				while (TRUE)
					__halt();
			}

			MMap = NewMap;
			WinOSMemoryRegions = NewRegions;
			WinOSRegionCapacity = NewRegionCapacity;
			MMapCapacity = NewCapacity;

			if (!WinOSX64MapRange(&X64PageTables,
				(UINT64)(UINTN)WinOSMemoryRegions,
				(UINT64)(UINTN)WinOSMemoryRegions,
				WinOSRegionCapacity * sizeof(WINOS_MEMORY_REGION),
                0x3ULL | (1ULL << 63)))
			{
				DEBUG_PRINT(ERROR, L"Failed to map the expanded WinOS memory-region array!");
				while (TRUE)
					__halt();
			}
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

		BootConfig.MemMap = (void*)MMap;
		BootConfig.MemMapSize = (uint64_t)CurrentMapSize;
		BootConfig.MemMapDescriptorSize = (uint64_t)DSize;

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

	KernelStart(WinOSBootInfo);

	while (TRUE)
		__halt();

	return EFI_SUCCESS;
}

EFI_STATUS EFIAPI UefiUnload()
{
	return EFI_SUCCESS;
}