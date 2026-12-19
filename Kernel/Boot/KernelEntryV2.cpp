#include <intrin.h>
#include <emmintrin.h>

#include <stdint.h>

#include "../../Boot/WinOSBootProtocol.h"
#include "../Architecture/x86_64/VirtualMemoryManager.h"
#include "../Architecture/x86_64/PhysicalAddressPolicy.h"
#include "../Memory/PhysicalMemoryManager.h"
#include "../Memory/BootstrapMemoryLayout.h"
#include "../Graphics/Graphics.h"

#include "../Architecture/x86_64/GDT.h"
#include "../Architecture/x86_64/IDT.h"

namespace
{
	volatile const uint64_t PermissionAuditReadOnlyData = 0x524F444154415749ULL;
	volatile uint64_t PermissionAuditWritableData = 0x5752444154415749ULL;

	constexpr unsigned short SerialPort = 0x3F8;

	void SerialInitialize()
	{
		__outbyte(SerialPort + 1, 0x00);
		__outbyte(SerialPort + 3, 0x80);
		__outbyte(SerialPort + 0, 0x01);
		__outbyte(SerialPort + 1, 0x00);
		__outbyte(SerialPort + 3, 0x03);
		__outbyte(SerialPort + 2, 0xC7);
		__outbyte(SerialPort + 4, 0x0B);
	}

	void DebugPortWrite(const char* message)
	{
		while (*message != 0)
		{
			unsigned int timeout = 1000000;
			while ((__inbyte(SerialPort + 5) & 0x20) == 0 && timeout != 0)
				--timeout;
			if (timeout == 0)
				return;
			__outbyte(SerialPort, static_cast<unsigned char>(*message++));
		}
	}

	bool RunCpuPermissionPrerequisiteTest()
	{
		constexpr unsigned long EferMsr = 0xC0000080UL;
		constexpr uint64_t Cr0WriteProtect = 1ULL << 16;
		constexpr uint64_t EferNoExecuteEnable = 1ULL << 11;

		const uint64_t cr0 = __readcr0();
		const uint64_t efer = __readmsr(EferMsr);
		const bool write_protect_enabled = (cr0 & Cr0WriteProtect) != 0;
		const bool no_execute_enabled = (efer & EferNoExecuteEnable) != 0;

		DebugPortWrite(write_protect_enabled
			? "KM:CPU:PERMISSIONS:PASS CR0.WP\n"
			: "KM:CPU:PERMISSIONS:FAIL CR0.WP\n");
		DebugPortWrite(no_execute_enabled
			? "KM:CPU:PERMISSIONS:PASS EFER.NXE\n"
			: "KM:CPU:PERMISSIONS:FAIL EFER.NXE\n");

		return write_protect_enabled && no_execute_enabled;
	}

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

	constexpr uint64_t PreVmmPageSize = 4096;
	constexpr uint64_t PreVmmPageMask = PreVmmPageSize - 1;
	constexpr uint64_t PreVmmAddressMask = 0x000FFFFFFFFFF000ULL;
	constexpr uint64_t PreVmmPresent = 1ULL;
	constexpr uint64_t PreVmmWritable = 1ULL << 1;
	constexpr uint64_t PreVmmUser = 1ULL << 2;
	constexpr uint64_t PreVmmLargePage = 1ULL << 7;
	constexpr uint64_t PreVmmCacheDisable = 1ULL << 4;
	constexpr uint64_t PreVmmNoExecute = 1ULL << 63;

	struct PRE_VMM_PAGE_INFO
	{
		uint64_t PhysicalPage;
		bool Writable;
		bool User;
		bool NoExecute;
		bool CacheDisable;
	};

	bool IsCanonicalRange(uint64_t address, uint64_t size, uint64_t alignment)
	{
		if (address == 0 || size == 0 || alignment == 0 ||
			(alignment & (alignment - 1)) != 0 ||
			(address & (alignment - 1)) != 0 ||
			address > UINT64_MAX - (size - 1))
			return false;

		const uint64_t last = address + size - 1;
		return IsCanonicalAddress(address) &&
			IsCanonicalAddress(last) &&
			((address >> 48) == (last >> 48));
	}

	uint64_t MakeRecursiveAddress(
		uint32_t first,
		uint32_t second,
		uint32_t third,
		uint32_t fourth)
	{
		uint64_t address =
			(static_cast<uint64_t>(first & 0x1FFU) << 39) |
			(static_cast<uint64_t>(second & 0x1FFU) << 30) |
			(static_cast<uint64_t>(third & 0x1FFU) << 21) |
			(static_cast<uint64_t>(fourth & 0x1FFU) << 12);
		if ((address & (1ULL << 47)) != 0)
			address |= 0xFFFF000000000000ULL;
		return address;
	}

	typedef bool (*PRE_VMM_READ_ENTRY)(
		void* context,
		uint64_t table_physical,
		uint64_t table_virtual,
		uint32_t index,
		uint64_t* entry_out);

	struct PRE_VMM_PAGE_TABLE_READER
	{
		void* Context;
		PRE_VMM_READ_ENTRY ReadEntry;
	};

	bool ReadLivePreVmmEntry(
		void* context,
		uint64_t table_physical,
		uint64_t table_virtual,
		uint32_t index,
		uint64_t* entry_out)
	{
		if (context == nullptr || entry_out == nullptr || index > 511)
			return false;
		const uint64_t root_physical =
			*static_cast<const uint64_t*>(context);
		uint64_t address = table_virtual;
		if (table_physical == root_physical)
			address = root_physical;
		else if (!IsCanonicalAddress(table_virtual))
			return false;
		const volatile uint64_t* table =
			reinterpret_cast<const volatile uint64_t*>(
				static_cast<uintptr_t>(address));
		*entry_out = table[index];
		return true;
	}

	/*
	 * Parent RW/US/NX bits are intentionally not policy gates here. They are
	 * accumulated into the effective result so the caller can distinguish a
	 * valid read-only/user-capable hierarchy from a malformed table pointer.
	 * Metadata policy is enforced by PreVmmValidateIdentityRangeWithReader.
	 */
	bool IsValidPreVmmTableEntry(uint64_t entry, uint64_t physical_limit)
	{
		const uint64_t physical = entry & PreVmmAddressMask;
		return (entry & PreVmmPresent) != 0 &&
			(entry & PreVmmLargePage) == 0 &&
			physical != 0 && physical < physical_limit;
	}

	bool PreVmmTranslatePageWithReader(
		uint64_t virtual_page,
		uint64_t root_physical,
		uint32_t recursive_index,
		uint64_t physical_limit,
		const PRE_VMM_PAGE_TABLE_READER& reader,
		PRE_VMM_PAGE_INFO* result)
	{
		if (result == nullptr || reader.ReadEntry == nullptr ||
			(virtual_page & PreVmmPageMask) != 0 ||
			!IsCanonicalAddress(virtual_page) ||
			recursive_index == 0 || recursive_index > 511 ||
			root_physical == 0 ||
			(root_physical & PreVmmPageMask) != 0 ||
			root_physical >= physical_limit)
			return false;

		uint64_t recursive_entry = 0;
		if (!reader.ReadEntry(reader.Context, root_physical,
			root_physical, recursive_index, &recursive_entry) ||
			(recursive_entry & (PreVmmPresent | PreVmmWritable)) !=
			(PreVmmPresent | PreVmmWritable) ||
			(recursive_entry & (PreVmmUser | PreVmmLargePage)) != 0 ||
			(recursive_entry & PreVmmNoExecute) == 0 ||
			(recursive_entry & PreVmmAddressMask) != root_physical)
			return false;

		const uint32_t pml4_index =
			static_cast<uint32_t>((virtual_page >> 39) & 0x1FF);
		const uint32_t pdpt_index =
			static_cast<uint32_t>((virtual_page >> 30) & 0x1FF);
		const uint32_t pd_index =
			static_cast<uint32_t>((virtual_page >> 21) & 0x1FF);
		const uint32_t pt_index =
			static_cast<uint32_t>((virtual_page >> 12) & 0x1FF);

		if (pml4_index == recursive_index)
			return false;

		uint64_t pml4_entry = 0;
		if (!reader.ReadEntry(reader.Context, root_physical,
			root_physical, pml4_index, &pml4_entry) ||
			!IsValidPreVmmTableEntry(pml4_entry, physical_limit))
			return false;

		const uint64_t pdpt_physical = pml4_entry & PreVmmAddressMask;
		const uint64_t pdpt_address = MakeRecursiveAddress(
			recursive_index, recursive_index, recursive_index, pml4_index);
		uint64_t pdpt_entry = 0;
		if (!reader.ReadEntry(reader.Context, pdpt_physical,
			pdpt_address, pdpt_index, &pdpt_entry) ||
			!IsValidPreVmmTableEntry(pdpt_entry, physical_limit))
			return false;

		const uint64_t pd_physical = pdpt_entry & PreVmmAddressMask;
		const uint64_t pd_address = MakeRecursiveAddress(
			recursive_index, recursive_index, pml4_index, pdpt_index);
		uint64_t pd_entry = 0;
		if (!reader.ReadEntry(reader.Context, pd_physical,
			pd_address, pd_index, &pd_entry) ||
			!IsValidPreVmmTableEntry(pd_entry, physical_limit))
			return false;

		const uint64_t pt_physical = pd_entry & PreVmmAddressMask;
		const uint64_t pt_address = MakeRecursiveAddress(
			recursive_index, pml4_index, pdpt_index, pd_index);
		uint64_t pt_entry = 0;
		if (!reader.ReadEntry(reader.Context, pt_physical,
			pt_address, pt_index, &pt_entry))
			return false;

		const uint64_t physical_page = pt_entry & PreVmmAddressMask;
		if ((pt_entry & PreVmmPresent) == 0 ||
			physical_page == 0 || physical_page >= physical_limit)
			return false;

		result->PhysicalPage = physical_page;
		result->Writable =
			((pml4_entry & pdpt_entry & pd_entry & pt_entry) &
				PreVmmWritable) != 0;
		result->User =
			((pml4_entry | pdpt_entry | pd_entry | pt_entry) &
				PreVmmUser) != 0;
		result->NoExecute =
			((pml4_entry | pdpt_entry | pd_entry | pt_entry) &
				PreVmmNoExecute) != 0;
		result->CacheDisable = (pt_entry & PreVmmCacheDisable) != 0;
		return true;
	}

	bool PreVmmTranslatePage(
		uint64_t virtual_page,
		uint64_t root_physical,
		uint32_t recursive_index,
		uint64_t physical_limit,
		PRE_VMM_PAGE_INFO* result)
	{
		uint64_t root_context = root_physical;
		const PRE_VMM_PAGE_TABLE_READER reader{
			&root_context, &ReadLivePreVmmEntry };
		return PreVmmTranslatePageWithReader(virtual_page, root_physical,
			recursive_index, physical_limit, reader, result);
	}

	bool PreVmmValidateIdentityRangeWithReader(
		uint64_t address,
		uint64_t size,
		uint64_t alignment,
		uint64_t root_physical,
		uint32_t recursive_index,
		uint64_t physical_limit,
		const PRE_VMM_PAGE_TABLE_READER& reader,
		bool require_writable,
		bool require_no_execute,
		bool require_cache_disable = false)
	{
		if (!IsCanonicalRange(address, size, alignment))
			return false;

		const uint64_t last = address + size - 1;
		uint64_t page = address & ~PreVmmPageMask;
		const uint64_t last_page = last & ~PreVmmPageMask;
		for (;;)
		{
			PRE_VMM_PAGE_INFO info{};
			if (!PreVmmTranslatePageWithReader(page, root_physical,
				recursive_index, physical_limit, reader, &info) ||
				info.PhysicalPage != page ||
				info.User ||
				(require_writable && !info.Writable) ||
				(require_no_execute && !info.NoExecute) ||
				(require_cache_disable && !info.CacheDisable))
				return false;

			if (page == last_page)
				break;
			if (page > UINT64_MAX - PreVmmPageSize)
				return false;
			page += PreVmmPageSize;
		}
		return true;
	}

	bool PreVmmValidateIdentityRange(
		uint64_t address,
		uint64_t size,
		uint64_t alignment,
		uint64_t root_physical,
		uint32_t recursive_index,
		uint64_t physical_limit,
		bool require_writable,
		bool require_no_execute,
		bool require_cache_disable = false)
	{
		uint64_t root_context = root_physical;
		const PRE_VMM_PAGE_TABLE_READER reader{
			&root_context, &ReadLivePreVmmEntry };
		return PreVmmValidateIdentityRangeWithReader(address, size,
			alignment, root_physical, recursive_index, physical_limit,
			reader, require_writable, require_no_execute,
			require_cache_disable);
	}

	/*
	 * Validate the complete page-table backing of a v4 resource descriptor
	 * array without reading any descriptor bytes. Call only after the caller
	 * has independently established the incoming root/recursive-slot trust
	 * anchor and validated the boot-info header fields used below.
	 */
	 /*
	  * Validate metadata storage before reading any fields from it. The caller
	  * must establish the root/recursive-slot trust anchor independently.
	  */
	bool PreVmmValidateBootInfoBackingWithReader(
		uint64_t address,
		uint64_t object_size,
		uint64_t root_physical,
		uint32_t recursive_index,
		uint64_t physical_limit,
		const PRE_VMM_PAGE_TABLE_READER& reader)
	{
		return object_size >= sizeof(WINOS_BOOT_INFO) &&
			PreVmmValidateIdentityRangeWithReader(
				address, object_size, alignof(WINOS_BOOT_INFO),
				root_physical, recursive_index, physical_limit, reader,
				true, true);
	}

	bool PreVmmValidateBootInfoBacking(
		uint64_t address,
		uint64_t object_size,
		uint64_t root_physical,
		uint32_t recursive_index,
		uint64_t physical_limit)
	{
		uint64_t root_context = root_physical;
		const PRE_VMM_PAGE_TABLE_READER reader{
			&root_context, &ReadLivePreVmmEntry };
		return PreVmmValidateBootInfoBackingWithReader(
			address, object_size, root_physical, recursive_index,
			physical_limit, reader);
	}

	bool PreVmmValidateMemoryMapBackingWithReader(
		uint64_t address,
		uint64_t count,
		uint32_t entry_size,
		uint64_t root_physical,
		uint32_t recursive_index,
		uint64_t physical_limit,
		const PRE_VMM_PAGE_TABLE_READER& reader)
	{
		if (count == 0 ||
			entry_size < sizeof(WINOS_MEMORY_REGION) ||
			count > UINT64_MAX / entry_size)
			return false;

		const uint64_t bytes = count * entry_size;
		return PreVmmValidateIdentityRangeWithReader(
			address, bytes, alignof(WINOS_MEMORY_REGION),
			root_physical, recursive_index, physical_limit, reader,
			true, true);
	}

	bool PreVmmValidateMemoryMapBacking(
		uint64_t address,
		uint64_t count,
		uint32_t entry_size,
		uint64_t root_physical,
		uint32_t recursive_index,
		uint64_t physical_limit)
	{
		uint64_t root_context = root_physical;
		const PRE_VMM_PAGE_TABLE_READER reader{
			&root_context, &ReadLivePreVmmEntry };
		return PreVmmValidateMemoryMapBackingWithReader(
			address, count, entry_size, root_physical,
			recursive_index, physical_limit, reader);
	}

	bool PreVmmValidateResourceMapBackingWithReader(
		uint64_t address,
		uint64_t count,
		uint32_t descriptor_size,
		uint64_t root_physical,
		uint32_t recursive_index,
		uint64_t physical_limit,
		const PRE_VMM_PAGE_TABLE_READER& reader)
	{
		constexpr uint64_t MaximumResourceCount = 64;
		if (count == 0 || count > MaximumResourceCount ||
			descriptor_size != sizeof(WINOS_BOOT_RESOURCE) ||
			count > UINT64_MAX / descriptor_size)
			return false;

		const uint64_t bytes = count * descriptor_size;
		return PreVmmValidateIdentityRangeWithReader(
			address, bytes, alignof(WINOS_BOOT_RESOURCE),
			root_physical, recursive_index, physical_limit, reader,
			true, true);
	}

	bool PreVmmValidateResourceMapBacking(
		uint64_t address,
		uint64_t count,
		uint32_t descriptor_size,
		uint64_t root_physical,
		uint32_t recursive_index,
		uint64_t physical_limit)
	{
		uint64_t root_context = root_physical;
		const PRE_VMM_PAGE_TABLE_READER reader{
			&root_context, &ReadLivePreVmmEntry };
		return PreVmmValidateResourceMapBackingWithReader(
			address, count, descriptor_size, root_physical,
			recursive_index, physical_limit, reader);
	}

	struct PRE_VMM_SYNTHETIC_TABLES
	{
		uint64_t Root[512];
		uint64_t Pdpt[512];
		uint64_t Pd[512];
		uint64_t Pt[512];
	};

	PRE_VMM_SYNTHETIC_TABLES SyntheticPreVmmTables{};

	constexpr uint64_t SyntheticRootPhysical = 0x1000;
	constexpr uint64_t SyntheticPdptPhysical = 0x2000;
	constexpr uint64_t SyntheticPdPhysical = 0x3000;
	constexpr uint64_t SyntheticPtPhysical = 0x4000;
	constexpr uint64_t SyntheticLeafPhysical = 0x5000;
	constexpr uint64_t SyntheticPhysicalLimit = 0x100000;
	constexpr uint32_t SyntheticRecursiveIndex = 510;
	constexpr uint64_t SyntheticVirtualPage = 0x0000000000005000ULL;
	constexpr uint64_t SyntheticPresentWritableNx =
		PreVmmPresent | PreVmmWritable | PreVmmNoExecute;

	bool ReadSyntheticPreVmmEntry(
		void* context,
		uint64_t table_physical,
		uint64_t,
		uint32_t index,
		uint64_t* entry_out)
	{
		if (context == nullptr || entry_out == nullptr || index > 511)
			return false;
		auto* tables = static_cast<PRE_VMM_SYNTHETIC_TABLES*>(context);
		const uint64_t* table = nullptr;
		switch (table_physical)
		{
		case SyntheticRootPhysical: table = tables->Root; break;
		case SyntheticPdptPhysical: table = tables->Pdpt; break;
		case SyntheticPdPhysical: table = tables->Pd; break;
		case SyntheticPtPhysical: table = tables->Pt; break;
		default: return false;
		}
		*entry_out = table[index];
		return true;
	}

	void ResetSyntheticPreVmmTables(uint64_t virtual_page = SyntheticVirtualPage)
	{
		for (uint32_t i = 0; i < 512; ++i)
		{
			SyntheticPreVmmTables.Root[i] = 0;
			SyntheticPreVmmTables.Pdpt[i] = 0;
			SyntheticPreVmmTables.Pd[i] = 0;
			SyntheticPreVmmTables.Pt[i] = 0;
		}
		const uint32_t pml4_index =
			static_cast<uint32_t>((virtual_page >> 39) & 0x1FF);
		const uint32_t pdpt_index =
			static_cast<uint32_t>((virtual_page >> 30) & 0x1FF);
		const uint32_t pd_index =
			static_cast<uint32_t>((virtual_page >> 21) & 0x1FF);
		const uint32_t pt_index =
			static_cast<uint32_t>((virtual_page >> 12) & 0x1FF);
		SyntheticPreVmmTables.Root[SyntheticRecursiveIndex] =
			SyntheticRootPhysical | SyntheticPresentWritableNx;
		SyntheticPreVmmTables.Root[pml4_index] =
			SyntheticPdptPhysical | SyntheticPresentWritableNx;
		SyntheticPreVmmTables.Pdpt[pdpt_index] =
			SyntheticPdPhysical | SyntheticPresentWritableNx;
		SyntheticPreVmmTables.Pd[pd_index] =
			SyntheticPtPhysical | SyntheticPresentWritableNx;
		SyntheticPreVmmTables.Pt[pt_index] =
			SyntheticLeafPhysical | SyntheticPresentWritableNx |
			PreVmmCacheDisable;
		SyntheticPreVmmTables.Pt[pt_index + 1] =
			(SyntheticLeafPhysical + PreVmmPageSize) |
			SyntheticPresentWritableNx | PreVmmCacheDisable;
	}

	bool RunBootstrapMemoryLayoutTests()
	{
		DebugPortWrite("KM:BOOTSTRAP:LAYOUT:BEFORE\n");
		bool success = true;
		auto Check = [&success](const char* name, bool passed)
			{
				DebugPortWrite(passed ? "KM:BOOTSTRAP:LAYOUT:PASS " :
					"KM:BOOTSTRAP:LAYOUT:FAIL ");
				DebugPortWrite(name);
				DebugPortWrite("\n");
				success = success && passed;
			};

		constexpr uint64_t Page = 4096;
		constexpr uint64_t Limit = 0x40000000;
		WINOS_BOOTSTRAP_MEMORY arena{};
		arena.PhysicalAddress = 0x100000;
		arena.VirtualAddress = 0x100000;
		arena.Size = 0x200000;
		arena.BitmapOffset = 0;
		arena.BitmapSize = 0x1000;
		arena.PageTablePoolOffset = 0x1000;
		arena.PageTablePoolSize = 128 * Page;

		WinOS::Memory::BootstrapMemoryLayout layout{};
		const bool valid = WinOS::Memory::ValidateBootstrapMemoryLayout(
			arena, Page, Limit, &layout);
		Check("valid-arena-layout", valid &&
			layout.BitmapPhysicalAddress == arena.PhysicalAddress &&
			layout.BitmapBackingSize == Page &&
			layout.PageTablePoolPhysicalAddress ==
			arena.PhysicalAddress + arena.PageTablePoolOffset &&
			WinOS::Memory::IsBootstrapPageTableRootInPool(
				layout, layout.PageTablePoolPhysicalAddress));

		auto Reject = [&](const char* name, WINOS_BOOTSTRAP_MEMORY candidate)
			{
				WinOS::Memory::BootstrapMemoryLayout ignored{};
				Check(name, !WinOS::Memory::ValidateBootstrapMemoryLayout(
					candidate, Page, Limit, &ignored));
			};

		auto invalid = arena;
		invalid.BitmapOffset = 1;
		Reject("reject-unaligned-bitmap-offset", invalid);

		invalid = arena;
		invalid.BitmapOffset = arena.PageTablePoolOffset;
		Reject("reject-bitmap-pool-overlap", invalid);

		invalid = arena;
		invalid.PageTablePoolOffset = arena.Size - Page;
		invalid.PageTablePoolSize = 2 * Page;
		Reject("reject-pool-outside-arena", invalid);

		invalid = arena;
		invalid.PhysicalAddress = Limit - Page;
		invalid.Size = 2 * Page;
		Reject("reject-arena-beyond-physical-limit", invalid);

		invalid = arena;
		invalid.BitmapSize = UINT64_MAX;
		Reject("reject-bitmap-rounding-overflow", invalid);

		invalid = arena;
		invalid.VirtualAddress = 0x0000800000000000ULL;
		Reject("reject-noncanonical-arena-range", invalid);

		Check("reject-root-outside-pool", valid &&
			!WinOS::Memory::IsBootstrapPageTableRootInPool(
				layout, layout.PageTablePoolPhysicalAddress +
				layout.PageTablePoolSize));

		DebugPortWrite(success
			? "KM:BOOTSTRAP:LAYOUT:COMPLETE\n"
			: "KM:BOOTSTRAP:LAYOUT:FAILED\n");
		return success;
	}

