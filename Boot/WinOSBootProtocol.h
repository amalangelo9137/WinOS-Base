#ifndef WINOS_BOOT_PROTOCOL_H
#define WINOS_BOOT_PROTOCOL_H

/*
 * WinOS Boot Protocol
 *
 * Firmware- and bootloader-independent handoff ABI between a WinOS boot
 * producer and kernel. EFI is one possible producer, not part of this ABI.
 * Keep this header valid in both C and C++ translation units.
 *
 * ABI rules:
 * - All fields use fixed-width integer types.
 * - Address fields are 64-bit integer addresses, never native pointers.
 * - Structures use natural alignment; do not pack them.
 * - Producers zero all reserved fields.
 * - Consumers validate magic, version, sizes, ranges and flags before use.
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WINOS_BOOT_PROTOCOL_MAGIC_V2 UINT64_C(0x325442534F4E4957) /* Legacy "WINOSBT2" */
#define WINOS_BOOT_PROTOCOL_MAGIC    UINT64_C(0x335442534F4E4957) /* "WINOSBT3" */
#define WINOS_BOOT_PROTOCOL_VERSION UINT32_C(3)

/* Architecture of the kernel image being entered. */
typedef enum WINOS_BOOT_ARCHITECTURE {
    WINOS_BOOT_ARCH_X86_64 = 1,
    WINOS_BOOT_ARCH_AARCH64 = 2
} WINOS_BOOT_ARCHITECTURE;

/* Generic physical-memory classifications. */
typedef enum WINOS_MEMORY_TYPE {
    WINOS_MEMORY_USABLE = 1,
    WINOS_MEMORY_RESERVED = 2,
    WINOS_MEMORY_BOOTLOADER_RECLAIMABLE = 3,
    WINOS_MEMORY_ACPI_RECLAIMABLE = 4,
    WINOS_MEMORY_MMIO = 5,
    WINOS_MEMORY_BAD = 6
} WINOS_MEMORY_TYPE;

typedef struct WINOS_MEMORY_REGION {
    uint64_t Base;       /* Physical base address. */
    uint64_t Length;     /* Region length in bytes. */
    uint32_t Type;       /* WINOS_MEMORY_TYPE. */
    uint32_t Reserved;   /* Must be zero in protocol v3. */
    uint64_t Attributes; /* Must be zero in protocol v3. */
} WINOS_MEMORY_REGION;

/* Framebuffer pixel layouts supported by the current protocol. */
typedef enum WINOS_PIXEL_FORMAT {
    WINOS_PIXEL_FORMAT_RGB_RESERVED_8 = 1,
    WINOS_PIXEL_FORMAT_BGR_RESERVED_8 = 2,
    WINOS_PIXEL_FORMAT_BIT_MASK = 3
} WINOS_PIXEL_FORMAT;

#define WINOS_FRAMEBUFFER_PRESENT  UINT32_C(0x00000001)
#define WINOS_FRAMEBUFFER_MAPPED   UINT32_C(0x00000002)
#define WINOS_FRAMEBUFFER_WRITABLE UINT32_C(0x00000004)

typedef struct WINOS_FRAMEBUFFER {
    uint64_t PhysicalAddress;
    uint64_t VirtualAddress;
    uint64_t Size;                 /* Framebuffer span in bytes. */
    uint32_t Width;
    uint32_t Height;
    uint32_t PixelsPerScanLine;    /* Pixel stride, not byte stride. */
    uint32_t PixelFormat;          /* WINOS_PIXEL_FORMAT. */
    uint32_t Flags;                /* WINOS_FRAMEBUFFER_* */
    uint32_t Reserved;
    uint32_t RedMask;
    uint32_t GreenMask;
    uint32_t BlueMask;
    uint32_t ReservedMask;
} WINOS_FRAMEBUFFER;

/*
 * A single contiguous, page-aligned physical allocation reserved by the
 * boot producer for early kernel memory-management metadata.
 *
 * The complete arena must be mapped read/write at VirtualAddress for the
 * duration of the initial handoff. The physical and virtual ranges describe
 * the same bytes. Offsets are relative to the beginning of the arena.
 *
 * Bitmap storage is supplied by the producer; the kernel must not choose an
 * arbitrary physical address and cast it to a pointer.
 *
 * The page-table pool is accessible through the arena's virtual mapping.
 * The active root table must be inside the pool. Other live page-table pages
 * used at handoff must be outside this pool; every pool page except the root
 * page is available for the kernel to allocate as a new page-table page.
 * The producer must reserve the entire pool and avoid placing additional
 * live page tables in its unused pages.
 *
 * The architecture-specific state identifies the active root table.
 */
typedef struct WINOS_BOOTSTRAP_MEMORY {
    uint64_t PhysicalAddress;
    uint64_t VirtualAddress;
    uint64_t Size;
    uint64_t BitmapOffset;
    uint64_t BitmapSize;
    uint64_t PageTablePoolOffset;
    uint64_t PageTablePoolSize;
} WINOS_BOOTSTRAP_MEMORY;

