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

#include "Shared.h"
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

extern CONST UINT32 _gUefiDriverRevision = 0;
CHAR8* gEfiCallerBaseName = "WinOS";

#define INFO L"i"
#define WARN L"!"
#define ERROR L"X"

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

		Regions[Index].Base = Descriptor->PhysicalStart;
		Regions[Index].Length = Descriptor->NumberOfPages * EFI_PAGE_SIZE;
		Regions[Index].Type = TranslateEfiMemoryType(Descriptor->Type);
		Regions[Index].Reserved = 0;
		Regions[Index].Attributes = 0;
	}
	*RegionCount = Count;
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
		DEBUG_PRINT(ERROR, L"Failed to open file\n");
		DEBUG_PRINT(ERROR, L"    Path: %s\n", Path);
		DEBUG_PRINT(ERROR, L"    Status: %r\n", Status);
		return NULL;
	}

	DEBUG_PRINT(INFO, L"Opened file\n");
	DEBUG_PRINT(INFO, L"    Path: %s\n", Path);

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
		DEBUG_PRINT(ERROR, L"Failed to allocate file info buffer\n");
		DEBUG_PRINT(ERROR, L"    Path: %s\n", Path);
		DEBUG_PRINT(ERROR, L"    Requested size: %u bytes\n", FileInfoSize);
		DEBUG_PRINT(ERROR, L"    Status: %r\n", Status);

		Status = LoadedFile->Close(LoadedFile);

		if (EFI_ERROR(Status))
		{
			DEBUG_PRINT(WARN, L"Failed to close file after error\n");
			DEBUG_PRINT(WARN, L"    Status: %r\n", Status);
		}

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
		DEBUG_PRINT(ERROR, L"Failed to get file information\n");
		DEBUG_PRINT(ERROR, L"    Path: %s\n", Path);
		DEBUG_PRINT(ERROR, L"    File info buffer size: %u bytes\n", FileInfoSize);
		DEBUG_PRINT(ERROR, L"    Status: %r\n", Status);

		Status = LoadedFile->Close(LoadedFile);

		if (EFI_ERROR(Status))
		{
			DEBUG_PRINT(WARN, L"Failed to close file after error\n");
			DEBUG_PRINT(WARN, L"    Status: %r\n", Status);
		}

		Status = gBS->FreePool(FileInfo);

		if (EFI_ERROR(Status))
		{
			DEBUG_PRINT(WARN, L"Failed to free file info buffer\n");
			DEBUG_PRINT(WARN, L"    Status: %r\n", Status);
		}

		return NULL;
	}

	UINTN FileSize = FileInfo->FileSize;

	//
	// FileInfo is no longer needed.
	//
	Status = gBS->FreePool(FileInfo);

	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(WARN, L"Failed to free file info buffer\n");
		DEBUG_PRINT(WARN, L"    Path: %s\n", Path);
		DEBUG_PRINT(WARN, L"    Status: %r\n", Status);

		Status = LoadedFile->Close(LoadedFile);

		if (EFI_ERROR(Status))
		{
			DEBUG_PRINT(WARN, L"Failed to close file\n");
			DEBUG_PRINT(WARN, L"    Status: %r\n", Status);
		}

		return NULL;
	}

	DEBUG_PRINT(INFO, L"File information retrieved\n");
	DEBUG_PRINT(INFO, L"    Path: %s\n", Path);
	DEBUG_PRINT(INFO, L"    File size: %u bytes\n", FileSize);

	//
	// Empty files are not useful to the caller.
	//
	if (FileSize == 0)
	{
		DEBUG_PRINT(WARN, L"File is empty\n");
		DEBUG_PRINT(WARN, L"    Path: %s\n", Path);

		Status = LoadedFile->Close(LoadedFile);

		if (EFI_ERROR(Status))
		{
			DEBUG_PRINT(WARN, L"Failed to close empty file\n");
			DEBUG_PRINT(WARN, L"    Status: %r\n", Status);
		}

		return NULL;
	}

	//
	// Calculate required number of pages.
	//
	UINTN NumPages = (FileSize + 4095) / 4096;

	DEBUG_PRINT(INFO, L"Calculated memory requirements\n");
	DEBUG_PRINT(INFO, L"    File size: %u bytes\n", FileSize);
	DEBUG_PRINT(INFO, L"    Page size: 4096 bytes\n");
	DEBUG_PRINT(INFO, L"    Pages required: %u\n", NumPages);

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
		DEBUG_PRINT(ERROR, L"Failed to allocate file pages\n");
		DEBUG_PRINT(ERROR, L"    Path: %s\n", Path);
		DEBUG_PRINT(ERROR, L"    File size: %u bytes\n", FileSize);
		DEBUG_PRINT(ERROR, L"    Pages requested: %u\n", NumPages);
		DEBUG_PRINT(ERROR, L"    Status: %r\n", Status);

		Status = LoadedFile->Close(LoadedFile);

		if (EFI_ERROR(Status))
		{
			DEBUG_PRINT(WARN, L"[!] LoadFileIntoRAM: Failed to close file after error\n");
			DEBUG_PRINT(WARN, L"    Status: %r\n", Status);
		}

		return NULL;
	}

	void* FileBuffer = (void*)FileBufferAddr;

	DEBUG_PRINT(INFO, L"Allocated file buffer\n");
	DEBUG_PRINT(INFO, L"    Address: %p\n", FileBuffer);
	DEBUG_PRINT(INFO, L"    Pages: %u\n", NumPages);
	DEBUG_PRINT(INFO, L"    Capacity: %u bytes\n", NumPages * 4096);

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
		DEBUG_PRINT(ERROR, L"Failed to read file;\n	Path: %s,\n	Buffer: %p,\n	Expected size: %u bytes,\n	Bytes read: %u bytes,\n	Pages allocated: %u,\n	Status: %r",
			Path, FileBuffer, ExpectedFileSize, FileSize, NumPages, Status);

		Status = LoadedFile->Close(LoadedFile);

		if (EFI_ERROR(Status))
		{
			DEBUG_PRINT(ERROR, L"Failed to close file after read error;\n	Status: %r",
				Status);
		}

		//
		// IMPORTANT:
		// FileBuffer was allocated with AllocatePages().
		// This allocation must be released here on failure.
		//
		Status = gBS->FreePages(FileBufferAddr, NumPages);

		if (EFI_ERROR(Status))
		{
			DEBUG_PRINT(ERROR, L"Failed to free file buffer;\n	Address: %p,\n	Pages: %u,\n	Status: %r",
				FileBuffer, NumPages, Status);
		}

		return NULL;
	}

	//
	// File is no longer needed.
	//
	Status = LoadedFile->Close(LoadedFile);

	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"File loaded, but Close() failed;\n	Path: %s,\n	Status: %r",
			Path, Status);

		//
		// The file contents were successfully loaded, so the buffer
		// still belongs to the caller.
		//
	}

	//
	// Report actual loaded size to caller.
	//
	if (LoadedSize != NULL)
	{
		*LoadedSize = FileSize;
	}

	DEBUG_PRINT(INFO, L"File loaded successfully;\n	Path: %s,\n	Buffer: %p,\n	Expected Size: %u bytes,\n	Loaded Size: %u bytes,\n	Pages allocated: %u",
		Path, FileBuffer, ExpectedFileSize, FileSize, NumPages);

	if (LoadedSize != NULL)
	{
		DEBUG_PRINT(INFO, L"	LoadedSize output: %u\n", *LoadedSize);
	}
	else
	{
		DEBUG_PRINT(INFO, L"	LoadedSize output: NULL\n");
	}

	return FileBuffer;
}

