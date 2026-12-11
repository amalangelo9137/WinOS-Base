#include "VirtualMemoryManager.h"

#include <intrin.h>

namespace WinOS::Architecture::X86_64
{
    namespace
    {
        constexpr uint64_t CanonicalAddressMask = 0x0000FFFFFFFFFFFFULL;
        constexpr uint64_t AddressSignBit = 1ULL << 47;
        constexpr uint64_t PageIndexMask = 0x1FFULL;
        constexpr uint64_t PoolAlignmentMask = VirtualMemoryManager::PageSize - 1;

        __declspec(noinline) uint64_t GetUnmapRangeContinuationAddress()
        {
            return reinterpret_cast<uint64_t>(_ReturnAddress());
        }
    }

    bool VirtualMemoryManager::IsCanonical(uint64_t address)
    {
        const uint64_t upper = address >> 48;
        return (address & AddressSignBit) ? upper == 0xFFFF : upper == 0;
    }

    uint64_t VirtualMemoryManager::MakeRecursiveAddress(
        uint16_t recursive_index,
        size_t pml4_index,
        size_t pdpt_index,
        size_t pd_index,
        unsigned target_level)
    {
        uint64_t address = 0;
        switch (target_level)
        {
        case 2: // PDPT: [R, R, R, PML4]
            address = (static_cast<uint64_t>(recursive_index) << 39) |
                      (static_cast<uint64_t>(recursive_index) << 30) |
                      (static_cast<uint64_t>(recursive_index) << 21) |
                      (static_cast<uint64_t>(pml4_index) << 12);
            break;
        case 1: // PD: [R, R, PML4, PDPT]
            address = (static_cast<uint64_t>(recursive_index) << 39) |
                      (static_cast<uint64_t>(recursive_index) << 30) |
                      (static_cast<uint64_t>(pml4_index) << 21) |
                      (static_cast<uint64_t>(pdpt_index) << 12);
            break;
        case 0: // PT: [R, PML4, PDPT, PD]
            address = (static_cast<uint64_t>(recursive_index) << 39) |
                      (static_cast<uint64_t>(pml4_index) << 30) |
                      (static_cast<uint64_t>(pdpt_index) << 21) |
                      (static_cast<uint64_t>(pd_index) << 12);
            break;
        default:
            return 0;
        }

        if (address & AddressSignBit)
            address |= ~CanonicalAddressMask;
        return address;
    }

    void VirtualMemoryManager::InvalidatePage(uint64_t virtual_address)
    {
        __invlpg(reinterpret_cast<void*>(virtual_address));
    }