/*
 * x86-64 initial CPU/MMU state.
 *
 * The active root table must be located inside the supplied page-table pool.
 * RootTableVirtualAddress must be a valid writable virtual address for that
 * same physical page. The producer must install a recursive page-table
 * mapping at RecursiveMappingIndex before entering the kernel. The kernel's
 * x86-64 VMM uses that mapping to access page-table levels without assuming
 * that arbitrary physical memory is identity-mapped.
 *
 * The firmware stack range remains mapped and writable during the transition.
 * The dedicated kernel stack is mapped read/write and non-executable. The
 * kernel entry switches to it before invoking kernel initialization.
 */
typedef struct WINOS_BOOT_X86_64_STATE {
    uint64_t PageTableRootPhysicalAddress;
    uint64_t PageTableRootVirtualAddress;
    uint64_t StackBase;             /* Firmware stack range retained for transition. */
    uint64_t StackSize;
    uint64_t KernelStackBase;        /* Dedicated kernel stack physical/virtual base. */
    uint64_t KernelStackSize;
    uint32_t RecursiveMappingIndex; /* Valid PML4 index: 1..511; zero is reserved. */
    uint32_t Flags;                  /* Must be zero in protocol v3. */
} WINOS_BOOT_X86_64_STATE;

/*
 * The memory map is an array of WINOS_MEMORY_REGION entries. Its address is
 * a virtual address readable under the page tables active at handoff.
 * Memory-region Base/Length values always describe physical memory.
 *
 * MemoryMapEntrySize is a stride; consumers must require at least
 * sizeof(WINOS_MEMORY_REGION) and validate count/stride arithmetic.
 *
 * ArchitectureDataAddress points to the structure selected by Architecture:
 * WINOS_BOOT_X86_64_STATE for x86-64 in protocol v3. It must be readable
 * throughout the initial handoff.
 */
typedef struct WINOS_BOOT_INFO {
    uint64_t Magic;
    uint32_t Version;
    uint32_t HeaderSize;             /* sizeof(WINOS_BOOT_INFO) for protocol v3. */
    uint32_t Architecture;           /* WINOS_BOOT_ARCHITECTURE. */
    uint32_t Flags;                  /* Must be zero in protocol v3. */
    uint64_t MemoryMapAddress;       /* Virtual address of region array. */
    uint64_t MemoryMapCount;
    uint32_t MemoryMapEntrySize;
    uint32_t Reserved;
    WINOS_FRAMEBUFFER Framebuffer;   /* Flags == 0 means unavailable. */
    WINOS_BOOTSTRAP_MEMORY BootstrapMemory;
    uint64_t ArchitectureDataAddress;
    uint64_t ArchitectureDataSize;
} WINOS_BOOT_INFO;

/*
 * Protocol v3 ABI guards. These checks intentionally work in both C and C++
 * without relying on compiler-specific static-assert syntax.
 */
#define WINOS_BOOT_ABI_ASSERT(Name, Expression) \
    typedef char WINOS_BOOT_ABI_ASSERT_##Name[(Expression) ? 1 : -1]

WINOS_BOOT_ABI_ASSERT(uint64_size, sizeof(uint64_t) == 8);
WINOS_BOOT_ABI_ASSERT(uint32_size, sizeof(uint32_t) == 4);

WINOS_BOOT_ABI_ASSERT(memory_region_size, sizeof(WINOS_MEMORY_REGION) == 32);
WINOS_BOOT_ABI_ASSERT(memory_region_attributes_offset,
    offsetof(WINOS_MEMORY_REGION, Attributes) == 24);

WINOS_BOOT_ABI_ASSERT(framebuffer_size, sizeof(WINOS_FRAMEBUFFER) == 64);
WINOS_BOOT_ABI_ASSERT(framebuffer_flags_offset,
    offsetof(WINOS_FRAMEBUFFER, Flags) == 40);
WINOS_BOOT_ABI_ASSERT(framebuffer_masks_offset,
    offsetof(WINOS_FRAMEBUFFER, RedMask) == 48);

WINOS_BOOT_ABI_ASSERT(bootstrap_memory_size,
    sizeof(WINOS_BOOTSTRAP_MEMORY) == 56);
WINOS_BOOT_ABI_ASSERT(x86_64_state_size,
    sizeof(WINOS_BOOT_X86_64_STATE) == 56);
WINOS_BOOT_ABI_ASSERT(x86_64_state_recursive_index_offset,
    offsetof(WINOS_BOOT_X86_64_STATE, RecursiveMappingIndex) == 48);

WINOS_BOOT_ABI_ASSERT(boot_info_size, sizeof(WINOS_BOOT_INFO) == 184);
WINOS_BOOT_ABI_ASSERT(boot_info_framebuffer_offset,
    offsetof(WINOS_BOOT_INFO, Framebuffer) == 48);
WINOS_BOOT_ABI_ASSERT(boot_info_bootstrap_memory_offset,
    offsetof(WINOS_BOOT_INFO, BootstrapMemory) == 112);
WINOS_BOOT_ABI_ASSERT(boot_info_architecture_data_offset,
    offsetof(WINOS_BOOT_INFO, ArchitectureDataAddress) == 168);

#undef WINOS_BOOT_ABI_ASSERT

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* WINOS_BOOT_PROTOCOL_H */
