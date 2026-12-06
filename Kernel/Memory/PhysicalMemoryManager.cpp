#include "PhysicalMemoryManager.h"

namespace WinOS::Memory
{
    namespace
    {
        constexpr uint32_t MemoryUsable = WINOS_MEMORY_USABLE;
        constexpr uint32_t MemoryTypeMaximum = WINOS_MEMORY_BAD;

        bool IsCanonicalVirtualRange(uint64_t address, uint64_t size)
        {
            if (size == 0 || address > UINT64_MAX - (size - 1))
                return false;

            const uint64_t last_address = address + size - 1;
            const uint64_t first_upper = address >> 48;
            const uint64_t last_upper = last_address >> 48;
            const bool first_canonical =
                (address & (1ULL << 47)) ? first_upper == 0xFFFF : first_upper == 0;
            const bool last_canonical =
                (last_address & (1ULL << 47)) ? last_upper == 0xFFFF : last_upper == 0;

            return first_canonical && last_canonical &&
                first_upper == last_upper;
        }

        const WINOS_MEMORY_REGION& RegionAt(
            const uint8_t* regions,
            size_t stride,
            size_t index)
        {
            return *reinterpret_cast<const WINOS_MEMORY_REGION*>(
                regions + index * stride);
        }
    }

    bool PhysicalMemoryManager::Initialize(
        const WINOS_BOOT_INFO* boot_info,
        uint64_t physical_address_limit_exclusive)
    {
        m_initialized = false;

        if (boot_info == nullptr ||
            boot_info->Magic != WINOS_BOOT_PROTOCOL_MAGIC ||
            boot_info->Version != WINOS_BOOT_PROTOCOL_VERSION ||
            boot_info->HeaderSize < sizeof(WINOS_BOOT_INFO) ||
            boot_info->Flags != 0 ||
            boot_info->Reserved != 0 ||
            boot_info->MemoryMapAddress == 0 ||
            boot_info->MemoryMapCount == 0 ||
            boot_info->MemoryMapCount > static_cast<uint64_t>(SIZE_MAX))
            return false;

        const size_t region_stride = boot_info->MemoryMapEntrySize;
        if (region_stride < sizeof(WINOS_MEMORY_REGION) ||
            (region_stride % alignof(WINOS_MEMORY_REGION)) != 0 ||
            (boot_info->MemoryMapAddress % alignof(WINOS_MEMORY_REGION)) != 0)
            return false;

        const uint64_t region_count = boot_info->MemoryMapCount;
        if (region_count > UINT64_MAX / region_stride)
            return false;

        const uint64_t memory_map_bytes = region_count * region_stride;
        if (!IsCanonicalVirtualRange(
                boot_info->MemoryMapAddress, memory_map_bytes))
            return false;

        const WINOS_BOOTSTRAP_MEMORY& arena = boot_info->BootstrapMemory;
        if (arena.Size == 0 ||
            (arena.PhysicalAddress & (PageSize - 1)) != 0 ||
            (arena.VirtualAddress & (PageSize - 1)) != 0 ||
            arena.PhysicalAddress > UINT64_MAX - arena.Size ||
            arena.VirtualAddress > UINT64_MAX - arena.Size ||
            arena.BitmapOffset > arena.Size ||
            arena.BitmapSize == 0 ||
            arena.BitmapSize > arena.Size - arena.BitmapOffset ||
            (arena.BitmapOffset & (PageSize - 1)) != 0 ||
            arena.BitmapSize > UINT64_MAX - (PageSize - 1))
            return false;

        const uint64_t bitmap_backing_size =
            (arena.BitmapSize + PageSize - 1) & ~(PageSize - 1);
        if (bitmap_backing_size > arena.Size - arena.BitmapOffset)
            return false;

        const uint64_t bitmap_physical =
            arena.PhysicalAddress + arena.BitmapOffset;
        const uint64_t bitmap_virtual =
            arena.VirtualAddress + arena.BitmapOffset;

        if (bitmap_physical > UINT64_MAX - bitmap_backing_size ||
            !IsCanonicalVirtualRange(bitmap_virtual, bitmap_backing_size))
            return false;

        const auto* regions = reinterpret_cast<const WINOS_MEMORY_REGION*>(
            boot_info->MemoryMapAddress);
        return Initialize(
            regions,
            static_cast<size_t>(region_count),
            region_stride,
            reinterpret_cast<void*>(bitmap_virtual),
            bitmap_physical,
            arena.BitmapSize,
            physical_address_limit_exclusive);
    }

    bool PhysicalMemoryManager::Initialize(
        const WINOS_MEMORY_REGION* regions,
        size_t region_count,
        void* bitmap_virtual_address,
        uint64_t bitmap_physical_address,
        uint64_t bitmap_size,
        uint64_t physical_address_limit_exclusive)
    {
        return Initialize(
            regions,
            region_count,
            sizeof(WINOS_MEMORY_REGION),
            bitmap_virtual_address,
            bitmap_physical_address,
            bitmap_size,
            physical_address_limit_exclusive);
    }