    bool VirtualMemoryManager::Initialize(
        const WINOS_BOOT_INFO* boot_info,
        uint64_t physical_address_limit_exclusive)
    {
        m_initialized = false;
        m_root = nullptr;
        m_pool_virtual = nullptr;
        m_pool_physical = 0;
        m_pool_size = 0;
        m_next_pool_offset = 0;
        m_root_physical = 0;
        m_physical_address_limit_exclusive = 0;
        m_recursive_index = 0;
        m_kernel_root = nullptr;
        m_kernel_root_physical = 0;
        m_kernel_recursive_index = 0;
        m_kernel_owned_mapped_page_count = 0;
        m_kernel_owned_active = false;

        if (physical_address_limit_exclusive < (1ULL << 36) ||
            physical_address_limit_exclusive > (1ULL << 52) ||
            (physical_address_limit_exclusive & (PageSize - 1)) != 0 ||
            (physical_address_limit_exclusive &
                (physical_address_limit_exclusive - 1)) != 0 ||
            boot_info == nullptr ||
            boot_info->Magic != WINOS_BOOT_PROTOCOL_MAGIC ||
            boot_info->Version != WINOS_BOOT_PROTOCOL_VERSION ||
            boot_info->HeaderSize < sizeof(WINOS_BOOT_INFO) ||
            boot_info->Architecture != WINOS_BOOT_ARCH_X86_64 ||
            boot_info->ArchitectureDataAddress == 0 ||
            boot_info->ArchitectureDataSize < sizeof(WINOS_BOOT_X86_64_STATE))
            return false;

        const auto* state = reinterpret_cast<const WINOS_BOOT_X86_64_STATE*>(
            boot_info->ArchitectureDataAddress);
        const auto& arena = boot_info->BootstrapMemory;

        if (state->Flags != 0 ||
            state->RecursiveMappingIndex == 0 ||
            state->RecursiveMappingIndex > 511 ||
            (state->PageTableRootPhysicalAddress & PoolAlignmentMask) != 0 ||
            (state->PageTableRootVirtualAddress & PoolAlignmentMask) != 0 ||
            (arena.PhysicalAddress & PoolAlignmentMask) != 0 ||
            (arena.VirtualAddress & PoolAlignmentMask) != 0 ||
            (arena.PageTablePoolOffset & PoolAlignmentMask) != 0 ||
            (arena.PageTablePoolSize & PoolAlignmentMask) != 0 ||
            arena.Size == 0 ||
            arena.PhysicalAddress > UINT64_MAX - arena.Size ||
            arena.VirtualAddress > UINT64_MAX - arena.Size ||
            !IsCanonical(arena.VirtualAddress) ||
            !IsCanonical(arena.VirtualAddress + arena.Size - 1) ||
            (arena.VirtualAddress >> 48) !=
                ((arena.VirtualAddress + arena.Size - 1) >> 48) ||
            state->StackSize == 0 ||
            state->StackBase > UINT64_MAX - state->StackSize ||
            state->KernelStackBase == 0 ||
            state->KernelStackSize < PageSize ||
            (state->KernelStackBase & PoolAlignmentMask) != 0 ||
            (state->KernelStackSize & PoolAlignmentMask) != 0 ||
            state->KernelStackBase > UINT64_MAX - state->KernelStackSize ||
            !IsCanonical(state->StackBase) ||
            !IsCanonical(state->StackBase + state->StackSize - 1) ||
            !IsCanonical(state->KernelStackBase) ||
            !IsCanonical(state->KernelStackBase + state->KernelStackSize - 1) ||
            (state->KernelStackBase >> 48) !=
                ((state->KernelStackBase + state->KernelStackSize - 1) >> 48) ||
            (state->StackBase >> 48) !=
                ((state->StackBase + state->StackSize - 1) >> 48) ||
            !IsCanonical(state->PageTableRootVirtualAddress) ||
            arena.BitmapSize == 0 ||
            arena.BitmapOffset > arena.Size ||
            arena.BitmapSize > UINT64_MAX - (PageSize - 1) ||
            arena.PageTablePoolOffset > arena.Size ||
            arena.PageTablePoolSize > arena.Size - arena.PageTablePoolOffset ||
            arena.PageTablePoolSize < PageSize)
            return false;

        const uint64_t bitmap_backing_size =
            (arena.BitmapSize + PageSize - 1) & ~(PageSize - 1);
        if (bitmap_backing_size > arena.Size - arena.BitmapOffset)
            return false;

        const uint64_t bitmap_end_offset =
            arena.BitmapOffset + bitmap_backing_size;
        const uint64_t pool_end_offset =
            arena.PageTablePoolOffset + arena.PageTablePoolSize;
        if (arena.BitmapOffset < pool_end_offset &&
            arena.PageTablePoolOffset < bitmap_end_offset)
            return false;

        const uint64_t pool_physical = arena.PhysicalAddress + arena.PageTablePoolOffset;
        const uint64_t pool_virtual = arena.VirtualAddress + arena.PageTablePoolOffset;
        const uint64_t root_physical = state->PageTableRootPhysicalAddress;
        const uint64_t pool_end = pool_physical + arena.PageTablePoolSize;

        if ((pool_physical & ~AddressMask) != 0 ||
            ((pool_end - PageSize) & ~AddressMask) != 0 ||
            pool_physical >= physical_address_limit_exclusive ||
            pool_end > physical_address_limit_exclusive ||
            (root_physical & ~AddressMask) != 0 ||
            root_physical < pool_physical ||
            root_physical > pool_end - PageSize ||
            state->PageTableRootVirtualAddress !=
                pool_virtual + (root_physical - pool_physical))
            return false;

        // The protocol assigns the pool to the loader's root table and to
        // unused pages available for future page-table levels. The root page
        // itself is skipped by the allocator below.
        auto* root = reinterpret_cast<uint64_t*>(
            state->PageTableRootVirtualAddress);
        const uint64_t recursive_entry = root[state->RecursiveMappingIndex];
        if ((recursive_entry & PageFlags::Present) == 0 ||
            (recursive_entry & PageFlags::Writable) == 0 ||
            (recursive_entry & PageFlags::NoExecute) == 0 ||
            (recursive_entry & EntryLargePage) != 0 ||
            (recursive_entry & AddressMask) != root_physical)
            return false;

        volatile uint8_t stack_marker = 0;
        const uint64_t current_stack_address =
            reinterpret_cast<uint64_t>(&stack_marker);
        if (current_stack_address < state->KernelStackBase ||
            current_stack_address >= state->KernelStackBase + state->KernelStackSize)
            return false;

        m_pool_virtual = reinterpret_cast<uint8_t*>(pool_virtual);
        m_pool_physical = pool_physical;
        m_pool_size = arena.PageTablePoolSize;
        m_root_physical = root_physical;
        m_physical_address_limit_exclusive = physical_address_limit_exclusive;
        m_root = root;
        m_recursive_index = static_cast<uint16_t>(state->RecursiveMappingIndex);
        m_next_pool_offset = 0;
        m_initialized = true;
        return true;
    }


