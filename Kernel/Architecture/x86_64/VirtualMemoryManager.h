#pragma once

#include <stddef.h>
#include <stdint.h>
#include "../../Boot/WinOSBootProtocol.h"

namespace WinOS::Architecture::X86_64
{
    // 4 KiB x86-64 page-table entry flags accepted by MapPage.
    namespace PageFlags
    {
        constexpr uint64_t Present       = 1ULL << 0;
        constexpr uint64_t Writable      = 1ULL << 1;
        constexpr uint64_t User          = 1ULL << 2;
        constexpr uint64_t WriteThrough  = 1ULL << 3;
        constexpr uint64_t CacheDisable  = 1ULL << 4;
        constexpr uint64_t Accessed      = 1ULL << 5;
        constexpr uint64_t Dirty         = 1ULL << 6;
        constexpr uint64_t PageAttribute = 1ULL << 7;
        constexpr uint64_t Global        = 1ULL << 8;
        constexpr uint64_t NoExecute     = 1ULL << 63;
    }

    class VirtualMemoryManager
    {
    public:
        static constexpr uint64_t PageSize = 4096;

        bool Initialize(
            const WINOS_BOOT_INFO* boot_info,
            uint64_t physical_address_limit_exclusive);

        // Builds and validates a separate hierarchy, then activates it explicitly.
        bool BuildKernelOwnedAddressSpace();
        bool ValidateKernelOwnedAddressSpace();
        bool ActivateKernelOwnedAddressSpace();
        // Re-audits the active CR3 and proves every page-table page belongs to the kernel pool.
        bool ValidateActiveKernelOwnedAddressSpace() const;
        bool IsKernelOwnedAddressSpaceActive() const
        {
            return m_kernel_owned_active;
        }

        uint64_t GetKernelOwnedRootPhysicalAddress() const
        {
            return m_kernel_root_physical;
        }
        uint64_t GetKernelOwnedRecursiveMappingIndex() const
        {
            return m_kernel_recursive_index;
        }
        uint64_t GetKernelOwnedMappedPageCount() const
        {
            return m_kernel_owned_mapped_page_count;
        }

        bool MapPage(uint64_t virtual_address, uint64_t physical_address, uint64_t flags);
        bool UnmapPage(uint64_t virtual_address);
        // Atomically removes a contiguous virtual range only when every page maps
        // the corresponding contiguous physical page. Maximum: 1024 pages.
        // Does not release frames or reclaim intermediate page-table pages.
        bool UnmapRange(uint64_t virtual_base, uint64_t physical_base, uint64_t size);
        bool Translate(uint64_t virtual_address, uint64_t* physical_address) const;
        bool QueryPageFlags(uint64_t virtual_address, uint64_t* flags) const;
        // Returns effective Present/Writable/User/NoExecute permissions across all four levels.
        bool QueryEffectivePageFlags(uint64_t virtual_address, uint64_t* flags) const;

        bool IsInitialized() const { return m_initialized; }
        uint64_t GetRecursiveMappingIndex() const { return m_recursive_index; }
        uint64_t GetRootVirtualAddress() const
        {
            return reinterpret_cast<uint64_t>(m_root);
        }
        uint64_t GetPhysicalAddressLimit() const
        {
            return m_physical_address_limit_exclusive;
        }

    private:
        static constexpr uint64_t AddressMask = 0x000FFFFFFFFFF000ULL;
        static constexpr uint64_t EntryLargePage = 1ULL << 7;
        static constexpr uint64_t AllowedFlags =
            PageFlags::Present | PageFlags::Writable | PageFlags::User |
            PageFlags::WriteThrough | PageFlags::CacheDisable |
            PageFlags::Accessed | PageFlags::Dirty | PageFlags::PageAttribute |
            PageFlags::Global | PageFlags::NoExecute;

        uint64_t* m_root = nullptr;
        uint8_t* m_pool_virtual = nullptr;
        uint64_t m_pool_physical = 0;
        uint64_t m_pool_size = 0;
        uint64_t m_next_pool_offset = 0;
        uint64_t m_root_physical = 0;
        uint64_t m_physical_address_limit_exclusive = 0;
        uint16_t m_recursive_index = 0;
        bool m_initialized = false;

        // Candidate hierarchy state is retained for ownership tracking after activation.
        uint64_t* m_kernel_root = nullptr;
        uint64_t m_kernel_root_physical = 0;
        uint16_t m_kernel_recursive_index = 0;
        uint64_t m_kernel_owned_mapped_page_count = 0;
        bool m_kernel_owned_active = false;

        static bool IsCanonical(uint64_t address);
        static uint64_t MakeRecursiveAddress(
            uint16_t recursive_index,
            size_t pml4_index,
            size_t pdpt_index,
            size_t pd_index,
            unsigned target_level);
        static void InvalidatePage(uint64_t virtual_address);

        uint64_t* GetTable(uint64_t virtual_address, unsigned target_level) const;
        bool AllocateTable(uint64_t** table, uint64_t* physical_address);
        bool CloneTable(
            const uint64_t* source,
            uint64_t* destination,
            unsigned level,
            size_t pml4_index,
            size_t pdpt_index,
            size_t pd_index);
        bool CompareTables(
            const uint64_t* source,
            const uint64_t* destination,
            unsigned level,
            size_t pml4_index,
            size_t pdpt_index,
            size_t pd_index,
            uint64_t* mapped_page_count) const;
        bool EnsureTable(uint64_t* parent, size_t index, uint64_t virtual_address,
                         unsigned child_level, uint64_t parent_flags, uint64_t** child);
    };
}
