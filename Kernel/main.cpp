#include <intrin.h>
#include <cstdint>

#include "../Boot/WinOSBootProtocol.h"

extern "C" [[noreturn]] void KernelStartV2(
	const WINOS_BOOT_INFO* boot_info,
	uint64_t page_table_root_physical,
	uint64_t kernel_stack_top,
	uint64_t recursive_mapping_index);

// Keep one absolute image-relative pointer in the PE data image. The linker
// must emit a DIR64 base-relocation entry for this initializer so the EFI
// loader can safely load the kernel away from its preferred ImageBase.
static volatile uint64_t KernelRelocationTarget = 0;
static volatile uint64_t* volatile KernelRelocationAnchor = &KernelRelocationTarget;

extern "C" __declspec(dllexport) void KernelMain(
	void* boot_argument,
	uint64_t page_table_root_physical,
	uint64_t kernel_stack_top,
	uint64_t recursive_mapping_index)
{
	/*
	 * Do not dereference boot_argument here. The four register arguments are
	 * the private transition envelope; KernelStartV2 installs the producer
	 * CR3 and proves metadata mappings before reading the v3 structure.
	 */
	if (KernelRelocationAnchor == nullptr)
	{
		for (;;) __halt();
	}

	KernelStartV2(
		reinterpret_cast<const WINOS_BOOT_INFO*>(boot_argument),
		page_table_root_physical,
		kernel_stack_top,
		recursive_mapping_index);
}