    bool VirtualMemoryManager::CloneTable(
        const uint64_t* source,
        uint64_t* destination,
        unsigned level,
        size_t pml4_index,
        size_t pdpt_index,
        size_t pd_index)
    {
        if (source == nullptr || destination == nullptr || level > 3)
            return false;

        for (size_t index = 0; index < 512; ++index)
        {
            // The source recursive entry is an address-space implementation
            // detail, not a mapping to reproduce in the candidate hierarchy.
            if (level == 3 && index == m_recursive_index)
                continue;

            const uint64_t entry = source[index];
            if ((entry & PageFlags::Present) == 0)
            {
                destination[index] = entry;
                continue;
            }

            // At PT level bit 7 is PAT, not a large-page marker.
            if (level == 0)
            {
                destination[index] = entry;
                continue;
            }

            // This builder deliberately supports the existing 4 KiB-only
            // hierarchy. Do not reinterpret 1 GiB or 2 MiB mappings.
            if ((entry & EntryLargePage) != 0)
                return false;

            size_t child_pml4 = pml4_index;
            size_t child_pdpt = pdpt_index;
            size_t child_pd = pd_index;
            if (level == 3)
                child_pml4 = index;
            else if (level == 2)
                child_pdpt = index;
            else
                child_pd = index;

            const uint64_t source_child_address = MakeRecursiveAddress(
                m_recursive_index,
                child_pml4,
                child_pdpt,
                child_pd,
                level - 1);
            if (source_child_address == 0)
                return false;

            auto* source_child =
                reinterpret_cast<const uint64_t*>(source_child_address);
            uint64_t* destination_child = nullptr;
            uint64_t destination_child_physical = 0;
            if (!AllocateTable(&destination_child, &destination_child_physical))
                return false;

            // Preserve every non-address bit, including effective permissions,
            // cache policy, accessed state and NX.
            destination[index] =
                (entry & ~AddressMask) |
                (destination_child_physical & AddressMask);

            if (!CloneTable(
                source_child,
                destination_child,
                level - 1,
                child_pml4,
                child_pdpt,
                child_pd))
                return false;
        }

        return true;
    }

    bool VirtualMemoryManager::CompareTables(
        const uint64_t* source,
        const uint64_t* destination,
        unsigned level,
        size_t pml4_index,
        size_t pdpt_index,
        size_t pd_index,
        uint64_t* mapped_page_count) const
    {
        if (source == nullptr || destination == nullptr ||
            mapped_page_count == nullptr || level > 3)
            return false;

        for (size_t index = 0; index < 512; ++index)
        {
            // Ignore the old and new recursive slots; they intentionally differ.
            if (level == 3 &&
                (index == m_recursive_index ||
                 index == m_kernel_recursive_index))
                continue;

            const uint64_t source_entry = source[index];
            const uint64_t destination_entry = destination[index];
            const bool source_present =
                (source_entry & PageFlags::Present) != 0;
            const bool destination_present =
                (destination_entry & PageFlags::Present) != 0;

            if (source_present != destination_present)
                return false;

            if (!source_present)
            {
                if (source_entry != destination_entry)
                    return false;
                continue;
            }

            if (level == 0)
            {
                // Leaf entries must match in all mapping-policy bits. This
                // preserves framebuffer cache policy and per-page permissions.
                // Hardware may set Accessed and Dirty independently in
                // either hierarchy while the kernel continues executing. They
                // are not mapping-policy differences and must not fail cloning.
                constexpr uint64_t HardwareUpdatedLeafBits =
                    (1ULL << 5) | (1ULL << 6);
                if (((source_entry ^ destination_entry) &
                     ~HardwareUpdatedLeafBits) != 0 ||
                    *mapped_page_count == UINT64_MAX)
                    return false;
                ++(*mapped_page_count);
                continue;
            }

            if ((source_entry & EntryLargePage) != 0 ||
                (destination_entry & EntryLargePage) != 0 ||
                ((source_entry & ~(AddressMask | (1ULL << 5))) !=
                 (destination_entry & ~(AddressMask | (1ULL << 5)))))
                return false;

            size_t child_pml4 = pml4_index;
            size_t child_pdpt = pdpt_index;
            size_t child_pd = pd_index;
            if (level == 3)
                child_pml4 = index;
            else if (level == 2)
                child_pdpt = index;
            else
                child_pd = index;

            const uint64_t source_child_address = MakeRecursiveAddress(
                m_recursive_index,
                child_pml4,
                child_pdpt,
                child_pd,
                level - 1);
            if (source_child_address == 0)
                return false;

            const uint64_t destination_child_physical =
                destination_entry & AddressMask;
            if (destination_child_physical < m_pool_physical)
                return false;

            const uint64_t destination_child_offset =
                destination_child_physical - m_pool_physical;
            if ((destination_child_offset & (PageSize - 1)) != 0 ||
                destination_child_offset > m_pool_size - PageSize)
                return false;

            const auto* source_child =
                reinterpret_cast<const uint64_t*>(source_child_address);
            const auto* destination_child =
                reinterpret_cast<const uint64_t*>(
                    m_pool_virtual + destination_child_offset);

            if (!CompareTables(
                source_child,
                destination_child,
                level - 1,
                child_pml4,
                child_pdpt,
                child_pd,
                mapped_page_count))
                return false;
        }

        return true;
    }