/// <summary>
/// Build boot configurations (init).
/// </summary>
void BuildBootConfig(EFI_GRAPHICS_OUTPUT_PROTOCOL* GOP) {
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

	gST->ConOut->ClearScreen(gST->ConOut);

	Print(L"==> WinOS UEFI Loader v1.4.1 <==\n");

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

	DEBUG_PRINT(INFO, L"Root directory position reset!\n");

	//
	// ------------------------------------------------------------
	// Build BootConfig
	// ------------------------------------------------------------
	//

	DEBUG_PRINT(INFO, L"Building BootConfig...\n");

	BuildBootConfig(GOP);

	DEBUG_PRINT(INFO, L"BootConfig ready\n");
	DEBUG_PRINT(INFO, L"    Assets: %p\n", BootConfig.Assets);
	DEBUG_PRINT(INFO, L"    FrameBuffer: %p\n", BootConfig.GOPExports.FBAddress);
	DEBUG_PRINT(INFO, L"    Resolution: %u x %u\n",
		BootConfig.GOPExports.HorizontalResolution,
		BootConfig.GOPExports.VerticalResolution);
	DEBUG_PRINT(INFO, L"    PixelsPerScanLine: %u\n",
		BootConfig.GOPExports.PixelsPerScanLine);

	//
	// ------------------------------------------------------------
	// 11. Load font
	// ------------------------------------------------------------
	//

	DEBUG_PRINT(INFO, L"Loading font\n");
	DEBUG_PRINT(INFO, L"    Path: \\font.psf\n");

	void* FontFileBuffer = LoadFileIntoRAM(
		RootDir,
		L"font.psf",
		NULL
	);

	if (FontFileBuffer == NULL)
	{
		DEBUG_PRINT(INFO, L"Failed to load font\n");
		DEBUG_PRINT(INFO, L"    Path: \\font.psf\n");

		RootDir->Close(RootDir);

		return EFI_NOT_FOUND;
	}

	BootConfig.Font = (PSF1_HEADER*)FontFileBuffer;

	DEBUG_PRINT(INFO, L"Font loaded\n");
	DEBUG_PRINT(INFO, L"    Address: %p\n", FontFileBuffer);
	DEBUG_PRINT(INFO, L"    BootConfig.Font: %p\n",
		BootConfig.Font);

	//
	// ------------------------------------------------------------
	// 12. Load kernel
	// ------------------------------------------------------------
	//

	DEBUG_PRINT(INFO, L"Loading kernel\n");
	DEBUG_PRINT(INFO, L"    Path: \\KERNEL\n");

	UINTN KernelFileSize = 0;

	void* KernelRaw = LoadFileIntoRAM(
		RootDir,
		L"\\KERNEL",
		&KernelFileSize
	);

	if (KernelRaw == NULL)
	{
		DEBUG_PRINT(ERROR, L"Failed to load kernel\n");
		DEBUG_PRINT(ERROR, L"    Path: \\KERNEL\n");

		RootDir->Close(RootDir);

		while (TRUE)
			__halt();
	}

	DEBUG_PRINT(INFO, L"Kernel loaded\n");
	DEBUG_PRINT(INFO, L"    Address: %p\n", KernelRaw);
	DEBUG_PRINT(INFO, L"    Size: %u bytes\n", KernelFileSize);

	//
	// ------------------------------------------------------------
	// 13. Validate DOS header
	// ------------------------------------------------------------
	//

	if (KernelFileSize < sizeof(EFI_IMAGE_DOS_HEADER))
	{
		DEBUG_PRINT(ERROR, L"Kernel is too small for a DOS header\n");
		DEBUG_PRINT(ERROR, L"    Kernel size: %u bytes\n", KernelFileSize);
		DEBUG_PRINT(ERROR, L"    Required: %u bytes\n",
			sizeof(EFI_IMAGE_DOS_HEADER));

		while (TRUE)
			__halt();
	}

	EFI_IMAGE_DOS_HEADER* DOSHeader =
		(EFI_IMAGE_DOS_HEADER*)KernelRaw;

	DEBUG_PRINT(INFO, L"Checking DOS header\n");
	DEBUG_PRINT(INFO, L"    e_magic: 0x%x\n", DOSHeader->e_magic);
	DEBUG_PRINT(INFO, L"    e_lfanew: %u\n", DOSHeader->e_lfanew);

	if (DOSHeader->e_magic != EFI_IMAGE_DOS_SIGNATURE)
	{
		DEBUG_PRINT(ERROR, L"Invalid DOS header signature\n");
		DEBUG_PRINT(ERROR, L"    Expected: 0x%x\n",
			EFI_IMAGE_DOS_SIGNATURE);
		DEBUG_PRINT(ERROR, L"    Received: 0x%x\n",
			DOSHeader->e_magic);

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
		DEBUG_PRINT(ERROR, L"Invalid negative e_lfanew\n");
		DEBUG_PRINT(ERROR, L"    e_lfanew: %d\n", DOSHeader->e_lfanew);

		while (TRUE)
			__halt();
	}

	UINTN NTHeaderOffset =
		(UINTN)DOSHeader->e_lfanew;

	if (KernelFileSize < sizeof(EFI_IMAGE_NT_HEADERS64) ||
		NTHeaderOffset > KernelFileSize - sizeof(EFI_IMAGE_NT_HEADERS64))
	{
		DEBUG_PRINT(ERROR, L"NT header exceeds kernel file bounds\n");
		DEBUG_PRINT(ERROR, L"    Kernel size: %u bytes\n", KernelFileSize);
		DEBUG_PRINT(ERROR, L"    NT header offset: %u\n", NTHeaderOffset);
		DEBUG_PRINT(ERROR, L"    NT header size: %u bytes\n",
			sizeof(EFI_IMAGE_NT_HEADERS64));

		while (TRUE)
			__halt();
	}

	EFI_IMAGE_NT_HEADERS64* NTHeaders =
		(EFI_IMAGE_NT_HEADERS64*)
		((UINT8*)KernelRaw + NTHeaderOffset);

	DEBUG_PRINT(INFO, L"NT header located\n");
	DEBUG_PRINT(INFO, L"    Address: %p\n", NTHeaders);
	DEBUG_PRINT(INFO, L"    Offset: %u\n", NTHeaderOffset);
	DEBUG_PRINT(INFO, L"    Signature: 0x%x\n", NTHeaders->Signature);

	//
	// ------------------------------------------------------------
	// 15. Validate NT signature
	// ------------------------------------------------------------
	//

	if (NTHeaders->Signature != EFI_IMAGE_NT_SIGNATURE)
	{
		DEBUG_PRINT(ERROR, L"Invalid NT header signature\n");
		DEBUG_PRINT(ERROR, L"    Expected: 0x%x\n",
			EFI_IMAGE_NT_SIGNATURE);
		DEBUG_PRINT(ERROR, L"    Received: 0x%x\n",
			NTHeaders->Signature);

		while (TRUE)
			__halt();
	}

	if (NTHeaders->FileHeader.Machine != 0x8664 ||
		NTHeaders->FileHeader.SizeOfOptionalHeader < sizeof(NTHeaders->OptionalHeader) ||
		NTHeaders->OptionalHeader.Magic != 0x20B)
	{
		DEBUG_PRINT(ERROR, L"Kernel is not a valid PE32+ x86-64 image\n");
		while (TRUE) __halt();
	}

	UINTN OptionalHeaderOffset =
		NTHeaderOffset + sizeof(UINT32) + sizeof(NTHeaders->FileHeader);
	if (OptionalHeaderOffset > KernelFileSize ||
		NTHeaders->FileHeader.SizeOfOptionalHeader > KernelFileSize - OptionalHeaderOffset)
	{
		DEBUG_PRINT(ERROR, L"Kernel optional header exceeds file bounds\n");
		while (TRUE) __halt();
	}

	DEBUG_PRINT(INFO, L"PE headers look valid\n");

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
		DEBUG_PRINT(ERROR, L"Invalid kernel image size\n");
		while (TRUE) __halt();
	}
	UINTN KernelPages = (KernelImageSize + 4095) / 4096;

	UINTN NumberOfSections =
		NTHeaders->FileHeader.NumberOfSections;

	UINTN EntryPointOffset = NTHeaders->OptionalHeader.AddressOfEntryPoint;
	if (EntryPointOffset >= KernelImageSize)
	{
		DEBUG_PRINT(ERROR, L"Kernel entry point is outside the image\n");
		while (TRUE) __halt();
	}

	DEBUG_PRINT(INFO, L"Kernel memory requirements\n");
	DEBUG_PRINT(INFO, L"    Preferred ImageBase: %p\n",
		(void*)KernelBase);
	DEBUG_PRINT(INFO, L"    SizeOfImage: %u bytes\n",
		KernelImageSize);
	DEBUG_PRINT(INFO, L"    Pages required: %u\n",
		KernelPages);
	DEBUG_PRINT(INFO, L"    Sections: %u\n",
		NumberOfSections);
	DEBUG_PRINT(INFO, L"    EntryPoint RVA: 0x%x\n",
		EntryPointOffset);

	//
	// ------------------------------------------------------------
	// 17. Allocate kernel at preferred address
	// ------------------------------------------------------------
	//

	Status = gBS->AllocatePages(
		AllocateAddress,
		EfiLoaderCode,
		KernelPages,
		&KernelBase
	);

	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(WARN, L"Preferred kernel address unavailable\n");
		DEBUG_PRINT(WARN, L"    Preferred address: %p\n",
			(void*)NTHeaders->OptionalHeader.ImageBase);
		DEBUG_PRINT(WARN, L"    Pages requested: %u\n", KernelPages);
		DEBUG_PRINT(WARN, L"    Status: %r\n", Status);

		//
		// Retry anywhere.
		//
		KernelBase =
			NTHeaders->OptionalHeader.ImageBase;

		Status = gBS->AllocatePages(
			AllocateAnyPages,
			EfiLoaderCode,
			KernelPages,
			&KernelBase
		);

		if (EFI_ERROR(Status))
		{
			DEBUG_PRINT(ERROR, L"Failed to allocate kernel memory\n");
			DEBUG_PRINT(ERROR, L"    Pages requested: %u\n", KernelPages);
			DEBUG_PRINT(ERROR, L"    Status: %r\n", Status);

			while (TRUE)
				__halt();
		}

		DEBUG_PRINT(INFO, L"Kernel allocated at fallback address\n");
	}
	else
	{
		DEBUG_PRINT(INFO, L"Kernel allocated at preferred address\n");
	}

	DEBUG_PRINT(INFO, L"    KernelBase: %p\n", (void*)KernelBase);
	DEBUG_PRINT(INFO, L"    Pages: %u\n", KernelPages);

	//
	// ------------------------------------------------------------
	// 18. Copy PE sections into kernel memory
	// ------------------------------------------------------------
	//

	UINTN SectionTableOffset =
		OptionalHeaderOffset + NTHeaders->FileHeader.SizeOfOptionalHeader;
	if (NumberOfSections > (UINTN)-1 / sizeof(EFI_IMAGE_SECTION_HEADER))
	{
		DEBUG_PRINT(ERROR, L"Kernel section count overflows section table size\n");
		while (TRUE) __halt();
	}
	UINTN SectionTableSize =
		NumberOfSections * sizeof(EFI_IMAGE_SECTION_HEADER);
	if (SectionTableOffset > KernelFileSize ||
		SectionTableSize > KernelFileSize - SectionTableOffset)
	{
		DEBUG_PRINT(ERROR, L"Kernel section table exceeds file bounds\n");
		while (TRUE) __halt();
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
			DEBUG_PRINT(ERROR, L"Kernel section %u exceeds image/file bounds\n", i);
			while (TRUE) __halt();
		}
	}

	DEBUG_PRINT(INFO, L"Copying kernel sections\n");
	for (UINTN i = 0; i < NumberOfSections; ++i)
	{
		UINTN SectionVirtualSize = Section[i].Misc.VirtualSize;
		DEBUG_PRINT(INFO, L"    Section %u\n", i);
		DEBUG_PRINT(INFO, L"        VirtualAddress: 0x%x\n", Section[i].VirtualAddress);
		DEBUG_PRINT(INFO, L"        RawOffset: 0x%x\n", Section[i].PointerToRawData);
		DEBUG_PRINT(INFO, L"        RawSize: %u bytes\n", Section[i].SizeOfRawData);

		UINT8* Destination = (UINT8*)KernelBase + Section[i].VirtualAddress;
		gBS->CopyMem(Destination,
			(UINT8*)KernelRaw + Section[i].PointerToRawData,
			Section[i].SizeOfRawData);
		if (SectionVirtualSize > Section[i].SizeOfRawData)
			SetMem(Destination + Section[i].SizeOfRawData,
				SectionVirtualSize - Section[i].SizeOfRawData, 0);
	}

	DEBUG_PRINT(INFO, L"Kernel sections copied\n");
	UINT32 RelocationRva = 0;
	UINT32 RelocationSize = 0;
	if (NTHeaders->OptionalHeader.NumberOfRvaAndSizes > 5)
	{
		RelocationRva = NTHeaders->OptionalHeader.DataDirectory[5].VirtualAddress;
		RelocationSize = NTHeaders->OptionalHeader.DataDirectory[5].Size;
	}
	DEBUG_PRINT(INFO, L"PE relocation diagnostics\\n");
	DEBUG_PRINT(INFO, L"    Preferred ImageBase: %p\\n", (void*)NTHeaders->OptionalHeader.ImageBase);
	DEBUG_PRINT(INFO, L"    Actual KernelBase: %p\\n", (void*)KernelBase);
	DEBUG_PRINT(INFO, L"    Relocation delta: 0x%lx\\n",
		(UINT64)KernelBase - (UINT64)NTHeaders->OptionalHeader.ImageBase);
	DEBUG_PRINT(INFO, L"    NumberOfRvaAndSizes: %u\\n",
		NTHeaders->OptionalHeader.NumberOfRvaAndSizes);
	DEBUG_PRINT(INFO, L"    Relocation RVA: 0x%x\\n", RelocationRva);
	DEBUG_PRINT(INFO, L"    Relocation size: %u\\n", RelocationSize);
	DEBUG_PRINT(INFO, L"    COFF characteristics: 0x%x\\n",
		NTHeaders->FileHeader.Characteristics);
	DEBUG_PRINT(INFO, L"    DLL characteristics: 0x%x\\n",
		NTHeaders->OptionalHeader.DllCharacteristics);

	if (!ApplyKernelBaseRelocations((UINT8*)KernelBase, KernelImageSize,
		NTHeaders->OptionalHeader.ImageBase, KernelBase,
		RelocationRva, RelocationSize))
	{
		DEBUG_PRINT(ERROR, L"Kernel base relocations are missing or invalid\n");
		while (TRUE) __halt();
	}
	DEBUG_PRINT(INFO, L"Kernel relocations applied\n");

	//
	// ------------------------------------------------------------
	// 19. Calculate kernel entry point
	// ------------------------------------------------------------
	//

	typedef void (*KERNEL_ENTRY)(BOOT_CONFIG*);

	KERNEL_ENTRY KernelStart =
		(KERNEL_ENTRY)
		(KernelBase +
			NTHeaders->OptionalHeader.AddressOfEntryPoint);

	DEBUG_PRINT(INFO, L"Kernel entry point prepared\n");
	DEBUG_PRINT(INFO, L"    KernelBase: %p\n", (void*)KernelBase);
	DEBUG_PRINT(INFO, L"    EntryPoint RVA: 0x%x\n",
		NTHeaders->OptionalHeader.AddressOfEntryPoint);
	DEBUG_PRINT(INFO, L"    KernelStart: %p\n",
		(void*)KernelStart);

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

	DEBUG_PRINT(INFO, L"Querying memory map size\n");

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
		DEBUG_PRINT(ERROR, L"Initial GetMemoryMap() failed unexpectedly\n");
		DEBUG_PRINT(ERROR, L"    Status: %r\n", Status);
		DEBUG_PRINT(ERROR, L"    Reported size: %u\n", MMapSize);
		DEBUG_PRINT(ERROR, L"    Descriptor size: %u\n", DSize);

		while (TRUE)
			__halt();
	}

	DEBUG_PRINT(INFO, L"Memory map size obtained\n");
	DEBUG_PRINT(INFO, L"    Required size: %u bytes\n", MMapSize);
	DEBUG_PRINT(INFO, L"    Descriptor size: %u bytes\n", DSize);
	DEBUG_PRINT(INFO, L"    Descriptor version: 0x%x\n", DVer);

	//
	// ------------------------------------------------------------
	// 21. Add safety space and allocate memory map
	// ------------------------------------------------------------
	//

	UINTN MMapSafetyBuffer = 4096;

	MMapSize += MMapSafetyBuffer;

	DEBUG_PRINT(INFO, L"Allocating memory map buffer\n");
	DEBUG_PRINT(INFO, L"    Buffer size: %u bytes\n", MMapSize);
	DEBUG_PRINT(INFO, L"    Safety buffer: %u bytes\n",
		MMapSafetyBuffer);

	Status = gBS->AllocatePool(
		EfiLoaderData,
		MMapSize,
		(void**)&MMap
	);

	UINTN MMapCapacity = MMapSize;

	/* Allocate protocol storage before the final memory-map query. */
	if (DSize < sizeof(EFI_MEMORY_DESCRIPTOR) || MMapCapacity / DSize == 0)
	{
		DEBUG_PRINT(ERROR, L"Invalid EFI memory descriptor size\n");
		while (TRUE) __halt();
	}
	UINTN WinOSRegionCapacity = MMapCapacity / sizeof(EFI_MEMORY_DESCRIPTOR);
	if (WinOSRegionCapacity > (UINTN)-1 / sizeof(WINOS_MEMORY_REGION))
	{
		DEBUG_PRINT(ERROR, L"WinOS memory-region capacity overflow\n");
		while (TRUE) __halt();
	}
	WINOS_BOOT_INFO* WinOSBootInfo = NULL;
	WINOS_MEMORY_REGION* WinOSMemoryRegions = NULL;
	Status = gBS->AllocatePool(EfiLoaderData, sizeof(WINOS_BOOT_INFO),
		(void**)&WinOSBootInfo);
	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to allocate WinOS boot information: %r\n", Status);
		while (TRUE) __halt();
	}
	Status = gBS->AllocatePool(EfiLoaderData,
		WinOSRegionCapacity * sizeof(WINOS_MEMORY_REGION),
		(void**)&WinOSMemoryRegions);
	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to allocate WinOS memory-region array: %r\n", Status);
		while (TRUE) __halt();
	}

	if (EFI_ERROR(Status))
	{
		DEBUG_PRINT(ERROR, L"Failed to allocate memory map buffer\n");
		DEBUG_PRINT(ERROR, L"    Requested size: %u bytes\n", MMapSize);
		DEBUG_PRINT(ERROR, L"    Status: %r\n", Status);

		while (TRUE)
			__halt();
	}

	DEBUG_PRINT(INFO, L"Memory map buffer allocated\n");
	DEBUG_PRINT(INFO, L"    Address: %p\n", MMap);
	DEBUG_PRINT(INFO, L"    Capacity: %u bytes\n", MMapSize);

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
		DEBUG_PRINT(ERROR, L"Failed to retrieve memory map\n");
		DEBUG_PRINT(ERROR, L"    Buffer: %p\n", MMap);
		DEBUG_PRINT(ERROR, L"    Buffer capacity: %u bytes\n", MMapSize);
		DEBUG_PRINT(ERROR, L"    Status: %r\n", Status);

		gBS->FreePool(MMap);

		while (TRUE)
			__halt();
	}

	DEBUG_PRINT(INFO, L"Memory map retrieved\n");
	DEBUG_PRINT(INFO, L"    Address: %p\n", MMap);
	DEBUG_PRINT(INFO, L"    Used size: %u bytes\n", MMapSize);
	DEBUG_PRINT(INFO, L"    Descriptor size: %u bytes\n", DSize);
	DEBUG_PRINT(INFO, L"    Descriptor version: 0x%x\n", DVer);
	DEBUG_PRINT(INFO, L"    Map key: %u\n", MMapKey);

	//
	// ------------------------------------------------------------
	// 23. Store memory map in BootConfig
	// ------------------------------------------------------------
	//

	BootConfig.MemMap = (void*)MMap;
	BootConfig.MemMapSize = (uint64_t)MMapSize;
	BootConfig.MemMapDescriptorSize = (uint64_t)DSize;

	DEBUG_PRINT(INFO, L"BootConfig memory map configured\n");
	DEBUG_PRINT(INFO, L"    MemMap: %p\n", BootConfig.MemMap);
	DEBUG_PRINT(INFO, L"    MemMapSize: %llu\n",
		BootConfig.MemMapSize);
	DEBUG_PRINT(INFO, L"    DescriptorSize: %llu\n",
		BootConfig.MemMapDescriptorSize);

	//