	bool RunPreVmmSyntheticHierarchyTests()
	{
		DebugPortWrite("KM:BOOTVMM:TABLETEST:BEFORE\n");
		bool success = true;
		auto Check = [&success](const char* name, bool passed)
			{
				DebugPortWrite(passed ? "KM:BOOTVMM:TABLETEST:PASS " :
					"KM:BOOTVMM:TABLETEST:FAIL ");
				DebugPortWrite(name);
				DebugPortWrite("\n");
				success = success && passed;
			};
		const PRE_VMM_PAGE_TABLE_READER reader{
			&SyntheticPreVmmTables, &ReadSyntheticPreVmmEntry };
		PRE_VMM_PAGE_INFO info{};

		ResetSyntheticPreVmmTables();
		Check("valid-four-level-hierarchy",
			PreVmmTranslatePageWithReader(SyntheticVirtualPage,
				SyntheticRootPhysical, SyntheticRecursiveIndex,
				SyntheticPhysicalLimit, reader, &info) &&
			info.PhysicalPage == SyntheticLeafPhysical &&
			info.Writable && !info.User && info.NoExecute &&
			info.CacheDisable);

		ResetSyntheticPreVmmTables(0x0000012345678000ULL);
		Check("valid-nonzero-page-table-indices",
			PreVmmTranslatePageWithReader(0x0000012345678000ULL,
				SyntheticRootPhysical, SyntheticRecursiveIndex,
				SyntheticPhysicalLimit, reader, &info) &&
			info.PhysicalPage == SyntheticLeafPhysical &&
			info.Writable && !info.User && info.NoExecute);

		ResetSyntheticPreVmmTables();
		SyntheticPreVmmTables.Root[
			(SyntheticVirtualPage >> 39) & 0x1FF] =
			PreVmmPresent | PreVmmWritable;
			Check("reject-zero-intermediate-table-address",
				!PreVmmTranslatePageWithReader(SyntheticVirtualPage,
					SyntheticRootPhysical, SyntheticRecursiveIndex,
					SyntheticPhysicalLimit, reader, &info));

			ResetSyntheticPreVmmTables();
			SyntheticPreVmmTables.Root[
				(SyntheticVirtualPage >> 39) & 0x1FF] =
				0x7000 | SyntheticPresentWritableNx;
				Check("reject-unresolvable-intermediate-table",
					!PreVmmTranslatePageWithReader(SyntheticVirtualPage,
						SyntheticRootPhysical, SyntheticRecursiveIndex,
						SyntheticPhysicalLimit, reader, &info));

				ResetSyntheticPreVmmTables();
				Check("reject-intermediate-table-at-physical-limit",
					!PreVmmTranslatePageWithReader(SyntheticVirtualPage,
						SyntheticRootPhysical, SyntheticRecursiveIndex,
						SyntheticPdptPhysical, reader, &info));

				ResetSyntheticPreVmmTables();
				SyntheticPreVmmTables.Root[
					(SyntheticVirtualPage >> 39) & 0x1FF] &= ~PreVmmPresent;
				Check("reject-nonpresent-pml4",
					!PreVmmTranslatePageWithReader(SyntheticVirtualPage,
						SyntheticRootPhysical, SyntheticRecursiveIndex,
						SyntheticPhysicalLimit, reader, &info));

				ResetSyntheticPreVmmTables();
				SyntheticPreVmmTables.Pdpt[
					(SyntheticVirtualPage >> 30) & 0x1FF] &= ~PreVmmPresent;
				Check("reject-nonpresent-pdpt",
					!PreVmmTranslatePageWithReader(SyntheticVirtualPage,
						SyntheticRootPhysical, SyntheticRecursiveIndex,
						SyntheticPhysicalLimit, reader, &info));

				ResetSyntheticPreVmmTables();
				SyntheticPreVmmTables.Pd[
					(SyntheticVirtualPage >> 21) & 0x1FF] &= ~PreVmmPresent;
				Check("reject-nonpresent-pd",
					!PreVmmTranslatePageWithReader(SyntheticVirtualPage,
						SyntheticRootPhysical, SyntheticRecursiveIndex,
						SyntheticPhysicalLimit, reader, &info));

				ResetSyntheticPreVmmTables();
				SyntheticPreVmmTables.Pt[
					(SyntheticVirtualPage >> 12) & 0x1FF] &= ~PreVmmPresent;
				Check("reject-nonpresent-pt",
					!PreVmmTranslatePageWithReader(SyntheticVirtualPage,
						SyntheticRootPhysical, SyntheticRecursiveIndex,
						SyntheticPhysicalLimit, reader, &info));

				ResetSyntheticPreVmmTables();
				SyntheticPreVmmTables.Root[
					(SyntheticVirtualPage >> 39) & 0x1FF] |= PreVmmLargePage;
				Check("reject-large-page-at-pml4",
					!PreVmmTranslatePageWithReader(SyntheticVirtualPage,
						SyntheticRootPhysical, SyntheticRecursiveIndex,
						SyntheticPhysicalLimit, reader, &info));

				ResetSyntheticPreVmmTables();
				SyntheticPreVmmTables.Pdpt[
					(SyntheticVirtualPage >> 30) & 0x1FF] |= PreVmmLargePage;
				Check("reject-large-page-at-pdpt",
					!PreVmmTranslatePageWithReader(SyntheticVirtualPage,
						SyntheticRootPhysical, SyntheticRecursiveIndex,
						SyntheticPhysicalLimit, reader, &info));

				ResetSyntheticPreVmmTables();
				SyntheticPreVmmTables.Pd[
					(SyntheticVirtualPage >> 21) & 0x1FF] |= PreVmmLargePage;
				Check("reject-large-page-at-pd",
					!PreVmmTranslatePageWithReader(SyntheticVirtualPage,
						SyntheticRootPhysical, SyntheticRecursiveIndex,
						SyntheticPhysicalLimit, reader, &info));

				ResetSyntheticPreVmmTables();
				SyntheticPreVmmTables.Root[SyntheticRecursiveIndex] &=
                    ~PreVmmNoExecute;
                Check("reject-executable-recursive-root-alias",
                    !PreVmmTranslatePageWithReader(SyntheticVirtualPage,
                        SyntheticRootPhysical, SyntheticRecursiveIndex,
                        SyntheticPhysicalLimit, reader, &info));

				ResetSyntheticPreVmmTables();
				SyntheticPreVmmTables.Root[
					(SyntheticVirtualPage >> 39) & 0x1FF] &= ~PreVmmWritable;
				Check("effective-readonly-from-pml4",
					PreVmmTranslatePageWithReader(SyntheticVirtualPage,
						SyntheticRootPhysical, SyntheticRecursiveIndex,
						SyntheticPhysicalLimit, reader, &info) && !info.Writable);

				ResetSyntheticPreVmmTables();
				SyntheticPreVmmTables.Pdpt[
					(SyntheticVirtualPage >> 30) & 0x1FF] |= PreVmmUser;
				Check("effective-user-from-pdpt",
					PreVmmTranslatePageWithReader(SyntheticVirtualPage,
						SyntheticRootPhysical, SyntheticRecursiveIndex,
						SyntheticPhysicalLimit, reader, &info) && info.User);

				ResetSyntheticPreVmmTables();
				SyntheticPreVmmTables.Root[
					(SyntheticVirtualPage >> 39) & 0x1FF] &= ~PreVmmNoExecute;
				SyntheticPreVmmTables.Pdpt[
					(SyntheticVirtualPage >> 30) & 0x1FF] &= ~PreVmmNoExecute;
				SyntheticPreVmmTables.Pd[
					(SyntheticVirtualPage >> 21) & 0x1FF] &= ~PreVmmNoExecute;
				SyntheticPreVmmTables.Pt[
					(SyntheticVirtualPage >> 12) & 0x1FF] &= ~PreVmmNoExecute;
				Check("effective-executable-only-when-all-levels-allow",
					PreVmmTranslatePageWithReader(SyntheticVirtualPage,
						SyntheticRootPhysical, SyntheticRecursiveIndex,
						SyntheticPhysicalLimit, reader, &info) && !info.NoExecute);

				ResetSyntheticPreVmmTables();
				SyntheticPreVmmTables.Pt[
					(SyntheticVirtualPage >> 12) & 0x1FF] =
					0x200000 | SyntheticPresentWritableNx;
					Check("reject-leaf-at-physical-limit",
						!PreVmmTranslatePageWithReader(SyntheticVirtualPage,
							SyntheticRootPhysical, SyntheticRecursiveIndex,
							0x200000, reader, &info));

					ResetSyntheticPreVmmTables();
					Check("identity-range-valid-backing-and-policy",
						PreVmmValidateIdentityRangeWithReader(SyntheticVirtualPage,
							PreVmmPageSize * 2, PreVmmPageSize, SyntheticRootPhysical,
							SyntheticRecursiveIndex, SyntheticPhysicalLimit, reader,
							true, true, true));

					ResetSyntheticPreVmmTables();
					SyntheticPreVmmTables.Pt[
						(SyntheticVirtualPage >> 12) & 0x1FF] =
						0x6000 | SyntheticPresentWritableNx | PreVmmCacheDisable;
						Check("identity-range-rejects-backing-mismatch",
							!PreVmmValidateIdentityRangeWithReader(SyntheticVirtualPage,
								PreVmmPageSize, PreVmmPageSize, SyntheticRootPhysical,
								SyntheticRecursiveIndex, SyntheticPhysicalLimit, reader,
								true, true, true));

						ResetSyntheticPreVmmTables();
						SyntheticPreVmmTables.Pt[
							(SyntheticVirtualPage >> 12) & 0x1FF] &=
							~PreVmmCacheDisable;
							Check("identity-range-rejects-missing-framebuffer-pcd",
								!PreVmmValidateIdentityRangeWithReader(SyntheticVirtualPage,
									PreVmmPageSize, PreVmmPageSize, SyntheticRootPhysical,
									SyntheticRecursiveIndex, SyntheticPhysicalLimit, reader,
									true, true, true));

							ResetSyntheticPreVmmTables();
							SyntheticPreVmmTables.Pdpt[
								(SyntheticVirtualPage >> 30) & 0x1FF] &= ~PreVmmWritable;
							Check("identity-range-rejects-effective-readonly",
								!PreVmmValidateIdentityRangeWithReader(SyntheticVirtualPage,
									PreVmmPageSize, PreVmmPageSize, SyntheticRootPhysical,
									SyntheticRecursiveIndex, SyntheticPhysicalLimit, reader,
									true, true));

							ResetSyntheticPreVmmTables();
							SyntheticPreVmmTables.Pd[
								(SyntheticVirtualPage >> 21) & 0x1FF] |= PreVmmUser;
							Check("identity-range-rejects-effective-user",
								!PreVmmValidateIdentityRangeWithReader(SyntheticVirtualPage,
									PreVmmPageSize, PreVmmPageSize, SyntheticRootPhysical,
									SyntheticRecursiveIndex, SyntheticPhysicalLimit, reader,
									true, true));

							ResetSyntheticPreVmmTables();
							SyntheticPreVmmTables.Pt[
								(SyntheticVirtualPage >> 12) & 0x1FF] &= ~PreVmmNoExecute;
							SyntheticPreVmmTables.Pd[
								(SyntheticVirtualPage >> 21) & 0x1FF] &= ~PreVmmNoExecute;
							SyntheticPreVmmTables.Pdpt[
								(SyntheticVirtualPage >> 30) & 0x1FF] &= ~PreVmmNoExecute;
							SyntheticPreVmmTables.Root[
								(SyntheticVirtualPage >> 39) & 0x1FF] &= ~PreVmmNoExecute;
							Check("identity-range-rejects-executable-page",
								!PreVmmValidateIdentityRangeWithReader(SyntheticVirtualPage,
									PreVmmPageSize, PreVmmPageSize, SyntheticRootPhysical,
									SyntheticRecursiveIndex, SyntheticPhysicalLimit, reader,
									true, true));

							ResetSyntheticPreVmmTables();
							Check("reject-recursive-slot-target",
								!PreVmmTranslatePageWithReader(
									MakeRecursiveAddress(SyntheticRecursiveIndex, 0, 0, 0),
									SyntheticRootPhysical, SyntheticRecursiveIndex,
									SyntheticPhysicalLimit, reader, &info));

							/* A 48-byte descriptor beginning 24 bytes before a page boundary
							 * must have both backing pages verified before it can be read. */
							ResetSyntheticPreVmmTables();
							Check("resource-map-backing-valid-partial-boundary",
								PreVmmValidateResourceMapBackingWithReader(
									SyntheticVirtualPage + PreVmmPageSize - 24, 1,
									sizeof(WINOS_BOOT_RESOURCE), SyntheticRootPhysical,
									SyntheticRecursiveIndex, SyntheticPhysicalLimit, reader));

							ResetSyntheticPreVmmTables();
							SyntheticPreVmmTables.Pt[
								((SyntheticVirtualPage + PreVmmPageSize) >> 12) & 0x1FF] =
								0x7000 | SyntheticPresentWritableNx;
								Check("resource-map-backing-rejects-second-page-mismatch",
									!PreVmmValidateResourceMapBackingWithReader(
										SyntheticVirtualPage + PreVmmPageSize - 24, 1,
										sizeof(WINOS_BOOT_RESOURCE), SyntheticRootPhysical,
										SyntheticRecursiveIndex, SyntheticPhysicalLimit, reader));

								ResetSyntheticPreVmmTables();
								SyntheticPreVmmTables.Pt[
									((SyntheticVirtualPage + PreVmmPageSize) >> 12) & 0x1FF] &=
									~PreVmmPresent;
									Check("resource-map-backing-rejects-unmapped-second-page",
										!PreVmmValidateResourceMapBackingWithReader(
											SyntheticVirtualPage + PreVmmPageSize - 24, 1,
											sizeof(WINOS_BOOT_RESOURCE), SyntheticRootPhysical,
											SyntheticRecursiveIndex, SyntheticPhysicalLimit, reader));

									ResetSyntheticPreVmmTables();
									Check("resource-map-backing-rejects-count-overflow",
										!PreVmmValidateResourceMapBackingWithReader(
											SyntheticVirtualPage, UINT64_MAX,
											sizeof(WINOS_BOOT_RESOURCE), SyntheticRootPhysical,
											SyntheticRecursiveIndex, SyntheticPhysicalLimit, reader));

									ResetSyntheticPreVmmTables();
									Check("resource-map-backing-rejects-invalid-stride",
										!PreVmmValidateResourceMapBackingWithReader(
											SyntheticVirtualPage, 1,
											sizeof(WINOS_BOOT_RESOURCE) - 1, SyntheticRootPhysical,
											SyntheticRecursiveIndex, SyntheticPhysicalLimit, reader));

									/* Boot-info backing must be proven before any header field is read. */
									ResetSyntheticPreVmmTables();
									const uint64_t boot_info_boundary =
										SyntheticVirtualPage + PreVmmPageSize -
										alignof(WINOS_BOOT_INFO);
									Check("boot-info-backing-valid-page-boundary",
										PreVmmValidateBootInfoBackingWithReader(
											boot_info_boundary, sizeof(WINOS_BOOT_INFO),
											SyntheticRootPhysical, SyntheticRecursiveIndex,
											SyntheticPhysicalLimit, reader));

									ResetSyntheticPreVmmTables();
									SyntheticPreVmmTables.Pt[
										((SyntheticVirtualPage + PreVmmPageSize) >> 12) & 0x1FF] =
										0x7000 | SyntheticPresentWritableNx;
										Check("boot-info-backing-rejects-second-page-mismatch",
											!PreVmmValidateBootInfoBackingWithReader(
												boot_info_boundary, sizeof(WINOS_BOOT_INFO),
												SyntheticRootPhysical, SyntheticRecursiveIndex,
												SyntheticPhysicalLimit, reader));

										ResetSyntheticPreVmmTables();
										SyntheticPreVmmTables.Pt[
											((SyntheticVirtualPage + PreVmmPageSize) >> 12) & 0x1FF] &=
											~PreVmmPresent;
											Check("boot-info-backing-rejects-unmapped-second-page",
												!PreVmmValidateBootInfoBackingWithReader(
													boot_info_boundary, sizeof(WINOS_BOOT_INFO),
													SyntheticRootPhysical, SyntheticRecursiveIndex,
													SyntheticPhysicalLimit, reader));

											ResetSyntheticPreVmmTables();
											Check("boot-info-backing-rejects-short-object",
												!PreVmmValidateBootInfoBackingWithReader(
													SyntheticVirtualPage, sizeof(WINOS_BOOT_INFO) - 1,
													SyntheticRootPhysical, SyntheticRecursiveIndex,
													SyntheticPhysicalLimit, reader));

											/* The complete strided memory-map array is checked before iteration. */
											ResetSyntheticPreVmmTables();
											const uint64_t memory_map_boundary =
												SyntheticVirtualPage + PreVmmPageSize -
												alignof(WINOS_MEMORY_REGION);
											Check("memory-map-backing-valid-page-boundary",
												PreVmmValidateMemoryMapBackingWithReader(
													memory_map_boundary, 2, sizeof(WINOS_MEMORY_REGION),
													SyntheticRootPhysical, SyntheticRecursiveIndex,
													SyntheticPhysicalLimit, reader));

											ResetSyntheticPreVmmTables();
											SyntheticPreVmmTables.Pt[
												((SyntheticVirtualPage + PreVmmPageSize) >> 12) & 0x1FF] =
												0x7000 | SyntheticPresentWritableNx;
												Check("memory-map-backing-rejects-second-page-mismatch",
													!PreVmmValidateMemoryMapBackingWithReader(
														memory_map_boundary, 2, sizeof(WINOS_MEMORY_REGION),
														SyntheticRootPhysical, SyntheticRecursiveIndex,
														SyntheticPhysicalLimit, reader));

												ResetSyntheticPreVmmTables();
												SyntheticPreVmmTables.Pt[
													((SyntheticVirtualPage + PreVmmPageSize) >> 12) & 0x1FF] &=
													~PreVmmPresent;
													Check("memory-map-backing-rejects-unmapped-second-page",
														!PreVmmValidateMemoryMapBackingWithReader(
															memory_map_boundary, 2, sizeof(WINOS_MEMORY_REGION),
															SyntheticRootPhysical, SyntheticRecursiveIndex,
															SyntheticPhysicalLimit, reader));

													ResetSyntheticPreVmmTables();
													Check("memory-map-backing-rejects-count-overflow",
														!PreVmmValidateMemoryMapBackingWithReader(
															SyntheticVirtualPage, UINT64_MAX,
															sizeof(WINOS_MEMORY_REGION), SyntheticRootPhysical,
															SyntheticRecursiveIndex, SyntheticPhysicalLimit, reader));

													ResetSyntheticPreVmmTables();
													Check("memory-map-backing-rejects-short-stride",
														!PreVmmValidateMemoryMapBackingWithReader(
															SyntheticVirtualPage, 1,
															sizeof(WINOS_MEMORY_REGION) - 1, SyntheticRootPhysical,
															SyntheticRecursiveIndex, SyntheticPhysicalLimit, reader));

													ResetSyntheticPreVmmTables();
													Check("memory-map-backing-rejects-empty-array",
														!PreVmmValidateMemoryMapBackingWithReader(
															SyntheticVirtualPage, 0,
															sizeof(WINOS_MEMORY_REGION), SyntheticRootPhysical,
															SyntheticRecursiveIndex, SyntheticPhysicalLimit, reader));

													DebugPortWrite(success ? "KM:BOOTVMM:TABLETEST:COMPLETE\n" :
														"KM:BOOTVMM:TABLETEST:FAILURE\n");
													return success;
	}

	bool RunPreVmmAddressPreflightTests()
	{
		DebugPortWrite("KM:BOOTVMM:PREFLIGHT:BEFORE\n");
		bool success = true;
		auto Check = [&success](const char* name, bool passed)
			{
				DebugPortWrite(passed ? "KM:BOOTVMM:PREFLIGHT:PASS " :
					"KM:BOOTVMM:PREFLIGHT:FAIL ");
				DebugPortWrite(name);
				DebugPortWrite("\n");
				success = success && passed;
			};

		Check("recursive-pml4-address",
			MakeRecursiveAddress(510, 510, 510, 510) ==
			0xFFFFFF7FBFDFE000ULL);
		Check("recursive-pdpt-address",
			MakeRecursiveAddress(510, 510, 510, 0) ==
			0xFFFFFF7FBFC00000ULL);
		Check("recursive-pd-address",
			MakeRecursiveAddress(510, 510, 0, 0) ==
			0xFFFFFF7F80000000ULL);
		Check("recursive-pt-address",
			MakeRecursiveAddress(510, 0, 0, 0) ==
			0xFFFFFF0000000000ULL);
		Check("recursive-pdpt-nonzero-index",
			MakeRecursiveAddress(510, 510, 510, 1) ==
			0xFFFFFF7FBFC01000ULL);
		Check("recursive-pd-nonzero-indices",
			MakeRecursiveAddress(510, 510, 1, 2) ==
			0xFFFFFF7F80202000ULL);
		Check("recursive-pt-nonzero-indices",
			MakeRecursiveAddress(510, 1, 2, 3) ==
			0xFFFFFF0040403000ULL);
		Check("canonical-low-range",
			IsCanonicalRange(0x1000, sizeof(WINOS_BOOT_INFO), 8));
		Check("canonical-high-range",
			IsCanonicalRange(0xFFFF800000001000ULL, 0x1000, 0x1000));
		Check("reject-noncanonical-range",
			!IsCanonicalRange(0x0000800000000000ULL, 0x1000, 1));
		Check("reject-cross-half-range",
			!IsCanonicalRange(0x00007FFFFFFFF000ULL, 0x2000, 0x1000));
		Check("reject-overflow-range",
			!IsCanonicalRange(UINT64_MAX - 7, 16, 8));
		Check("reject-misaligned-range",
			!IsCanonicalRange(0x1001, 0x1000, 0x1000));

		DebugPortWrite(success
			? "KM:BOOTVMM:PREFLIGHT:COMPLETE\n"
			: "KM:BOOTVMM:PREFLIGHT:FAILURE\n");
		return success;
	}

	bool ValidateTransitionScalars(
		const WINOS_BOOT_INFO* boot_info,
		uint64_t root_physical,
		uint64_t kernel_stack_top,
		uint64_t recursive_index,
		uint64_t* physical_limit_out)
	{
		uint64_t physical_limit = 0;
		if (physical_limit_out == nullptr ||
			!WinOS::Architecture::X86_64::GetPhysicalAddressLimit(
				&physical_limit))
			return false;

		const uint64_t boot_info_address =
			reinterpret_cast<uint64_t>(boot_info);
		if (!IsCanonicalRange(boot_info_address, sizeof(WINOS_BOOT_INFO),
			alignof(WINOS_BOOT_INFO)) ||
			root_physical == 0 ||
			(root_physical & PreVmmPageMask) != 0 ||
			(root_physical & ~PreVmmAddressMask) != 0 ||
			root_physical >= physical_limit ||
			!IsCanonicalAddress(root_physical) ||
			kernel_stack_top == 0 ||
			!IsCanonicalAddress(kernel_stack_top) ||
			(kernel_stack_top & 0xFULL) != 0 ||
			recursive_index == 0 || recursive_index > 511)
			return false;

		const uint64_t cr0 = __readcr0();
		const uint64_t cr4 = __readcr4();
		const uint64_t efer = __readmsr(0xC0000080UL);
		if ((cr0 & ((1ULL << 31) | (1ULL << 16))) !=
			((1ULL << 31) | (1ULL << 16)) ||
			/* LA57, PCIDE, PKE, CET and PKS are outside this bootstrap contract. */
			(cr4 & ((1ULL << 12) | (1ULL << 17) | (1ULL << 22) |
				(1ULL << 23) | (1ULL << 24))) != 0 ||
			(efer & (1ULL << 10)) == 0 ||
			(efer & (1ULL << 11)) == 0)
			return false;

		*physical_limit_out = physical_limit;
		return true;
	}

	struct BOOT_HANDOFF_RANGE
	{
		uint64_t Address;
		uint64_t Size;
	};

	/*
	 * Backing validation proves that each object is mapped to its expected
	 * physical pages. This second check proves that independently-owned
	 * handoff objects do not share any backing page, even when their logical
	 * byte ranges occupy disjoint portions of that page.
	 *
	 * Inclusive page bounds avoid an align-up overflow at the top of the
	 * address space: validate the byte end first, then round it outward with
	 * the page mask.
	 */
	bool AreBootHandoffRangesDisjoint(
		const BOOT_HANDOFF_RANGE* ranges,
		uint64_t range_count)
	{
		if (ranges == nullptr || range_count == 0)
			return false;

		for (uint64_t i = 0; i < range_count; ++i)
		{
			if (ranges[i].Address == 0 || ranges[i].Size == 0 ||
				ranges[i].Address > UINT64_MAX - (ranges[i].Size - 1))
				return false;

			const uint64_t first_i =
				ranges[i].Address & ~PreVmmPageMask;
			const uint64_t last_i =
				(ranges[i].Address + ranges[i].Size - 1) |
				PreVmmPageMask;

			for (uint64_t j = i + 1; j < range_count; ++j)
			{
				if (ranges[j].Address == 0 || ranges[j].Size == 0 ||
					ranges[j].Address > UINT64_MAX - (ranges[j].Size - 1))
					return false;

				const uint64_t first_j =
					ranges[j].Address & ~PreVmmPageMask;
				const uint64_t last_j =
					(ranges[j].Address + ranges[j].Size - 1) |
					PreVmmPageMask;

				if (first_i <= last_j && first_j <= last_i)
					return false;
			}
		}
		return true;
	}

	bool RunBootHandoffRangeSeparationTests()
	{
		DebugPortWrite("KM:BOOTRANGE:PREFLIGHT:BEFORE\n");
		bool success = true;
		auto Check = [&success](const char* name, bool passed)
			{
				DebugPortWrite(passed ? "KM:BOOTRANGE:PREFLIGHT:PASS " :
					"KM:BOOTRANGE:PREFLIGHT:FAIL ");
				DebugPortWrite(name);
				DebugPortWrite("\n");
				success = success && passed;
			};

		const BOOT_HANDOFF_RANGE adjacent[] =
		{
			{ 0x1000, 0x1000 }, { 0x2000, 0x1000 }, { 0x4000, 0x1000 }
		};
		Check("accept-adjacent-ranges",
			AreBootHandoffRangesDisjoint(adjacent, 3));

		const BOOT_HANDOFF_RANGE page_boundary_adjacent[] =
		{
			{ 0x1003, 0x0FFD }, { 0x2000, 0x1000 }
		};
		Check("accept-page-boundary-adjacency",
			AreBootHandoffRangesDisjoint(page_boundary_adjacent, 2));

		const BOOT_HANDOFF_RANGE same_page_disjoint_bytes[] =
		{
			{ 0x1100, 0x0100 }, { 0x1200, 0x0100 }
		};
		Check("reject-same-page-disjoint-objects",
			!AreBootHandoffRangesDisjoint(same_page_disjoint_bytes, 2));

		const BOOT_HANDOFF_RANGE cross_page_alias[] =
		{
			{ 0x1FF0, 0x0020 }, { 0x2FF0, 0x0020 }
		};
		Check("reject-cross-page-backing-alias",
			!AreBootHandoffRangesDisjoint(cross_page_alias, 2));

		const BOOT_HANDOFF_RANGE canonical_edge_adjacent[] =
		{
			{ 0x00007FFFFFFFF000ULL, 0x1000 },
			{ 0xFFFF800000000000ULL, 0x1000 }
		};
		Check("accept-canonical-half-boundary-separation",
			AreBootHandoffRangesDisjoint(canonical_edge_adjacent, 2));

		const BOOT_HANDOFF_RANGE overlap[] =
		{
			{ 0x1000, 0x2000 }, { 0x2FFF, 0x1000 }
		};
		Check("reject-partial-overlap",
			!AreBootHandoffRangesDisjoint(overlap, 2));

		const BOOT_HANDOFF_RANGE containment[] =
		{
			{ 0x1000, 0x4000 }, { 0x2000, 0x1000 }
		};
		Check("reject-contained-range",
			!AreBootHandoffRangesDisjoint(containment, 2));

		const BOOT_HANDOFF_RANGE zero[] =
		{
			{ 0x1000, 0x1000 }, { 0x3000, 0 }
		};
		Check("reject-zero-sized-range",
			!AreBootHandoffRangesDisjoint(zero, 2));

		const BOOT_HANDOFF_RANGE overflow[] =
		{
			{ UINT64_MAX - 0x7FF, 0x1000 }
		};
		Check("reject-overflowing-range",
			!AreBootHandoffRangesDisjoint(overflow, 1));

		DebugPortWrite(success
			? "KM:BOOTRANGE:PREFLIGHT:COMPLETE\n"
			: "KM:BOOTRANGE:PREFLIGHT:FAILED\n");
		return success;
	}

	typedef bool (*PRE_VMM_READ_METADATA)(
		void* context,
		uint64_t address,
		void* destination,
		uint64_t size);

	struct PRE_VMM_METADATA_READER
	{
		void* Context;
		PRE_VMM_READ_METADATA ReadMetadata;
	};

	bool ReadLivePreVmmMetadata(
		void*,
		uint64_t address,
		void* destination,
		uint64_t size)
	{
		if (address == 0 || destination == nullptr || size == 0 ||
			address > UINT64_MAX - (size - 1) ||
			!IsCanonicalRange(address, size, 1))
			return false;

		const volatile uint8_t* source =
			reinterpret_cast<const volatile uint8_t*>(
				static_cast<uintptr_t>(address));
		auto* output = static_cast<uint8_t*>(destination);
		for (uint64_t index = 0; index < size; ++index)
			output[index] = source[index];
		return true;
	}

	/*
	 * Shared consumer-side handoff verifier. Every metadata load is routed
	 * through the injected metadata reader, and every page-table read,
	 * including the recursive root slot, is routed through the PTE reader.
	 * Callers must establish any execution-context preconditions (notably
	 * active CR3 equality for the live path) before entering this core.
	 */
	bool PreVmmVerifyBootHandoffWithReaders(
		uint64_t boot_info_address,
		uint64_t root_physical,
		uint64_t kernel_stack_top,
		uint32_t recursive_index,
		uint64_t physical_limit,
		uint64_t current_stack_address,
		const PRE_VMM_PAGE_TABLE_READER& page_table_reader,
		const PRE_VMM_METADATA_READER& metadata_reader,
		bool emit_diagnostics = false)
	{
		auto Reject = [emit_diagnostics](const char* reason)
			{
				if (emit_diagnostics)
				{
					DebugPortWrite("KM:HANDOFF:REJECT:");
					DebugPortWrite(reason);
					DebugPortWrite("\n");
				}
				return false;
			};

		if (page_table_reader.ReadEntry == nullptr ||
			metadata_reader.ReadMetadata == nullptr ||
			!PreVmmValidateBootInfoBackingWithReader(
				boot_info_address, sizeof(WINOS_BOOT_INFO), root_physical,
				recursive_index, physical_limit, page_table_reader))
			return Reject("reader-or-boot-info-backing");

		_ReadBarrier();
		_mm_lfence();

		WINOS_BOOT_INFO boot_info{};
		if (!metadata_reader.ReadMetadata(metadata_reader.Context,
			boot_info_address, &boot_info, sizeof(boot_info)))
			return Reject("boot-info-read");

		if (boot_info.Magic != WINOS_BOOT_PROTOCOL_MAGIC ||
			boot_info.Version != WINOS_BOOT_PROTOCOL_VERSION ||
			boot_info.HeaderSize < sizeof(WINOS_BOOT_INFO) ||
			boot_info.Architecture != WINOS_BOOT_ARCH_X86_64 ||
			boot_info.Flags != 0 || boot_info.Reserved != 0 ||
			boot_info.ArchitectureDataSize <
			sizeof(WINOS_BOOT_X86_64_STATE))
			return Reject("boot-info-header");

		if (!PreVmmValidateIdentityRangeWithReader(
			boot_info.ArchitectureDataAddress,
			sizeof(WINOS_BOOT_X86_64_STATE),
			alignof(WINOS_BOOT_X86_64_STATE), root_physical,
			recursive_index, physical_limit, page_table_reader,
			true, true))
			return Reject("architecture-state-backing");

		_ReadBarrier();
		_mm_lfence();

		WINOS_BOOT_X86_64_STATE state{};
		if (!metadata_reader.ReadMetadata(metadata_reader.Context,
			boot_info.ArchitectureDataAddress, &state, sizeof(state)))
			return Reject("architecture-state-read");

		if (state.Flags != 0 ||
			state.PageTableRootPhysicalAddress != root_physical ||
			state.PageTableRootVirtualAddress != root_physical ||
			state.RecursiveMappingIndex != recursive_index ||
			state.KernelStackBase == 0 ||
			state.KernelStackSize < PreVmmPageSize ||
			(state.KernelStackBase & PreVmmPageMask) != 0 ||
			(state.KernelStackSize & PreVmmPageMask) != 0 ||
			state.KernelStackBase >
			UINT64_MAX - state.KernelStackSize ||
			state.KernelStackBase + state.KernelStackSize != kernel_stack_top ||
			state.StackBase == 0 || state.StackSize < PreVmmPageSize ||
			(state.StackBase & PreVmmPageMask) != 0 ||
			(state.StackSize & PreVmmPageMask) != 0 ||
			state.StackBase > UINT64_MAX - state.StackSize)
			return Reject("architecture-state-fields");

		if (!PreVmmValidateIdentityRangeWithReader(
			state.StackBase, state.StackSize, PreVmmPageSize,
			root_physical, recursive_index, physical_limit,
			page_table_reader, true, true) ||
			!PreVmmValidateIdentityRangeWithReader(
				state.KernelStackBase, state.KernelStackSize,
				PreVmmPageSize, root_physical, recursive_index,
				physical_limit, page_table_reader, true, true))
			return Reject("transition-or-kernel-stack-mapping");

		if (current_stack_address < state.StackBase ||
			current_stack_address >= state.StackBase + state.StackSize)
			return Reject("current-transition-stack-range");

		const WINOS_BOOTSTRAP_MEMORY& arena = boot_info.BootstrapMemory;
		WinOS::Memory::BootstrapMemoryLayout arena_layout{};
		if (arena.VirtualAddress != arena.PhysicalAddress ||
			!WinOS::Memory::ValidateBootstrapMemoryLayout(
				arena, PreVmmPageSize, physical_limit, &arena_layout) ||
			!WinOS::Memory::IsBootstrapPageTableRootInPool(
				arena_layout, root_physical) ||
			!PreVmmValidateIdentityRangeWithReader(
				arena.VirtualAddress, arena.Size, PreVmmPageSize,
				root_physical, recursive_index, physical_limit,
				page_table_reader, true, true))
			return Reject("bootstrap-arena-layout-or-mapping");

		if (!PreVmmValidateMemoryMapBackingWithReader(
			boot_info.MemoryMapAddress, boot_info.MemoryMapCount,
			boot_info.MemoryMapEntrySize, root_physical,
			recursive_index, physical_limit, page_table_reader))
			return Reject("memory-map-backing");

		const WINOS_FRAMEBUFFER& framebuffer = boot_info.Framebuffer;
		if ((framebuffer.Flags & WINOS_FRAMEBUFFER_PRESENT) == 0 ||
			(framebuffer.Flags & (WINOS_FRAMEBUFFER_MAPPED |
				WINOS_FRAMEBUFFER_WRITABLE)) !=
			(WINOS_FRAMEBUFFER_MAPPED | WINOS_FRAMEBUFFER_WRITABLE) ||
			framebuffer.VirtualAddress != framebuffer.PhysicalAddress ||
			!PreVmmValidateIdentityRangeWithReader(
				framebuffer.VirtualAddress, framebuffer.Size, 1,
				root_physical, recursive_index, physical_limit,
				page_table_reader, true, true, true))
			return Reject("framebuffer-policy-or-mapping");

		if (boot_info.MemoryMapCount >
			UINT64_MAX / boot_info.MemoryMapEntrySize)
			return Reject("memory-map-size-overflow");
		const uint64_t memory_map_bytes =
			boot_info.MemoryMapCount * boot_info.MemoryMapEntrySize;
		const BOOT_HANDOFF_RANGE owned_ranges[] =
		{
			{ boot_info_address, sizeof(WINOS_BOOT_INFO) },
			{ boot_info.ArchitectureDataAddress,
				sizeof(WINOS_BOOT_X86_64_STATE) },
			{ boot_info.MemoryMapAddress, memory_map_bytes },
			{ arena.VirtualAddress, arena.Size },
			{ state.StackBase, state.StackSize },
			{ state.KernelStackBase, state.KernelStackSize },
			{ framebuffer.VirtualAddress, framebuffer.Size }
		};
		return AreBootHandoffRangesDisjoint(
			owned_ranges, sizeof(owned_ranges) / sizeof(owned_ranges[0]));
	}

#if defined(WINOS_DEBUG_RUN_STARTUP_PREFLIGHT_TESTS)
	struct SYNTHETIC_BOOT_PRODUCER_FIXTURE
	{
		PRE_VMM_SYNTHETIC_TABLES Tables{};
		WINOS_BOOT_INFO BootInfo{};
		WINOS_BOOT_X86_64_STATE ArchitectureState{};
		WINOS_MEMORY_REGION MemoryMap[2]{};
		uint64_t BootInfoReads = 0;
		uint64_t ArchitectureStateReads = 0;
		uint64_t MemoryMapReads = 0;
		uint64_t BootInfoAddress = 0;
		uint64_t ArchitectureStateAddress = 0;
		uint64_t MemoryMapAddress = 0;
	};