    bool VirtualMemoryManager::BuildKernelOwnedAddressSpace()
    {
        if (!m_initialized || m_kernel_root != nullptr)
            return false;

        uint64_t* candidate_root = nullptr;
        uint64_t candidate_root_physical = 0;
        if (!AllocateTable(&candidate_root, &candidate_root_physical))
            return false;

        // Deep-copy every live table. Sharing lower-level provider tables would
        // leave the kernel's address space dependent on boot-provider storage.
        if (!CloneTable(m_root, candidate_root, 3, 0, 0, 0))
            return false;

        uint16_t candidate_recursive_index = 0;
        bool recursive_slot_found = false;
        for (uint16_t index = 1; index <= 511; ++index)
        {
            if (index == m_recursive_index || candidate_root[index] != 0)
                continue;

            candidate_recursive_index = index;
            recursive_slot_found = true;
            break;
        }

        if (!recursive_slot_found)
            return false;

        candidate_root[candidate_recursive_index] =
            (candidate_root_physical & AddressMask) |
            PageFlags::Present |
            PageFlags::Writable |
            PageFlags::NoExecute;

        m_kernel_root = candidate_root;
        m_kernel_root_physical = candidate_root_physical;
        m_kernel_recursive_index = candidate_recursive_index;
        m_kernel_owned_mapped_page_count = 0;
        return true;
    }

    bool VirtualMemoryManager::ValidateKernelOwnedAddressSpace()
    {
        if (!m_initialized || m_kernel_root == nullptr ||
            m_kernel_root_physical == 0 ||
            m_kernel_recursive_index == 0 ||
            m_kernel_recursive_index > 511 ||
            m_kernel_recursive_index == m_recursive_index)
            return false;

        const uint64_t expected_recursive_entry =
            (m_kernel_root_physical & AddressMask) |
            PageFlags::Present |
            PageFlags::Writable |
            PageFlags::NoExecute;
        if (m_kernel_root[m_kernel_recursive_index] !=
            expected_recursive_entry)
            return false;

        uint64_t mapped_page_count = 0;
        if (!CompareTables(
            m_root,
            m_kernel_root,
            3,
            0,
            0,
            0,
            &mapped_page_count) ||
            mapped_page_count == 0)
            return false;

        m_kernel_owned_mapped_page_count = mapped_page_count;
        return true;
    }

    bool VirtualMemoryManager::ActivateKernelOwnedAddressSpace()
    {
        constexpr uint64_t Cr4PageGlobalEnable = 1ULL << 7;
        constexpr uint64_t Cr4La57 = 1ULL << 12;
        constexpr uint64_t Cr4Pcide = 1ULL << 17;

        if (!m_initialized || m_kernel_root == nullptr ||
            m_kernel_root_physical == 0 ||
            m_kernel_recursive_index == 0 ||
            m_kernel_recursive_index > 511 ||
            m_kernel_owned_mapped_page_count == 0 ||
            m_kernel_owned_active ||
            m_root_physical == m_kernel_root_physical ||
            (__readcr3() & AddressMask) != m_root_physical)
            return false;

        // The current implementation deliberately supports four-level paging
        // without PCIDs. Refuse to switch if the CPU state has drifted.
        const uint64_t cr4 = __readcr4();
        if ((cr4 & (Cr4La57 | Cr4Pcide)) != 0)
            return false;

        const uint64_t expected_recursive_entry =
            (m_kernel_root_physical & AddressMask) |
            PageFlags::Present |
            PageFlags::Writable |
            PageFlags::NoExecute;
        if (m_kernel_root[m_kernel_recursive_index] !=
            expected_recursive_entry)
            return false;

        // All mappings, including this function and its current stack, were
        // cloned and validated before this point. Keep interrupts disabled
        // across the root change and flush global translations when enabled.
        _disable();
        if ((cr4 & Cr4PageGlobalEnable) != 0)
            __writecr4(cr4 & ~Cr4PageGlobalEnable);

        __writecr3(m_kernel_root_physical);

        if ((cr4 & Cr4PageGlobalEnable) != 0)
            __writecr4(cr4);

        if ((__readcr3() & AddressMask) != m_kernel_root_physical)
            return false;

        // From here onward the candidate hierarchy is the active authority.
        // Its bootstrap-pool mappings preserve the allocator's backing memory.
        m_root = m_kernel_root;
        m_root_physical = m_kernel_root_physical;
        m_recursive_index = m_kernel_recursive_index;
        m_kernel_owned_active = true;
        return true;
    }