// ------------------------------------------------------------
// 24. Exit UEFI Boot Services
// ------------------------------------------------------------
//

	DEBUG_PRINT(INFO, L"Preparing to exit Boot Services...\n");

	/*
	 * Retry with a fresh map key when ExitBootServices reports that the
	 * memory map changed. The map buffer is reused; no allocation or logging
	 * occurs between a successful GetMemoryMap and ExitBootServices.
	 */
	BOOLEAN BootServicesExited = FALSE;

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
			if (CurrentMapSize > (UINTN)-1 - 4096)
			{
				DEBUG_PRINT(ERROR, L"Memory map capacity overflow\n");
				while (TRUE) __halt();
			}

			UINTN NewCapacity = CurrentMapSize + 4096;
			if (DSize < sizeof(EFI_MEMORY_DESCRIPTOR) ||
				NewCapacity / sizeof(EFI_MEMORY_DESCRIPTOR) > (UINTN)-1 / sizeof(WINOS_MEMORY_REGION))
			{
				DEBUG_PRINT(ERROR, L"Invalid memory-map growth requirements\n");
				while (TRUE) __halt();
			}
			UINTN NewRegionCapacity = NewCapacity / sizeof(EFI_MEMORY_DESCRIPTOR);
			EFI_MEMORY_DESCRIPTOR* NewMap = NULL;
			WINOS_MEMORY_REGION* NewRegions = NULL;

			Status = gBS->AllocatePool(
				EfiLoaderData,
				NewCapacity,
				(void**)&NewMap
			);

			if (EFI_ERROR(Status))
			{
				DEBUG_PRINT(ERROR, L"Failed to grow memory map buffer: %r\n", Status);
				while (TRUE) __halt();
			}

			Status = gBS->AllocatePool(EfiLoaderData,
				NewRegionCapacity * sizeof(WINOS_MEMORY_REGION),
				(void**)&NewRegions);
			if (EFI_ERROR(Status))
			{
				DEBUG_PRINT(ERROR, L"Failed to grow WinOS memory-region array: %r\n", Status);
				while (TRUE) __halt();
			}
			Status = gBS->FreePool(WinOSMemoryRegions);
			if (EFI_ERROR(Status))
			{
				DEBUG_PRINT(ERROR, L"Failed to release old WinOS memory-region array: %r\n", Status);
				while (TRUE) __halt();
			}

			Status = gBS->FreePool(MMap);
			if (EFI_ERROR(Status))
			{
				DEBUG_PRINT(ERROR, L"Failed to release old memory map buffer: %r\n", Status);
				while (TRUE) __halt();
			}

			MMap = NewMap;
			WinOSMemoryRegions = NewRegions;
			WinOSRegionCapacity = NewRegionCapacity;
			MMapCapacity = NewCapacity;
			continue;
		}

		if (EFI_ERROR(Status))
		{
			DEBUG_PRINT(ERROR, L"GetMemoryMap failed during ExitBootServices retry: %r\n", Status);
			while (TRUE) __halt();
		}

		/*
		 * Only plain assignments occur after GetMemoryMap. In particular,
		 * do not print diagnostics or call any other Boot Service here.
		 */
		BootConfig.MemMap = (void*)MMap;
		BootConfig.MemMapSize = (uint64_t)CurrentMapSize;
		BootConfig.MemMapDescriptorSize = (uint64_t)DSize;

		UINTN WinOSRegionCount = 0;
		if (!TranslateEfiMemoryMap(MMap, CurrentMapSize, DSize,
			WinOSMemoryRegions, WinOSRegionCapacity, &WinOSRegionCount))
		{
			DEBUG_PRINT(ERROR, L"Failed to translate EFI memory map to WinOS regions\n");
			while (TRUE) __halt();
		}
		SetMem(WinOSBootInfo, sizeof(*WinOSBootInfo), 0);
		WinOSBootInfo->Magic = WINOS_BOOT_PROTOCOL_MAGIC;
		WinOSBootInfo->Version = WINOS_BOOT_PROTOCOL_VERSION;
		WinOSBootInfo->HeaderSize = sizeof(WINOS_BOOT_INFO);
		WinOSBootInfo->Architecture = WINOS_BOOT_ARCH_X86_64;
		WinOSBootInfo->MemoryMapAddress = (uint64_t)(UINTN)WinOSMemoryRegions;
		WinOSBootInfo->MemoryMapCount = WinOSRegionCount;
		WinOSBootInfo->MemoryMapEntrySize = sizeof(WINOS_MEMORY_REGION);
		InitializeWinOSFramebuffer(&WinOSBootInfo->Framebuffer, GOP);

		Status = gBS->ExitBootServices(ImageHandle, MMapKey);

		if (!EFI_ERROR(Status))
		{
			BootServicesExited = TRUE;
			break;
		}

		if (Status != EFI_INVALID_PARAMETER)
		{
			DEBUG_PRINT(ERROR, L"ExitBootServices failed: %r\n", Status);
			while (TRUE) __halt();
		}
	}

	if (!BootServicesExited)
	{
		DEBUG_PRINT(ERROR, L"ExitBootServices exhausted its retry limit\n");
		while (TRUE) __halt();
	}

	//
	// Boot Services are now gone.
	// DO NOT use gBS from this point onward.
	//

	KernelStart(&BootConfig);

	while (TRUE)
		__halt();

	return EFI_SUCCESS;
}

EFI_STATUS EFIAPI UefiUnload()
{
	return EFI_SUCCESS;
}