#include "PhysicalMemoryManager.h"

namespace WinOS::Memory
{
    namespace
    {
        constexpr uint32_t MemoryUsable = WINOS_MEMORY_USABLE;
        constexpr uint64_t MaxPhysicalPageAddress = 0x000FFFFFFFFFF000ULL;
    }

    bool PhysicalMemoryManager::Initialize(
        const WINOS_MEMORY_REGION* regions,
        size_t region_count,
        void* bitmap_virtual_address,
        uint64_t bitmap_physical_address,
        uint64_t bitmap_size)
    {
        m_initialized = false;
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

        if (highest_address == 0 || highest_address > MaxPhysicalPageAddress + PageSize)
            return false;

        const uint64_t total_pages = (highest_address + PageSize - 1) / PageSize;
        if (total_pages > UINT64_MAX - 7)
            return false;

        const uint64_t required_bitmap_size = (total_pages + 7) / 8;
        if (bitmap_size < required_bitmap_size)
            return false;

        // Validate that region ranges are page-aligned and non-overlapping.
        // A malformed map must not make reserved physical memory allocatable.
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

        m_bitmap = static_cast<uint8_t*>(bitmap_virtual_address);
        m_bitmap_physical_address = bitmap_physical_address;
        m_bitmap_size = required_bitmap_size;
        m_total_pages = total_pages;

        // Begin fully reserved. Only explicitly usable regions become free.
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

        // The bitmap's own backing pages are never available to callers.
        const uint64_t bitmap_pages = (required_bitmap_size + PageSize - 1) / PageSize;
        const uint64_t bitmap_first_page = bitmap_physical_address / PageSize;
        if (bitmap_first_page > total_pages ||
            bitmap_pages > total_pages - bitmap_first_page)
            return false;

        for (uint64_t page = 0; page < bitmap_pages; ++page)
            SetPageAllocated(bitmap_first_page + page);

        // Any padding bits beyond the final physical page remain allocated.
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
        if (page >= m_total_pages || IsPageAllocated(page) || !IsPageUsable(page))
            return false;

        // This page was already free: reject double-free.
        return false;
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
        // Initialization has already encoded the usable/reserved distinction.
        // A separate ownership bitmap is needed to safely validate frees.
        return page_index < m_total_pages;
    }
}