    bool VirtualMemoryManager::ValidateActiveKernelOwnedAddressSpace() const
    {
        constexpr uint64_t Cr4La57 = 1ULL << 12;
        constexpr uint64_t Cr4Pcide = 1ULL << 17;

        if (!m_initialized || !m_kernel_owned_active ||
            m_root == nullptr || m_kernel_root == nullptr ||
            m_root != m_kernel_root ||
            m_root_physical == 0 ||
            m_root_physical != m_kernel_root_physical ||
            m_recursive_index == 0 ||
            m_recursive_index > 511 ||
            m_recursive_index != m_kernel_recursive_index ||
            m_pool_virtual == nullptr ||
            m_pool_size < PageSize ||
            (__readcr3() & AddressMask) != m_root_physical ||
            (__readcr4() & (Cr4La57 | Cr4Pcide)) != 0)
            return false;

        // The active root itself must be a page owned by the kernel's pool,
        // and its virtual pointer must be the corresponding pool alias.
        if ((m_root_physical & (PageSize - 1)) != 0 ||
            m_root_physical < m_pool_physical)
            return false;

        const uint64_t root_offset = m_root_physical - m_pool_physical;
        if ((root_offset & (PageSize - 1)) != 0 ||
            root_offset > m_pool_size - PageSize ||
            reinterpret_cast<uint64_t>(m_root) !=
                reinterpret_cast<uint64_t>(m_pool_virtual + root_offset))
            return false;

        const uint64_t expected_recursive_entry =
            (m_root_physical & AddressMask) |
            PageFlags::Present |
            PageFlags::Writable |
            PageFlags::NoExecute;
        if (m_root[m_recursive_index] != expected_recursive_entry)
            return false;

        // Re-walk the active tree through its live recursive aliases. Passing
        // the same tree as source and destination makes CompareTables enforce
        // the pool-backing rule for every present intermediate table page.
        uint64_t mapped_page_count = 0;
        if (!CompareTables(m_root, m_root, 3, 0, 0, 0,
                &mapped_page_count) ||
            mapped_page_count == 0 ||
            mapped_page_count != m_kernel_owned_mapped_page_count)
            return false;

        return true;
    }

    uint64_t* VirtualMemoryManager::GetTable(
        uint64_t virtual_address,
        unsigned target_level) const
    {
        const size_t pml4 = (virtual_address >> 39) & PageIndexMask;
        const size_t pdpt = (virtual_address >> 30) & PageIndexMask;
        const size_t pd = (virtual_address >> 21) & PageIndexMask;

        if (target_level == 3)
            return m_root;

        const uint64_t recursive_address = MakeRecursiveAddress(
            m_recursive_index, pml4, pdpt, pd, target_level);
        if (recursive_address == 0)
            return nullptr;

        return reinterpret_cast<uint64_t*>(recursive_address);
    }

    bool VirtualMemoryManager::AllocateTable(
        uint64_t** table,
        uint64_t* physical_address)
    {
        if (table == nullptr || physical_address == nullptr)
            return false;

        while (m_next_pool_offset <= m_pool_size - PageSize)
        {
            const uint64_t offset = m_next_pool_offset;
            m_next_pool_offset += PageSize;
            const uint64_t candidate_physical = m_pool_physical + offset;

            if (candidate_physical == m_root_physical)
                continue;

            auto* candidate = reinterpret_cast<uint64_t*>(m_pool_virtual + offset);
            for (size_t i = 0; i < 512; ++i)
                candidate[i] = 0;

            *table = candidate;
            *physical_address = candidate_physical;
            return true;
        }

        return false;
    }

    bool VirtualMemoryManager::EnsureTable(
        uint64_t* parent,
        size_t index,
        uint64_t virtual_address,
        unsigned child_level,
        uint64_t parent_flags,
        uint64_t** child)
    {
        if (parent == nullptr || child == nullptr || index > 511)
            return false;

        const uint64_t required_parent_flags =
            parent_flags & (PageFlags::Writable | PageFlags::User);
        const bool mapping_is_executable =
            (parent_flags & PageFlags::NoExecute) == 0;
        uint64_t entry = parent[index];
        if (entry & PageFlags::Present)
        {
            // Large pages and reserved PML4 large-page bits are unsupported.
            if (entry & EntryLargePage)
                return false;

            // Parent NX is inherited by every leaf below this entry. Do not
            // silently clear it: that would broaden execution permissions for
            // sibling mappings. Refuse executable mappings in an NX subtree.
            if (mapping_is_executable && (entry & PageFlags::NoExecute))
                return false;

            // Existing hierarchy permissions are authoritative. Promoting
            // Writable/User here could activate dormant permission bits in
            // descendant leaves, changing access to mappings unrelated to this
            // request. Fail closed instead of widening an existing subtree.
            if ((entry & required_parent_flags) != required_parent_flags)
                return false;

            *child = GetTable(virtual_address, child_level);
            return *child != nullptr;
        }

        uint64_t* new_table = nullptr;
        uint64_t new_table_physical = 0;
        if (!AllocateTable(&new_table, &new_table_physical))
            return false;

        parent[index] = (new_table_physical & AddressMask) |
                        PageFlags::Present | required_parent_flags;

        const uint64_t recursive_address = MakeRecursiveAddress(
            m_recursive_index,
            (virtual_address >> 39) & PageIndexMask,
            (virtual_address >> 30) & PageIndexMask,
            (virtual_address >> 21) & PageIndexMask,
            child_level);
        if (recursive_address != 0)
            InvalidatePage(recursive_address);

        *child = new_table;
        return true;
    }

