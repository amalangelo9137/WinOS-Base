#pragma once

#include <stddef.h>
#include <stdint.h>
#include "Shared.h"

#define PAGE_SIZE 4096ULL

// The x86-64 EFI memory descriptor prefix used by the boot contract.
// desc_size may be larger than this structure; the manager intentionally
// reads only the fields defined by the UEFI descriptor prefix.
struct KERNEL_EFI_MEMORY_DESCRIPTOR {
    uint32_t Type;
    uint32_t Pad;
    uint64_t PhysicalStart;
    uint64_t VirtualStart;
    uint64_t NumberOfPages;
    uint64_t Attribute;
};

class PhysicalMemoryManager {
private:
    static constexpr uint32_t EFI_CONVENTIONAL_MEMORY = 7;

    uint8_t* m_Bitmap = nullptr;
    size_t m_BitmapSize = 0;
    size_t m_TotalPages = 0;

    void* m_MemoryMap = nullptr;
    uint64_t m_MemoryMapSize = 0;
    uint64_t m_DescriptorSize = 0;

    uint64_t m_BitmapPhysicalStart = 0;
    uint64_t m_BitmapPages = 0;
    bool m_Initialized = false;

    void SetBit(size_t page_index) {
        m_Bitmap[page_index / 8] |= static_cast<uint8_t>(1u << (page_index % 8));
    }

    void ClearBit(size_t page_index) {
        m_Bitmap[page_index / 8] &= static_cast<uint8_t>(~(1u << (page_index % 8)));
    }

    bool TestBit(size_t page_index) const {
        return (m_Bitmap[page_index / 8] & (1u << (page_index % 8))) != 0;
    }

    KERNEL_EFI_MEMORY_DESCRIPTOR* GetDescriptor(size_t index) const {
        return reinterpret_cast<KERNEL_EFI_MEMORY_DESCRIPTOR*>(
            static_cast<uint8_t*>(m_MemoryMap) + (index * m_DescriptorSize));
    }

    size_t GetDescriptorCount() const {
        return static_cast<size_t>(m_MemoryMapSize / m_DescriptorSize);
    }

