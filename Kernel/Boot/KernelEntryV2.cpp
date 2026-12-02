#include <intrin.h>
#include <stdint.h>

#include "../../Boot/WinOSBootProtocol.h"
#include "../Architecture/x86_64/VirtualMemoryManager.h"
#include "../Memory/PhysicalMemoryManager.h"
#include "../CrucialInternals/GDT.h"
#include "../CrucialInternals/IDT.h"

namespace
{
    WinOS::Memory::PhysicalMemoryManager PhysicalMemory;
    WinOS::Architecture::X86_64::VirtualMemoryManager VirtualMemory;

    [[noreturn]] void Halt()
    {
        for (;;)
            __halt();
    }

    bool IsCanonicalAddress(uint64_t address)
    {
        const uint64_t upper = address >> 48;
        return (address & (1ULL << 47)) ? upper == 0xFFFF : upper == 0;
    }

    bool ValidateFramebuffer(const WINOS_FRAMEBUFFER& framebuffer)
    {
        constexpr uint32_t RequiredFlags =
            WINOS_FRAMEBUFFER_PRESENT |
            WINOS_FRAMEBUFFER_MAPPED |
            WINOS_FRAMEBUFFER_WRITABLE;

        if ((framebuffer.Flags & RequiredFlags) != RequiredFlags ||
            (framebuffer.Flags & ~RequiredFlags) != 0 ||
            framebuffer.Reserved != 0 ||
            framebuffer.PhysicalAddress == 0 ||
            framebuffer.VirtualAddress == 0 ||
            framebuffer.Size == 0 ||
            framebuffer.Width == 0 ||
            framebuffer.Height == 0 ||
            framebuffer.PixelsPerScanLine < framebuffer.Width ||
            (framebuffer.VirtualAddress & 3) != 0 ||
            !IsCanonicalAddress(framebuffer.VirtualAddress) ||
            framebuffer.VirtualAddress > UINT64_MAX - framebuffer.Size ||
            !IsCanonicalAddress(framebuffer.VirtualAddress + framebuffer.Size - 1) ||
            (framebuffer.VirtualAddress >> 48) !=
                ((framebuffer.VirtualAddress + framebuffer.Size - 1) >> 48) ||
            framebuffer.PhysicalAddress > UINT64_MAX - framebuffer.Size)
            return false;

        if (framebuffer.Height >
            UINT64_MAX / framebuffer.PixelsPerScanLine)
            return false;

        const uint64_t pixel_count =
            static_cast<uint64_t>(framebuffer.PixelsPerScanLine) *
            framebuffer.Height;
        if (pixel_count > UINT64_MAX / sizeof(uint32_t))
            return false;

        const uint64_t required_size = pixel_count * sizeof(uint32_t);
        if (required_size > framebuffer.Size)
            return false;

        switch (framebuffer.PixelFormat)
        {
        case WINOS_PIXEL_FORMAT_RGB_RESERVED_8:
        case WINOS_PIXEL_FORMAT_BGR_RESERVED_8:
            return true;

        case WINOS_PIXEL_FORMAT_BIT_MASK:
            return (framebuffer.RedMask | framebuffer.GreenMask |
                    framebuffer.BlueMask) != 0;

        default:
            return false;
        }
    }

    void DrawInitialPixel(const WINOS_FRAMEBUFFER& framebuffer)
    {
        const uint64_t x = framebuffer.Width / 2;
        const uint64_t y = framebuffer.Height / 2;
        const uint64_t pixel_index =
            y * framebuffer.PixelsPerScanLine + x;
        uint32_t pixel = 0x00FFFFFF;
        if (framebuffer.PixelFormat == WINOS_PIXEL_FORMAT_BIT_MASK)
            pixel = framebuffer.RedMask |
                    framebuffer.GreenMask |
                    framebuffer.BlueMask;

        auto* pixels = reinterpret_cast<volatile uint32_t*>(
            framebuffer.VirtualAddress);
        pixels[pixel_index] = pixel;
    }
}

extern "C" void KernelMainV2(const WINOS_BOOT_INFO* boot_info);
extern "C" [[noreturn]] void WinOSX64EnterKernelStack(
    const WINOS_BOOT_INFO* boot_info, uint64_t kernel_stack_top);

/*
 * The kernel PE entry dispatches here while the firmware page tables are
 * still active. This function lives in the kernel image, so its next
 * instruction remains mapped after loading the producer's CR3.
 */
extern "C" [[noreturn]] void KernelStartV2(
    const WINOS_BOOT_INFO* boot_info,
    uint64_t page_table_root_physical,
    uint64_t kernel_stack_top)
{
    if (boot_info == nullptr ||
        kernel_stack_top == 0 || (kernel_stack_top & 0xFULL) != 0 ||
        page_table_root_physical == 0 ||
        (page_table_root_physical & 0xFFF) != 0 ||
        (page_table_root_physical & ~0x000FFFFFFFFFF000ULL) != 0)
        Halt();

    const unsigned __int64 cr4 = __readcr4();
    // This VMM currently supports four-level paging without PCIDs.
    if ((cr4 & ((1ULL << 12) | (1ULL << 17))) != 0)
        Halt();

    __disable();

    // Drop stale global translations before installing the loader's root.
    if ((cr4 & (1ULL << 7)) != 0)
        __writecr4(cr4 & ~(1ULL << 7));

    __writecr3(page_table_root_physical);

    if ((cr4 & (1ULL << 7)) != 0)
        __writecr4(cr4);

    WinOSX64EnterKernelStack(boot_info, kernel_stack_top);
}

extern "C" void KernelMainV2(const WINOS_BOOT_INFO* boot_info)
{
    // Install kernel-owned segmentation and exception handling before subsystem initialization.
    // Keep maskable interrupts disabled; hardware IRQ setup is a separate milestone.
    __disable();
    InitGDT();
    InitIDT();

    if (boot_info == nullptr ||
        boot_info->Magic != WINOS_BOOT_PROTOCOL_MAGIC ||
        boot_info->Version != WINOS_BOOT_PROTOCOL_VERSION ||
        boot_info->HeaderSize < sizeof(WINOS_BOOT_INFO) ||
        boot_info->Architecture != WINOS_BOOT_ARCH_X86_64 ||
        boot_info->Flags != 0 ||
        boot_info->Reserved != 0)
        Halt();

    if (!PhysicalMemory.Initialize(boot_info))
        Halt();

    if (!VirtualMemory.Initialize(boot_info))
        Halt();

    if (!ValidateFramebuffer(boot_info->Framebuffer))
        Halt();

    DrawInitialPixel(boot_info->Framebuffer);
    Halt();
}