    bool VirtualMemoryManager::MapPage(
        uint64_t virtual_address,
        uint64_t physical_address,
        uint64_t flags)
    {
        if (!m_initialized || !IsCanonical(virtual_address) ||
            (virtual_address & PoolAlignmentMask) != 0 ||
            (physical_address & PoolAlignmentMask) != 0 ||
            (physical_address & ~AddressMask) != 0 ||
            physical_address >= m_physical_address_limit_exclusive ||
            (flags & ~AllowedFlags) != 0 ||
            (flags & PageFlags::Present) == 0 ||
            ((flags & PageFlags::Writable) != 0 &&
             (flags & PageFlags::NoExecute) == 0))
            return false;

        const size_t pml4 = (virtual_address >> 39) & PageIndexMask;
        const size_t pdpt = (virtual_address >> 30) & PageIndexMask;
        const size_t pd = (virtual_address >> 21) & PageIndexMask;
        const size_t pt = (virtual_address >> 12) & PageIndexMask;
        if (pml4 == m_recursive_index)
            return false;

        // Reject an existing leaf before EnsureTable can promote permissions
        // on any ancestor. A failed duplicate request must be side-effect free.
        const uint64_t existing_pml4_entry = m_root[pml4];
        if (existing_pml4_entry & PageFlags::Present)
        {
            if (existing_pml4_entry & EntryLargePage)
                return false;

            const uint64_t* existing_pdpt_table =
                GetTable(virtual_address, 2);
            if (existing_pdpt_table == nullptr)
                return false;

            const uint64_t existing_pdpt_entry =
                existing_pdpt_table[pdpt];
            if (existing_pdpt_entry & PageFlags::Present)
            {
                if (existing_pdpt_entry & EntryLargePage)
                    return false;

                const uint64_t* existing_pd_table =
                    GetTable(virtual_address, 1);
                if (existing_pd_table == nullptr)
                    return false;

                const uint64_t existing_pd_entry = existing_pd_table[pd];
                if (existing_pd_entry & PageFlags::Present)
                {
                    if (existing_pd_entry & EntryLargePage)
                        return false;

                    const uint64_t* existing_pt_table =
                        GetTable(virtual_address, 0);
                    if (existing_pt_table == nullptr ||
                        (existing_pt_table[pt] & PageFlags::Present))
                        return false;
                }
            }
        }

        // Existing parent permissions are never widened by MapPage.
        // Require Writable/User only when the requested leaf needs them.
        // NX is inherited and may be added only to newly-created levels.
        const uint64_t parent_flags =
            flags & (PageFlags::Writable | PageFlags::User |
                     PageFlags::NoExecute);

        uint64_t* pdpt_table = nullptr;
        if (!EnsureTable(m_root, pml4, virtual_address, 2,
                         parent_flags, &pdpt_table))
            return false;

        uint64_t* pd_table = nullptr;
        if (!EnsureTable(pdpt_table, pdpt, virtual_address, 1,
                         parent_flags, &pd_table))
            return false;

        uint64_t* pt_table = nullptr;
        if (!EnsureTable(pd_table, pd, virtual_address, 0,
                         parent_flags, &pt_table))
            return false;

        if (pt_table[pt] & PageFlags::Present)
            return false;

        pt_table[pt] = (physical_address & AddressMask) | flags;
        InvalidatePage(virtual_address);
        return true;
    }

    bool VirtualMemoryManager::UnmapPage(uint64_t virtual_address)
    {
        if (!m_initialized || !IsCanonical(virtual_address) ||
            (virtual_address & PoolAlignmentMask) != 0)
            return false;

        const size_t pml4 = (virtual_address >> 39) & PageIndexMask;
        const size_t pdpt = (virtual_address >> 30) & PageIndexMask;
        const size_t pd = (virtual_address >> 21) & PageIndexMask;
        const size_t pt = (virtual_address >> 12) & PageIndexMask;
        if (pml4 == m_recursive_index)
            return false;

        if ((m_root[pml4] & PageFlags::Present) == 0 ||
            (m_root[pml4] & EntryLargePage) != 0)
            return false;

        const uint64_t* pdpt_table = GetTable(virtual_address, 2);
        if (pdpt_table == nullptr ||
            (pdpt_table[pdpt] & PageFlags::Present) == 0 ||
            (pdpt_table[pdpt] & EntryLargePage) != 0)
            return false;

        const uint64_t* pd_table = GetTable(virtual_address, 1);
        if (pd_table == nullptr ||
            (pd_table[pd] & PageFlags::Present) == 0 ||
            (pd_table[pd] & EntryLargePage) != 0)
            return false;

        uint64_t* pt_table = GetTable(virtual_address, 0);
        if (pt_table == nullptr || (pt_table[pt] & PageFlags::Present) == 0)
            return false;

        pt_table[pt] = 0;
        InvalidatePage(virtual_address);
        return true;
    }

