#ifndef WINOS_BOOT_PROTOCOL_H
#define WINOS_BOOT_PROTOCOL_H

/*
 * WinOS Boot Protocol
 *
 * Firmware-independent handoff ABI between a WinOS bootloader and kernel.
 * Keep this header valid in both C and C++ translation units.
 *
 * ABI rules:
 * - All fields use fixed-width integer types.
 * - Address fields are 64-bit integer addresses, never native pointers.
 * - Structures use the compiler's natural alignment; do not pack them.
 * - Unknown fields/flags must not be assumed to have meaning.
 * - Reserved fields and currently undefined attributes must be zero.
 */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WINOS_BOOT_PROTOCOL_MAGIC   UINT64_C(0x315442534F4E4957) /* "WINOSBT1" */
#define WINOS_BOOT_PROTOCOL_VERSION UINT32_C(1)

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

/*
 * Attributes are reserved in protocol v1. A producer must set this field
 * to zero; a consumer must ignore no nonzero value silently and should
 * reject values it does not understand.
 */
typedef struct WINOS_MEMORY_REGION {
    uint64_t Base;       /* Physical base address. */
    uint64_t Length;     /* Region length in bytes. */
    uint32_t Type;       /* WINOS_MEMORY_TYPE. */
    uint32_t Reserved;   /* Must be zero in v1. */
    uint64_t Attributes; /* Must be zero in v1. */
} WINOS_MEMORY_REGION;

/* Framebuffer pixel layouts supported by protocol v1. */
typedef enum WINOS_PIXEL_FORMAT {
    WINOS_PIXEL_FORMAT_RGB_RESERVED_8 = 1,
    WINOS_PIXEL_FORMAT_BGR_RESERVED_8 = 2,
    WINOS_PIXEL_FORMAT_BIT_MASK = 3
} WINOS_PIXEL_FORMAT;

#define WINOS_FRAMEBUFFER_PRESENT       UINT32_C(0x00000001)
#define WINOS_FRAMEBUFFER_MAPPED        UINT32_C(0x00000002)
#define WINOS_FRAMEBUFFER_WRITABLE      UINT32_C(0x00000004)

typedef struct WINOS_FRAMEBUFFER {
    uint64_t PhysicalAddress;
    uint64_t VirtualAddress;
    uint64_t Size;                 /* Mapped framebuffer span in bytes. */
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
 * The memory map is an array of WINOS_MEMORY_REGION entries. The address
 * is a virtual address readable under the page tables active at handoff.
 * Memory-region Base/Length values always describe physical memory.
 *
 * MemoryMapEntrySize permits a future producer to append fields to each
 * entry while preserving the v1 prefix. Consumers must validate that the
 * stride is at least sizeof(WINOS_MEMORY_REGION).
 */
typedef struct WINOS_BOOT_INFO {
    uint64_t Magic;
    uint32_t Version;
    uint32_t HeaderSize;           /* sizeof(WINOS_BOOT_INFO) for v1. */
    uint32_t Architecture;         /* WINOS_BOOT_ARCHITECTURE. */
    uint32_t Flags;                /* Must be zero in v1. */
    uint64_t MemoryMapAddress;     /* Virtual address of the region array. */
    uint64_t MemoryMapCount;
    uint32_t MemoryMapEntrySize;
    uint32_t Reserved;
    WINOS_FRAMEBUFFER Framebuffer; /* Flags == 0 means unavailable. */
} WINOS_BOOT_INFO;

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* WINOS_BOOT_PROTOCOL_H */
