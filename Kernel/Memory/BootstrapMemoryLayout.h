#pragma once

#include <stdint.h>

#include "../../Boot/WinOSBootProtocol.h"

namespace WinOS::Memory
{
    struct BootstrapMemoryLayout
    {
        uint64_t BitmapPhysicalAddress;
        uint64_t BitmapVirtualAddress;
        uint64_t BitmapLogicalSize;
        uint64_t BitmapBackingSize;
        uint64_t PageTablePoolPhysicalAddress;
        uint64_t PageTablePoolVirtualAddress;
        uint64_t PageTablePoolSize;
    };

    inline bool IsCanonicalBootstrapVirtualRange(uint64_t address, uint64_t size)
    {
        if (address == 0 || size == 0 ||
            address > UINT64_MAX - (size - 1))
            return false;
        const uint64_t last = address + size - 1;
        const uint64_t first_upper = address >> 48;
        const uint64_t last_upper = last >> 48;
        const bool first_canonical =
            (address & (1ULL << 47)) ? first_upper == 0xFFFF : first_upper == 0;
        const bool last_canonical =
            (last & (1ULL << 47)) ? last_upper == 0xFFFF : last_upper == 0;
        return first_canonical && last_canonical && first_upper == last_upper;
    }

    /*
     * Shared structural contract for the producer-supplied bootstrap arena.
     * Mapping identity and page permissions are proved by the caller.
     */
    inline bool ValidateBootstrapMemoryLayout(
        const WINOS_BOOTSTRAP_MEMORY& arena,
        uint64_t page_size,
        uint64_t physical_address_limit_exclusive,
        BootstrapMemoryLayout* layout_out)
    {
        if (layout_out == nullptr || page_size == 0 ||
            (page_size & (page_size - 1)) != 0 ||
            physical_address_limit_exclusive < page_size ||
            arena.PhysicalAddress == 0 || arena.VirtualAddress == 0 ||
            arena.Size == 0 ||
            (arena.PhysicalAddress & (page_size - 1)) != 0 ||
            (arena.VirtualAddress & (page_size - 1)) != 0 ||
            (arena.Size & (page_size - 1)) != 0 ||
            arena.PhysicalAddress > UINT64_MAX - arena.Size ||
            arena.VirtualAddress > UINT64_MAX - arena.Size ||
            arena.PhysicalAddress + arena.Size > physical_address_limit_exclusive ||
            !IsCanonicalBootstrapVirtualRange(arena.VirtualAddress, arena.Size))
            return false;

        if ((arena.BitmapOffset & (page_size - 1)) != 0 ||
            arena.BitmapSize == 0 || arena.BitmapOffset > arena.Size ||
            arena.BitmapSize > arena.Size - arena.BitmapOffset ||
            arena.BitmapSize > UINT64_MAX - (page_size - 1))
            return false;
        const uint64_t bitmap_backing_size =
            (arena.BitmapSize + page_size - 1) & ~(page_size - 1);
        if (bitmap_backing_size > arena.Size - arena.BitmapOffset)
            return false;

        if ((arena.PageTablePoolOffset & (page_size - 1)) != 0 ||
            arena.PageTablePoolOffset > arena.Size ||
            arena.PageTablePoolSize < page_size ||
            (arena.PageTablePoolSize & (page_size - 1)) != 0 ||
            arena.PageTablePoolSize > arena.Size - arena.PageTablePoolOffset)
            return false;

        const uint64_t bitmap_end = arena.BitmapOffset + bitmap_backing_size;
        const uint64_t pool_end =
            arena.PageTablePoolOffset + arena.PageTablePoolSize;
        if (arena.BitmapOffset < pool_end &&
            arena.PageTablePoolOffset < bitmap_end)
            return false;

        BootstrapMemoryLayout layout{};
        layout.BitmapPhysicalAddress = arena.PhysicalAddress + arena.BitmapOffset;
        layout.BitmapVirtualAddress = arena.VirtualAddress + arena.BitmapOffset;
        layout.BitmapLogicalSize = arena.BitmapSize;
        layout.BitmapBackingSize = bitmap_backing_size;
        layout.PageTablePoolPhysicalAddress =
            arena.PhysicalAddress + arena.PageTablePoolOffset;
        layout.PageTablePoolVirtualAddress =
            arena.VirtualAddress + arena.PageTablePoolOffset;
        layout.PageTablePoolSize = arena.PageTablePoolSize;

        if (layout.BitmapPhysicalAddress > UINT64_MAX - layout.BitmapBackingSize ||
            layout.PageTablePoolPhysicalAddress >
                UINT64_MAX - layout.PageTablePoolSize ||
            layout.PageTablePoolPhysicalAddress + layout.PageTablePoolSize >
                physical_address_limit_exclusive ||
            !IsCanonicalBootstrapVirtualRange(
                layout.BitmapVirtualAddress, layout.BitmapBackingSize) ||
            !IsCanonicalBootstrapVirtualRange(
                layout.PageTablePoolVirtualAddress, layout.PageTablePoolSize))
            return false;

        *layout_out = layout;
        return true;
    }

    inline bool IsBootstrapPageTableRootInPool(
        const BootstrapMemoryLayout& layout,
        uint64_t root_physical_address,
        uint64_t page_size = 4096)
    {
        if (page_size == 0 || root_physical_address == 0 ||
            (root_physical_address & (page_size - 1)) != 0 ||
            layout.PageTablePoolSize < page_size ||
            root_physical_address < layout.PageTablePoolPhysicalAddress ||
            root_physical_address >
                layout.PageTablePoolPhysicalAddress +
                layout.PageTablePoolSize - page_size)
            return false;
        return true;
    }
}