    bool VirtualMemoryManager::UnmapRange(
        uint64_t virtual_base,
        uint64_t physical_base,
        uint64_t size)
    {
        constexpr uint64_t MaximumUnmapPages = 1024;
        constexpr uint64_t Cr4La57 = 1ULL << 12;
        constexpr uint64_t Cr4Pcide = 1ULL << 17;
        if (!m_initialized ||
            (__readcr3() & AddressMask) != m_root_physical ||
            (__readcr4() & (Cr4La57 | Cr4Pcide)) != 0 ||
            virtual_base == 0 || size == 0 ||
            (virtual_base & PoolAlignmentMask) != 0 ||
            (physical_base & PoolAlignmentMask) != 0 ||
            (size & PoolAlignmentMask) != 0 ||
            size / PageSize > MaximumUnmapPages ||
            virtual_base > UINT64_MAX - size ||
            physical_base > UINT64_MAX - size)
            return false;

        const uint64_t virtual_end = virtual_base + size;
        const uint64_t physical_end = physical_base + size;
        const uint64_t virtual_last = virtual_end - PageSize;
        const uint64_t physical_last = physical_end - PageSize;

        if (!IsCanonical(virtual_base) || !IsCanonical(virtual_last) ||
            (virtual_base >> 48) != (virtual_last >> 48) ||
            (physical_end > m_physical_address_limit_exclusive) ||
            (physical_last & ~AddressMask) != 0)
            return false;

        // The active page-table pool is both backing storage and live paging
        // structures. It must never be removed by this general range primitive.
        const uint64_t pool_virtual =
            reinterpret_cast<uint64_t>(m_pool_virtual);
        const uint64_t pool_virtual_end = pool_virtual + m_pool_size;
        const uint64_t pool_physical_end = m_pool_physical + m_pool_size;
        if ((virtual_base < pool_virtual_end &&
             pool_virtual < virtual_end) ||
            (physical_base < pool_physical_end &&
             m_pool_physical < physical_end))
            return false;

        // Refuse to remove the current stack page or the caller's continuation.
        // Callers remain responsible for proving that no other code/data
        // references the target range before requesting its removal.
        volatile uint8_t stack_marker = 0;
        const uint64_t stack_address =
            reinterpret_cast<uint64_t>(&stack_marker);
        const uint64_t caller_return_address =
            reinterpret_cast<uint64_t>(_ReturnAddress());
        // Also protect the instruction stream inside UnmapRange itself. The
        // no-inline helper returns to a continuation within this method.
        const uint64_t method_continuation =
            GetUnmapRangeContinuationAddress();
        if ((stack_address >= virtual_base && stack_address < virtual_end) ||
            (caller_return_address >= virtual_base &&
             caller_return_address < virtual_end) ||
            (method_continuation >= virtual_base &&
             method_continuation < virtual_end))
            return false;

        // This VMM is currently an early single-core, externally serialized
        // component. Disable local interrupts so an interrupt handler cannot
        // observe or mutate a partially processed range. Preserve the caller's
        // original IF state exactly.
        const uint64_t original_rflags = __readeflags();
        _disable();
        _ReadWriteBarrier();

        bool valid = true;
        for (uint64_t offset = 0; offset < size; offset += PageSize)
        {
            const uint64_t page = virtual_base + offset;
            const uint64_t expected_physical = physical_base + offset;
            const size_t pml4 = (page >> 39) & PageIndexMask;
            uint64_t translated_physical = 0;

            if (pml4 == m_recursive_index ||
                !Translate(page, &translated_physical) ||
                translated_physical != expected_physical)
            {
                valid = false;
                break;
            }
        }

        // No page-table entry is changed until the complete range has passed
        // preflight. With local interrupts disabled and no SMP VMM callers,
        // the commit walk is deterministic and cannot encounter a new hole.
        if (valid)
        {
            for (uint64_t offset = 0; offset < size; offset += PageSize)
            {
                const uint64_t page = virtual_base + offset;
                uint64_t* pt_table = GetTable(page, 0);
                const size_t pt = (page >> 12) & PageIndexMask;
                pt_table[pt] = 0;
                InvalidatePage(page);
            }
        }

        _ReadWriteBarrier();
        if ((original_rflags & (1ULL << 9)) != 0)
            _enable();

        return valid;
    }

    bool VirtualMemoryManager::Translate(
        uint64_t virtual_address,
        uint64_t* physical_address) const
    {
        if (!m_initialized || physical_address == nullptr ||
            !IsCanonical(virtual_address))
            return false;

        const size_t pml4 = (virtual_address >> 39) & PageIndexMask;
        const size_t pdpt = (virtual_address >> 30) & PageIndexMask;
        const size_t pd = (virtual_address >> 21) & PageIndexMask;
        const size_t pt = (virtual_address >> 12) & PageIndexMask;
        if (pml4 == m_recursive_index)
            return false;

        const uint64_t pml4_entry = m_root[pml4];
        if ((pml4_entry & PageFlags::Present) == 0 ||
            (pml4_entry & EntryLargePage) != 0)
            return false;

        const uint64_t* pdpt_table = GetTable(virtual_address, 2);
        if (pdpt_table == nullptr)
            return false;
        const uint64_t pdpt_entry = pdpt_table[pdpt];
        if ((pdpt_entry & PageFlags::Present) == 0 ||
            (pdpt_entry & EntryLargePage) != 0)
            return false;

        const uint64_t* pd_table = GetTable(virtual_address, 1);
        if (pd_table == nullptr)
            return false;
        const uint64_t pd_entry = pd_table[pd];
        if ((pd_entry & PageFlags::Present) == 0 ||
            (pd_entry & EntryLargePage) != 0)
            return false;

        const uint64_t* pt_table = GetTable(virtual_address, 0);
        if (pt_table == nullptr)
            return false;
        const uint64_t pt_entry = pt_table[pt];
        if ((pt_entry & PageFlags::Present) == 0)
            return false;

        *physical_address = (pt_entry & AddressMask) |
                            (virtual_address & (PageSize - 1));
        return true;
    }