	SYNTHETIC_BOOT_PRODUCER_FIXTURE SyntheticBootProducerFixture{};

	constexpr uint64_t SyntheticProducerArenaBase = 0x01000000ULL;
	constexpr uint64_t SyntheticProducerArenaSize = 0x00010000ULL;
	constexpr uint64_t SyntheticProducerRootPhysical = 0x01001000ULL;
	constexpr uint64_t SyntheticProducerPdptPhysical = 0x01002000ULL;
	constexpr uint64_t SyntheticProducerPdPhysical = 0x01003000ULL;
	constexpr uint64_t SyntheticProducerPtPhysical = 0x01004000ULL;
	constexpr uint64_t SyntheticProducerBootInfoAddress = 0x01010FF0ULL;
	constexpr uint64_t SyntheticProducerStateAddress = 0x01012000ULL;
	constexpr uint64_t SyntheticProducerMemoryMapAddress = 0x01013000ULL;
	constexpr uint64_t SyntheticProducerTransitionStackBase = 0x01014000ULL;
	constexpr uint64_t SyntheticProducerKernelStackBase = 0x01016000ULL;
	constexpr uint64_t SyntheticProducerFramebufferAddress = 0x01018000ULL;
	constexpr uint64_t SyntheticProducerKernelImageBase = 0x01020000ULL;
	constexpr uint64_t SyntheticProducerPhysicalLimit = 0x04000000ULL;

	void ResetSyntheticBootProducerFixture(
		SYNTHETIC_BOOT_PRODUCER_FIXTURE& fixture)
	{
		volatile uint8_t* bytes =
			reinterpret_cast<volatile uint8_t*>(&fixture);

		for (uint64_t i = 0; i < sizeof(fixture); ++i)
			bytes[i] = 0;
		fixture.BootInfoAddress = SyntheticProducerBootInfoAddress;
		fixture.ArchitectureStateAddress = SyntheticProducerStateAddress;
		fixture.MemoryMapAddress = SyntheticProducerMemoryMapAddress;

		const uint64_t table_flags =
			PreVmmPresent | PreVmmWritable | PreVmmNoExecute;
		fixture.Tables.Root[SyntheticRecursiveIndex] =
			SyntheticProducerRootPhysical | table_flags;
		fixture.Tables.Root[0] =
			SyntheticProducerPdptPhysical | table_flags;
		fixture.Tables.Pdpt[0] =
			SyntheticProducerPdPhysical | table_flags;
		fixture.Tables.Pd[8] =
			SyntheticProducerPtPhysical | table_flags;

		/*
		 * All fixture addresses are within one 2 MiB leaf-table window.
		 * Identity-map the arena and all handoff objects; the framebuffer
		 * additionally receives the cache-disable policy required by v3.
		 */
		for (uint32_t page = 0; page <= 24; ++page)
		{
			const uint64_t address =
				SyntheticProducerArenaBase +
				static_cast<uint64_t>(page) * PreVmmPageSize;
			uint64_t entry = address | table_flags;
			if (page == 24)
				entry |= PreVmmCacheDisable;
			fixture.Tables.Pt[(address >> 12) & 0x1FF] = entry;
		}

		fixture.BootInfo.Magic = WINOS_BOOT_PROTOCOL_MAGIC;
		fixture.BootInfo.Version = WINOS_BOOT_PROTOCOL_VERSION;
		fixture.BootInfo.HeaderSize = sizeof(WINOS_BOOT_INFO);
		fixture.BootInfo.Architecture = WINOS_BOOT_ARCH_X86_64;
		fixture.BootInfo.MemoryMapAddress = fixture.MemoryMapAddress;
		fixture.BootInfo.MemoryMapCount = 2;
		fixture.BootInfo.MemoryMapEntrySize = sizeof(WINOS_MEMORY_REGION);
		fixture.BootInfo.ArchitectureDataAddress =
			fixture.ArchitectureStateAddress;
		fixture.BootInfo.ArchitectureDataSize =
			sizeof(WINOS_BOOT_X86_64_STATE);

		fixture.BootInfo.BootstrapMemory.PhysicalAddress =
			SyntheticProducerArenaBase;
		fixture.BootInfo.BootstrapMemory.VirtualAddress =
			SyntheticProducerArenaBase;
		fixture.BootInfo.BootstrapMemory.Size =
			SyntheticProducerArenaSize;
		fixture.BootInfo.BootstrapMemory.BitmapOffset = 0x5000;
		fixture.BootInfo.BootstrapMemory.BitmapSize = 0x1000;
		fixture.BootInfo.BootstrapMemory.PageTablePoolOffset = 0x1000;
		fixture.BootInfo.BootstrapMemory.PageTablePoolSize = 0x4000;

		fixture.BootInfo.Framebuffer.PhysicalAddress =
			SyntheticProducerFramebufferAddress;
		fixture.BootInfo.Framebuffer.VirtualAddress =
			SyntheticProducerFramebufferAddress;
		fixture.BootInfo.Framebuffer.Size = PreVmmPageSize;
		fixture.BootInfo.Framebuffer.Width = 640;
		fixture.BootInfo.Framebuffer.Height = 480;
		fixture.BootInfo.Framebuffer.PixelsPerScanLine = 640;
		fixture.BootInfo.Framebuffer.PixelFormat =
			WINOS_PIXEL_FORMAT_RGB_RESERVED_8;
		fixture.BootInfo.Framebuffer.Flags =
			WINOS_FRAMEBUFFER_PRESENT |
			WINOS_FRAMEBUFFER_MAPPED |
			WINOS_FRAMEBUFFER_WRITABLE;

		fixture.ArchitectureState.PageTableRootPhysicalAddress =
			SyntheticProducerRootPhysical;
		fixture.ArchitectureState.PageTableRootVirtualAddress =
			SyntheticProducerRootPhysical;
		fixture.ArchitectureState.StackBase =
			SyntheticProducerTransitionStackBase;
		fixture.ArchitectureState.StackSize = 0x2000;
		fixture.ArchitectureState.KernelStackBase =
			SyntheticProducerKernelStackBase;
		fixture.ArchitectureState.KernelStackSize = 0x2000;
		fixture.ArchitectureState.RecursiveMappingIndex =
			SyntheticRecursiveIndex;

		/* Live allocations are reserved; only the lower range is usable. */
		fixture.MemoryMap[0] = {
			0, SyntheticProducerArenaBase, WINOS_MEMORY_USABLE, 0, 0
		};
		fixture.MemoryMap[1] = {
			SyntheticProducerArenaBase, 0x00100000ULL,
			WINOS_MEMORY_RESERVED, 0, 0
		};
	}

	bool ReadSyntheticBootProducerEntry(
		void* context,
		uint64_t table_physical,
		uint64_t,
		uint32_t index,
		uint64_t* entry_out)
	{
		if (context == nullptr || entry_out == nullptr || index > 511)
			return false;
		auto* fixture =
			static_cast<SYNTHETIC_BOOT_PRODUCER_FIXTURE*>(context);
		if (table_physical == SyntheticProducerRootPhysical)
		{
			const uint64_t root_mapping =
				fixture->Tables.Pt[
					(SyntheticProducerRootPhysical >> 12) & 0x1FF];
			if ((root_mapping & PreVmmPresent) == 0 ||
				(root_mapping & PreVmmAddressMask) !=
				SyntheticProducerRootPhysical)
				return false;
			*entry_out = fixture->Tables.Root[index];
			return true;
		}
		if (table_physical == SyntheticProducerPdptPhysical)
		{
			*entry_out = fixture->Tables.Pdpt[index];
			return true;
		}
		if (table_physical == SyntheticProducerPdPhysical)
		{
			*entry_out = fixture->Tables.Pd[index];
			return true;
		}
		if (table_physical == SyntheticProducerPtPhysical)
		{
			*entry_out = fixture->Tables.Pt[index];
			return true;
		}
		return false;
	}

	bool CopySyntheticBytes(
		const void* source,
		void* destination,
		uint64_t size)
	{
		if (source == nullptr || destination == nullptr || size == 0)
			return false;
		const auto* input = static_cast<const uint8_t*>(source);
		auto* output = static_cast<uint8_t*>(destination);
		for (uint64_t index = 0; index < size; ++index)
			output[index] = input[index];
		return true;
	}

	bool ReadSyntheticBootProducerMetadata(
		void* context,
		uint64_t address,
		void* destination,
		uint64_t size)
	{
		if (context == nullptr || destination == nullptr || size == 0)
			return false;
		auto* fixture =
			static_cast<SYNTHETIC_BOOT_PRODUCER_FIXTURE*>(context);

		if (address == fixture->BootInfoAddress &&
			size == sizeof(WINOS_BOOT_INFO))
		{
			++fixture->BootInfoReads;
			return CopySyntheticBytes(
				&fixture->BootInfo, destination, size);
		}
		if (address == fixture->ArchitectureStateAddress &&
			size == sizeof(WINOS_BOOT_X86_64_STATE))
		{
			++fixture->ArchitectureStateReads;
			return CopySyntheticBytes(
				&fixture->ArchitectureState, destination, size);
		}
		if (fixture->BootInfo.MemoryMapEntrySize == 0 ||
			fixture->BootInfo.MemoryMapCount >
			UINT64_MAX / fixture->BootInfo.MemoryMapEntrySize)
			return false;
		const uint64_t map_bytes =
			fixture->BootInfo.MemoryMapCount *
			fixture->BootInfo.MemoryMapEntrySize;
		if (fixture->MemoryMapAddress > UINT64_MAX - map_bytes)
			return false;
		if (address >= fixture->MemoryMapAddress &&
			address <= UINT64_MAX - size &&
			address + size <= fixture->MemoryMapAddress + map_bytes)
		{
			++fixture->MemoryMapReads;
			const uint64_t offset = address - fixture->MemoryMapAddress;
			if (map_bytes > sizeof(fixture->MemoryMap) ||
				offset > map_bytes || size > map_bytes - offset)
				return false;
			const auto* map_bytes_source =
				reinterpret_cast<const uint8_t*>(fixture->MemoryMap);
			return CopySyntheticBytes(
				map_bytes_source + offset, destination, size);
		}
		return false;
	}

	bool SyntheticProducerMapKeepsLiveAllocationsReserved(
		const SYNTHETIC_BOOT_PRODUCER_FIXTURE& fixture)
	{
		const uint64_t boot_info_first =
			fixture.BootInfoAddress & ~PreVmmPageMask;
		const uint64_t boot_info_last =
			(fixture.BootInfoAddress + sizeof(WINOS_BOOT_INFO) - 1) |
			PreVmmPageMask;
		const BOOT_HANDOFF_RANGE live_physical_ranges[] =
		{
			{ SyntheticProducerKernelImageBase, 0x8000 },
			{ SyntheticProducerRootPhysical, 0x4000 },
			{ boot_info_first, boot_info_last - boot_info_first + 1 },
			{ fixture.ArchitectureStateAddress,
				sizeof(WINOS_BOOT_X86_64_STATE) },
			{ fixture.MemoryMapAddress,
				fixture.BootInfo.MemoryMapCount *
					fixture.BootInfo.MemoryMapEntrySize },
			{ fixture.BootInfo.BootstrapMemory.PhysicalAddress,
				fixture.BootInfo.BootstrapMemory.Size },
			{ fixture.ArchitectureState.StackBase,
				fixture.ArchitectureState.StackSize },
			{ fixture.ArchitectureState.KernelStackBase,
				fixture.ArchitectureState.KernelStackSize },
			{ fixture.BootInfo.Framebuffer.PhysicalAddress,
				fixture.BootInfo.Framebuffer.Size }
		};

		for (const auto& live : live_physical_ranges)
		{
			if (live.Address == 0 || live.Size == 0 ||
				live.Address > UINT64_MAX - live.Size)
				return false;
			const uint64_t live_end = live.Address + live.Size;
			for (const auto& region : fixture.MemoryMap)
			{
				if (region.Length == 0 ||
					region.Type != WINOS_MEMORY_USABLE)
					continue;
				if (region.Base > UINT64_MAX - region.Length)
					return false;
				const uint64_t region_end = region.Base + region.Length;
				if (live.Address < region_end && region.Base < live_end)
					return false;
			}
		}
		return true;
	}

	bool RunSyntheticBootProducerFixtureTests()
	{
		DebugPortWrite("KM:BOOTPRODUCER:FIXTURE:BEFORE\n");
		auto& fixture = SyntheticBootProducerFixture;
		bool success = true;
		auto Check = [&success](const char* name, bool passed)
			{
				DebugPortWrite(passed ? "KM:BOOTPRODUCER:FIXTURE:PASS " :
					"KM:BOOTPRODUCER:FIXTURE:FAIL ");
				DebugPortWrite(name);
				DebugPortWrite("\n");
				success = success && passed;
			};
		auto RunCore = [&fixture]()
			{
				const PRE_VMM_PAGE_TABLE_READER page_reader{
					&fixture, &ReadSyntheticBootProducerEntry };
				const PRE_VMM_METADATA_READER metadata_reader{
					&fixture, &ReadSyntheticBootProducerMetadata };
				return PreVmmVerifyBootHandoffWithReaders(
					fixture.BootInfoAddress,
					SyntheticProducerRootPhysical,
					SyntheticProducerKernelStackBase + 0x2000,
					SyntheticRecursiveIndex,
					SyntheticProducerPhysicalLimit,
					SyntheticProducerTransitionStackBase + 0x1000,
					page_reader, metadata_reader);
			};

		ResetSyntheticBootProducerFixture(fixture);
		Check("accept-valid-external-metadata-layout",
			RunCore() && fixture.BootInfoReads == 1 &&
			fixture.ArchitectureStateReads == 1 &&
			fixture.MemoryMapReads == 0);

		ResetSyntheticBootProducerFixture(fixture);
		fixture.Tables.Pt[(SyntheticProducerBootInfoAddress >> 12) & 0x1FF] = 0;
		Check("reject-boot-info-unmapped-first-backing-page-before-read",
			!RunCore() && fixture.BootInfoReads == 0);

		ResetSyntheticBootProducerFixture(fixture);
		fixture.Tables.Pt[((SyntheticProducerBootInfoAddress >> 12) & 0x1FF) + 1] = 0;
		Check("reject-boot-info-unmapped-second-backing-page-before-read",
			!RunCore() && fixture.BootInfoReads == 0);

		ResetSyntheticBootProducerFixture(fixture);
		fixture.Tables.Pt[((SyntheticProducerBootInfoAddress >> 12) & 0x1FF) + 1] =
			0x03000000ULL | PreVmmPresent | PreVmmWritable | PreVmmNoExecute;
		Check("reject-boot-info-mismatched-second-backing-page-before-read",
			!RunCore() && fixture.BootInfoReads == 0);

		ResetSyntheticBootProducerFixture(fixture);
		fixture.Tables.Pt[(SyntheticProducerRootPhysical >> 12) & 0x1FF] = 0;
		Check("reject-unavailable-identity-root-before-metadata-read",
			!RunCore() && fixture.BootInfoReads == 0);

		ResetSyntheticBootProducerFixture(fixture);
		fixture.Tables.Root[SyntheticRecursiveIndex] &= ~PreVmmPresent;
		Check("reject-malformed-recursive-root-before-metadata-read",
			!RunCore() && fixture.BootInfoReads == 0);

		ResetSyntheticBootProducerFixture(fixture);
		fixture.Tables.Pt[(SyntheticProducerStateAddress >> 12) & 0x1FF] = 0;
		Check("reject-state-backing-before-state-read",
			!RunCore() && fixture.BootInfoReads == 1 &&
			fixture.ArchitectureStateReads == 0);

		ResetSyntheticBootProducerFixture(fixture);
		fixture.Tables.Pt[(SyntheticProducerStateAddress >> 12) & 0x1FF] &=
			~PreVmmWritable;
		Check("reject-read-only-state-before-state-read",
			!RunCore() && fixture.ArchitectureStateReads == 0);

		ResetSyntheticBootProducerFixture(fixture);
		fixture.Tables.Pt[(SyntheticProducerStateAddress >> 12) & 0x1FF] |=
			PreVmmUser;
		Check("reject-user-state-before-state-read",
			!RunCore() && fixture.ArchitectureStateReads == 0);

		ResetSyntheticBootProducerFixture(fixture);
		fixture.Tables.Pt[(SyntheticProducerStateAddress >> 12) & 0x1FF] &=
			~PreVmmNoExecute;
		Check("accept-leaf-executable-when-parent-enforces-nx",
			RunCore() && fixture.ArchitectureStateReads == 1);

		ResetSyntheticBootProducerFixture(fixture);
		fixture.Tables.Pt[(SyntheticProducerMemoryMapAddress >> 12) & 0x1FF] = 0;
		Check("reject-memory-map-backing-before-map-consumption",
			!RunCore() && fixture.BootInfoReads == 1 &&
			fixture.ArchitectureStateReads == 1 &&
			fixture.MemoryMapReads == 0);

		ResetSyntheticBootProducerFixture(fixture);
		fixture.BootInfo.MemoryMapCount = UINT64_MAX;
		Check("reject-memory-map-count-overflow-before-map-consumption",
			!RunCore() && fixture.MemoryMapReads == 0);

		ResetSyntheticBootProducerFixture(fixture);
		fixture.BootInfo.MemoryMapCount = 0;
		Check("reject-empty-memory-map-before-map-consumption",
			!RunCore() && fixture.MemoryMapReads == 0);

		ResetSyntheticBootProducerFixture(fixture);
		fixture.BootInfo.MemoryMapEntrySize =
			static_cast<uint32_t>(sizeof(WINOS_MEMORY_REGION) - 8);
		Check("reject-short-memory-map-stride-before-map-consumption",
			!RunCore() && fixture.MemoryMapReads == 0);

		ResetSyntheticBootProducerFixture(fixture);
		fixture.ArchitectureStateAddress =
			fixture.BootInfoAddress - 0x100;
		fixture.BootInfo.ArchitectureDataAddress =
			fixture.ArchitectureStateAddress;
		Check("reject-disjoint-objects-sharing-one-backing-page",
			!RunCore() && fixture.BootInfoReads == 1 &&
			fixture.ArchitectureStateReads == 1);

		ResetSyntheticBootProducerFixture(fixture);
		fixture.ArchitectureState.StackBase = 0;
		Check("reject-invalid-transition-stack",
			!RunCore() && fixture.ArchitectureStateReads == 1);

		ResetSyntheticBootProducerFixture(fixture);
		fixture.BootInfo.BootstrapMemory.PageTablePoolSize = 0;
		Check("reject-invalid-bootstrap-arena",
			!RunCore() && fixture.ArchitectureStateReads == 1);

		ResetSyntheticBootProducerFixture(fixture);
		fixture.Tables.Pt[(SyntheticProducerFramebufferAddress >> 12) & 0x1FF] &=
			~PreVmmCacheDisable;
		Check("reject-framebuffer-cache-policy",
			!RunCore() && fixture.ArchitectureStateReads == 1);

		ResetSyntheticBootProducerFixture(fixture);
		Check("producer-oracle-accepts-live-pages-as-reserved",
			SyntheticProducerMapKeepsLiveAllocationsReserved(fixture));
		fixture.MemoryMap[1].Type = WINOS_MEMORY_USABLE;
		Check("producer-oracle-rejects-live-pages-as-usable",
			!SyntheticProducerMapKeepsLiveAllocationsReserved(fixture));

		DebugPortWrite(success
			? "KM:BOOTPRODUCER:FIXTURE:COMPLETE\n"
			: "KM:BOOTPRODUCER:FIXTURE:FAILED\n");
		return success;
	}
#endif

	/*
	 * Live wrapper: preserve the active-CR3 precondition, then supply readers
	 * that access the current producer hierarchy and its already-validated
	 * identity-mapped metadata.
	 */
	bool PreVmmVerifyBootHandoff(
		const WINOS_BOOT_INFO* boot_info,
		uint64_t root_physical,
		uint64_t kernel_stack_top,
		uint32_t recursive_index,
		uint64_t physical_limit)
	{
		if ((__readcr3() & PreVmmAddressMask) != root_physical)
		{
			DebugPortWrite("KM:HANDOFF:REJECT:cr3-root-mismatch\n");
			return false;
		}

		uint64_t root_context = root_physical;
		const PRE_VMM_PAGE_TABLE_READER page_table_reader{
			&root_context, &ReadLivePreVmmEntry };
		const PRE_VMM_METADATA_READER metadata_reader{
			nullptr, &ReadLivePreVmmMetadata };
		volatile uint8_t current_stack_probe = 0;
		const uint64_t current_stack_address =
			reinterpret_cast<uint64_t>(&current_stack_probe);

		return PreVmmVerifyBootHandoffWithReaders(
			reinterpret_cast<uint64_t>(boot_info), root_physical,
			kernel_stack_top, recursive_index, physical_limit,
			current_stack_address, page_table_reader, metadata_reader, true);
	}

	bool ValidateBootTransitionInputs(
		const WINOS_BOOT_INFO* boot_info,
		uint64_t page_table_root_physical,
		uint64_t kernel_stack_top,
		bool check_transition_arguments = true)
	{
		uint64_t physical_address_limit_exclusive = 0;
		if (!WinOS::Architecture::X86_64::GetPhysicalAddressLimit(
			&physical_address_limit_exclusive))
			return false;

		constexpr uint64_t PageSize = 4096;
		constexpr uint64_t PageMask = PageSize - 1;
		constexpr uint64_t AddressMask = 0x000FFFFFFFFFF000ULL;

		if (boot_info == nullptr)
			return false;

		const uint64_t boot_info_address =
			reinterpret_cast<uint64_t>(boot_info);
		if ((boot_info_address % alignof(WINOS_BOOT_INFO)) != 0 ||
			!IsCanonicalAddress(boot_info_address) ||
			boot_info_address > UINT64_MAX - sizeof(WINOS_BOOT_INFO) ||
			!IsCanonicalAddress(boot_info_address + sizeof(WINOS_BOOT_INFO) - 1) ||
			(boot_info_address >> 48) !=
			((boot_info_address + sizeof(WINOS_BOOT_INFO) - 1) >> 48))
			return false;

		if (boot_info->Magic != WINOS_BOOT_PROTOCOL_MAGIC ||
			boot_info->Version != WINOS_BOOT_PROTOCOL_VERSION ||
			boot_info->HeaderSize < sizeof(WINOS_BOOT_INFO) ||
			boot_info->Architecture != WINOS_BOOT_ARCH_X86_64 ||
			boot_info->Flags != 0 || boot_info->Reserved != 0)
			return false;

		const uint64_t state_address = boot_info->ArchitectureDataAddress;
		if (state_address == 0 ||
			boot_info->ArchitectureDataSize < sizeof(WINOS_BOOT_X86_64_STATE) ||
			(state_address % alignof(WINOS_BOOT_X86_64_STATE)) != 0 ||
			state_address > UINT64_MAX - sizeof(WINOS_BOOT_X86_64_STATE) ||
			!IsCanonicalAddress(state_address) ||
			!IsCanonicalAddress(state_address +
				sizeof(WINOS_BOOT_X86_64_STATE) - 1) ||
			(state_address >> 48) !=
			((state_address + sizeof(WINOS_BOOT_X86_64_STATE) - 1) >> 48))
			return false;

		const auto* state =
			reinterpret_cast<const WINOS_BOOT_X86_64_STATE*>(state_address);
		if (state->Flags != 0 ||
			state->RecursiveMappingIndex == 0 ||
			state->RecursiveMappingIndex > 511 ||
			(check_transition_arguments &&
				state->PageTableRootPhysicalAddress != page_table_root_physical) ||
			state->PageTableRootPhysicalAddress == 0 ||
			(state->PageTableRootPhysicalAddress & PageMask) != 0 ||
			(state->PageTableRootPhysicalAddress & ~AddressMask) != 0 ||
			state->PageTableRootPhysicalAddress >= physical_address_limit_exclusive ||
			(state->PageTableRootVirtualAddress & PageMask) != 0 ||
			!IsCanonicalAddress(state->PageTableRootVirtualAddress))
			return false;

		if (state->StackBase == 0 ||
			state->StackSize < PageSize ||
			(state->StackBase & PageMask) != 0 ||
			(state->StackSize & PageMask) != 0 ||
			state->StackBase > UINT64_MAX - state->StackSize ||
			!IsCanonicalAddress(state->StackBase) ||
			!IsCanonicalAddress(state->StackBase + state->StackSize - 1) ||
			(state->StackBase >> 48) !=
			((state->StackBase + state->StackSize - 1) >> 48))
			return false;

		if (state->KernelStackBase == 0 ||
			state->KernelStackSize < PageSize ||
			(state->KernelStackBase & PageMask) != 0 ||
			(state->KernelStackSize & PageMask) != 0 ||
			state->KernelStackBase > UINT64_MAX - state->KernelStackSize)
			return false;

		const uint64_t kernel_stack_end =
			state->KernelStackBase + state->KernelStackSize;
		const uint64_t validated_kernel_stack_top =
			check_transition_arguments ? kernel_stack_top : kernel_stack_end;
		if ((check_transition_arguments &&
			kernel_stack_top != kernel_stack_end) ||
			(validated_kernel_stack_top & 0xFULL) != 0 ||
			!IsCanonicalAddress(state->KernelStackBase) ||
			!IsCanonicalAddress(kernel_stack_end - 1) ||
			!IsCanonicalAddress(validated_kernel_stack_top) ||
			(state->KernelStackBase >> 48) !=
			((kernel_stack_end - 1) >> 48) ||
			(state->KernelStackBase >> 48) !=
			(validated_kernel_stack_top >> 48))
			return false;

		return true;
	}