    bool PhysicalMemoryManager::Initialize(
        const WINOS_MEMORY_REGION* regions,
        size_t region_count,
        size_t region_stride,
        void* bitmap_virtual_address,
        uint64_t bitmap_physical_address,
        uint64_t bitmap_size,
        uint64_t physical_address_limit_exclusive)
    {
        m_initialized = false;
        m_regions = nullptr;
        m_region_count = 0;
        m_region_stride = sizeof(WINOS_MEMORY_REGION);
        m_bitmap = nullptr;
        m_bitmap_physical_address = 0;
        m_bitmap_size = 0;
        m_total_pages = 0;

        if (regions == nullptr || region_count == 0 ||
            region_stride < sizeof(WINOS_MEMORY_REGION) ||
            (region_stride % alignof(WINOS_MEMORY_REGION)) != 0 ||
            region_count > SIZE_MAX / region_stride ||
            bitmap_virtual_address == nullptr ||
            (bitmap_physical_address & (PageSize - 1)) != 0 ||
            bitmap_size == 0 ||
            physical_address_limit_exclusive < PageSize ||
            (physical_address_limit_exclusive & (PageSize - 1)) != 0)
            return false;

        const auto* region_bytes = reinterpret_cast<const uint8_t*>(regions);
        const uintptr_t region_address = reinterpret_cast<uintptr_t>(regions);
        const size_t region_bytes_size = region_count * region_stride;
        if ((region_address % alignof(WINOS_MEMORY_REGION)) != 0 ||
            region_address > UINTPTR_MAX - region_bytes_size)
            return false;

        uint64_t highest_address = 0;
        for (size_t i = 0; i < region_count; ++i)
        {
            const WINOS_MEMORY_REGION& region =
                RegionAt(region_bytes, region_stride, i);

            if (region.Reserved != 0 || region.Attributes != 0 ||
                region.Type < WINOS_MEMORY_USABLE ||
                region.Type > MemoryTypeMaximum)
                return false;

            if (region.Length == 0)
                continue;
            if (region.Base > UINT64_MAX - region.Length)
                return false;

            const uint64_t end = region.Base + region.Length;
            if (end > highest_address)
                highest_address = end;
        }

        if (highest_address == 0 || highest_address > physical_address_limit_exclusive)
            return false;

        const uint64_t total_pages = (highest_address + PageSize - 1) / PageSize;
        if (total_pages > UINT64_MAX - 7)
            return false;

        const uint64_t required_bitmap_size = (total_pages + 7) / 8;
        const uintptr_t bitmap_address =
            reinterpret_cast<uintptr_t>(bitmap_virtual_address);
        if (bitmap_size < required_bitmap_size ||
            required_bitmap_size > SIZE_MAX ||
            !IsCanonicalVirtualRange(bitmap_address, required_bitmap_size))
            return false;

        // The producer's memory map must describe disjoint, page-aligned
        // regions. Reject ambiguity rather than risk freeing reserved memory.
        for (size_t i = 0; i < region_count; ++i)
        {
            const WINOS_MEMORY_REGION& current =
                RegionAt(region_bytes, region_stride, i);
            if (current.Length == 0)
                continue;
            if ((current.Base & (PageSize - 1)) != 0 ||
                (current.Length & (PageSize - 1)) != 0)
                return false;

            const uint64_t current_end = current.Base + current.Length;
            for (size_t j = i + 1; j < region_count; ++j)
            {
                const WINOS_MEMORY_REGION& other =
                    RegionAt(region_bytes, region_stride, j);
                if (other.Length == 0)
                    continue;

                const uint64_t other_end = other.Base + other.Length;
                if (current.Base < other_end && other.Base < current_end)
                    return false;
            }
        }

        const uint64_t bitmap_pages =
            (required_bitmap_size + PageSize - 1) / PageSize;
        if (bitmap_physical_address >= physical_address_limit_exclusive ||
            bitmap_pages >
                (physical_address_limit_exclusive - bitmap_physical_address) / PageSize)
            return false;

        const uint64_t bitmap_end = bitmap_physical_address + bitmap_pages * PageSize;

        /*
         * The bitmap backing may cross adjacent memory-map entries when the
         * producer splits an allocation by memory type or resource boundary.
         * Require continuous coverage by non-USABLE entries, but do not
         * require the entire backing range to fit inside one entry.
         *
         * Region overlap was rejected above, so at most one entry can cover
         * the current cursor. The map need not be sorted.
         */
        uint64_t bitmap_cursor = bitmap_physical_address;
        while (bitmap_cursor < bitmap_end)
        {
            const WINOS_MEMORY_REGION* covering_region = nullptr;
            uint64_t covering_region_end = 0;

            for (size_t i = 0; i < region_count; ++i)
            {
                const WINOS_MEMORY_REGION& region =
                    RegionAt(region_bytes, region_stride, i);
                if (region.Length == 0)
                    continue;

                const uint64_t region_end = region.Base + region.Length;
                if (region.Base <= bitmap_cursor &&
                    bitmap_cursor < region_end)
                {
                    covering_region = &region;
                    covering_region_end = region_end;
                    break;
                }
            }

            if (covering_region == nullptr ||
                covering_region->Type == MemoryUsable)
                return false;

            bitmap_cursor = covering_region_end < bitmap_end
                ? covering_region_end
                : bitmap_end;
        }

        m_regions = region_bytes;
        m_region_count = region_count;
        m_region_stride = region_stride;
        m_bitmap = static_cast<uint8_t*>(bitmap_virtual_address);
        m_bitmap_physical_address = bitmap_physical_address;
        m_bitmap_size = required_bitmap_size;
        m_total_pages = total_pages;

        // Start fully reserved; only explicitly usable regions become free.
        for (uint64_t i = 0; i < m_bitmap_size; ++i)
            m_bitmap[i] = 0xFF;

        for (size_t i = 0; i < region_count; ++i)
        {
            const WINOS_MEMORY_REGION& region =
                RegionAt(region_bytes, region_stride, i);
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

    const WINOS_MEMORY_REGION& PhysicalMemoryManager::GetRegion(size_t index) const
    {
        return RegionAt(m_regions, m_region_stride, index);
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
            const WINOS_MEMORY_REGION& region = GetRegion(i);
            if (region.Type != MemoryUsable || region.Length == 0)
                continue;

            const uint64_t end = region.Base + region.Length;
            if (address >= region.Base && address < end)
                return true;
        }
        return false;
    }
}
