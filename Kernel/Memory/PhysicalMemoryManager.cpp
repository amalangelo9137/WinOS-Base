#include "PhysicalMemoryManager.h"

namespace WinOS::Memory
{
    namespace
    {
        constexpr uint32_t MemoryUsable = WINOS_MEMORY_USABLE;
        constexpr uint64_t MaxPhysicalAddressExclusive = 0x0010000000000000ULL;
    }

    bool PhysicalMemoryManager::Initialize(
        const WINOS_MEMORY_REGION* regions,
        size_t region_count,
        void* bitmap_virtual_address,
        uint64_t bitmap_physical_address,
        uint64_t bitmap_size)
    {
        m_initialized = false;
        m_regions = nullptr;
        m_region_count = 0;
        m_bitmap = nullptr;
        m_bitmap_physical_address = 0;
        m_bitmap_size = 0;
        m_total_pages = 0;

        if (regions == nullptr || region_count == 0 ||
            bitmap_virtual_address == nullptr ||
            (bitmap_physical_address & (PageSize - 1)) != 0 ||
            bitmap_size == 0)
            return false;

        uint64_t highest_address = 0;
        for (size_t i = 0; i < region_count; ++i)
        {
            const WINOS_MEMORY_REGION& region = regions[i];
            if (region.Length == 0)
                continue;
            if (region.Base > UINT64_MAX - region.Length)
                return false;

            const uint64_t end = region.Base + region.Length;
            if (end > highest_address)
                highest_address = end;
        }

        if (highest_address == 0 || highest_address > MaxPhysicalAddressExclusive)
            return false;

        const uint64_t total_pages = (highest_address + PageSize - 1) / PageSize;
        if (total_pages > UINT64_MAX - 7)
            return false;

        const uint64_t required_bitmap_size = (total_pages + 7) / 8;
        if (bitmap_size < required_bitmap_size)
            return false;

        // The producer's memory map must describe disjoint, page-aligned
        // regions. Reject ambiguity rather than risk freeing reserved memory.
        for (size_t i = 0; i < region_count; ++i)
        {
            const WINOS_MEMORY_REGION& current = regions[i];
            if (current.Length == 0)
                continue;
            if ((current.Base & (PageSize - 1)) != 0 ||
                (current.Length & (PageSize - 1)) != 0)
                return false;

            const uint64_t current_end = current.Base + current.Length;
            for (size_t j = i + 1; j < region_count; ++j)
            {
                const WINOS_MEMORY_REGION& other = regions[j];
                if (other.Length == 0)
                    continue;

                const uint64_t other_end = other.Base + other.Length;
                if (current.Base < other_end && other.Base < current_end)
                    return false;
            }
        }

        const uint64_t bitmap_pages =
            (required_bitmap_size + PageSize - 1) / PageSize;
        if (bitmap_physical_address > MaxPhysicalAddressExclusive ||
            bitmap_pages > (MaxPhysicalAddressExclusive - bitmap_physical_address) / PageSize)
            return false;

        const uint64_t bitmap_end = bitmap_physical_address + bitmap_pages * PageSize;
        bool bitmap_is_reserved = false;
        for (size_t i = 0; i < region_count; ++i)
        {
            const WINOS_MEMORY_REGION& region = regions[i];
            if (region.Type == MemoryUsable || region.Length == 0)
                continue;

            const uint64_t region_end = region.Base + region.Length;
            if (bitmap_physical_address >= region.Base && bitmap_end <= region_end)
            {
                bitmap_is_reserved = true;
                break;
            }
        }
        if (!bitmap_is_reserved)
            return false;

        m_regions = regions;
        m_region_count = region_count;
        m_bitmap = static_cast<uint8_t*>(bitmap_virtual_address);
        m_bitmap_physical_address = bitmap_physical_address;
        m_bitmap_size = required_bitmap_size;
        m_total_pages = total_pages;

        // Start fully reserved; only explicit usable regions become free.
        for (uint64_t i = 0; i < m_bitmap_size; ++i)
            m_bitmap[i] = 0xFF;

        for (size_t i = 0; i < region_count; ++i)
        {
            const WINOS_MEMORY_REGION& region = regions[i];
            if (region.Type != MemoryUsable || region.Length == 0)
                continue;

            const uint64_t first_page = region.Base / PageSize;
            const uint64_t page_count = region.Length / PageSize;
            for (uint64_t page = 0; page < page_count; ++page)
                SetPageFree(first_page + page);
        }

        // The bitmap's physical backing must never be allocated.
        const uint64_t first_bitmap_page = bitmap_physical_address / PageSize;
        for (uint64_t page = 0; page < bitmap_pages; ++page)
            SetPageAllocated(first_bitmap_page + page);

        // Keep padding bits beyond the physical page count allocated.
        for (uint64_t page = total_pages; page < m_bitmap_size * 8; ++page)
            SetPageAllocated(page);

        m_initialized = true;
        return true;
    }

    bool PhysicalMemoryManager::AllocatePage(uint64_t* physical_address)
    {
        if (!m_initialized || physical_address == nullptr)
            return false;

        for (uint64_t page = 0; page < m_total_pages; ++page)
        {
            if (IsPageAllocated(page))
                continue;

            SetPageAllocated(page);
            *physical_address = page * PageSize;
            return true;
        }
        return false;
    }

    bool PhysicalMemoryManager::FreePage(uint64_t physical_address)
    {
        if (!m_initialized || (physical_address & (PageSize - 1)) != 0)
            return false;

        const uint64_t page = physical_address / PageSize;
        if (page >= m_total_pages || !IsPageAllocated(page) || !IsPageUsable(page))
            return false;

        SetPageFree(page);
        return true;
    }

    bool PhysicalMemoryManager::IsPageAllocated(uint64_t page_index) const
    {
        return (m_bitmap[page_index / 8] & (1u << (page_index % 8))) != 0;
    }

    void PhysicalMemoryManager::SetPageAllocated(uint64_t page_index)
    {
        m_bitmap[page_index / 8] |= static_cast<uint8_t>(1u << (page_index % 8));
    }

    void PhysicalMemoryManager::SetPageFree(uint64_t page_index)
    {
        m_bitmap[page_index / 8] &= static_cast<uint8_t>(~(1u << (page_index % 8)));
    }

    bool PhysicalMemoryManager::IsPageUsable(uint64_t page_index) const
    {
        const uint64_t address = page_index * PageSize;
        for (size_t i = 0; i < m_region_count; ++i)
        {
            const WINOS_MEMORY_REGION& region = m_regions[i];
            if (region.Type != MemoryUsable || region.Length == 0)
                continue;

            const uint64_t end = region.Base + region.Length;
            if (address >= region.Base && address < end)
                return true;
        }
        return false;
    }
}