	bool RunBootTransitionPreflightTests()
	{
		SerialInitialize();
		DebugPortWrite("KM:BOOTPREFLIGHT:BEFORE\n");

		WINOS_BOOT_INFO info{};
		WINOS_BOOT_X86_64_STATE state{};
		info.Magic = WINOS_BOOT_PROTOCOL_MAGIC;
		info.Version = WINOS_BOOT_PROTOCOL_VERSION;
		info.HeaderSize = sizeof(WINOS_BOOT_INFO);
		info.Architecture = WINOS_BOOT_ARCH_X86_64;
		info.ArchitectureDataAddress = reinterpret_cast<uint64_t>(&state);
		info.ArchitectureDataSize = sizeof(state);

		state.PageTableRootPhysicalAddress = 0x00300000ULL;
		state.PageTableRootVirtualAddress = 0x00300000ULL;
		state.StackBase = 0x00400000ULL;
		state.StackSize = 0x00010000ULL;
		state.KernelStackBase = 0x00500000ULL;
		state.KernelStackSize = 0x00010000ULL;
		state.RecursiveMappingIndex = 510;

		const uint64_t root = state.PageTableRootPhysicalAddress;
		const uint64_t stack_top =
			state.KernelStackBase + state.KernelStackSize;
		bool success = true;
		auto Check = [&success](const char* name, bool passed)
			{
				DebugPortWrite(passed ? "KM:BOOTPREFLIGHT:PASS " :
					"KM:BOOTPREFLIGHT:FAIL ");
				DebugPortWrite(name);
				DebugPortWrite("\n");
				success = success && passed;
			};

		Check("valid-contract",
			ValidateBootTransitionInputs(&info, root, stack_top));
		Check("valid-contract-derived-transition-values",
			ValidateBootTransitionInputs(&info, 0, 0, false));
		Check("null-boot-info",
			!ValidateBootTransitionInputs(nullptr, root, stack_top));
		Check("unaligned-boot-info",
			!ValidateBootTransitionInputs(
				reinterpret_cast<const WINOS_BOOT_INFO*>(1), root, stack_top));
		Check("noncanonical-boot-info",
			!ValidateBootTransitionInputs(
				reinterpret_cast<const WINOS_BOOT_INFO*>(0x0000800000000000ULL),
				root, stack_top));
		Check("overflowing-boot-info-range",
			!ValidateBootTransitionInputs(
				reinterpret_cast<const WINOS_BOOT_INFO*>(0xFFFFFFFFFFFFFFF8ULL),
				root, stack_top));

		const WINOS_BOOT_INFO original_info = info;
		info.Magic ^= 1;
		Check("bad-magic", !ValidateBootTransitionInputs(&info, root, stack_top));
		info = original_info;
		info.Version++;
		Check("bad-version", !ValidateBootTransitionInputs(&info, root, stack_top));
		info = original_info;
		info.HeaderSize = sizeof(WINOS_BOOT_INFO) - 1;
		Check("short-header", !ValidateBootTransitionInputs(&info, root, stack_top));
		info = original_info;
		info.Architecture = WINOS_BOOT_ARCH_AARCH64;
		Check("wrong-architecture",
			!ValidateBootTransitionInputs(&info, root, stack_top));
		info = original_info;
		info.Flags = 1;
		Check("reserved-boot-flags",
			!ValidateBootTransitionInputs(&info, root, stack_top));
		info = original_info;
		info.Reserved = 1;
		Check("reserved-header-field",
			!ValidateBootTransitionInputs(&info, root, stack_top));

		info = original_info;
		info.ArchitectureDataAddress = 0;
		Check("null-architecture-state",
			!ValidateBootTransitionInputs(&info, root, stack_top));
		info = original_info;
		info.ArchitectureDataAddress++;
		Check("unaligned-architecture-state",
			!ValidateBootTransitionInputs(&info, root, stack_top));
		info = original_info;
		info.ArchitectureDataAddress = 0x0000800000000000ULL;
		Check("noncanonical-architecture-state",
			!ValidateBootTransitionInputs(&info, root, stack_top));
		info = original_info;
		info.ArchitectureDataAddress = 0xFFFFFFFFFFFFFFF8ULL;
		Check("overflowing-architecture-state-range",
			!ValidateBootTransitionInputs(&info, root, stack_top));
		info = original_info;
		info.ArchitectureDataSize = sizeof(state) - 1;
		Check("short-architecture-state",
			!ValidateBootTransitionInputs(&info, root, stack_top));

		const WINOS_BOOT_X86_64_STATE original_state = state;
		state.Flags = 1;
		Check("reserved-architecture-flags",
			!ValidateBootTransitionInputs(&info, root, stack_top));
		state = original_state;
		state.RecursiveMappingIndex = 0;
		Check("recursive-index-zero",
			!ValidateBootTransitionInputs(&info, root, stack_top));
		state = original_state;
		state.RecursiveMappingIndex = 512;
		Check("recursive-index-out-of-range",
			!ValidateBootTransitionInputs(&info, root, stack_top));
		state = original_state;
		state.PageTableRootPhysicalAddress += 0x1000;
		Check("root-argument-mismatch",
			!ValidateBootTransitionInputs(&info, root, stack_top));
		state = original_state;
		state.PageTableRootPhysicalAddress |= 1;
		Check("unaligned-root-physical",
			!ValidateBootTransitionInputs(&info, root, stack_top));
		state = original_state;
		state.PageTableRootPhysicalAddress = 0x0010000000000000ULL;
		Check("root-physical-out-of-range",
			!ValidateBootTransitionInputs(&info,
				state.PageTableRootPhysicalAddress, stack_top));
		state = original_state;
		uint64_t detected_physical_limit = 0;
		const bool physical_limit_detected =
			WinOS::Architecture::X86_64::GetPhysicalAddressLimit(
				&detected_physical_limit);
		Check("physical-address-limit-detected", physical_limit_detected);
		if (physical_limit_detected)
		{
			state.PageTableRootPhysicalAddress = detected_physical_limit;
			Check("root-at-cpu-physical-limit",
				!ValidateBootTransitionInputs(
					&info, detected_physical_limit, stack_top));
		}
		state = original_state;
		state.PageTableRootVirtualAddress |= 1;
		Check("unaligned-root-virtual",
			!ValidateBootTransitionInputs(&info, root, stack_top));
		state = original_state;
		state.PageTableRootVirtualAddress = 0x0000800000000000ULL;
		Check("noncanonical-root-virtual",
			!ValidateBootTransitionInputs(&info, root, stack_top));

		state = original_state;
		state.StackBase = 0;
		Check("zero-firmware-stack-base",
			!ValidateBootTransitionInputs(&info, root, stack_top));
		state = original_state;
		state.StackSize = 0;
		Check("empty-firmware-stack",
			!ValidateBootTransitionInputs(&info, root, stack_top));
		state = original_state;
		state.StackBase++;
		Check("unaligned-firmware-stack",
			!ValidateBootTransitionInputs(&info, root, stack_top));
		state = original_state;
		state.StackBase = UINT64_MAX - 0xFFF;
		state.StackSize = 0x2000;
		Check("overflowing-firmware-stack",
			!ValidateBootTransitionInputs(&info, root, stack_top));
		state = original_state;
		state.StackBase = 0x00007FFFFFFFF000ULL;
		state.StackSize = 0x2000;
		Check("cross-half-firmware-stack",
			!ValidateBootTransitionInputs(&info, root, stack_top));

		state = original_state;
		state.KernelStackBase = 0;
		Check("zero-kernel-stack-base",
			!ValidateBootTransitionInputs(&info, root, stack_top));
		state = original_state;
		state.KernelStackSize = 0;
		Check("empty-kernel-stack",
			!ValidateBootTransitionInputs(&info, root, stack_top));
		state = original_state;
		state.KernelStackBase++;
		Check("unaligned-kernel-stack",
			!ValidateBootTransitionInputs(&info, root, stack_top));
		state = original_state;
		state.KernelStackBase = UINT64_MAX - 0xFFF;
		state.KernelStackSize = 0x2000;
		Check("overflowing-kernel-stack",
			!ValidateBootTransitionInputs(&info, root, stack_top));
		state = original_state;
		Check("kernel-stack-top-mismatch",
			!ValidateBootTransitionInputs(&info, root, stack_top - 0x1000));
		state = original_state;
		Check("kernel-stack-top-unaligned",
			!ValidateBootTransitionInputs(&info, root, stack_top - 8));
		state = original_state;
		state.KernelStackBase = 0x00007FFFFFFFF000ULL;
		state.KernelStackSize = 0x2000;
		Check("cross-half-kernel-stack",
			!ValidateBootTransitionInputs(&info, root,
				state.KernelStackBase + state.KernelStackSize));

		DebugPortWrite(success
			? "KM:BOOTPREFLIGHT:COMPLETE\n"
			: "KM:BOOTPREFLIGHT:FAILURE\n");
		return success;
	}

	bool IsValidV4VirtualRange(
		uint64_t address, uint64_t size, uint64_t alignment)
	{
		if (address == 0 || size == 0 || alignment == 0 ||
			(address % alignment) != 0 ||
			address > UINT64_MAX - size)
			return false;

		const uint64_t end = address + size - 1;
		return IsCanonicalAddress(address) &&
			IsCanonicalAddress(end) &&
			(address >> 48) == (end >> 48);
	}

	bool AreV4VirtualRangesDisjoint(
		uint64_t first_address, uint64_t first_size,
		uint64_t second_address, uint64_t second_size)
	{
		if (first_size == 0 || second_size == 0 ||
			first_address > UINT64_MAX - first_size ||
			second_address > UINT64_MAX - second_size)
			return false;

		const uint64_t first_end = first_address + first_size;
		const uint64_t second_end = second_address + second_size;
		return first_end <= second_address || second_end <= first_address;
	}

	bool ValidateV4MemoryMap(
		const WINOS_BOOT_INFO_V4* boot_info,
		uint64_t physical_address_limit)
	{
		constexpr uint64_t PageSize = 4096;
		const auto* regions = reinterpret_cast<const WINOS_MEMORY_REGION*>(
			boot_info->MemoryMapAddress);
		uint64_t previous_end = 0;

		for (uint64_t index = 0; index < boot_info->MemoryMapCount; ++index)
		{
			const auto* bytes = reinterpret_cast<const uint8_t*>(regions) +
				index * boot_info->MemoryMapEntrySize;
			const auto& region =
				*reinterpret_cast<const WINOS_MEMORY_REGION*>(bytes);
			if (region.Length == 0 ||
				(region.Base & (PageSize - 1)) != 0 ||
				(region.Length & (PageSize - 1)) != 0 ||
				region.Base > UINT64_MAX - region.Length ||
				region.Base + region.Length > physical_address_limit ||
				region.Type < WINOS_MEMORY_USABLE ||
				region.Type > WINOS_MEMORY_BAD ||
				region.Reserved != 0 || region.Attributes != 0 ||
				(index != 0 && region.Base < previous_end))
				return false;
			previous_end = region.Base + region.Length;
		}
		return true;
	}

	bool ValidateV4ResourceMemoryMapCoverage(
		const WINOS_BOOT_INFO_V4* boot_info)
	{
		const auto* resources = reinterpret_cast<const WINOS_BOOT_RESOURCE*>(
			boot_info->ResourceMapAddress);
		const auto* regions = reinterpret_cast<const WINOS_MEMORY_REGION*>(
			boot_info->MemoryMapAddress);

		for (uint64_t resource_index = 0;
			resource_index < boot_info->ResourceMapCount; ++resource_index)
		{
			const auto& resource = resources[resource_index];
			const uint64_t resource_end = resource.PhysicalBase + resource.Size;
			const uint32_t expected_type =
				resource.Ownership == WINOS_BOOT_OWNERSHIP_PRODUCER &&
				resource.ReleaseCondition != WINOS_BOOT_RELEASE_NEVER_AUTOMATIC
				? WINOS_MEMORY_BOOTLOADER_RECLAIMABLE
				: WINOS_MEMORY_RESERVED;
			uint64_t cursor = resource.PhysicalBase;

			for (uint64_t region_index = 0;
				region_index < boot_info->MemoryMapCount && cursor < resource_end;
				++region_index)
			{
				const auto* bytes = reinterpret_cast<const uint8_t*>(regions) +
					region_index * boot_info->MemoryMapEntrySize;
				const auto& region =
					*reinterpret_cast<const WINOS_MEMORY_REGION*>(bytes);
				const uint64_t region_end = region.Base + region.Length;
				if (region_end <= cursor)
					continue;
				if (region.Base > cursor || region.Type != expected_type)
					return false;
				cursor = region_end < resource_end ? region_end : resource_end;
			}

			if (cursor != resource_end)
				return false;
		}
		return true;
	}

	bool ValidateBootInfoV4Metadata(
		const WINOS_BOOT_INFO_V4* boot_info,
		uint64_t physical_address_limit)
	{
		constexpr uint64_t PageSize = 4096;
		constexpr uint64_t PageMask = PageSize - 1;
		constexpr uint64_t MaximumResourceCount = 64;

		if (boot_info == nullptr || physical_address_limit == 0)
			return false;

		const uint64_t boot_info_address =
			reinterpret_cast<uint64_t>(boot_info);
		if (!IsValidV4VirtualRange(
			boot_info_address, sizeof(WINOS_BOOT_INFO_V4),
			alignof(WINOS_BOOT_INFO_V4)))
			return false;

		if (boot_info->Magic != WINOS_BOOT_PROTOCOL_MAGIC_V4 ||
			boot_info->Version != WINOS_BOOT_PROTOCOL_VERSION_V4 ||
			boot_info->HeaderSize < sizeof(WINOS_BOOT_INFO_V4) ||
			boot_info->Architecture != WINOS_BOOT_ARCH_X86_64 ||
			boot_info->Flags != 0 || boot_info->Reserved != 0 ||
			boot_info->ResourceMapFlags != 0)
			return false;

		if (boot_info->MemoryMapCount == 0 ||
			boot_info->MemoryMapEntrySize < sizeof(WINOS_MEMORY_REGION) ||
			boot_info->MemoryMapCount >
			UINT64_MAX / boot_info->MemoryMapEntrySize)
			return false;

		const uint64_t memory_map_bytes =
			boot_info->MemoryMapCount * boot_info->MemoryMapEntrySize;
		if (!IsValidV4VirtualRange(
			boot_info->MemoryMapAddress, memory_map_bytes,
			alignof(WINOS_MEMORY_REGION)))
			return false;

		if (!IsValidV4VirtualRange(
			boot_info->ArchitectureDataAddress,
			boot_info->ArchitectureDataSize,
			alignof(WINOS_BOOT_X86_64_STATE)) ||
			boot_info->ArchitectureDataSize <
			sizeof(WINOS_BOOT_X86_64_STATE))
			return false;

		if (boot_info->ResourceMapCount == 0 ||
			boot_info->ResourceMapCount > MaximumResourceCount ||
			boot_info->ResourceDescriptorSize != sizeof(WINOS_BOOT_RESOURCE) ||
			boot_info->ResourceMapCount >
			UINT64_MAX / boot_info->ResourceDescriptorSize)
			return false;

		const uint64_t resource_map_bytes =
			boot_info->ResourceMapCount *
			boot_info->ResourceDescriptorSize;
		if (!IsValidV4VirtualRange(
			boot_info->ResourceMapAddress, resource_map_bytes,
			alignof(WINOS_BOOT_RESOURCE)))
			return false;

		/* All independently referenced handoff metadata must occupy disjoint
		 * virtual ranges; otherwise one buffer could rewrite another after
		 * validation or while the consumer copies it. */
		if (!AreV4VirtualRangesDisjoint(
			boot_info_address, sizeof(WINOS_BOOT_INFO_V4),
			boot_info->MemoryMapAddress, memory_map_bytes) ||
			!AreV4VirtualRangesDisjoint(
				boot_info_address, sizeof(WINOS_BOOT_INFO_V4),
				boot_info->ArchitectureDataAddress,
				boot_info->ArchitectureDataSize) ||
			!AreV4VirtualRangesDisjoint(
				boot_info_address, sizeof(WINOS_BOOT_INFO_V4),
				boot_info->ResourceMapAddress, resource_map_bytes) ||
			!AreV4VirtualRangesDisjoint(
				boot_info->MemoryMapAddress, memory_map_bytes,
				boot_info->ArchitectureDataAddress,
				boot_info->ArchitectureDataSize) ||
			!AreV4VirtualRangesDisjoint(
				boot_info->MemoryMapAddress, memory_map_bytes,
				boot_info->ResourceMapAddress, resource_map_bytes) ||
			!AreV4VirtualRangesDisjoint(
				boot_info->ArchitectureDataAddress,
				boot_info->ArchitectureDataSize,
				boot_info->ResourceMapAddress, resource_map_bytes))
			return false;

		if (!ValidateV4MemoryMap(boot_info, physical_address_limit))
			return false;

		const auto* resources =
			reinterpret_cast<const WINOS_BOOT_RESOURCE*>(
				boot_info->ResourceMapAddress);

		for (uint64_t index = 0; index < boot_info->ResourceMapCount; ++index)
		{
			const WINOS_BOOT_RESOURCE& resource = resources[index];
			if (resource.PhysicalBase == 0 ||
				(resource.PhysicalBase & PageMask) != 0 ||
				resource.Size == 0 || (resource.Size & PageMask) != 0 ||
				resource.PhysicalBase > UINT64_MAX - resource.Size ||
				resource.PhysicalBase + resource.Size >
				physical_address_limit ||
				resource.Kind < WINOS_BOOT_RESOURCE_KERNEL_IMAGE ||
				resource.Kind > WINOS_BOOT_RESOURCE_OTHER ||
				resource.Ownership < WINOS_BOOT_OWNERSHIP_PRODUCER ||
				resource.Ownership > WINOS_BOOT_OWNERSHIP_SHARED_READ_ONLY ||
				resource.ReleaseCondition >
				WINOS_BOOT_RELEASE_AFTER_EXPLICIT_KERNEL_RELEASE ||
				resource.Flags != 0 || resource.Reserved != 0)
				return false;

			if (resource.VirtualBase != 0 &&
				!IsValidV4VirtualRange(
					resource.VirtualBase, resource.Size, PageSize))
				return false;

			/* Non-producer resources cannot be automatically released. */
			if (resource.Ownership != WINOS_BOOT_OWNERSHIP_PRODUCER &&
				resource.ReleaseCondition !=
				WINOS_BOOT_RELEASE_NEVER_AUTOMATIC)
				return false;

			for (uint64_t prior_index = 0;
				prior_index < index; ++prior_index)
			{
				const WINOS_BOOT_RESOURCE& prior = resources[prior_index];
				const uint64_t resource_physical_end =
					resource.PhysicalBase + resource.Size;
				const uint64_t prior_physical_end =
					prior.PhysicalBase + prior.Size;
				if (resource.PhysicalBase < prior_physical_end &&
					prior.PhysicalBase < resource_physical_end)
					return false;

				if (resource.VirtualBase != 0 && prior.VirtualBase != 0)
				{
					const uint64_t resource_virtual_end =
						resource.VirtualBase + resource.Size;
					const uint64_t prior_virtual_end =
						prior.VirtualBase + prior.Size;
					if (resource.VirtualBase < prior_virtual_end &&
						prior.VirtualBase < resource_virtual_end)
						return false;
				}
			}
		}

		return ValidateV4ResourceMemoryMapCoverage(boot_info);
	}