    bool VirtualMemoryManager::QueryPageFlags(
        uint64_t virtual_address,
        uint64_t* flags) const
    {
        if (!m_initialized || flags == nullptr ||
            !IsCanonical(virtual_address))
            return false;

        const size_t pml4 = (virtual_address >> 39) & PageIndexMask;
        const size_t pdpt = (virtual_address >> 30) & PageIndexMask;
        const size_t pd = (virtual_address >> 21) & PageIndexMask;
        const size_t pt = (virtual_address >> 12) & PageIndexMask;
        if (pml4 == m_recursive_index)
            return false;

        const uint64_t pml4_entry = m_root[pml4];
        if ((pml4_entry & PageFlags::Present) == 0 ||
            (pml4_entry & EntryLargePage) != 0)
            return false;

        const uint64_t* pdpt_table = GetTable(virtual_address, 2);
        if (pdpt_table == nullptr)
            return false;
        const uint64_t pdpt_entry = pdpt_table[pdpt];
        if ((pdpt_entry & PageFlags::Present) == 0 ||
            (pdpt_entry & EntryLargePage) != 0)
            return false;

        const uint64_t* pd_table = GetTable(virtual_address, 1);
        if (pd_table == nullptr)
            return false;
        const uint64_t pd_entry = pd_table[pd];
        if ((pd_entry & PageFlags::Present) == 0 ||
            (pd_entry & EntryLargePage) != 0)
            return false;

        const uint64_t* pt_table = GetTable(virtual_address, 0);
        if (pt_table == nullptr)
            return false;
        const uint64_t pt_entry = pt_table[pt];
        if ((pt_entry & PageFlags::Present) == 0)
            return false;

        *flags = pt_entry & ~AddressMask;
        return true;
    }
    bool VirtualMemoryManager::QueryEffectivePageFlags(
        uint64_t virtual_address,
        uint64_t* flags) const
    {
        if (!m_initialized || flags == nullptr ||
            !IsCanonical(virtual_address))
            return false;

        const size_t pml4 = (virtual_address >> 39) & PageIndexMask;
        const size_t pdpt = (virtual_address >> 30) & PageIndexMask;
        const size_t pd = (virtual_address >> 21) & PageIndexMask;
        const size_t pt = (virtual_address >> 12) & PageIndexMask;
        if (pml4 == m_recursive_index)
            return false;

        const uint64_t pml4_entry = m_root[pml4];
        if ((pml4_entry & PageFlags::Present) == 0 ||
            (pml4_entry & EntryLargePage) != 0)
            return false;

        const uint64_t* pdpt_table = GetTable(virtual_address, 2);
        if (pdpt_table == nullptr)
            return false;
        const uint64_t pdpt_entry = pdpt_table[pdpt];
        if ((pdpt_entry & PageFlags::Present) == 0 ||
            (pdpt_entry & EntryLargePage) != 0)
            return false;

        const uint64_t* pd_table = GetTable(virtual_address, 1);
        if (pd_table == nullptr)
            return false;
        const uint64_t pd_entry = pd_table[pd];
        if ((pd_entry & PageFlags::Present) == 0 ||
            (pd_entry & EntryLargePage) != 0)
            return false;

        const uint64_t* pt_table = GetTable(virtual_address, 0);
        if (pt_table == nullptr)
            return false;
        const uint64_t pt_entry = pt_table[pt];
        if ((pt_entry & PageFlags::Present) == 0)
            return false;

        const uint64_t writable_mask = PageFlags::Writable;
        const uint64_t user_mask = PageFlags::User;
        const uint64_t no_execute_mask = PageFlags::NoExecute;

        uint64_t effective = PageFlags::Present;
        if (((pml4_entry & pdpt_entry & pd_entry & pt_entry) &
             writable_mask) != 0)
            effective |= PageFlags::Writable;
        if (((pml4_entry & pdpt_entry & pd_entry & pt_entry) &
             user_mask) != 0)
            effective |= PageFlags::User;
        if (((pml4_entry | pdpt_entry | pd_entry | pt_entry) &
             no_execute_mask) != 0)
            effective |= PageFlags::NoExecute;

        *flags = effective;
        return true;
    }

}
