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

        // Bitmap storage is supplied by the boot producer and mapped at the
        // given virtual address. Its physical backing must be reserved.
        bool Initialize(
            const WINOS_BOOT_INFO* boot_info,
            uint64_t physical_address_limit_exclusive);

        bool Initialize(
            const WINOS_MEMORY_REGION* regions,
            size_t region_count,
            void* bitmap_virtual_address,
            uint64_t bitmap_physical_address,
            uint64_t bitmap_size,
            uint64_t physical_address_limit_exclusive);

        bool Initialize(
            const WINOS_MEMORY_REGION* regions,
            size_t region_count,
            size_t region_stride,
            void* bitmap_virtual_address,
            uint64_t bitmap_physical_address,
            uint64_t bitmap_size,
            uint64_t physical_address_limit_exclusive);

        bool AllocatePage(uint64_t* physical_address);
        bool FreePage(uint64_t physical_address);
        bool IsInitialized() const { return m_initialized; }
        uint64_t GetTotalPageCount() const { return m_total_pages; }
        uint64_t GetBitmapSize() const { return m_bitmap_size; }

    private:
        const uint8_t* m_regions = nullptr;
        size_t m_region_count = 0;
        size_t m_region_stride = sizeof(WINOS_MEMORY_REGION);
        uint8_t* m_bitmap = nullptr;
        uint64_t m_bitmap_physical_address = 0;
        uint64_t m_bitmap_size = 0;
        uint64_t m_total_pages = 0;
        bool m_initialized = false;

        const WINOS_MEMORY_REGION& GetRegion(size_t index) const;
        bool IsPageAllocated(uint64_t page_index) const;
        void SetPageAllocated(uint64_t page_index);
        void SetPageFree(uint64_t page_index);
        bool IsPageUsable(uint64_t page_index) const;
    };
}