    bool IsConventionalPage(size_t page_index) const {
        const size_t descriptor_count = GetDescriptorCount();

        for (size_t i = 0; i < descriptor_count; ++i) {
            const auto* descriptor = GetDescriptor(i);
            if (descriptor->Type != EFI_CONVENTIONAL_MEMORY)
                continue;

            const uint64_t start_page = descriptor->PhysicalStart / PAGE_SIZE;
            const uint64_t end_page = start_page + descriptor->NumberOfPages;

            if (page_index >= start_page && page_index < end_page)
                return true;
        }

        return false;
    }

public:
    // The early boot environment must identity-map conventional physical RAM:
    // the bitmap is stored at its physical address and accessed directly.
    bool Initialize(void* mem_map, uint64_t map_size, uint64_t desc_size) {
        m_Initialized = false;
        m_Bitmap = nullptr;
        m_BitmapSize = 0;
        m_TotalPages = 0;
        m_MemoryMap = nullptr;
        m_MemoryMapSize = 0;
        m_DescriptorSize = 0;
        m_BitmapPhysicalStart = 0;
        m_BitmapPages = 0;

        if (mem_map == nullptr ||
            map_size == 0 ||
            desc_size < sizeof(KERNEL_EFI_MEMORY_DESCRIPTOR) ||
            map_size % desc_size != 0)
            return false;

        const uint64_t descriptor_count_64 = map_size / desc_size;
        if (descriptor_count_64 == 0 ||
            descriptor_count_64 > static_cast<uint64_t>(SIZE_MAX))
            return false;

        uint64_t highest_address = 0;

        // Pass 1: validate descriptor ranges and determine the physical limit.
        for (size_t i = 0; i < static_cast<size_t>(descriptor_count_64); ++i) {
            auto* descriptor = reinterpret_cast<KERNEL_EFI_MEMORY_DESCRIPTOR*>(
                static_cast<uint8_t*>(mem_map) + (i * desc_size));

            if (descriptor->NumberOfPages == 0)
                continue;

            if (descriptor->NumberOfPages >
                (UINT64_MAX - descriptor->PhysicalStart) / PAGE_SIZE)
                return false;

            const uint64_t end_address =
                descriptor->PhysicalStart + descriptor->NumberOfPages * PAGE_SIZE;

            if (end_address > highest_address)
                highest_address = end_address;
        }

        if (highest_address == 0)
            return false;

        const uint64_t total_pages_64 =
            highest_address / PAGE_SIZE + ((highest_address % PAGE_SIZE) != 0 ? 1 : 0);

        if (total_pages_64 == 0 ||
            total_pages_64 > static_cast<uint64_t>(SIZE_MAX) - 7)
            return false;

        m_TotalPages = static_cast<size_t>(total_pages_64);
        m_BitmapSize = (m_TotalPages + 7) / 8;

        const uint64_t bitmap_pages =
            (static_cast<uint64_t>(m_BitmapSize) + PAGE_SIZE - 1) / PAGE_SIZE;

        // Pass 2: find a conventional-memory range large enough for the bitmap.
        uint64_t bitmap_physical_start = 0;
        for (size_t i = 0; i < static_cast<size_t>(descriptor_count_64); ++i) {
            auto* descriptor = reinterpret_cast<KERNEL_EFI_MEMORY_DESCRIPTOR*>(
                static_cast<uint8_t*>(mem_map) + (i * desc_size));

            if (descriptor->Type != EFI_CONVENTIONAL_MEMORY ||
                descriptor->PhysicalStart % PAGE_SIZE != 0 ||
                descriptor->NumberOfPages < bitmap_pages)
                continue;

            bitmap_physical_start = descriptor->PhysicalStart;
            break;
        }

        if (bitmap_physical_start == 0)
            return false;

        // This relies on the bootloader's early identity mapping contract.
        auto* bitmap = reinterpret_cast<uint8_t*>(bitmap_physical_start);
        if (bitmap == nullptr)
            return false;

        for (size_t i = 0; i < m_BitmapSize; ++i)
            bitmap[i] = 0xFF;

        m_MemoryMap = mem_map;
        m_MemoryMapSize = map_size;
        m_DescriptorSize = desc_size;
        m_Bitmap = bitmap;
        m_BitmapPhysicalStart = bitmap_physical_start;
        m_BitmapPages = bitmap_pages;

        // Pass 3: mark only conventional-memory pages as available.
        for (size_t i = 0; i < GetDescriptorCount(); ++i) {
            const auto* descriptor = GetDescriptor(i);
            if (descriptor->Type != EFI_CONVENTIONAL_MEMORY)
                continue;

            const uint64_t start_page = descriptor->PhysicalStart / PAGE_SIZE;
            for (uint64_t page = 0; page < descriptor->NumberOfPages; ++page) {
                const uint64_t page_index = start_page + page;
                if (page_index < m_TotalPages)
                    ClearBit(static_cast<size_t>(page_index));
            }
        }

        // Pass 4: reserve every page occupied by the bitmap itself.
        const size_t bitmap_start_page =
            static_cast<size_t>(m_BitmapPhysicalStart / PAGE_SIZE);

        for (uint64_t i = 0; i < m_BitmapPages; ++i)
            SetBit(bitmap_start_page + static_cast<size_t>(i));

        m_Initialized = true;
        return true;
    }

    void* AllocatePage() {
        if (!m_Initialized)
            return nullptr;

        for (size_t i = 0; i < m_TotalPages; ++i) {
            if (!TestBit(i)) {
                SetBit(i);
                return reinterpret_cast<void*>(
                    static_cast<uint64_t>(i) * PAGE_SIZE);
            }
        }

        return nullptr;
    }

    bool FreePage(void* physical_address) {
        if (!m_Initialized || physical_address == nullptr)
            return false;

        const uint64_t address = reinterpret_cast<uint64_t>(physical_address);
        if (address % PAGE_SIZE != 0)
            return false;

        const uint64_t page_index_64 = address / PAGE_SIZE;
        if (page_index_64 >= m_TotalPages)
            return false;

        const size_t page_index = static_cast<size_t>(page_index_64);

        // Never release firmware/kernel-reserved memory or the bitmap itself.
        if (!IsConventionalPage(page_index))
            return false;

        const uint64_t bitmap_start_page = m_BitmapPhysicalStart / PAGE_SIZE;
        if (page_index_64 >= bitmap_start_page &&
            page_index_64 < bitmap_start_page + m_BitmapPages)
            return false;

        // A clear bit is already free; reject double-free attempts.
        if (!TestBit(page_index))
            return false;

        ClearBit(page_index);
        return true;
    }

    bool IsInitialized() const {
        return m_Initialized;
    }

    size_t GetTotalPages() const {
        return m_TotalPages;
    }

    size_t GetBitmapSize() const {
        return m_BitmapSize;
    }
};
