#pragma once

#include <stddef.h>
#include <stdint.h>

#include "../../Boot/WinOSBootProtocol.h"

namespace WinOS::Memory
{
    class PhysicalMemoryManager
    {
    public:
        static constexpr uint64_t PageSize = 4096;

        // The bitmap storage is supplied by the boot producer. It must cover
        // every physical page address described by the memory map.
        bool Initialize(
            const WINOS_MEMORY_REGION* regions,
            size_t region_count,
            void* bitmap_virtual_address,
            uint64_t bitmap_physical_address,
            uint64_t bitmap_size);

        bool AllocatePage(uint64_t* physical_address);
        bool FreePage(uint64_t physical_address);
        bool IsInitialized() const { return m_initialized; }
        uint64_t GetTotalPageCount() const { return m_total_pages; }
        uint64_t GetBitmapSize() const { return m_bitmap_size; }

    private:
        uint8_t* m_bitmap = nullptr;
        uint64_t m_bitmap_physical_address = 0;
        uint64_t m_bitmap_size = 0;
        uint64_t m_total_pages = 0;
        bool m_initialized = false;

        bool IsPageAllocated(uint64_t page_index) const;
        void SetPageAllocated(uint64_t page_index);
        void SetPageFree(uint64_t page_index);
        bool IsPageUsable(uint64_t page_index) const;
    };
}