	bool RunBootProtocolV4MetadataPreflightTests()
	{
		WINOS_BOOT_INFO_V4 info{};
		WINOS_BOOT_RESOURCE resources[2]{};
		WINOS_MEMORY_REGION memory_map[2]{};
		WINOS_BOOT_X86_64_STATE architecture_state{};
		constexpr uint64_t PhysicalLimit = 1ULL << 52;

		info.Magic = WINOS_BOOT_PROTOCOL_MAGIC_V4;
		info.Version = WINOS_BOOT_PROTOCOL_VERSION_V4;
		info.HeaderSize = sizeof(info);
		info.Architecture = WINOS_BOOT_ARCH_X86_64;
		info.MemoryMapAddress = reinterpret_cast<uint64_t>(memory_map);
		info.MemoryMapCount = 2;
		info.MemoryMapEntrySize = sizeof(WINOS_MEMORY_REGION);
		memory_map[0] = { 0x00200000ULL, 0x2000ULL,
			WINOS_MEMORY_BOOTLOADER_RECLAIMABLE, 0, 0 };
		memory_map[1] = { 0x00300000ULL, 0x1000ULL,
			WINOS_MEMORY_RESERVED, 0, 0 };
		info.ArchitectureDataAddress =
			reinterpret_cast<uint64_t>(&architecture_state);
		info.ArchitectureDataSize = sizeof(architecture_state);
		info.ResourceMapAddress = reinterpret_cast<uint64_t>(resources);
		info.ResourceMapCount = 2;
		info.ResourceDescriptorSize = sizeof(WINOS_BOOT_RESOURCE);

		resources[0] = {
			0x00200000ULL, 0, 0x2000ULL,
			WINOS_BOOT_RESOURCE_PRODUCER_METADATA,
			WINOS_BOOT_OWNERSHIP_PRODUCER,
			WINOS_BOOT_RELEASE_AFTER_HANDOFF_CONSUMED, 0, 0
		};
		resources[1] = {
			0x00300000ULL, 0, 0x1000ULL,
			WINOS_BOOT_RESOURCE_PRODUCER_PAGE_TABLES,
			WINOS_BOOT_OWNERSHIP_KERNEL,
			WINOS_BOOT_RELEASE_NEVER_AUTOMATIC, 0, 0
		};

		bool success = true;
		auto Check = [&success](const char* name, bool passed)
			{
				DebugPortWrite(passed ? "KM:BOOTV4:PREFLIGHT:PASS " :
					"KM:BOOTV4:PREFLIGHT:FAIL ");
				DebugPortWrite(name);
				DebugPortWrite("\n");
				success = success && passed;
			};

		const WINOS_BOOT_INFO_V4 original_info = info;
		const WINOS_BOOT_RESOURCE original_resources[2] =
		{ resources[0], resources[1] };

		Check("valid-metadata",
			ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		Check("null-boot-info",
			!ValidateBootInfoV4Metadata(nullptr, PhysicalLimit));
		Check("zero-physical-limit",
			!ValidateBootInfoV4Metadata(&info, 0));

		const uint64_t original_memory_map_address = info.MemoryMapAddress;
		const uint64_t original_architecture_address = info.ArchitectureDataAddress;
		const uint64_t original_resource_map_address = info.ResourceMapAddress;
		info.ResourceMapAddress = original_memory_map_address;
		Check("metadata-memory-map-resource-alias",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		info.ResourceMapAddress = original_resource_map_address;
		info.ArchitectureDataAddress = original_memory_map_address;
		info.ArchitectureDataSize = sizeof(memory_map);
		Check("metadata-memory-map-architecture-alias",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		info.ArchitectureDataAddress = original_architecture_address;
		info.ArchitectureDataSize = sizeof(architecture_state);
		info.ResourceMapAddress = reinterpret_cast<uint64_t>(&info);
		Check("metadata-boot-info-resource-alias",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		info.ResourceMapAddress = original_resource_map_address;

		memory_map[1].Base = memory_map[0].Base + 0x1000;
		Check("overlapping-memory-map-regions",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		memory_map[1] = { 0x00100000ULL, 0x1000ULL,
			WINOS_MEMORY_RESERVED, 0, 0 };
		Check("unsorted-memory-map-regions",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		memory_map[1] = { 0x00300000ULL, 0x1000ULL,
			WINOS_MEMORY_RESERVED, 0, 0 };
		memory_map[0].Reserved = 1;
		Check("nonzero-memory-map-reserved",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		memory_map[0].Reserved = 0;
		memory_map[0].Type = 99;
		Check("unknown-memory-map-type",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		memory_map[0].Type = WINOS_MEMORY_BOOTLOADER_RECLAIMABLE;
		memory_map[0].Length = 0;
		Check("zero-memory-map-region-size",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		memory_map[0].Length = 0x2000ULL;
		memory_map[0].Type = WINOS_MEMORY_USABLE;
		Check("resource-overlaps-usable-memory",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		memory_map[0].Type = WINOS_MEMORY_RESERVED;
		Check("resource-memory-map-classification-mismatch",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		memory_map[0].Type = WINOS_MEMORY_BOOTLOADER_RECLAIMABLE;
		memory_map[0].Base += 0x1000;
		memory_map[0].Length = 0x1000;
		Check("resource-memory-map-coverage-gap",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		memory_map[0] = { 0x00200000ULL, 0x2000ULL,
			WINOS_MEMORY_BOOTLOADER_RECLAIMABLE, 0, 0 };

		info.Magic ^= 1;
		Check("bad-magic", !ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		info = original_info;
		info.Version++;
		Check("bad-version", !ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		info = original_info;
		info.HeaderSize = sizeof(info) - 1;
		Check("short-header", !ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		info = original_info;
		info.Flags = 1;
		Check("nonzero-header-flags",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		info = original_info;
		info.ResourceMapFlags = 1;
		Check("nonzero-resource-map-flags",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		info = original_info;
		info.MemoryMapEntrySize = sizeof(WINOS_MEMORY_REGION) - 1;
		Check("short-memory-map-stride",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		info = original_info;
		info.MemoryMapCount = UINT64_MAX;
		Check("memory-map-size-overflow",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		info = original_info;
		info.ResourceMapAddress = 0;
		Check("null-resource-map",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		info = original_info;
		info.ResourceMapCount = 0;
		Check("empty-resource-map",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		info = original_info;
		info.ResourceMapCount = UINT64_MAX;
		Check("resource-count-overflow",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		info = original_info;
		info.ResourceDescriptorSize = sizeof(WINOS_BOOT_RESOURCE) - 1;
		Check("short-resource-descriptor",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		info = original_info;

		resources[0].PhysicalBase++;
		Check("unaligned-resource-physical-base",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		resources[0] = original_resources[0];
		resources[0].Size = 0;
		Check("zero-resource-size",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		resources[0] = original_resources[0];
		resources[0].PhysicalBase = UINT64_MAX - 0xFFF;
		resources[0].Size = 0x2000;
		Check("overflowing-resource-extent",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		resources[0] = original_resources[0];
		resources[0].PhysicalBase = PhysicalLimit - 0x1000;
		resources[0].Size = 0x2000;
		Check("resource-beyond-physical-limit",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		resources[0] = original_resources[0];
		resources[0].Kind = 0;
		Check("unknown-resource-kind",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		resources[0] = original_resources[0];
		resources[0].Ownership = 0;
		Check("unknown-resource-ownership",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		resources[0] = original_resources[0];
		resources[0].ReleaseCondition =
			WINOS_BOOT_RELEASE_AFTER_EXPLICIT_KERNEL_RELEASE + 1;
		Check("unknown-release-condition",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		resources[0] = original_resources[0];
		resources[0].Flags = 1;
		Check("nonzero-resource-flags",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		resources[0] = original_resources[0];
		resources[0].Reserved = 1;
		Check("nonzero-resource-reserved",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		resources[0] = original_resources[0];
		resources[1].PhysicalBase = resources[0].PhysicalBase + 0x1000;
		Check("overlapping-physical-resources",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		resources[1] = original_resources[1];
		resources[0].VirtualBase = 0x0000000100000000ULL;
		resources[1].VirtualBase = 0x0000000100001000ULL;
		Check("overlapping-virtual-resources",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		resources[0] = original_resources[0];
		resources[1] = original_resources[1];
		resources[1].ReleaseCondition =
			WINOS_BOOT_RELEASE_AFTER_HANDOFF_CONSUMED;
		Check("non-producer-automatic-release",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		resources[0] = original_resources[0];
		resources[1] = original_resources[1];
		resources[0].VirtualBase = UINT64_MAX - 0xFFF;
		Check("overflowing-resource-virtual-range",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		resources[0] = original_resources[0];
		resources[0].VirtualBase = 0x0000800000000000ULL;
		Check("noncanonical-resource-virtual-range",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));
		resources[0] = original_resources[0];
		info = original_info;
		info.Reserved = 1;
		Check("nonzero-v4-header-reserved",
			!ValidateBootInfoV4Metadata(&info, PhysicalLimit));

		DebugPortWrite(success
			? "KM:BOOTV4:PREFLIGHT:COMPLETE\n"
			: "KM:BOOTV4:PREFLIGHT:FAILURE\n");
		return success;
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

	bool RunFramebufferDescriptorTests()
	{
		DebugPortWrite("KM:FBPREFLIGHT:BEFORE\n");

		WINOS_FRAMEBUFFER framebuffer{};
		framebuffer.PhysicalAddress = 0x00100000ULL;
		framebuffer.VirtualAddress = 0x00200000ULL;
		framebuffer.Size = 640ULL * 480ULL * sizeof(uint32_t);
		framebuffer.Width = 640;
		framebuffer.Height = 480;
		framebuffer.PixelsPerScanLine = 640;
		framebuffer.PixelFormat = WINOS_PIXEL_FORMAT_RGB_RESERVED_8;
		framebuffer.Flags = WINOS_FRAMEBUFFER_PRESENT |
			WINOS_FRAMEBUFFER_MAPPED | WINOS_FRAMEBUFFER_WRITABLE;

		bool success = true;
		auto Check = [&success](const char* name, bool passed)
			{
				DebugPortWrite(passed ? "KM:FBPREFLIGHT:PASS " :
					"KM:FBPREFLIGHT:FAIL ");
				DebugPortWrite(name);
				DebugPortWrite("\n");
				success = success && passed;
			};

		Check("valid-descriptor", ValidateFramebuffer(framebuffer));

		framebuffer.Flags &= ~WINOS_FRAMEBUFFER_PRESENT;
		Check("missing-present", !ValidateFramebuffer(framebuffer));
		framebuffer.Flags |= WINOS_FRAMEBUFFER_PRESENT;
		framebuffer.Flags &= ~WINOS_FRAMEBUFFER_MAPPED;
		Check("missing-mapped", !ValidateFramebuffer(framebuffer));
		framebuffer.Flags |= WINOS_FRAMEBUFFER_MAPPED;
		framebuffer.Flags &= ~WINOS_FRAMEBUFFER_WRITABLE;
		Check("missing-writable", !ValidateFramebuffer(framebuffer));
		framebuffer.Flags |= WINOS_FRAMEBUFFER_WRITABLE;
		framebuffer.Flags |= 0x80000000U;
		Check("unknown-flags", !ValidateFramebuffer(framebuffer));
		framebuffer.Flags &= ~0x80000000U;
		framebuffer.Reserved = 1;
		Check("reserved-field", !ValidateFramebuffer(framebuffer));
		framebuffer.Reserved = 0;
		framebuffer.PhysicalAddress = 0;
		Check("zero-physical-address", !ValidateFramebuffer(framebuffer));
		framebuffer.PhysicalAddress = 0x00100000ULL;
		framebuffer.VirtualAddress = 0;
		Check("zero-virtual-address", !ValidateFramebuffer(framebuffer));
		framebuffer.VirtualAddress = 0x0000800000000000ULL;
		Check("noncanonical-virtual-address", !ValidateFramebuffer(framebuffer));
		framebuffer.VirtualAddress = UINT64_MAX - 0x7FF;
		Check("overflowing-virtual-range", !ValidateFramebuffer(framebuffer));
		framebuffer.VirtualAddress = 0x00200000ULL;
		framebuffer.Width = 0;
		Check("zero-width", !ValidateFramebuffer(framebuffer));
		framebuffer.Width = 640;
		framebuffer.PixelsPerScanLine = 639;
		Check("short-stride", !ValidateFramebuffer(framebuffer));
		framebuffer.PixelsPerScanLine = 640;
		framebuffer.Size = 16;
		Check("undersized-buffer", !ValidateFramebuffer(framebuffer));
		framebuffer.Size = 640ULL * 480ULL * sizeof(uint32_t);
		framebuffer.PixelFormat = 0xFFFFFFFFU;
		Check("unknown-pixel-format", !ValidateFramebuffer(framebuffer));

		DebugPortWrite(success
			? "KM:FBPREFLIGHT:COMPLETE\n"
			: "KM:FBPREFLIGHT:FAILURE\n");
		return success;
	}

	bool DrawInitialPixel(const WINOS_FRAMEBUFFER& framebuffer)
	{
		const uint32_t x = framebuffer.Width / 2;
		const uint32_t y = framebuffer.Height / 2;
		return WinOS::Graphics::WritePixel(x, y, 0x00FFFFFF);
	}

	bool RunGraphicsApiTests(const WINOS_FRAMEBUFFER& descriptor)
	{
		const auto& active = WinOS::Graphics::GetFramebuffer();
		const bool descriptor_matches =
			active.Address == reinterpret_cast<uint32_t*>(descriptor.VirtualAddress) &&
			active.Size == descriptor.Size &&
			active.Width == descriptor.Width &&
			active.Height == descriptor.Height &&
			active.PixelsPerScanLine == descriptor.PixelsPerScanLine;
		const bool rejects_x_edge =
			!WinOS::Graphics::WritePixel(descriptor.Width, 0, 0x00FFFFFF);
		const bool rejects_y_edge =
			!WinOS::Graphics::WritePixel(0, descriptor.Height, 0x00FFFFFF);

		DebugPortWrite(descriptor_matches
			? "KM:GRAPHICS:PASS descriptor-state\n"
			: "KM:GRAPHICS:FAIL descriptor-state\n");
		DebugPortWrite(rejects_x_edge
			? "KM:GRAPHICS:PASS x-boundary\n"
			: "KM:GRAPHICS:FAIL x-boundary\n");
		DebugPortWrite(rejects_y_edge
			? "KM:GRAPHICS:PASS y-boundary\n"
			: "KM:GRAPHICS:FAIL y-boundary\n");
		return descriptor_matches && rejects_x_edge && rejects_y_edge;
	}
	void DrawStatusPixel(const WINOS_FRAMEBUFFER& framebuffer, uint32_t stage)
	{
		if (stage >= 5)
			return;

		const uint32_t red = framebuffer.RedMask;
		const uint32_t green = framebuffer.GreenMask;
		const uint32_t blue = framebuffer.BlueMask;
		uint32_t pixel = 0;

		if (framebuffer.PixelFormat == WINOS_PIXEL_FORMAT_BIT_MASK)
		{
			const uint32_t colors[] = { red, green, blue, red | green, red | blue };
			pixel = colors[stage];
		}
		else if (framebuffer.PixelFormat == WINOS_PIXEL_FORMAT_RGB_RESERVED_8)
		{
			const uint32_t colors[] = {
				0x000000FF, 0x0000FF00, 0x00FF0000, 0x0000FFFF, 0x00FF00FF
			};
			pixel = colors[stage];
		}
		else
		{
			const uint32_t colors[] = {
				0x00FF0000, 0x0000FF00, 0x000000FF, 0x00FFFF00, 0x00FF00FF
			};
			pixel = colors[stage];
		}

		constexpr uint64_t PreferredSize = 8;
		const uint64_t square_size =
			framebuffer.Width / 5 < PreferredSize
			? framebuffer.Width / 5
			: PreferredSize;
		const uint64_t bounded_size =
			framebuffer.Height < square_size
			? framebuffer.Height
			: square_size;
		if (bounded_size == 0)
			return;

		const uint64_t total_width = bounded_size * 5;
		const uint64_t x_start = (framebuffer.Width - total_width) / 2;
		const uint64_t center_y = framebuffer.Height / 2;
		const uint64_t y_start =
			center_y + bounded_size + 1 < framebuffer.Height
			? center_y + 2
			: (center_y > bounded_size ? center_y - bounded_size - 1 : 0);

		auto* pixels = reinterpret_cast<volatile uint32_t*>(
			framebuffer.VirtualAddress);
		const uint64_t x = x_start + stage * bounded_size;
		for (uint64_t y = y_start;
			y < y_start + bounded_size && y < framebuffer.Height; ++y)
		{
			for (uint64_t column = 0; column < bounded_size; ++column)
			{
				const uint64_t pixel_index =
					y * framebuffer.PixelsPerScanLine + x + column;
				pixels[pixel_index] = pixel;
			}
		}
	}

	bool RunPmmInputValidationTests()
	{
		DebugPortWrite("KM:PMMPREFLIGHT:BEFORE\n");

		const WINOS_MEMORY_REGION baseline[2] =
		{
			{ 0x00100000ULL, 0x00010000ULL, WINOS_MEMORY_USABLE, 0, 0 },
			{ 0x00200000ULL, 0x00001000ULL, WINOS_MEMORY_RESERVED, 0, 0 }
		};

		bool success = true;
		uint64_t test_physical_address_limit = 1ULL << 52;
		auto Check = [&success, &test_physical_address_limit](
			const char* name,
			const WINOS_MEMORY_REGION* regions,
			size_t count,
			size_t stride,
			void* bitmap_virtual,
			uint64_t bitmap_physical,
			uint64_t bitmap_size,
			bool expected)
			{
				WinOS::Memory::PhysicalMemoryManager manager;
				const bool initialized = manager.Initialize(
					regions, count, stride, bitmap_virtual,
					bitmap_physical, bitmap_size,
					test_physical_address_limit);
				const bool passed = initialized == expected &&
					(!expected || manager.IsInitialized());
				DebugPortWrite(passed ? "KM:PMMPREFLIGHT:PASS " :
					"KM:PMMPREFLIGHT:FAIL ");
				DebugPortWrite(name);
				DebugPortWrite("\n");
				success = success && passed;
			};

		WINOS_MEMORY_REGION regions[2] = { baseline[0], baseline[1] };
		// Keep the 4 KiB test bitmap out of the kernel stack. MSVC emits
		// __chkstk for large stack frames, which this freestanding kernel
		// intentionally does not link against.
		static alignas(4096) uint8_t valid_bitmap[4096]{};
		Check("valid-map", regions, 2, sizeof(WINOS_MEMORY_REGION),
			valid_bitmap, 0x00200000ULL, sizeof(valid_bitmap), true);
		test_physical_address_limit = 0x00210000ULL;
		Check("valid-map-with-reduced-physical-limit", regions, 2,
			sizeof(WINOS_MEMORY_REGION), valid_bitmap,
			0x00200000ULL, sizeof(valid_bitmap), true);
		test_physical_address_limit = 0;
		Check("zero-physical-address-limit", regions, 2,
			sizeof(WINOS_MEMORY_REGION), valid_bitmap,
			0x00200000ULL, sizeof(valid_bitmap), false);
		test_physical_address_limit = 0x00110000ULL;
		regions[1] = { 0x00110000ULL, 0x00001000ULL,
			WINOS_MEMORY_RESERVED, 0, 0 };
		Check("memory-map-exceeds-physical-address-limit", regions, 2,
			sizeof(WINOS_MEMORY_REGION), valid_bitmap,
			0x00110000ULL, sizeof(valid_bitmap), false);
		regions[1] = baseline[1];
		test_physical_address_limit = 1ULL << 52;
		Check("null-regions", nullptr, 2, sizeof(WINOS_MEMORY_REGION),
			valid_bitmap, 0x00200000ULL, sizeof(valid_bitmap), false);
		Check("zero-region-count", regions, 0, sizeof(WINOS_MEMORY_REGION),
			valid_bitmap, 0x00200000ULL, sizeof(valid_bitmap), false);
		Check("short-region-stride", regions, 2,
			sizeof(WINOS_MEMORY_REGION) - 1, valid_bitmap,
			0x00200000ULL, sizeof(valid_bitmap), false);
		Check("unaligned-region-stride", regions, 2,
			sizeof(WINOS_MEMORY_REGION) + 1, valid_bitmap,
			0x00200000ULL, sizeof(valid_bitmap), false);
		Check("null-bitmap", regions, 2, sizeof(WINOS_MEMORY_REGION),
			nullptr, 0x00200000ULL, sizeof(valid_bitmap), false);
		Check("unaligned-bitmap-physical", regions, 2,
			sizeof(WINOS_MEMORY_REGION), valid_bitmap,
			0x00200001ULL, sizeof(valid_bitmap), false);
		Check("zero-bitmap-size", regions, 2, sizeof(WINOS_MEMORY_REGION),
			valid_bitmap, 0x00200000ULL, 0, false);
		Check("undersized-bitmap", regions, 2, sizeof(WINOS_MEMORY_REGION),
			valid_bitmap, 0x00200000ULL, 1, false);
		Check("noncanonical-bitmap-virtual", regions, 2,
			sizeof(WINOS_MEMORY_REGION),
			reinterpret_cast<void*>(0x0000800000000000ULL),
			0x00200000ULL, sizeof(valid_bitmap), false);

		regions[0] = baseline[0]; regions[1] = baseline[1];
		regions[0].Reserved = 1;
		Check("reserved-region-field", regions, 2, sizeof(WINOS_MEMORY_REGION),
			valid_bitmap, 0x00200000ULL, sizeof(valid_bitmap), false);
		regions[0] = baseline[0]; regions[1] = baseline[1];
		regions[0].Attributes = 1;
		Check("unknown-region-attributes", regions, 2,
			sizeof(WINOS_MEMORY_REGION), valid_bitmap,
			0x00200000ULL, sizeof(valid_bitmap), false);
		regions[0] = baseline[0]; regions[1] = baseline[1];
		regions[0].Type = 0;
		Check("unknown-region-type", regions, 2, sizeof(WINOS_MEMORY_REGION),
			valid_bitmap, 0x00200000ULL, sizeof(valid_bitmap), false);
		regions[0] = baseline[0]; regions[1] = baseline[1];
		regions[0].Base = UINT64_MAX - 0xFFF;
		regions[0].Length = 0x2000;
		Check("region-range-overflow", regions, 2, sizeof(WINOS_MEMORY_REGION),
			valid_bitmap, 0x00200000ULL, sizeof(valid_bitmap), false);
		regions[0] = baseline[0]; regions[1] = baseline[1];
		regions[0].Base = 0x00100001ULL;
		Check("unaligned-region-base", regions, 2, sizeof(WINOS_MEMORY_REGION),
			valid_bitmap, 0x00200000ULL, sizeof(valid_bitmap), false);
		regions[0] = baseline[0]; regions[1] = baseline[1];
		regions[0].Length--;
		Check("unaligned-region-length", regions, 2, sizeof(WINOS_MEMORY_REGION),
			valid_bitmap, 0x00200000ULL, sizeof(valid_bitmap), false);
		regions[0] = baseline[0]; regions[1] = baseline[1];
		regions[1].Base = 0x00108000ULL;
		Check("overlapping-regions", regions, 2, sizeof(WINOS_MEMORY_REGION),
			valid_bitmap, 0x00200000ULL, sizeof(valid_bitmap), false);
		regions[0] = baseline[0]; regions[1] = baseline[1];
		regions[0].Length = 0;
		regions[1].Length = 0;
		Check("empty-physical-map", regions, 2, sizeof(WINOS_MEMORY_REGION),
			valid_bitmap, 0x00200000ULL, sizeof(valid_bitmap), false);
		regions[0] = baseline[0]; regions[1] = baseline[1];
		regions[1].Base = 0x0010000000000000ULL;
		regions[1].Length = 0x1000;
		Check("physical-address-out-of-range", regions, 2,
			sizeof(WINOS_MEMORY_REGION), valid_bitmap,
			0x00200000ULL, sizeof(valid_bitmap), false);
		regions[0] = baseline[0]; regions[1] = baseline[1];
		Check("bitmap-not-in-reserved-region", regions, 2,
			sizeof(WINOS_MEMORY_REGION), valid_bitmap,
			0x00300000ULL, sizeof(valid_bitmap), false);

		/*
		 * A bitmap may span adjacent non-USABLE entries. Use a 256 MiB
		 * highest-address marker so the required bitmap occupies two pages.
		 */
		static alignas(4096) uint8_t split_bitmap[8192]{};
		WINOS_MEMORY_REGION split_reserved[4] =
		{
			{ 0x00100000ULL, 0x00010000ULL, WINOS_MEMORY_USABLE, 0, 0 },
			{ 0x00201000ULL, 0x00001000ULL,
				WINOS_MEMORY_BOOTLOADER_RECLAIMABLE, 0, 0 },
			{ 0x00200000ULL, 0x00001000ULL, WINOS_MEMORY_RESERVED, 0, 0 },
			{ 0x0FFFF000ULL, 0x00001000ULL, WINOS_MEMORY_RESERVED, 0, 0 }
		};
		Check("bitmap-spans-adjacent-nonusable-regions",
			split_reserved, 4, sizeof(WINOS_MEMORY_REGION),
			split_bitmap, 0x00200000ULL, sizeof(split_bitmap), true);

		WINOS_MEMORY_REGION split_with_gap[4] =
		{
			{ 0x00100000ULL, 0x00010000ULL, WINOS_MEMORY_USABLE, 0, 0 },
			{ 0x00200000ULL, 0x00001000ULL, WINOS_MEMORY_RESERVED, 0, 0 },
			{ 0x00202000ULL, 0x00001000ULL,
				WINOS_MEMORY_BOOTLOADER_RECLAIMABLE, 0, 0 },
			{ 0x0FFFF000ULL, 0x00001000ULL, WINOS_MEMORY_RESERVED, 0, 0 }
		};
		Check("bitmap-backing-gap-rejected", split_with_gap, 4,
			sizeof(WINOS_MEMORY_REGION), split_bitmap,
			0x00200000ULL, sizeof(split_bitmap), false);

		WINOS_MEMORY_REGION split_with_usable[5] =
		{
			{ 0x00100000ULL, 0x00010000ULL, WINOS_MEMORY_USABLE, 0, 0 },
			{ 0x00200000ULL, 0x00001000ULL, WINOS_MEMORY_RESERVED, 0, 0 },
			{ 0x00201000ULL, 0x00001000ULL, WINOS_MEMORY_USABLE, 0, 0 },
			{ 0x00202000ULL, 0x00001000ULL,
				WINOS_MEMORY_BOOTLOADER_RECLAIMABLE, 0, 0 },
			{ 0x0FFFF000ULL, 0x00001000ULL, WINOS_MEMORY_RESERVED, 0, 0 }
		};
		Check("bitmap-backing-usable-page-rejected", split_with_usable, 5,
			sizeof(WINOS_MEMORY_REGION), split_bitmap,
			0x00200000ULL, sizeof(split_bitmap), false);

		DebugPortWrite(success
			? "KM:PMMPREFLIGHT:COMPLETE\n"
			: "KM:PMMPREFLIGHT:FAILURE\n");
		return success;
	}

	bool RunPmmBasicTest()
	{
		uint64_t first_physical_address = 0;
		uint64_t second_physical_address = 0;

		if (!PhysicalMemory.AllocatePage(&first_physical_address))
			return false;

		if (!PhysicalMemory.AllocatePage(&second_physical_address))
		{
			PhysicalMemory.FreePage(first_physical_address);
			return false;
		}

		bool success = first_physical_address != second_physical_address &&
			(first_physical_address & 0xFFFULL) == 0 &&
			(second_physical_address & 0xFFFULL) == 0;

		// Reject unaligned and out-of-range frees without changing allocation state.
		if (PhysicalMemory.FreePage(first_physical_address + 1))
			success = false;
		if (PhysicalMemory.FreePage(UINT64_MAX & ~0xFFFULL))
			success = false;

		if (!PhysicalMemory.FreePage(first_physical_address))
			success = false;
		if (PhysicalMemory.FreePage(first_physical_address))
			success = false;
		if (!PhysicalMemory.FreePage(second_physical_address))
			success = false;

		return success;
	}

	bool RunVmmBasicTest()
	{
		using namespace WinOS::Architecture::X86_64;

		constexpr uint64_t TestVirtualAddress = 0x0000600000000000ULL;
		constexpr uint64_t TestOffset = 0x123;
		constexpr uint64_t TestFlags =
			PageFlags::Present | PageFlags::Writable | PageFlags::NoExecute;
		constexpr uint64_t WritableExecutableFlags =
			PageFlags::Present | PageFlags::Writable;

		uint64_t translated_address = 0;
		uint64_t observed_flags = 0;
		uint64_t effective_flags = 0;
		if (VirtualMemory.Translate(TestVirtualAddress, &translated_address) ||
			VirtualMemory.QueryPageFlags(TestVirtualAddress, &observed_flags) ||
			VirtualMemory.QueryPageFlags(TestVirtualAddress, nullptr) ||
			VirtualMemory.QueryEffectivePageFlags(
				TestVirtualAddress, &effective_flags) ||
			VirtualMemory.QueryEffectivePageFlags(TestVirtualAddress, nullptr))
			return false;

		uint64_t physical_address = 0;
		if (!PhysicalMemory.AllocatePage(&physical_address))
			return false;

		bool success = true;

		// Reject invalid virtual/physical alignment and unsupported addresses.
		if (VirtualMemory.MapPage(TestVirtualAddress + 1, physical_address, TestFlags))
			success = false;
		if (VirtualMemory.MapPage(TestVirtualAddress, physical_address + 1, TestFlags))
			success = false;
		if (VirtualMemory.MapPage(
			TestVirtualAddress, 0x0010000000000000ULL, TestFlags))
			success = false;
		const uint64_t physical_address_limit =
			VirtualMemory.GetPhysicalAddressLimit();
		const uint64_t limit_test_virtual_address =
			TestVirtualAddress + 2 * VirtualMemoryManager::PageSize;
		const bool physical_limit_rejected =
			physical_address_limit != 0 &&
			!VirtualMemory.MapPage(limit_test_virtual_address,
				physical_address_limit, TestFlags) &&
			!VirtualMemory.Translate(limit_test_virtual_address,
				&translated_address);
		DebugPortWrite(physical_limit_rejected
			? "KM:VMMTEST:PHYSADDR:PASS\n"
			: "KM:VMMTEST:PHYSADDR:FAIL\n");
		if (!physical_limit_rejected)
			success = false;
		if (VirtualMemory.MapPage(0x0000800000000000ULL, physical_address, TestFlags))
			success = false;
		if (VirtualMemory.MapPage(
			TestVirtualAddress, physical_address, PageFlags::Writable | PageFlags::NoExecute))
			success = false;
		if (VirtualMemory.MapPage(
			TestVirtualAddress, physical_address, TestFlags | (1ULL << 9)))
			success = false;
		if (VirtualMemory.MapPage(
			TestVirtualAddress, physical_address, WritableExecutableFlags))
			success = false;
		if (!VirtualMemory.MapPage(TestVirtualAddress, physical_address, TestFlags))
			success = false;
		if (VirtualMemory.MapPage(TestVirtualAddress, physical_address, TestFlags))
			success = false;
		if (!VirtualMemory.QueryPageFlags(TestVirtualAddress, &observed_flags) ||
			observed_flags != TestFlags)
			success = false;
		if (!VirtualMemory.QueryEffectivePageFlags(
			TestVirtualAddress, &effective_flags) ||
			effective_flags != TestFlags)
			success = false;
		if (!VirtualMemory.Translate(
			TestVirtualAddress + TestOffset, &translated_address) ||
			translated_address != physical_address + TestOffset)
			success = false;
		if (VirtualMemory.Translate(TestVirtualAddress, nullptr))
			success = false;
		if (VirtualMemory.Translate(0x0000800000000000ULL, &translated_address))
			success = false;
		if (VirtualMemory.UnmapPage(TestVirtualAddress + 1))
			success = false;
		if (VirtualMemory.UnmapPage(0x0000800000000000ULL))
			success = false;
		if (!VirtualMemory.UnmapPage(TestVirtualAddress))
			success = false;
		if (VirtualMemory.Translate(TestVirtualAddress, &translated_address))
			success = false;
		if (VirtualMemory.UnmapPage(TestVirtualAddress))
			success = false;

		// Two virtual pages must retain independent translations and lifetimes.
		constexpr uint64_t SecondVirtualAddress =
			TestVirtualAddress + VirtualMemoryManager::PageSize;
		constexpr uint64_t SecondTestOffset = VirtualMemoryManager::PageSize - 1;
		uint64_t second_physical_address = 0;
		if (!PhysicalMemory.AllocatePage(&second_physical_address))
		{
			success = false;
		}
		else
		{
			const bool first_page_mapped =
				VirtualMemory.MapPage(TestVirtualAddress, physical_address, TestFlags);
			const bool second_page_mapped =
				VirtualMemory.MapPage(SecondVirtualAddress,
					second_physical_address, TestFlags);
			if (!first_page_mapped || !second_page_mapped)
				success = false;

			if (first_page_mapped &&
				(!VirtualMemory.Translate(TestVirtualAddress + TestOffset,
					&translated_address) ||
					translated_address != physical_address + TestOffset))
				success = false;

			if (second_page_mapped &&
				(!VirtualMemory.Translate(
					SecondVirtualAddress + SecondTestOffset, &translated_address) ||
					translated_address != second_physical_address + SecondTestOffset))
				success = false;

			if (first_page_mapped && !VirtualMemory.UnmapPage(TestVirtualAddress))
				success = false;

			// Removing the first leaf must not affect the adjacent mapping.
			if (second_page_mapped &&
				(!VirtualMemory.Translate(
					SecondVirtualAddress + SecondTestOffset, &translated_address) ||
					translated_address != second_physical_address + SecondTestOffset))
				success = false;

			if (second_page_mapped && !VirtualMemory.UnmapPage(SecondVirtualAddress))
				success = false;

			if (VirtualMemory.Translate(TestVirtualAddress, &translated_address) ||
				VirtualMemory.Translate(SecondVirtualAddress, &translated_address))
				success = false;

			// Cross a 2 MiB boundary to exercise a separate page-table branch.
			constexpr uint64_t CrossTableVirtualAddress =
				TestVirtualAddress + (1ULL << 21);
			constexpr uint64_t CrossTableTestOffset = 0x5A5;
			const bool base_page_mapped =
				VirtualMemory.MapPage(TestVirtualAddress, physical_address, TestFlags);
			const bool cross_table_page_mapped =
				VirtualMemory.MapPage(CrossTableVirtualAddress,
					second_physical_address, TestFlags);
			if (!base_page_mapped || !cross_table_page_mapped)
				success = false;

			if (base_page_mapped &&
				(!VirtualMemory.Translate(TestVirtualAddress + TestOffset,
					&translated_address) ||
					translated_address != physical_address + TestOffset))
				success = false;

			if (cross_table_page_mapped &&
				(!VirtualMemory.Translate(
					CrossTableVirtualAddress + CrossTableTestOffset,
					&translated_address) ||
					translated_address != second_physical_address + CrossTableTestOffset))
				success = false;

			if (base_page_mapped && !VirtualMemory.UnmapPage(TestVirtualAddress))
				success = false;

			// Unmapping one page-table branch must leave the other branch intact.
			if (cross_table_page_mapped &&
				(!VirtualMemory.Translate(
					CrossTableVirtualAddress + CrossTableTestOffset,
					&translated_address) ||
					translated_address != second_physical_address + CrossTableTestOffset))
				success = false;

			if (cross_table_page_mapped &&
				!VirtualMemory.UnmapPage(CrossTableVirtualAddress))
				success = false;

			if (VirtualMemory.Translate(TestVirtualAddress, &translated_address) ||
				VirtualMemory.Translate(CrossTableVirtualAddress, &translated_address))
				success = false;

			// Cross a 1 GiB boundary to exercise a separate PDPT branch.
			constexpr uint64_t CrossPdptVirtualAddress =
				TestVirtualAddress + (1ULL << 30);
			constexpr uint64_t CrossPdptTestOffset = 0x7B;
			const bool base_pdpt_page_mapped =
				VirtualMemory.MapPage(TestVirtualAddress, physical_address, TestFlags);
			const bool cross_pdpt_page_mapped =
				VirtualMemory.MapPage(CrossPdptVirtualAddress,
					second_physical_address, TestFlags);
			if (!base_pdpt_page_mapped || !cross_pdpt_page_mapped)
				success = false;

			if (base_pdpt_page_mapped &&
				(!VirtualMemory.Translate(TestVirtualAddress + TestOffset,
					&translated_address) ||
					translated_address != physical_address + TestOffset))
				success = false;

			if (cross_pdpt_page_mapped &&
				(!VirtualMemory.Translate(
					CrossPdptVirtualAddress + CrossPdptTestOffset,
					&translated_address) ||
					translated_address != second_physical_address + CrossPdptTestOffset))
				success = false;

			if (base_pdpt_page_mapped &&
				!VirtualMemory.UnmapPage(TestVirtualAddress))
				success = false;

			// Removing one PDPT branch must leave the other branch intact.
			if (cross_pdpt_page_mapped &&
				(!VirtualMemory.Translate(
					CrossPdptVirtualAddress + CrossPdptTestOffset,
					&translated_address) ||
					translated_address != second_physical_address + CrossPdptTestOffset))
				success = false;

			if (cross_pdpt_page_mapped &&
				!VirtualMemory.UnmapPage(CrossPdptVirtualAddress))
				success = false;

			if (VirtualMemory.Translate(TestVirtualAddress, &translated_address) ||
				VirtualMemory.Translate(CrossPdptVirtualAddress, &translated_address))
				success = false;

			// Cross a 512 GiB boundary to exercise a separate PML4 branch.
			constexpr uint64_t CrossPml4VirtualAddress =
				TestVirtualAddress + (1ULL << 39);
			constexpr uint64_t CrossPml4TestOffset = 0x2D1;
			const bool base_pml4_page_mapped =
				VirtualMemory.MapPage(TestVirtualAddress, physical_address, TestFlags);
			const bool cross_pml4_page_mapped =
				VirtualMemory.MapPage(CrossPml4VirtualAddress,
					second_physical_address, TestFlags);
			if (!base_pml4_page_mapped || !cross_pml4_page_mapped)
				success = false;

			if (base_pml4_page_mapped &&
				(!VirtualMemory.Translate(TestVirtualAddress + TestOffset,
					&translated_address) ||
					translated_address != physical_address + TestOffset))
				success = false;

			if (cross_pml4_page_mapped &&
				(!VirtualMemory.Translate(
					CrossPml4VirtualAddress + CrossPml4TestOffset,
					&translated_address) ||
					translated_address != second_physical_address + CrossPml4TestOffset))
				success = false;

			if (base_pml4_page_mapped &&
				!VirtualMemory.UnmapPage(TestVirtualAddress))
				success = false;

			// Removing one PML4 branch must leave the other branch intact.
			if (cross_pml4_page_mapped &&
				(!VirtualMemory.Translate(
					CrossPml4VirtualAddress + CrossPml4TestOffset,
					&translated_address) ||
					translated_address != second_physical_address + CrossPml4TestOffset))
				success = false;

			if (cross_pml4_page_mapped &&
				!VirtualMemory.UnmapPage(CrossPml4VirtualAddress))
				success = false;

			if (VirtualMemory.Translate(TestVirtualAddress, &translated_address) ||
				VirtualMemory.Translate(CrossPml4VirtualAddress, &translated_address))
				success = false;

			if (!PhysicalMemory.FreePage(second_physical_address))
				success = false;
		}

		// Read-only executable mappings are valid under W^X.
		if (!VirtualMemory.MapPage(
			TestVirtualAddress, physical_address, PageFlags::Present))
			success = false;
		if (!VirtualMemory.QueryPageFlags(TestVirtualAddress, &observed_flags) ||
			observed_flags != PageFlags::Present)
			success = false;
		if (!VirtualMemory.QueryEffectivePageFlags(
			TestVirtualAddress, &effective_flags) ||
			effective_flags != PageFlags::Present)
			success = false;
		if (!VirtualMemory.Translate(
			TestVirtualAddress + TestOffset, &translated_address) ||
			translated_address != physical_address + TestOffset)
			success = false;
		if (!VirtualMemory.UnmapPage(TestVirtualAddress))
			success = false;

		// Read-only NX mappings are also valid.
		if (!VirtualMemory.MapPage(
			TestVirtualAddress, physical_address,
			PageFlags::Present | PageFlags::NoExecute))
			success = false;
		if (!VirtualMemory.QueryPageFlags(TestVirtualAddress, &observed_flags) ||
			observed_flags != (PageFlags::Present | PageFlags::NoExecute))
			success = false;
		if (!VirtualMemory.QueryEffectivePageFlags(
			TestVirtualAddress, &effective_flags) ||
			effective_flags != (PageFlags::Present | PageFlags::NoExecute))
			success = false;
		if (!VirtualMemory.Translate(
			TestVirtualAddress + TestOffset, &translated_address) ||
			translated_address != physical_address + TestOffset)
			success = false;
		if (!VirtualMemory.UnmapPage(TestVirtualAddress))
			success = false;

		// The loader's existing kernel hierarchy is supervisor-only.
		// User mappings must be rejected rather than promoting its parent.
		constexpr uint64_t UserTestVirtualAddress =
			TestVirtualAddress + 2 * VirtualMemoryManager::PageSize;
		if (VirtualMemory.MapPage(
			UserTestVirtualAddress, physical_address,
			PageFlags::Present | PageFlags::User))
			success = false;
		if (VirtualMemory.Translate(UserTestVirtualAddress, &translated_address))
			success = false;

		if (VirtualMemory.Translate(TestVirtualAddress, &translated_address))
			success = false;
		if (VirtualMemory.UnmapPage(TestVirtualAddress))
			success = false;

		if (!PhysicalMemory.FreePage(physical_address))
			success = false;

		return success;
	}

	bool VmmTestCheck(const char* name, bool passed);

	bool RunVmmAddressEdgeTests()
	{
		using namespace WinOS::Architecture::X86_64;

		constexpr uint64_t HighCanonicalAddress = 0xFFFF800000000000ULL;
		constexpr uint64_t TestFlags =
			PageFlags::Present | PageFlags::Writable | PageFlags::NoExecute;
		constexpr uint64_t LastByteOffset = VirtualMemoryManager::PageSize - 1;

		bool success = true;
		auto Check = [&success](const char* name, bool passed)
			{
				if (!VmmTestCheck(name, passed))
					success = false;
			};

		uint64_t physical = 0;
		if (!PhysicalMemory.AllocatePage(&physical))
			return VmmTestCheck("address-edge-allocate", false);

		const bool mapped =
			VirtualMemory.MapPage(HighCanonicalAddress, physical, TestFlags);
		Check("upper-half-canonical-map", mapped);

		if (mapped)
		{
			uint64_t translated = UINT64_MAX;
			Check("upper-half-first-byte",
				VirtualMemory.Translate(HighCanonicalAddress, &translated) &&
				translated == physical);

			translated = 0;
			Check("upper-half-last-byte",
				VirtualMemory.Translate(
					HighCanonicalAddress + LastByteOffset, &translated) &&
				translated == physical + LastByteOffset);

			Check("upper-half-unmap",
				VirtualMemory.UnmapPage(HighCanonicalAddress));
		}

		uint64_t unchanged_output = 0xA55AA55AA55AA55AULL;
		const bool absent_translation =
			!VirtualMemory.Translate(HighCanonicalAddress, &unchanged_output);
		Check("failed-translate-preserves-output",
			absent_translation &&
			unchanged_output == 0xA55AA55AA55AA55AULL);

		const uint64_t recursive_index =
			VirtualMemory.GetRecursiveMappingIndex();
		uint64_t recursive_address = recursive_index << 39;
		if ((recursive_address & (1ULL << 47)) != 0)
			recursive_address |= 0xFFFF000000000000ULL;

		Check("recursive-slot-map-rejected",
			!VirtualMemory.MapPage(recursive_address, physical, TestFlags));
		Check("recursive-slot-translate-rejected",
			!VirtualMemory.Translate(recursive_address, &unchanged_output));
		Check("recursive-slot-unmap-rejected",
			!VirtualMemory.UnmapPage(recursive_address));

		Check("address-edge-double-unmap-rejected",
			!VirtualMemory.UnmapPage(HighCanonicalAddress));

		Check("address-edge-unaligned-virtual-rejected",
			!VirtualMemory.MapPage(
				HighCanonicalAddress + 1, physical, TestFlags));
		Check("address-edge-noncanonical-virtual-rejected",
			!VirtualMemory.MapPage(
				0x0000800000000000ULL, physical, TestFlags));
		Check("address-edge-unaligned-physical-rejected",
			!VirtualMemory.MapPage(
				HighCanonicalAddress, physical + 1, TestFlags));
		Check("address-edge-out-of-range-physical-rejected",
			!VirtualMemory.MapPage(
				HighCanonicalAddress, 0x0010000000000000ULL, TestFlags));
		Check("address-edge-present-required",
			!VirtualMemory.MapPage(
				HighCanonicalAddress, physical,
				PageFlags::Writable | PageFlags::NoExecute));
		Check("address-edge-unknown-flag-rejected",
			!VirtualMemory.MapPage(
				HighCanonicalAddress, physical,
				TestFlags | (1ULL << 9)));
		Check("address-edge-writable-executable-rejected",
			!VirtualMemory.MapPage(
				HighCanonicalAddress, physical,
				PageFlags::Present | PageFlags::Writable));

		Check("address-edge-physical-free",
			PhysicalMemory.FreePage(physical));
		return success;
	}

	bool VmmTestCheck(const char* name, bool passed)
	{
		DebugPortWrite(passed ? "KM:VMMTEST:PASS " : "KM:VMMTEST:FAIL ");
		DebugPortWrite(name);
		DebugPortWrite("\n");
		return passed;
	}

	__declspec(noinline) bool VmmTestCallerContinuationGuard()
	{
		using namespace WinOS::Architecture::X86_64;

		constexpr uint64_t Page = VirtualMemoryManager::PageSize;
		const uint64_t code_page =
			reinterpret_cast<uint64_t>(&VmmTestCallerContinuationGuard) & ~(Page - 1);

		// The call's return instruction is inside this small, non-inlined
		// function. The volatile post-call store prevents tail-call conversion,
		// keeping the continuation inside this page for the guard assertion.
		const bool rejected =
			!VirtualMemory.UnmapRange(code_page, code_page, Page);
		volatile uint64_t post_call_marker = code_page;
		return rejected && post_call_marker == code_page;
	}

	bool RunVmmTransactionalRangeUnmapTests()
	{
		using namespace WinOS::Architecture::X86_64;

		constexpr uint64_t Base = 0x0000500000000000ULL;
		constexpr uint64_t Page = VirtualMemoryManager::PageSize;
		constexpr uint64_t TestFlags =
			PageFlags::Present | PageFlags::Writable | PageFlags::NoExecute;

		bool success = true;
		auto Check = [&success](const char* name, bool passed)
			{
				if (!VmmTestCheck(name, passed))
					success = false;
			};

		uint64_t physical = 0;
		if (!PhysicalMemory.AllocatePage(&physical))
			return VmmTestCheck("range-unmap-allocate", false);

		const bool mapped = VirtualMemory.MapPage(Base, physical, TestFlags);
		Check("range-unmap-setup-map", mapped);
		if (!mapped)
		{
			Check("range-unmap-setup-free",
				PhysicalMemory.FreePage(physical));
			return false;
		}

		uint64_t translated = UINT64_MAX;
		Check("range-unmap-setup-translation",
			VirtualMemory.Translate(Base, &translated) &&
			translated == physical);

		// A wrong expected physical base and a range containing an unmapped
		// second page must both fail without removing the valid first page.
		Check("range-unmap-wrong-physical-rejected",
			!VirtualMemory.UnmapRange(Base, physical + Page, Page));
		Check("range-unmap-hole-rejected",
			!VirtualMemory.UnmapRange(Base, physical, 2 * Page));
		translated = UINT64_MAX;
		Check("range-unmap-preflight-failure-is-atomic",
			VirtualMemory.Translate(Base, &translated) &&
			translated == physical);

		Check("range-unmap-unaligned-virtual-rejected",
			!VirtualMemory.UnmapRange(Base + 1, physical, Page));
		Check("range-unmap-unaligned-size-rejected",
			!VirtualMemory.UnmapRange(Base, physical, Page + 1));
		Check("range-unmap-zero-size-rejected",
			!VirtualMemory.UnmapRange(Base, physical, 0));
		Check("range-unmap-oversized-range-rejected",
			!VirtualMemory.UnmapRange(Base, physical, 1025 * Page));

		volatile uint8_t stack_marker = 0;
		const uint64_t stack_page =
			reinterpret_cast<uint64_t>(&stack_marker) & ~(Page - 1);
		Check("range-unmap-active-stack-rejected",
			!VirtualMemory.UnmapRange(stack_page, stack_page, Page));

		Check("range-unmap-caller-continuation-rejected",
			VmmTestCallerContinuationGuard());

		const uint64_t recursive_index =
			VirtualMemory.GetRecursiveMappingIndex();
		uint64_t recursive_address = recursive_index << 39;
		if ((recursive_address & (1ULL << 47)) != 0)
			recursive_address |= 0xFFFF000000000000ULL;
		Check("range-unmap-recursive-slot-rejected",
			!VirtualMemory.UnmapRange(recursive_address, 0, Page));

		Check("range-unmap-valid-range-accepted",
			VirtualMemory.UnmapRange(Base, physical, Page));
		translated = UINT64_MAX;
		Check("range-unmap-translation-removed",
			!VirtualMemory.Translate(Base, &translated) &&
			translated == UINT64_MAX);
		Check("range-unmap-double-remove-rejected",
			!VirtualMemory.UnmapRange(Base, physical, Page));
		Check("range-unmap-physical-frame-free",
			PhysicalMemory.FreePage(physical));

		/*
		 * Exercise a successful multi-page transaction using two contiguous
		 * pages from a dedicated writable kernel-data object. The aliases are
		 * removed without freeing the kernel image's backing pages.
		 */
		alignas(Page) static uint8_t multi_page_backing[2 * Page] = {};
		const uint64_t backing_virtual =
			reinterpret_cast<uint64_t>(&multi_page_backing[0]);
		uint64_t backing_physical = 0;
		uint64_t backing_second_physical = 0;
		const bool backing_contiguous =
			(backing_virtual & (Page - 1)) == 0 &&
			VirtualMemory.Translate(backing_virtual, &backing_physical) &&
			VirtualMemory.Translate(backing_virtual + Page,
				&backing_second_physical) &&
			(backing_physical & (Page - 1)) == 0 &&
			backing_second_physical == backing_physical + Page;
		Check("range-unmap-multipage-backing-contiguous",
			backing_contiguous);

		constexpr uint64_t MultiBase = Base + 16 * Page;
		bool multi_first_mapped = false;
		bool multi_second_mapped = false;
		if (backing_contiguous)
		{
			multi_first_mapped =
				VirtualMemory.MapPage(MultiBase, backing_physical, TestFlags);
			Check("range-unmap-multipage-first-map", multi_first_mapped);
			if (multi_first_mapped)
			{
				multi_second_mapped = VirtualMemory.MapPage(
					MultiBase + Page, backing_second_physical, TestFlags);
				Check("range-unmap-multipage-second-map",
					multi_second_mapped);
			}
		}
		else
		{
			Check("range-unmap-multipage-first-map", false);
			Check("range-unmap-multipage-second-map", false);
		}

		uint64_t multi_translation_first = UINT64_MAX;
		uint64_t multi_translation_second = UINT64_MAX;
		const bool multi_translations_valid =
			multi_first_mapped && multi_second_mapped &&
			VirtualMemory.Translate(MultiBase, &multi_translation_first) &&
			VirtualMemory.Translate(MultiBase + Page,
				&multi_translation_second) &&
			multi_translation_first == backing_physical &&
			multi_translation_second == backing_second_physical;
		Check("range-unmap-multipage-translations",
			multi_translations_valid);

		const bool multi_unmapped = multi_translations_valid &&
			VirtualMemory.UnmapRange(
				MultiBase, backing_physical, 2 * Page);
		Check("range-unmap-multipage-accepted", multi_unmapped);

		uint64_t multi_after_first = UINT64_MAX;
		uint64_t multi_after_second = UINT64_MAX;
		const bool multi_removed =
			multi_unmapped &&
			!VirtualMemory.Translate(MultiBase, &multi_after_first) &&
			multi_after_first == UINT64_MAX &&
			!VirtualMemory.Translate(MultiBase + Page, &multi_after_second) &&
			multi_after_second == UINT64_MAX;
		Check("range-unmap-multipage-both-removed", multi_removed);
		Check("range-unmap-multipage-double-remove-rejected",
			multi_unmapped && !VirtualMemory.UnmapRange(
				MultiBase, backing_physical, 2 * Page));

		if (!multi_removed)
		{
			if (multi_second_mapped)
				VirtualMemory.UnmapPage(MultiBase + Page);
			if (multi_first_mapped)
				VirtualMemory.UnmapPage(MultiBase);
		}

		/*
		 * Repeat the transaction across a 2 MiB page-table boundary. The first
		 * alias occupies the final PTE in one page table; the second occupies
		 * the first PTE in the next table.
		 */
		constexpr uint64_t PageTableBoundaryBase = Base + 511 * Page;
		const bool boundary_is_aligned =
			(PageTableBoundaryBase & ((2 * 1024 * 1024) - 1)) ==
			(2 * 1024 * 1024) - Page;
		Check("range-unmap-pt-boundary-address", boundary_is_aligned);

		bool boundary_first_mapped = false;
		bool boundary_second_mapped = false;
		if (backing_contiguous && boundary_is_aligned)
		{
			boundary_first_mapped = VirtualMemory.MapPage(
				PageTableBoundaryBase, backing_physical, TestFlags);
			Check("range-unmap-pt-boundary-first-map",
				boundary_first_mapped);
			if (boundary_first_mapped)
			{
				boundary_second_mapped = VirtualMemory.MapPage(
					PageTableBoundaryBase + Page,
					backing_second_physical, TestFlags);
				Check("range-unmap-pt-boundary-second-map",
					boundary_second_mapped);
			}
		}
		else
		{
			Check("range-unmap-pt-boundary-first-map", false);
			Check("range-unmap-pt-boundary-second-map", false);
		}

		uint64_t boundary_translation_first = UINT64_MAX;
		uint64_t boundary_translation_second = UINT64_MAX;
		const bool boundary_translations_valid =
			boundary_first_mapped && boundary_second_mapped &&
			VirtualMemory.Translate(
				PageTableBoundaryBase, &boundary_translation_first) &&
			VirtualMemory.Translate(
				PageTableBoundaryBase + Page, &boundary_translation_second) &&
			boundary_translation_first == backing_physical &&
			boundary_translation_second == backing_second_physical;
		Check("range-unmap-pt-boundary-translations",
			boundary_translations_valid);

		const bool boundary_unmapped = boundary_translations_valid &&
			VirtualMemory.UnmapRange(
				PageTableBoundaryBase, backing_physical, 2 * Page);
		Check("range-unmap-pt-boundary-accepted", boundary_unmapped);

		uint64_t boundary_after_first = UINT64_MAX;
		uint64_t boundary_after_second = UINT64_MAX;
		const bool boundary_removed =
			boundary_unmapped &&
			!VirtualMemory.Translate(
				PageTableBoundaryBase, &boundary_after_first) &&
			boundary_after_first == UINT64_MAX &&
			!VirtualMemory.Translate(
				PageTableBoundaryBase + Page, &boundary_after_second) &&
			boundary_after_second == UINT64_MAX;
		Check("range-unmap-pt-boundary-both-removed", boundary_removed);
		Check("range-unmap-pt-boundary-double-remove-rejected",
			boundary_unmapped && !VirtualMemory.UnmapRange(
				PageTableBoundaryBase, backing_physical, 2 * Page));

		if (!boundary_removed)
		{
			if (boundary_second_mapped)
				VirtualMemory.UnmapPage(PageTableBoundaryBase + Page);
			if (boundary_first_mapped)
				VirtualMemory.UnmapPage(PageTableBoundaryBase);
		}

		/*
		 * A rejected transaction must remain atomic even when its first mapped
		 * page is the final PTE of one table and the next page is absent in the
		 * following table.
		 */
		constexpr uint64_t HoleBoundaryBase = Base + 1023 * Page;
		const bool hole_boundary_is_aligned =
			(HoleBoundaryBase & ((2 * 1024 * 1024) - 1)) ==
			(2 * 1024 * 1024) - Page;
		Check("range-unmap-pt-boundary-hole-address",
			hole_boundary_is_aligned);

		bool hole_boundary_first_mapped = false;
		if (backing_contiguous && hole_boundary_is_aligned)
		{
			hole_boundary_first_mapped = VirtualMemory.MapPage(
				HoleBoundaryBase, backing_physical, TestFlags);
		}
		Check("range-unmap-pt-boundary-hole-first-map",
			hole_boundary_first_mapped);

		uint64_t hole_boundary_second_before = UINT64_MAX;
		const bool hole_boundary_second_initially_absent =
			!VirtualMemory.Translate(
				HoleBoundaryBase + Page, &hole_boundary_second_before) &&
			hole_boundary_second_before == UINT64_MAX;
		Check("range-unmap-pt-boundary-hole-second-absent",
			hole_boundary_second_initially_absent);

		const bool hole_boundary_rejected =
			hole_boundary_first_mapped &&
			hole_boundary_second_initially_absent &&
			!VirtualMemory.UnmapRange(
				HoleBoundaryBase, backing_physical, 2 * Page);
		Check("range-unmap-pt-boundary-hole-rejected",
			hole_boundary_rejected);

		uint64_t hole_boundary_first_after = UINT64_MAX;
		const bool hole_boundary_first_preserved =
			hole_boundary_rejected &&
			VirtualMemory.Translate(
				HoleBoundaryBase, &hole_boundary_first_after) &&
			hole_boundary_first_after == backing_physical;
		Check("range-unmap-pt-boundary-hole-first-preserved",
			hole_boundary_first_preserved);

		uint64_t hole_boundary_second_after = UINT64_MAX;
		const bool hole_boundary_second_still_absent =
			!VirtualMemory.Translate(
				HoleBoundaryBase + Page, &hole_boundary_second_after) &&
			hole_boundary_second_after == UINT64_MAX;
		Check("range-unmap-pt-boundary-hole-second-still-absent",
			hole_boundary_second_still_absent);

		const bool hole_boundary_cleanup =
			!hole_boundary_first_mapped ||
			VirtualMemory.UnmapPage(HoleBoundaryBase);
		Check("range-unmap-pt-boundary-hole-cleanup",
			hole_boundary_cleanup);

		/*
		 * Both pages are present, but the second aliases the first physical
		 * frame instead of the next contiguous frame. UnmapRange must reject
		 * the physical-extent mismatch without clearing either mapping.
		 */
		constexpr uint64_t MismatchBoundaryBase = Base + 2047 * Page;
		const bool mismatch_boundary_is_aligned =
			(MismatchBoundaryBase & ((2 * 1024 * 1024) - 1)) ==
			(2 * 1024 * 1024) - Page;
		Check("range-unmap-pt-boundary-mismatch-address",
			mismatch_boundary_is_aligned);

		bool mismatch_first_mapped = false;
		bool mismatch_second_mapped = false;
		if (mismatch_boundary_is_aligned && backing_contiguous)
		{
			mismatch_first_mapped = VirtualMemory.MapPage(
				MismatchBoundaryBase, backing_physical, TestFlags);
			if (mismatch_first_mapped)
			{
				mismatch_second_mapped = VirtualMemory.MapPage(
					MismatchBoundaryBase + Page,
					backing_physical, TestFlags);
			}
		}
		Check("range-unmap-pt-boundary-mismatch-first-map",
			mismatch_first_mapped);
		Check("range-unmap-pt-boundary-mismatch-second-map",
			mismatch_second_mapped);

		const bool mismatch_rejected =
			mismatch_first_mapped && mismatch_second_mapped &&
			!VirtualMemory.UnmapRange(
				MismatchBoundaryBase, backing_physical, 2 * Page);
		Check("range-unmap-pt-boundary-physical-mismatch-rejected",
			mismatch_rejected);

		uint64_t mismatch_first_after = UINT64_MAX;
		const bool mismatch_first_preserved =
			mismatch_rejected && VirtualMemory.Translate(
				MismatchBoundaryBase, &mismatch_first_after) &&
			mismatch_first_after == backing_physical;
		Check("range-unmap-pt-boundary-mismatch-first-preserved",
			mismatch_first_preserved);

		uint64_t mismatch_second_after = UINT64_MAX;
		const bool mismatch_second_preserved =
			mismatch_rejected && VirtualMemory.Translate(
				MismatchBoundaryBase + Page, &mismatch_second_after) &&
			mismatch_second_after == backing_physical;
		Check("range-unmap-pt-boundary-mismatch-second-preserved",
			mismatch_second_preserved);

		const bool mismatch_first_cleanup =
			!mismatch_first_mapped ||
			VirtualMemory.UnmapPage(MismatchBoundaryBase);
		const bool mismatch_second_cleanup =
			!mismatch_second_mapped ||
			VirtualMemory.UnmapPage(MismatchBoundaryBase + Page);
		Check("range-unmap-pt-boundary-mismatch-cleanup",
			mismatch_first_cleanup && mismatch_second_cleanup);

		return success;
	}

	bool RunVmmPhysicalAliasTests()
	{
		using namespace WinOS::Architecture::X86_64;

		constexpr uint64_t Base = 0x0000600000000000ULL;
		constexpr uint64_t Page = VirtualMemoryManager::PageSize;
		constexpr uint64_t FirstAlias = Base + 32 * Page;
		constexpr uint64_t SecondAlias = Base + 33 * Page;
		constexpr uint64_t SharedFlags =
			PageFlags::Present | PageFlags::Writable | PageFlags::NoExecute;

		bool success = true;
		auto Check = [&success](const char* name, bool passed)
			{
				if (!VmmTestCheck(name, passed))
					success = false;
			};

		uint64_t physical = 0;
		if (!PhysicalMemory.AllocatePage(&physical))
			return VmmTestCheck("alias-test-allocate", false);

		const bool first_mapped =
			VirtualMemory.MapPage(FirstAlias, physical, SharedFlags);
		Check("alias-first-map", first_mapped);

		const bool second_mapped =
			VirtualMemory.MapPage(SecondAlias, physical, SharedFlags);
		Check("alias-second-map", second_mapped);

		uint64_t first_translation = 0;
		uint64_t second_translation = 0;
		Check("alias-translations-match",
			first_mapped && second_mapped &&
			VirtualMemory.Translate(FirstAlias + 0x321, &first_translation) &&
			VirtualMemory.Translate(SecondAlias + 0x321, &second_translation) &&
			first_translation == physical + 0x321 &&
			second_translation == physical + 0x321);

		uint64_t first_flags = 0;
		uint64_t second_flags = 0;
		Check("alias-effective-flags-match",
			first_mapped && second_mapped &&
			VirtualMemory.QueryEffectivePageFlags(FirstAlias, &first_flags) &&
			VirtualMemory.QueryEffectivePageFlags(SecondAlias, &second_flags) &&
			first_flags == SharedFlags && second_flags == SharedFlags);

		const bool first_unmapped =
			first_mapped && VirtualMemory.UnmapPage(FirstAlias);
		Check("alias-first-unmap", first_unmapped);

		Check("alias-second-survives-first-unmap",
			second_mapped &&
			VirtualMemory.Translate(SecondAlias + 0x321, &second_translation) &&
			second_translation == physical + 0x321);

		Check("alias-first-no-longer-translates",
			!VirtualMemory.Translate(FirstAlias, &first_translation));

		const bool second_unmapped =
			second_mapped && VirtualMemory.UnmapPage(SecondAlias);
		Check("alias-second-unmap", second_unmapped);

		const bool all_aliases_unmapped =
			(!first_mapped || first_unmapped) &&
			(!second_mapped || second_unmapped);
		Check("alias-physical-free",
			all_aliases_unmapped && PhysicalMemory.FreePage(physical));
		return success;
	}

	bool RunVmmLargePageRejectionTests(const WINOS_BOOT_INFO* boot_info)
	{
		using namespace WinOS::Architecture::X86_64;

		constexpr uint64_t Base = 0x0000600000000000ULL;
		constexpr uint64_t Page = VirtualMemoryManager::PageSize;
		constexpr uint64_t LargePageBit = 1ULL << 7;
		constexpr uint64_t TestFlags =
			PageFlags::Present | PageFlags::Writable | PageFlags::NoExecute;

		bool success = true;
		auto Check = [&success](const char* name, bool passed)
			{
				if (!VmmTestCheck(name, passed))
					success = false;
			};

		const auto* state =
			reinterpret_cast<const WINOS_BOOT_X86_64_STATE*>(
				boot_info != nullptr ? boot_info->ArchitectureDataAddress : 0);
		const bool state_valid =
			boot_info != nullptr &&
			boot_info->ArchitectureDataAddress != 0 &&
			boot_info->ArchitectureDataSize >= sizeof(WINOS_BOOT_X86_64_STATE) &&
			state != nullptr &&
			VirtualMemory.GetRecursiveMappingIndex() > 0 &&
			VirtualMemory.GetRecursiveMappingIndex() < 512 &&
			VirtualMemory.GetRootVirtualAddress() != 0;
		Check("large-page-test-architecture-state", state_valid);
		if (!state_valid)
			return false;

		uint64_t physical = 0;
		if (!PhysicalMemory.AllocatePage(&physical))
			return VmmTestCheck("large-page-test-allocate", false);

		const bool mapped = VirtualMemory.MapPage(Base, physical, TestFlags);
		Check("large-page-test-base-map", mapped);
		if (!mapped)
		{
			Check("large-page-test-physical-free",
				PhysicalMemory.FreePage(physical));
			return false;
		}

		const uint64_t recursive_index = VirtualMemory.GetRecursiveMappingIndex();
		const size_t pml4_index = (Base >> 39) & 0x1FFULL;
		const size_t pdpt_index = (Base >> 30) & 0x1FFULL;
		const size_t pd_index = (Base >> 21) & 0x1FFULL;

		auto RecursiveAddress = [recursive_index](
			size_t pml4, size_t pdpt, size_t pd, unsigned level) -> uint64_t
			{
				uint64_t address = 0;
				switch (level)
				{
				case 2:
					address = (recursive_index << 39) |
						(recursive_index << 30) |
						(recursive_index << 21) | (pml4 << 12);
					break;
				case 1:
					address = (recursive_index << 39) |
						(recursive_index << 30) |
						(pml4 << 21) | (pdpt << 12);
					break;
				default:
					return 0;
				}
				if (address & (1ULL << 47))
					address |= 0xFFFF000000000000ULL;
				return address;
			};

		auto* root = reinterpret_cast<volatile uint64_t*>(
			VirtualMemory.GetRootVirtualAddress());
		auto* pdpt_table = reinterpret_cast<volatile uint64_t*>(
			RecursiveAddress(pml4_index, pdpt_index, pd_index, 2));
		auto* pd_table = reinterpret_cast<volatile uint64_t*>(
			RecursiveAddress(pml4_index, pdpt_index, pd_index, 1));
		Check("large-page-test-table-addresses",
			pdpt_table != nullptr && pd_table != nullptr);
		if (pdpt_table == nullptr || pd_table == nullptr)
		{
			Check("large-page-test-base-unmap", VirtualMemory.UnmapPage(Base));
			Check("large-page-test-physical-free",
				PhysicalMemory.FreePage(physical));
			return false;
		}

		auto RejectOperations = [&](volatile uint64_t* entry,
			const char* map_name, const char* unmap_name,
			const char* translate_name, const char* leaf_name,
			const char* effective_name)
			{
				const uint64_t original = *entry;
				*entry = original | LargePageBit;

				uint64_t translated = 0xA55AA55AA55AA55AULL;
				uint64_t flags = 0x5AA55AA55AA55AAULL;
				const bool map_rejected =
					!VirtualMemory.MapPage(Base + Page, physical, TestFlags);
				const bool unmap_rejected = !VirtualMemory.UnmapPage(Base);
				const bool translate_rejected =
					!VirtualMemory.Translate(Base, &translated) &&
					translated == 0xA55AA55AA55AA55AULL;
				const bool leaf_flags_rejected =
					!VirtualMemory.QueryPageFlags(Base, &flags) &&
					flags == 0x5AA55AA55AA55AAULL;
				const bool effective_flags_rejected =
					!VirtualMemory.QueryEffectivePageFlags(Base, &flags) &&
					flags == 0x5AA55AA55AA55AAULL;

				*entry = original;

				Check(map_name, map_rejected);
				Check(unmap_name, unmap_rejected);
				Check(translate_name, translate_rejected);
				Check(leaf_name, leaf_flags_rejected);
				Check(effective_name, effective_flags_rejected);
			};

		const uint64_t original_pml4 = root[pml4_index];
		RejectOperations(&root[pml4_index],
			"large-page-pml4-map-rejected",
			"large-page-pml4-unmap-rejected",
			"large-page-pml4-translate-rejected",
			"large-page-pml4-leaf-query-rejected",
			"large-page-pml4-effective-query-rejected");
		Check("large-page-pml4-restored",
			root[pml4_index] == original_pml4);

		const uint64_t original_pdpt = pdpt_table[pdpt_index];
		RejectOperations(&pdpt_table[pdpt_index],
			"large-page-pdpt-map-rejected",
			"large-page-pdpt-unmap-rejected",
			"large-page-pdpt-translate-rejected",
			"large-page-pdpt-leaf-query-rejected",
			"large-page-pdpt-effective-query-rejected");
		Check("large-page-pdpt-restored",
			pdpt_table[pdpt_index] == original_pdpt);

		const uint64_t original_pd = pd_table[pd_index];
		RejectOperations(&pd_table[pd_index],
			"large-page-pd-map-rejected",
			"large-page-pd-unmap-rejected",
			"large-page-pd-translate-rejected",
			"large-page-pd-leaf-query-rejected",
			"large-page-pd-effective-query-rejected");
		Check("large-page-pd-restored",
			pd_table[pd_index] == original_pd);

		uint64_t restored_translation = 0;
		Check("large-page-mapping-survives-restoration",
			VirtualMemory.Translate(Base, &restored_translation) &&
			restored_translation == physical);
		Check("large-page-base-unmap", VirtualMemory.UnmapPage(Base));
		Check("large-page-physical-free", PhysicalMemory.FreePage(physical));
		return success;
	}

	bool RunVmmNonPresentEntryTests(const WINOS_BOOT_INFO* boot_info)
	{
		using namespace WinOS::Architecture::X86_64;

		constexpr uint64_t Base = 0x0000600000000000ULL;
		constexpr uint64_t TestFlags =
			PageFlags::Present | PageFlags::Writable | PageFlags::NoExecute;
		constexpr uint64_t SentinelAddress = 0xA55AA55AA55AA55AULL;
		constexpr uint64_t SentinelFlags = 0x5AA55AA55AA55AAULL;

		bool success = true;
		auto Check = [&success](const char* name, bool passed)
			{
				if (!VmmTestCheck(name, passed))
					success = false;
			};

		const auto* state =
			reinterpret_cast<const WINOS_BOOT_X86_64_STATE*>(
				boot_info != nullptr ? boot_info->ArchitectureDataAddress : 0);
		const bool state_valid =
			boot_info != nullptr &&
			boot_info->ArchitectureDataAddress != 0 &&
			boot_info->ArchitectureDataSize >= sizeof(WINOS_BOOT_X86_64_STATE) &&
			state != nullptr &&
			VirtualMemory.GetRecursiveMappingIndex() > 0 &&
			VirtualMemory.GetRecursiveMappingIndex() < 512 &&
			VirtualMemory.GetRootVirtualAddress() != 0;
		Check("nonpresent-test-architecture-state", state_valid);
		if (!state_valid)
			return false;

		uint64_t physical = 0;
		if (!PhysicalMemory.AllocatePage(&physical))
			return VmmTestCheck("nonpresent-test-allocate", false);

		const bool mapped = VirtualMemory.MapPage(Base, physical, TestFlags);
		Check("nonpresent-test-base-map", mapped);
		if (!mapped)
		{
			Check("nonpresent-test-physical-free",
				PhysicalMemory.FreePage(physical));
			return false;
		}

		const uint64_t recursive = VirtualMemory.GetRecursiveMappingIndex();
		const size_t pml4_index = (Base >> 39) & 0x1FFULL;
		const size_t pdpt_index = (Base >> 30) & 0x1FFULL;
		const size_t pd_index = (Base >> 21) & 0x1FFULL;
		const size_t pt_index = (Base >> 12) & 0x1FFULL;

		auto RecursiveAddress = [recursive](
			size_t pml4, size_t pdpt, size_t pd, unsigned level) -> uint64_t
			{
				uint64_t address = 0;
				switch (level)
				{
				case 2:
					address = (recursive << 39) | (recursive << 30) |
						(recursive << 21) | (pml4 << 12);
					break;
				case 1:
					address = (recursive << 39) | (recursive << 30) |
						(pml4 << 21) | (pdpt << 12);
					break;
				case 0:
					address = (recursive << 39) | (pml4 << 30) |
						(pdpt << 21) | (pd << 12);
					break;
				default:
					return 0;
				}
				if (address & (1ULL << 47))
					address |= 0xFFFF000000000000ULL;
				return address;
			};

		auto* root = reinterpret_cast<volatile uint64_t*>(
			VirtualMemory.GetRootVirtualAddress());
		auto* pdpt_table = reinterpret_cast<volatile uint64_t*>(
			RecursiveAddress(pml4_index, pdpt_index, pd_index, 2));
		auto* pd_table = reinterpret_cast<volatile uint64_t*>(
			RecursiveAddress(pml4_index, pdpt_index, pd_index, 1));
		auto* pt_table = reinterpret_cast<volatile uint64_t*>(
			RecursiveAddress(pml4_index, pdpt_index, pd_index, 0));
		Check("nonpresent-test-table-addresses",
			pdpt_table != nullptr && pd_table != nullptr && pt_table != nullptr);

		if (pdpt_table != nullptr && pd_table != nullptr && pt_table != nullptr)
		{
			auto RejectNonPresent = [&](volatile uint64_t* entry,
				const char* unmap_name, const char* translate_name,
				const char* leaf_name, const char* effective_name,
				const char* preserved_name)
				{
					const uint64_t original = *entry;
					const uint64_t stale = (original & ~PageFlags::Present) |
						PageFlags::Writable | PageFlags::User |
						PageFlags::NoExecute | (1ULL << 5) | (1ULL << 6);
					*entry = stale;

					uint64_t translated = SentinelAddress;
					uint64_t flags = SentinelFlags;
					const bool unmap_rejected = !VirtualMemory.UnmapPage(Base);
					const bool translate_rejected =
						!VirtualMemory.Translate(Base, &translated) &&
						translated == SentinelAddress;
					const bool leaf_rejected =
						!VirtualMemory.QueryPageFlags(Base, &flags) &&
						flags == SentinelFlags;
					const bool effective_rejected =
						!VirtualMemory.QueryEffectivePageFlags(Base, &flags) &&
						flags == SentinelFlags;
					const bool entry_unchanged = *entry == stale;

					*entry = original;
					Check(unmap_name, unmap_rejected);
					Check(translate_name, translate_rejected);
					Check(leaf_name, leaf_rejected);
					Check(effective_name, effective_rejected);
					Check(preserved_name, entry_unchanged && *entry == original);
				};

			RejectNonPresent(&root[pml4_index],
				"nonpresent-pml4-unmap-rejected",
				"nonpresent-pml4-translate-rejected",
				"nonpresent-pml4-leaf-query-rejected",
				"nonpresent-pml4-effective-query-rejected",
				"nonpresent-pml4-entry-restored");
			RejectNonPresent(&pdpt_table[pdpt_index],
				"nonpresent-pdpt-unmap-rejected",
				"nonpresent-pdpt-translate-rejected",
				"nonpresent-pdpt-leaf-query-rejected",
				"nonpresent-pdpt-effective-query-rejected",
				"nonpresent-pdpt-entry-restored");
			RejectNonPresent(&pd_table[pd_index],
				"nonpresent-pd-unmap-rejected",
				"nonpresent-pd-translate-rejected",
				"nonpresent-pd-leaf-query-rejected",
				"nonpresent-pd-effective-query-rejected",
				"nonpresent-pd-entry-restored");
			RejectNonPresent(&pt_table[pt_index],
				"nonpresent-pt-unmap-rejected",
				"nonpresent-pt-translate-rejected",
				"nonpresent-pt-leaf-query-rejected",
				"nonpresent-pt-effective-query-rejected",
				"nonpresent-pt-entry-restored");
		}

		// A non-present entry is not an active mapping. MapPage may replace
		// stale contents at any level with a fresh table (or fresh leaf), but
		// must not mistake the stale address/permission bits for a live entry.
		auto RemapThroughNonPresentEntry = [&](volatile uint64_t* entry,
			const char* map_name, const char* translation_name,
			const char* effective_name, const char* unmap_name,
			const char* restored_name, const char* free_name)
			{
				uint64_t replacement_physical = 0;
				if (!PhysicalMemory.AllocatePage(&replacement_physical))
				{
					Check(map_name, false);
					Check(translation_name, false);
					Check(effective_name, false);
					Check(unmap_name, false);
					Check(restored_name, false);
					Check(free_name, false);
					return;
				}

				const uint64_t original = *entry;
				const uint64_t stale = (original & ~PageFlags::Present) |
					PageFlags::Writable | PageFlags::User |
					PageFlags::NoExecute | (1ULL << 5) | (1ULL << 6);
				*entry = stale;

				const bool mapped_replacement =
					VirtualMemory.MapPage(Base, replacement_physical, TestFlags);
				Check(map_name, mapped_replacement);

				uint64_t translated = SentinelAddress;
				const bool translated_replacement = mapped_replacement &&
					VirtualMemory.Translate(Base, &translated) &&
					translated == replacement_physical;
				Check(translation_name, translated_replacement);

				uint64_t effective_flags = SentinelFlags;
				const bool effective_permissions = mapped_replacement &&
					VirtualMemory.QueryEffectivePageFlags(Base, &effective_flags) &&
					effective_flags == TestFlags;
				Check(effective_name, effective_permissions);

				const bool unmapped_replacement = mapped_replacement &&
					VirtualMemory.UnmapPage(Base);
				Check(unmap_name, unmapped_replacement);

				// Restore the original parent/leaf entry so the original test mapping
				// remains reachable after this isolated replacement check.
				*entry = original;

				// MapPage/UnmapPage invalidate the target translation while the
				// replacement hierarchy is active. Restoring entries by directly
				// editing page tables does not invalidate those cached translations
				// or the recursive aliases used to inspect the original hierarchy.
				__invlpg(reinterpret_cast<void*>(Base));
				__invlpg(const_cast<uint64_t*>(pdpt_table));
				__invlpg(const_cast<uint64_t*>(pd_table));
				__invlpg(const_cast<uint64_t*>(pt_table));

				uint64_t original_translation = 0;
				const bool original_restored =
					VirtualMemory.Translate(Base, &original_translation) &&
					original_translation == physical;
				Check(restored_name, original_restored);
				Check(free_name, PhysicalMemory.FreePage(replacement_physical));
			};

		RemapThroughNonPresentEntry(&root[pml4_index],
			"nonpresent-pml4-remap-accepted",
			"nonpresent-pml4-remap-translation",
			"nonpresent-pml4-remap-effective-flags",
			"nonpresent-pml4-remap-unmap",
			"nonpresent-pml4-remap-original-restored",
			"nonpresent-pml4-remap-physical-free");
		RemapThroughNonPresentEntry(&pdpt_table[pdpt_index],
			"nonpresent-pdpt-remap-accepted",
			"nonpresent-pdpt-remap-translation",
			"nonpresent-pdpt-remap-effective-flags",
			"nonpresent-pdpt-remap-unmap",
			"nonpresent-pdpt-remap-original-restored",
			"nonpresent-pdpt-remap-physical-free");
		RemapThroughNonPresentEntry(&pd_table[pd_index],
			"nonpresent-pd-remap-accepted",
			"nonpresent-pd-remap-translation",
			"nonpresent-pd-remap-effective-flags",
			"nonpresent-pd-remap-unmap",
			"nonpresent-pd-remap-original-restored",
			"nonpresent-pd-remap-physical-free");
		RemapThroughNonPresentEntry(&pt_table[pt_index],
			"nonpresent-pt-remap-accepted",
			"nonpresent-pt-remap-translation",
			"nonpresent-pt-remap-effective-flags",
			"nonpresent-pt-remap-unmap",
			"nonpresent-pt-remap-original-restored",
			"nonpresent-pt-remap-physical-free");

		uint64_t restored = 0;
		Check("nonpresent-original-mapping-survives",
			VirtualMemory.Translate(Base, &restored) && restored == physical);
		Check("nonpresent-base-unmap", VirtualMemory.UnmapPage(Base));
		Check("nonpresent-physical-free", PhysicalMemory.FreePage(physical));
		return success;
	}

	bool RunVmmParentPermissionContractTests(const WINOS_BOOT_INFO* boot_info)
	{
		using namespace WinOS::Architecture::X86_64;

		constexpr uint64_t Base = 0x0000600000000000ULL;
		constexpr uint64_t Page = VirtualMemoryManager::PageSize;
		constexpr uint64_t ReadOnlyExecutable = PageFlags::Present;
		constexpr uint64_t ReadWriteNx =
			PageFlags::Present | PageFlags::Writable | PageFlags::NoExecute;
		constexpr uint64_t UserReadOnlyExecutable =
			PageFlags::Present | PageFlags::User;
		constexpr uint64_t LargePageBit = 1ULL << 7;

		bool success = true;
		auto Check = [&success](const char* name, bool passed)
			{
				if (!VmmTestCheck(name, passed))
					success = false;
			};

		const auto* state =
			reinterpret_cast<const WINOS_BOOT_X86_64_STATE*>(
				boot_info != nullptr ? boot_info->ArchitectureDataAddress : 0);
		const bool state_valid =
			boot_info != nullptr &&
			boot_info->ArchitectureDataAddress != 0 &&
			boot_info->ArchitectureDataSize >= sizeof(WINOS_BOOT_X86_64_STATE) &&
			state != nullptr &&
			VirtualMemory.GetRecursiveMappingIndex() > 0 &&
			VirtualMemory.GetRecursiveMappingIndex() < 512 &&
			VirtualMemory.GetRootVirtualAddress() != 0;
		Check("parent-contract-architecture-state", state_valid);
		if (!state_valid)
			return false;

		uint64_t physical_a = 0;
		uint64_t physical_b = 0;
		if (!PhysicalMemory.AllocatePage(&physical_a))
			return VmmTestCheck("parent-contract-allocate-a", false);
		if (!PhysicalMemory.AllocatePage(&physical_b))
		{
			PhysicalMemory.FreePage(physical_a);
			return VmmTestCheck("parent-contract-allocate-b", false);
		}

		const size_t pml4_index = (Base >> 39) & 0x1FFULL;
		auto* root = reinterpret_cast<volatile uint64_t*>(
			VirtualMemory.GetRootVirtualAddress());
		const uint64_t original_parent = root[pml4_index];
		const bool parent_valid =
			(original_parent & PageFlags::Present) != 0 &&
			(original_parent & LargePageBit) == 0 &&
			(original_parent & PageFlags::NoExecute) == 0;
		Check("parent-contract-existing-pml4-valid", parent_valid);

		if (!parent_valid)
		{
			Check("parent-contract-physical-free-a", PhysicalMemory.FreePage(physical_a));
			Check("parent-contract-physical-free-b", PhysicalMemory.FreePage(physical_b));
			return false;
		}

		uint64_t flags = 0;
		bool mapped_a = false;
		bool mapped_b = false;

		// A writable mapping must be rejected beneath a read-only
		// existing parent; MapPage must not widen that subtree.
		mapped_a = VirtualMemory.MapPage(Base + 16 * Page, physical_a,
			ReadOnlyExecutable);
		Check("parent-contract-writable-sibling-map", mapped_a);
		if (mapped_a)
		{
			const uint64_t restricted_parent =
				original_parent & ~PageFlags::Writable;
			root[pml4_index] = restricted_parent;
			Check("parent-contract-writable-parent-restricted",
				(root[pml4_index] & PageFlags::Writable) == 0);
			mapped_b = VirtualMemory.MapPage(Base + 17 * Page, physical_b,
				ReadWriteNx);
			Check("parent-contract-writable-map-rejected", !mapped_b);
			Check("parent-contract-writable-parent-unchanged",
				root[pml4_index] == restricted_parent);
			Check("parent-contract-readonly-sibling-stays-readonly",
				VirtualMemory.QueryEffectivePageFlags(
					Base + 16 * Page, &flags) && flags == PageFlags::Present);
		}
		root[pml4_index] = original_parent;
		if (mapped_a)
			Check("parent-contract-writable-sibling-unmap",
				VirtualMemory.UnmapPage(Base + 16 * Page));

		// A user mapping must be rejected beneath a supervisor-only
		// existing parent; the supervisor sibling remains unaffected.
		mapped_b = false;
		mapped_a = VirtualMemory.MapPage(Base + 18 * Page, physical_a,
			ReadOnlyExecutable);
		Check("parent-contract-supervisor-sibling-map", mapped_a);
		if (mapped_a)
		{
			const uint64_t supervisor_parent =
				original_parent & ~PageFlags::User;
			root[pml4_index] = supervisor_parent;
			Check("parent-contract-user-parent-restricted",
				(root[pml4_index] & PageFlags::User) == 0);
			mapped_b = VirtualMemory.MapPage(Base + 19 * Page, physical_b,
				UserReadOnlyExecutable);
			Check("parent-contract-user-map-rejected", !mapped_b);
			Check("parent-contract-user-parent-unchanged",
				root[pml4_index] == supervisor_parent);
			Check("parent-contract-supervisor-sibling-stays-supervisor",
				VirtualMemory.QueryEffectivePageFlags(
					Base + 18 * Page, &flags) && flags == PageFlags::Present);
		}
		root[pml4_index] = original_parent;
		if (mapped_a)
			Check("parent-contract-supervisor-sibling-unmap",
				VirtualMemory.UnmapPage(Base + 18 * Page));

		// NX inherited from a parent must block executable leaves, while
		// writable/NX leaves remain valid beneath that same parent.
		mapped_a = false;
		mapped_b = false;
		root[pml4_index] = original_parent | PageFlags::NoExecute;
		Check("parent-contract-nx-parent-rejects-executable",
			!VirtualMemory.MapPage(Base + 20 * Page, physical_a,
				ReadOnlyExecutable));
		Check("parent-contract-nx-parent-preserved",
			root[pml4_index] ==
			(original_parent | PageFlags::NoExecute));
		mapped_a = VirtualMemory.MapPage(Base + 21 * Page, physical_a,
			ReadWriteNx);
		Check("parent-contract-nx-parent-allows-rw-nx", mapped_a);
		if (mapped_a)
			Check("parent-contract-nx-leaf-effective",
				VirtualMemory.QueryEffectivePageFlags(
					Base + 21 * Page, &flags) && flags == ReadWriteNx);
		root[pml4_index] = original_parent;
		if (mapped_a)
			Check("parent-contract-nx-leaf-unmap",
				VirtualMemory.UnmapPage(Base + 21 * Page));

		Check("parent-contract-parent-restored",
			root[pml4_index] == original_parent);
		Check("parent-contract-physical-free-a",
			PhysicalMemory.FreePage(physical_a));
		Check("parent-contract-physical-free-b",
			PhysicalMemory.FreePage(physical_b));
		return success;
	}

	bool RunVmmDormantPermissionTests(const WINOS_BOOT_INFO* boot_info)
	{
		using namespace WinOS::Architecture::X86_64;

		constexpr uint64_t Base = 0x0000600000000000ULL;
		constexpr uint64_t Page = VirtualMemoryManager::PageSize;
		constexpr uint64_t ReadOnlyExecutable = PageFlags::Present;
		constexpr uint64_t ReadWriteNx =
			PageFlags::Present | PageFlags::Writable | PageFlags::NoExecute;
		constexpr uint64_t UserReadOnlyExecutable =
			PageFlags::Present | PageFlags::User;
		constexpr uint64_t LargePageBit = 1ULL << 7;

		bool success = true;
		auto Check = [&success](const char* name, bool passed)
			{
				if (!VmmTestCheck(name, passed))
					success = false;
			};

		const auto* state =
			reinterpret_cast<const WINOS_BOOT_X86_64_STATE*>(
				boot_info != nullptr ? boot_info->ArchitectureDataAddress : 0);
		const bool state_valid =
			boot_info != nullptr &&
			boot_info->ArchitectureDataAddress != 0 &&
			boot_info->ArchitectureDataSize >= sizeof(WINOS_BOOT_X86_64_STATE) &&
			state != nullptr &&
			VirtualMemory.GetRecursiveMappingIndex() > 0 &&
			VirtualMemory.GetRecursiveMappingIndex() < 512 &&
			VirtualMemory.GetRootVirtualAddress() != 0;
		Check("dormant-permission-architecture-state", state_valid);
		if (!state_valid)
			return false;

		uint64_t physical_a = 0;
		uint64_t physical_b = 0;
		if (!PhysicalMemory.AllocatePage(&physical_a))
			return VmmTestCheck("dormant-permission-allocate-a", false);
		if (!PhysicalMemory.AllocatePage(&physical_b))
		{
			PhysicalMemory.FreePage(physical_a);
			return VmmTestCheck("dormant-permission-allocate-b", false);
		}

		const size_t pml4_index = (Base >> 39) & 0x1FFULL;
		const size_t pdpt_index = (Base >> 30) & 0x1FFULL;
		const size_t pd_index = (Base >> 21) & 0x1FFULL;
		auto* root = reinterpret_cast<volatile uint64_t*>(
			VirtualMemory.GetRootVirtualAddress());
		const uint64_t original_parent = root[pml4_index];
		const bool parent_valid =
			(original_parent & PageFlags::Present) != 0 &&
			(original_parent & LargePageBit) == 0 &&
			(original_parent & PageFlags::NoExecute) == 0;
		Check("dormant-permission-existing-pml4-valid", parent_valid);
		if (!parent_valid)
		{
			Check("dormant-permission-free-a", PhysicalMemory.FreePage(physical_a));
			Check("dormant-permission-free-b", PhysicalMemory.FreePage(physical_b));
			return false;
		}

		uint64_t pt_address =
			(static_cast<uint64_t>(VirtualMemory.GetRecursiveMappingIndex()) << 39) |
			(static_cast<uint64_t>(pml4_index) << 30) |
			(static_cast<uint64_t>(pdpt_index) << 21) |
			(static_cast<uint64_t>(pd_index) << 12);
		if (pt_address & (1ULL << 47))
			pt_address |= 0xFFFF000000000000ULL;
		auto* pt = reinterpret_cast<volatile uint64_t*>(pt_address);
		uint64_t effective = 0;
		bool mapped_a = false;
		bool mapped_b = false;

		// Deliberately create a leaf whose Writable bit is dormant behind a
		// read-only parent, then observe whether a sibling map activates it.
		mapped_a = VirtualMemory.MapPage(Base + 22 * Page, physical_a,
			ReadOnlyExecutable);
		Check("dormant-writable-sibling-map", mapped_a);
		if (mapped_a)
		{
			const size_t leaf_index = ((Base + 22 * Page) >> 12) & 0x1FFULL;
			const uint64_t original_leaf = pt[leaf_index];
			root[pml4_index] = original_parent & ~PageFlags::Writable;
			pt[leaf_index] = original_leaf | PageFlags::Writable;
			Check("dormant-writable-leaf-hidden-by-parent",
				VirtualMemory.QueryEffectivePageFlags(
					Base + 22 * Page, &effective) &&
				effective == PageFlags::Present);
			const uint64_t restricted_parent =
				original_parent & ~PageFlags::Writable;
			mapped_b = VirtualMemory.MapPage(Base + 23 * Page, physical_b,
				ReadWriteNx);
			Check("dormant-writable-trigger-rejected", !mapped_b);
			Check("dormant-writable-parent-remains-restricted",
				root[pml4_index] == restricted_parent);
			Check("dormant-writable-leaf-remains-hidden",
				VirtualMemory.QueryEffectivePageFlags(
					Base + 22 * Page, &effective) &&
				effective == PageFlags::Present);
			pt[leaf_index] = original_leaf;
		}
		root[pml4_index] = original_parent;
		if (mapped_a)
			Check("dormant-writable-sibling-unmap",
				VirtualMemory.UnmapPage(Base + 22 * Page));
		if (mapped_b)
			Check("dormant-writable-trigger-unmap",
				VirtualMemory.UnmapPage(Base + 23 * Page));

		mapped_a = false;
		mapped_b = false;

		// Repeat for User: a supervisor-restricted parent can hide a User
		// leaf, and promotion may make that leaf user-accessible.
		mapped_a = VirtualMemory.MapPage(Base + 24 * Page, physical_a,
			ReadOnlyExecutable);
		Check("dormant-user-sibling-map", mapped_a);
		if (mapped_a)
		{
			const size_t leaf_index = ((Base + 24 * Page) >> 12) & 0x1FFULL;
			const uint64_t original_leaf = pt[leaf_index];
			root[pml4_index] = original_parent & ~PageFlags::User;
			pt[leaf_index] = original_leaf | PageFlags::User;
			Check("dormant-user-leaf-hidden-by-parent",
				VirtualMemory.QueryEffectivePageFlags(
					Base + 24 * Page, &effective) &&
				effective == PageFlags::Present);
			const uint64_t restricted_parent =
				original_parent & ~PageFlags::User;
			mapped_b = VirtualMemory.MapPage(Base + 25 * Page, physical_b,
				UserReadOnlyExecutable);
			Check("dormant-user-trigger-rejected", !mapped_b);
			Check("dormant-user-parent-remains-restricted",
				root[pml4_index] == restricted_parent);
			Check("dormant-user-leaf-remains-hidden",
				VirtualMemory.QueryEffectivePageFlags(
					Base + 24 * Page, &effective) &&
				effective == PageFlags::Present);
			pt[leaf_index] = original_leaf;
		}
		root[pml4_index] = original_parent;
		if (mapped_a)
			Check("dormant-user-sibling-unmap",
				VirtualMemory.UnmapPage(Base + 24 * Page));
		if (mapped_b)
			Check("dormant-user-trigger-unmap",
				VirtualMemory.UnmapPage(Base + 25 * Page));

		Check("dormant-permission-parent-restored",
			root[pml4_index] == original_parent);
		Check("dormant-permission-free-a", PhysicalMemory.FreePage(physical_a));
		Check("dormant-permission-free-b", PhysicalMemory.FreePage(physical_b));
		return success;
	}

	bool RunVmmPermissionRegressionTests(const WINOS_BOOT_INFO* boot_info)
	{
		using namespace WinOS::Architecture::X86_64;

		constexpr uint64_t Base = 0x0000600000000000ULL;
		constexpr uint64_t Page = VirtualMemoryManager::PageSize;
		constexpr uint64_t LargePageBit = 1ULL << 7;
		constexpr uint64_t ReadOnlyExecutable = PageFlags::Present;
		constexpr uint64_t ReadWriteNx =
			PageFlags::Present | PageFlags::Writable | PageFlags::NoExecute;

		bool success = true;
		uint64_t physical_a = 0;
		uint64_t physical_b = 0;
		if (!PhysicalMemory.AllocatePage(&physical_a))
			return VmmTestCheck("permission-test-allocate-a", false);
		if (!PhysicalMemory.AllocatePage(&physical_b))
		{
			PhysicalMemory.FreePage(physical_a);
			return VmmTestCheck("permission-test-allocate-b", false);
		}

		auto Check = [&success](const char* name, bool passed)
			{
				if (!VmmTestCheck(name, passed))
					success = false;
			};

		uint64_t flags = 0;
		uint64_t translated = 0;

		// A writable+NX leaf and a read-only executable leaf must coexist
		// beneath the same permissive parent hierarchy.
		const uint64_t writable_va = Base + 8 * Page;
		const uint64_t executable_va = Base + 9 * Page;
		const bool writable_mapped =
			VirtualMemory.MapPage(writable_va, physical_a, ReadWriteNx);
		Check("sibling-rw-nx-map", writable_mapped);
		const bool executable_mapped =
			VirtualMemory.MapPage(executable_va, physical_b, ReadOnlyExecutable);
		Check("sibling-ro-executable-map", executable_mapped);

		if (writable_mapped)
		{
			Check("sibling-rw-nx-effective",
				VirtualMemory.QueryEffectivePageFlags(writable_va, &flags) &&
				flags == ReadWriteNx);
		}
		if (executable_mapped)
		{
			Check("sibling-ro-executable-effective",
				VirtualMemory.QueryEffectivePageFlags(executable_va, &flags) &&
				flags == ReadOnlyExecutable);
		}
		if (writable_mapped)
			Check("sibling-rw-nx-unmap", VirtualMemory.UnmapPage(writable_va));
		if (executable_mapped)
			Check("sibling-ro-executable-unmap",
				VirtualMemory.UnmapPage(executable_va));

		// Exercise an inherited NX parent. Executable mappings must be
		// rejected without clearing NX; NX mappings must remain permitted.
		const auto* state =
			reinterpret_cast<const WINOS_BOOT_X86_64_STATE*>(
				boot_info != nullptr ? boot_info->ArchitectureDataAddress : 0);
		bool state_valid = boot_info != nullptr &&
			boot_info->ArchitectureDataAddress != 0 &&
			boot_info->ArchitectureDataSize >= sizeof(WINOS_BOOT_X86_64_STATE) &&
			state != nullptr &&
			VirtualMemory.GetRecursiveMappingIndex() > 0 &&
			VirtualMemory.GetRecursiveMappingIndex() < 512 &&
			VirtualMemory.GetRootVirtualAddress() != 0;
		Check("parent-test-architecture-state", state_valid);

		if (state_valid)
		{
			auto* root = reinterpret_cast<volatile uint64_t*>(
				VirtualMemory.GetRootVirtualAddress());
			const size_t pml4_index = (Base >> 39) & 0x1FFULL;
			const uint64_t original_parent = root[pml4_index];
			bool parent_present =
				(original_parent & PageFlags::Present) != 0 &&
				(original_parent & LargePageBit) == 0 &&
				(original_parent & PageFlags::NoExecute) == 0;
			Check("parent-test-existing-pml4-entry", parent_present);

			if (parent_present)
			{
				const uint64_t nx_parent =
					original_parent | PageFlags::NoExecute;
				const uint64_t rejected_executable_va = Base + 10 * Page;
				const uint64_t allowed_nx_va = Base + 11 * Page;

				root[pml4_index] = nx_parent;

				const bool executable_rejected =
					!VirtualMemory.MapPage(
						rejected_executable_va, physical_a, ReadOnlyExecutable);
				Check("nx-parent-rejects-executable", executable_rejected);
				Check("nx-parent-rejection-preserves-entry",
					root[pml4_index] == nx_parent);
				Check("nx-parent-rejection-leaves-va-unmapped",
					!VirtualMemory.Translate(rejected_executable_va, &translated));

				const bool nx_mapping_allowed =
					VirtualMemory.MapPage(allowed_nx_va, physical_a, ReadWriteNx);
				Check("nx-parent-allows-nx-leaf", nx_mapping_allowed);
				if (nx_mapping_allowed)
				{
					Check("nx-parent-effective-rw-nx",
						VirtualMemory.QueryEffectivePageFlags(allowed_nx_va, &flags) &&
						flags == ReadWriteNx);
					Check("nx-parent-retained-after-nx-map",
						(root[pml4_index] & PageFlags::NoExecute) != 0);
					Check("nx-parent-nx-leaf-unmap",
						VirtualMemory.UnmapPage(allowed_nx_va));
				}

				root[pml4_index] = original_parent;
				Check("nx-parent-restored", root[pml4_index] == original_parent);

				const bool executable_works_after_restore =
					VirtualMemory.MapPage(
						rejected_executable_va, physical_a, ReadOnlyExecutable);
				Check("executable-map-after-parent-restore",
					executable_works_after_restore);
				if (executable_works_after_restore)
					Check("executable-after-restore-unmap",
						VirtualMemory.UnmapPage(rejected_executable_va));
			}
		}

		// A supervisor-only existing hierarchy rejects user mappings without
		// widening the shared parent or changing existing supervisor leaves.
		const uint64_t supervisor_va = Base + 12 * Page;
		const uint64_t user_va = Base + 13 * Page;
		const bool supervisor_mapped =
			VirtualMemory.MapPage(supervisor_va, physical_a, ReadOnlyExecutable);
		Check("supervisor-first-map", supervisor_mapped);

		const auto* permission_state =
			reinterpret_cast<const WINOS_BOOT_X86_64_STATE*>(
				boot_info != nullptr ? boot_info->ArchitectureDataAddress : 0);
		const bool permission_state_valid =
			boot_info != nullptr &&
			boot_info->ArchitectureDataAddress != 0 &&
			boot_info->ArchitectureDataSize >= sizeof(WINOS_BOOT_X86_64_STATE) &&
			permission_state != nullptr &&
			VirtualMemory.GetRootVirtualAddress() != 0;
		Check("permission-parent-state-valid", permission_state_valid);

		if (supervisor_mapped && permission_state_valid)
		{
			auto* root = reinterpret_cast<volatile uint64_t*>(
				VirtualMemory.GetRootVirtualAddress());
			const size_t pml4_index = (Base >> 39) & 0x1FFULL;
			const uint64_t original_parent = root[pml4_index];
			const uint64_t supervisor_parent =
				original_parent & ~PageFlags::User;
			root[pml4_index] = supervisor_parent;

			const bool user_rejected = !VirtualMemory.MapPage(
				user_va, physical_b, PageFlags::Present | PageFlags::User);
			Check("user-map-rejected-by-supervisor-parent", user_rejected);
			Check("user-map-preserves-parent",
				root[pml4_index] == supervisor_parent);
			Check("supervisor-leaf-remains-supervisor",
				VirtualMemory.QueryEffectivePageFlags(supervisor_va, &flags) &&
				flags == ReadOnlyExecutable);

			root[pml4_index] = original_parent;
			Check("permission-parent-restored",
				root[pml4_index] == original_parent);
		}

		if (supervisor_mapped)
			Check("supervisor-first-unmap", VirtualMemory.UnmapPage(supervisor_va));

		Check("permission-test-physical-a-free",
			PhysicalMemory.FreePage(physical_a));
		Check("permission-test-physical-b-free",
			PhysicalMemory.FreePage(physical_b));

		DebugPortWrite(success ? "KM:VMMTEST:PERMISSIONS:OK\n" :
			"KM:VMMTEST:PERMISSIONS:FAIL\n");
		return success;
	}

#if defined(WINOS_ENABLE_CPU_FAULT_TESTS)
	bool RunCpuPermissionFaultTests()
	{
		using namespace WinOS::Architecture::X86_64;

		constexpr uint64_t Base = 0x0000600000000000ULL;
		constexpr uint64_t Page = VirtualMemoryManager::PageSize;
		constexpr uint64_t PageFaultErrorMask = 0x1FULL;
		constexpr uint64_t WriteProtectionError = 0x03ULL;
		constexpr uint64_t NxInstructionFetchError = 0x11ULL;

		const uint64_t write_test_va = Base + 16 * Page;
		uint64_t write_test_physical = 0;
		if (!PhysicalMemory.AllocatePage(&write_test_physical))
		{
			DebugPortWrite("KM:CPU:FAULTTEST:FAIL allocate-wp-page\n");
			return false;
		}

		if (!VirtualMemory.MapPage(
			write_test_va, write_test_physical, PageFlags::Present))
		{
			PhysicalMemory.FreePage(write_test_physical);
			DebugPortWrite("KM:CPU:FAULTTEST:FAIL map-readonly-page\n");
			return false;
		}

		const bool write_armed = ArmExpectedPageFault(
			WriteProtectionError, PageFaultErrorMask, write_test_va,
			reinterpret_cast<uint64_t>(&WriteProtectionFaultRecovery));
		if (!write_armed)
		{
			VirtualMemory.UnmapPage(write_test_va);
			PhysicalMemory.FreePage(write_test_physical);
			DebugPortWrite("KM:CPU:FAULTTEST:FAIL arm-wp-fault\n");
			return false;
		}

		TriggerWriteProtectionFault(
			reinterpret_cast<volatile uint8_t*>(write_test_va));
		const bool write_fault_observed = CompleteExpectedPageFault();
		DebugPortWrite(write_fault_observed
			? "KM:CPU:FAULTTEST:PASS CR0-WP\n"
			: "KM:CPU:FAULTTEST:FAIL CR0-WP-NOT-ENFORCED\n");

		const bool write_unmapped = VirtualMemory.UnmapPage(write_test_va);
		const bool write_freed = PhysicalMemory.FreePage(write_test_physical);
		if (!write_fault_observed || !write_unmapped || !write_freed)
			return false;

		const uint64_t code_write_va = Base + 18 * Page;
		const uint64_t nx_target_va = Base + 19 * Page;
		uint64_t code_physical = 0;
		if (!PhysicalMemory.AllocatePage(&code_physical))
		{
			DebugPortWrite("KM:CPU:FAULTTEST:FAIL allocate-nx-page\n");
			return false;
		}

		const uint64_t writable_nx_flags =
			PageFlags::Present | PageFlags::Writable | PageFlags::NoExecute;
		if (!VirtualMemory.MapPage(
			code_write_va, code_physical, writable_nx_flags))
		{
			PhysicalMemory.FreePage(code_physical);
			DebugPortWrite("KM:CPU:FAULTTEST:FAIL map-code-write-alias\n");
			return false;
		}

		*reinterpret_cast<volatile uint8_t*>(code_write_va) = 0xC3;
		if (!VirtualMemory.UnmapPage(code_write_va) ||
			!VirtualMemory.MapPage(
				nx_target_va, code_physical,
				PageFlags::Present | PageFlags::NoExecute))
		{
			VirtualMemory.UnmapPage(code_write_va);
			PhysicalMemory.FreePage(code_physical);
			DebugPortWrite("KM:CPU:FAULTTEST:FAIL prepare-nx-target\n");
			return false;
		}

		const bool nx_armed = ArmExpectedPageFault(
			NxInstructionFetchError, PageFaultErrorMask, nx_target_va,
			reinterpret_cast<uint64_t>(&NxExecutionFaultRecovery));
		if (!nx_armed)
		{
			VirtualMemory.UnmapPage(nx_target_va);
			PhysicalMemory.FreePage(code_physical);
			DebugPortWrite("KM:CPU:FAULTTEST:FAIL arm-nx-fault\n");
			return false;
		}

		TriggerNxExecutionFault(reinterpret_cast<void*>(nx_target_va));
		const bool nx_fault_observed = CompleteExpectedPageFault();
		DebugPortWrite(nx_fault_observed
			? "KM:CPU:FAULTTEST:PASS EFER-NXE\n"
			: "KM:CPU:FAULTTEST:FAIL NX-NOT-ENFORCED\n");

		const bool nx_unmapped = VirtualMemory.UnmapPage(nx_target_va);
		const bool code_freed = PhysicalMemory.FreePage(code_physical);
		return nx_fault_observed && nx_unmapped && code_freed;
	}

#endif // WINOS_ENABLE_CPU_FAULT_TESTS

	bool RunMemoryRegionPermissionAudit(const WINOS_BOOT_INFO* boot_info)
	{
		using namespace WinOS::Architecture::X86_64;

		constexpr uint64_t ReadOnlyExecutable = PageFlags::Present;
		constexpr uint64_t ReadOnlyNx =
			PageFlags::Present | PageFlags::NoExecute;
		constexpr uint64_t ReadWriteNx =
			PageFlags::Present | PageFlags::Writable | PageFlags::NoExecute;

		bool success = true;
		auto Check = [&success](const char* name, uint64_t address,
			uint64_t size, uint64_t expected_flags)
			{
				bool passed = size != 0 && address <= UINT64_MAX - size;
				uint64_t first_page = address & ~(VirtualMemoryManager::PageSize - 1);
				uint64_t last_page = 0;
				if (passed)
					last_page = (address + size - 1) & ~(VirtualMemoryManager::PageSize - 1);

				if (passed)
				{
					for (uint64_t page = first_page;; page += VirtualMemoryManager::PageSize)
					{
						uint64_t effective_flags = 0;
						if (!VirtualMemory.QueryEffectivePageFlags(page, &effective_flags) ||
							effective_flags != expected_flags)
						{
							passed = false;
							break;
						}
						if (page == last_page)
							break;
						if (page > UINT64_MAX - VirtualMemoryManager::PageSize)
						{
							passed = false;
							break;
						}
					}
				}

				DebugPortWrite(passed ? "KM:MEMPERM:PASS " : "KM:MEMPERM:FAIL ");
				DebugPortWrite(name);
				DebugPortWrite("\n");
				if (!passed)
					success = false;
			};

		if (boot_info == nullptr ||
			boot_info->ArchitectureDataAddress == 0 ||
			boot_info->ArchitectureDataSize < sizeof(WINOS_BOOT_X86_64_STATE))
		{
			DebugPortWrite("KM:MEMPERM:FAIL boot-state\n");
			return false;
		}

		const auto* state =
			reinterpret_cast<const WINOS_BOOT_X86_64_STATE*>(
				boot_info->ArchitectureDataAddress);

		Check("kernel-code", reinterpret_cast<uint64_t>(&RunMemoryRegionPermissionAudit),
			1, ReadOnlyExecutable);
		(void)PermissionAuditReadOnlyData;
		Check("kernel-read-only-data",
			reinterpret_cast<uint64_t>(&PermissionAuditReadOnlyData),
			sizeof(PermissionAuditReadOnlyData), ReadOnlyNx);
		(void)PermissionAuditWritableData;
		Check("kernel-writable-data",
			reinterpret_cast<uint64_t>(&PermissionAuditWritableData),
			sizeof(PermissionAuditWritableData), ReadWriteNx);

		volatile uint64_t stack_probe = 0;
		Check("active-kernel-stack",
			reinterpret_cast<uint64_t>(&stack_probe), sizeof(stack_probe), ReadWriteNx);

		Check("boot-info",
			reinterpret_cast<uint64_t>(boot_info), sizeof(*boot_info), ReadWriteNx);
		if (boot_info->MemoryMapCount != 0 &&
			boot_info->MemoryMapEntrySize != 0 &&
			boot_info->MemoryMapCount <=
			UINT64_MAX / boot_info->MemoryMapEntrySize)
		{
			Check("memory-map", boot_info->MemoryMapAddress,
				boot_info->MemoryMapCount * boot_info->MemoryMapEntrySize,
				ReadWriteNx);
		}
		else
		{
			Check("memory-map", 0, 0, ReadWriteNx);
		}

		Check("architecture-state", boot_info->ArchitectureDataAddress,
			sizeof(WINOS_BOOT_X86_64_STATE), ReadWriteNx);
		Check("bootstrap-arena", boot_info->BootstrapMemory.VirtualAddress,
			boot_info->BootstrapMemory.Size, ReadWriteNx);
		Check("firmware-stack", state->StackBase, state->StackSize, ReadWriteNx);
		Check("dedicated-kernel-stack", state->KernelStackBase,
			state->KernelStackSize, ReadWriteNx);
		Check("framebuffer", boot_info->Framebuffer.VirtualAddress,
			boot_info->Framebuffer.Size, ReadWriteNx);

		DebugPortWrite(success ? "KM:MEMPERM:OK\n" : "KM:MEMPERM:FAIL\n");
		return success;
	}
}

extern "C" void KernelMainV2(const WINOS_BOOT_INFO* boot_info);
extern "C" [[noreturn]] void WinOSX64EnterKernelStack(
	const WINOS_BOOT_INFO* boot_info, uint64_t kernel_stack_top);

bool RunKernelOwnedAddressSpaceSmokeTests(const WINOS_BOOT_INFO* boot_info)
{
	if (boot_info == nullptr ||
		!VirtualMemory.IsKernelOwnedAddressSpaceActive() ||
		VirtualMemory.GetRecursiveMappingIndex() !=
		VirtualMemory.GetKernelOwnedRecursiveMappingIndex())
		return false;

	volatile uint8_t stack_marker = 0;
	const uint64_t addresses[] =
	{
		reinterpret_cast<uint64_t>(&RunKernelOwnedAddressSpaceSmokeTests),
		reinterpret_cast<uint64_t>(&stack_marker),
		reinterpret_cast<uint64_t>(boot_info),
		boot_info->ArchitectureDataAddress,
		boot_info->BootstrapMemory.VirtualAddress,
		boot_info->Framebuffer.VirtualAddress
	};

	for (const uint64_t address : addresses)
	{
		uint64_t physical_address = 0;
		if (address == 0 ||
			!VirtualMemory.Translate(address, &physical_address) ||
			physical_address != address)
			return false;
	}

	uint64_t code_flags = 0;
	uint64_t stack_flags = 0;
	uint64_t boot_info_flags = 0;
	uint64_t framebuffer_flags = 0;
	if (!VirtualMemory.QueryPageFlags(addresses[0], &code_flags) ||
		!VirtualMemory.QueryPageFlags(addresses[1], &stack_flags) ||
		!VirtualMemory.QueryPageFlags(addresses[2], &boot_info_flags) ||
		!VirtualMemory.QueryPageFlags(addresses[5], &framebuffer_flags))
		return false;

	constexpr uint64_t Present = 1ULL;
	constexpr uint64_t Writable = 1ULL << 1;
	constexpr uint64_t CacheDisable = 1ULL << 4;
	constexpr uint64_t NoExecute = 1ULL << 63;

	const bool code_policy =
		(code_flags & Present) != 0 &&
		(code_flags & (Writable | NoExecute)) == 0;
	const bool stack_policy =
		(stack_flags & (Present | Writable | NoExecute)) ==
		(Present | Writable | NoExecute);
	const bool boot_info_policy =
		(boot_info_flags & (Present | Writable | NoExecute)) ==
		(Present | Writable | NoExecute);
	const bool framebuffer_policy =
		(framebuffer_flags & (Present | Writable | CacheDisable | NoExecute)) ==
		(Present | Writable | CacheDisable | NoExecute);

	DebugPortWrite(code_policy
		? "KM:VMM:OWNERSHIP:PASS kernel-code\n"
		: "KM:VMM:OWNERSHIP:FAIL kernel-code\n");
	DebugPortWrite(stack_policy
		? "KM:VMM:OWNERSHIP:PASS active-stack\n"
		: "KM:VMM:OWNERSHIP:FAIL active-stack\n");
	DebugPortWrite(boot_info_policy
		? "KM:VMM:OWNERSHIP:PASS boot-info\n"
		: "KM:VMM:OWNERSHIP:FAIL boot-info\n");
	DebugPortWrite(framebuffer_policy
		? "KM:VMM:OWNERSHIP:PASS framebuffer-policy\n"
		: "KM:VMM:OWNERSHIP:FAIL framebuffer-policy\n");

	return code_policy && stack_policy &&
		boot_info_policy && framebuffer_policy;
}

/*
 * The kernel PE entry dispatches here while the producer-supplied page tables
 * are still active. This function lives in the kernel image, so its next
 * instruction remains mapped after loading the producer's CR3.
 */
extern "C" [[noreturn]] void KernelStartV2(
	const WINOS_BOOT_INFO* boot_info,
	uint64_t page_table_root_physical,
	uint64_t kernel_stack_top,
	uint64_t recursive_mapping_index)
{
	/*
	 * The EFI producer writes to QEMU's debugcon (port 0xE9), while the
	 * kernel's diagnostics use COM1. Initialize COM1 at the earliest kernel
	 * C entry so failures before KernelMainV2 remain observable.
	 */
	SerialInitialize();
	DebugPortWrite("KM:KERNELSTART:ENTER\\n");

#if defined(WINOS_DEBUG_RUN_STARTUP_PREFLIGHT_TESTS)
	DebugPortWrite("KM:KERNELSTART:PREFLIGHT:BEFORE\\n");
	if (!RunBootTransitionPreflightTests() ||
		!RunBootProtocolV4MetadataPreflightTests() ||
		!RunPreVmmAddressPreflightTests() ||
		!RunBootstrapMemoryLayoutTests() ||
		!RunBootHandoffRangeSeparationTests() ||
		!RunPreVmmSyntheticHierarchyTests() ||
		!RunSyntheticBootProducerFixtureTests())
	{
		DebugPortWrite("KM:KERNELSTART:PREFLIGHT:FAIL\\n");
		Halt();
	}
	DebugPortWrite("KM:KERNELSTART:PREFLIGHT:OK\\n");
#endif

	uint64_t physical_limit = 0;
	DebugPortWrite("KM:KERNELSTART:SCALARS:BEFORE\\n");
	if (!ValidateTransitionScalars(
		boot_info, page_table_root_physical, kernel_stack_top,
		recursive_mapping_index, &physical_limit))
	{
		DebugPortWrite("KM:KERNELSTART:SCALARS:FAIL\\n");
		Halt();
	}
	DebugPortWrite("KM:KERNELSTART:SCALARS:OK\\n");

	const unsigned __int64 cr4 = __readcr4();
	_disable();

	/*
	 * Keep executing on the transition stack while the producer CR3 is active.
	 * Boot Protocol v3 requires the producer to retain this stack mapping.
	 * The dedicated kernel stack is verified before the assembly transition.
	 */
	DebugPortWrite("KM:KERNELSTART:CR3:BEFORE\\n");
	if ((cr4 & (1ULL << 7)) != 0)
		__writecr4(cr4 & ~(1ULL << 7));

	__writecr3(page_table_root_physical);

	if ((cr4 & (1ULL << 7)) != 0)
		__writecr4(cr4);
	DebugPortWrite("KM:KERNELSTART:CR3:OK\\n");

	DebugPortWrite("KM:KERNELSTART:HANDOFF:BEFORE\\n");
	if (!PreVmmVerifyBootHandoff(
		boot_info, page_table_root_physical, kernel_stack_top,
		static_cast<uint32_t>(recursive_mapping_index), physical_limit))
	{
		DebugPortWrite("KM:KERNELSTART:HANDOFF:FAIL\\n");
		Halt();
	}
	DebugPortWrite("KM:KERNELSTART:HANDOFF:OK\\n");

	_ReadBarrier();
	_mm_lfence();
	if (!ValidateBootTransitionInputs(
		boot_info, page_table_root_physical, kernel_stack_top))
	{
		DebugPortWrite("KM:KERNELSTART:INPUTS:FAIL\\n");
		Halt();
	}

	DebugPortWrite("KM:BOOTVMM:VERIFIED\\n");
	DebugPortWrite("KM:KERNELSTART:STACKSWITCH:BEFORE\\n");
	WinOSX64EnterKernelStack(boot_info, kernel_stack_top);
}

extern "C" void KernelMainV2(const WINOS_BOOT_INFO* boot_info)
{
	SerialInitialize();
	DebugPortWrite("KM:ENTRY\n");
	if (boot_info == nullptr ||
		boot_info->Magic != WINOS_BOOT_PROTOCOL_MAGIC ||
		boot_info->Version != WINOS_BOOT_PROTOCOL_VERSION ||
		boot_info->HeaderSize < sizeof(WINOS_BOOT_INFO) ||
		boot_info->Architecture != WINOS_BOOT_ARCH_X86_64 ||
		boot_info->Flags != 0 ||
		boot_info->Reserved != 0)
		Halt();

#if defined(WINOS_DEBUG_RUN_STARTUP_PREFLIGHT_TESTS)
	if (!RunFramebufferDescriptorTests())
		Halt();
#endif
	if (!ValidateFramebuffer(boot_info->Framebuffer))
		Halt();
	if (!WinOS::Graphics::Initialize(boot_info->Framebuffer))
		Halt();
	DebugPortWrite("KM:GRAPHICS:SDK:OK\n");
#if defined(WINOS_DEBUG_RUN_STARTUP_PREFLIGHT_TESTS)
	if (!RunGraphicsApiTests(boot_info->Framebuffer))
		Halt();
#endif

	DrawStatusPixel(boot_info->Framebuffer, 0);
	DebugPortWrite("KM:GDT:BEFORE\n");
	InitGDT();
	DebugPortWrite("KM:GDT:OK\n");
	DebugPortWrite("KM:IDT:BEFORE\n");
	InitIDT();
	DebugPortWrite("KM:IDT:OK\n");
	DebugPortWrite("KM:CPU:PERMISSIONS:BEFORE\n");
	if (!RunCpuPermissionPrerequisiteTest())
		Halt();
	DebugPortWrite("KM:CPU:PERMISSIONS:OK\n");
	DebugPortWrite("KM:PMM:BEFORE\n");
	uint64_t physical_address_limit = 0;
	if (!WinOS::Architecture::X86_64::GetPhysicalAddressLimit(
		&physical_address_limit))
		Halt();
	DebugPortWrite("KM:CPU:PHYSADDR:OK\n");
	if (!PhysicalMemory.Initialize(boot_info, physical_address_limit))
		Halt();

	DrawStatusPixel(boot_info->Framebuffer, 1);
	DebugPortWrite("KM:PMM:OK\n");
#if defined(WINOS_DEBUG_RUN_STARTUP_PREFLIGHT_TESTS)
	if (!RunPmmInputValidationTests())
		Halt();
	DebugPortWrite("KM:PMMTEST:BEFORE\n");
	if (!RunPmmBasicTest())
		Halt();
	DebugPortWrite("KM:PMMTEST:OK\n");
#endif
	DebugPortWrite("KM:VMM:BEFORE\n");
	if (!VirtualMemory.Initialize(boot_info, physical_address_limit))
		Halt();

	DrawStatusPixel(boot_info->Framebuffer, 2);
	DebugPortWrite("KM:VMM:OK\n");
#if defined(WINOS_DEBUG_RUN_STARTUP_PREFLIGHT_TESTS)
	DebugPortWrite("KM:VMMTEST:BEFORE\n");
	if (!RunVmmBasicTest())
		Halt();
	DebugPortWrite("KM:VMMTEST:OK\n");
	DebugPortWrite("KM:VMMTEST:ADDRESS:BEFORE\n");
	if (!RunVmmAddressEdgeTests())
		Halt();
	DebugPortWrite("KM:VMMTEST:ADDRESS:COMPLETE\n");
	DebugPortWrite("KM:VMMTEST:RANGEUNMAP:BEFORE\n");
	if (!RunVmmTransactionalRangeUnmapTests())
		Halt();
	DebugPortWrite("KM:VMMTEST:RANGEUNMAP:COMPLETE\n");
	DebugPortWrite("KM:VMMTEST:ALIAS:BEFORE\n");
	if (!RunVmmPhysicalAliasTests())
		Halt();
	DebugPortWrite("KM:VMMTEST:ALIAS:COMPLETE\n");
	DebugPortWrite("KM:VMMTEST:LARGEPAGE:BEFORE\n");
	if (!RunVmmLargePageRejectionTests(boot_info))
		Halt();
	DebugPortWrite("KM:VMMTEST:LARGEPAGE:COMPLETE\n");
	DebugPortWrite("KM:VMMTEST:NONPRESENT:BEFORE\n");
	if (!RunVmmNonPresentEntryTests(boot_info))
		Halt();
	DebugPortWrite("KM:VMMTEST:NONPRESENT:COMPLETE\n");
	DebugPortWrite("KM:VMMTEST:PARENT:BEFORE\n");
	if (!RunVmmParentPermissionContractTests(boot_info))
		Halt();
	DebugPortWrite("KM:VMMTEST:PARENT:COMPLETE\n");
	DebugPortWrite("KM:VMMTEST:DORMANT:BEFORE\n");
	if (!RunVmmDormantPermissionTests(boot_info))
		Halt();
	DebugPortWrite("KM:VMMTEST:DORMANT:COMPLETE\n");
	DebugPortWrite("KM:VMMTEST:PERMISSIONS:BEFORE\n");
	if (!RunVmmPermissionRegressionTests(boot_info))
		Halt();
	DebugPortWrite("KM:VMMTEST:PERMISSIONS:COMPLETE\n");
#endif
	DebugPortWrite("KM:MEMPERM:BEFORE\n");
	if (!RunMemoryRegionPermissionAudit(boot_info))
		Halt();
	DebugPortWrite("KM:VMM:OWNERSHIP:BEFORE\n");
	if (!VirtualMemory.BuildKernelOwnedAddressSpace())
		Halt();
	DebugPortWrite("KM:VMM:OWNERSHIP:BUILT\n");
	if (!VirtualMemory.ValidateKernelOwnedAddressSpace())
		Halt();
	DebugPortWrite("KM:VMM:OWNERSHIP:VALIDATED\n");
	DebugPortWrite("KM:VMM:OWNERSHIP:SWITCH:BEFORE\n");
	if (!VirtualMemory.ActivateKernelOwnedAddressSpace())
		Halt();
	DebugPortWrite("KM:VMM:OWNERSHIP:SWITCHED\n");
	DebugPortWrite("KM:VMM:OWNERSHIP:ACTIVEAUDIT:BEFORE\n");
	if (!VirtualMemory.ValidateActiveKernelOwnedAddressSpace())
		Halt();
	DebugPortWrite("KM:VMM:OWNERSHIP:ACTIVEAUDIT:PASS\n");
#if defined(WINOS_DEBUG_RUN_STARTUP_PREFLIGHT_TESTS)
	if (!RunKernelOwnedAddressSpaceSmokeTests(boot_info))
		Halt();
	DebugPortWrite("KM:VMM:OWNERSHIP:POSTSWITCH:MAPTEST:BEFORE\n");
	if (!RunVmmAddressEdgeTests())
		Halt();
	DebugPortWrite("KM:VMM:OWNERSHIP:POSTSWITCH:MAPTEST:OK\n");
	DebugPortWrite("KM:VMM:OWNERSHIP:POSTSWITCH:RANGEUNMAP:BEFORE\n");
	if (!RunVmmTransactionalRangeUnmapTests())
		Halt();
	DebugPortWrite("KM:VMM:OWNERSHIP:POSTSWITCH:RANGEUNMAP:OK\n");
	DebugPortWrite("KM:VMM:OWNERSHIP:POSTSWITCH:ALIASTEST:BEFORE\n");
	if (!RunVmmPhysicalAliasTests())
		Halt();
	DebugPortWrite("KM:VMM:OWNERSHIP:POSTSWITCH:ALIASTEST:OK\n");
	DebugPortWrite("KM:VMM:OWNERSHIP:POSTSWITCH:BASIC:BEFORE\n");
	if (!RunVmmBasicTest())
		Halt();
	DebugPortWrite("KM:VMM:OWNERSHIP:POSTSWITCH:BASIC:OK\n");
	DebugPortWrite("KM:VMM:OWNERSHIP:POSTSWITCH:LARGEPAGE:BEFORE\n");
	if (!RunVmmLargePageRejectionTests(boot_info))
		Halt();
	DebugPortWrite("KM:VMM:OWNERSHIP:POSTSWITCH:LARGEPAGE:OK\n");
	DebugPortWrite("KM:VMM:OWNERSHIP:POSTSWITCH:NONPRESENT:BEFORE\n");
	if (!RunVmmNonPresentEntryTests(boot_info))
		Halt();
	DebugPortWrite("KM:VMM:OWNERSHIP:POSTSWITCH:NONPRESENT:OK\n");
	DebugPortWrite("KM:VMM:OWNERSHIP:POSTSWITCH:PARENT:BEFORE\n");
	if (!RunVmmParentPermissionContractTests(boot_info))
		Halt();
	DebugPortWrite("KM:VMM:OWNERSHIP:POSTSWITCH:PARENT:OK\n");
	DebugPortWrite("KM:VMM:OWNERSHIP:POSTSWITCH:DORMANT:BEFORE\n");
	if (!RunVmmDormantPermissionTests(boot_info))
		Halt();
	DebugPortWrite("KM:VMM:OWNERSHIP:POSTSWITCH:DORMANT:OK\n");
	DebugPortWrite("KM:VMM:OWNERSHIP:POSTSWITCH:PERMISSIONS:BEFORE\n");
	if (!RunVmmPermissionRegressionTests(boot_info))
		Halt();
	DebugPortWrite("KM:VMM:OWNERSHIP:POSTSWITCH:PERMISSIONS:OK\n");
	DebugPortWrite("KM:VMM:OWNERSHIP:POSTSWITCH:OK\n");
#endif
	DebugPortWrite("KM:FB:BEFORE\n");
	DrawStatusPixel(boot_info->Framebuffer, 3);
	DebugPortWrite("KM:FB:OK\n");
	DebugPortWrite("KM:PIXEL:BEFORE\n");
	if (!DrawInitialPixel(boot_info->Framebuffer))
		Halt();
	DrawStatusPixel(boot_info->Framebuffer, 4);
	DebugPortWrite("KM:PIXEL:AFTER\n");

#if defined(WINOS_ENABLE_CPU_FAULT_TESTS)
	DebugPortWrite("KM:CPU:FAULTTEST:BEFORE\n");
	if (!RunCpuPermissionFaultTests())
		Halt();
	DebugPortWrite("KM:CPU:FAULTTEST:COMPLETE\n");
#else
	DebugPortWrite("KM:CPU:FAULTTEST:SKIPPED:NOT_ENABLED\n");
#endif

#if defined(WINOS_ENABLE_INT3_TEST)
	DebugPortWrite("KM:INT3:BEFORE\n");
	__debugbreak();
#endif

	Halt();
}