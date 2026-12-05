#include <intrin.h>
#include <cstdint>

#include "../Boot/WinOSBootProtocol.h"

extern "C" [[noreturn]] void KernelStartV2(
	const WINOS_BOOT_INFO* boot_info);

// Keep one absolute image-relative pointer in the PE data image. The linker
// must emit a DIR64 base-relocation entry for this initializer so the EFI
// loader can safely load the kernel away from its preferred ImageBase.
static volatile uint64_t KernelRelocationTarget = 0;
static volatile uint64_t* volatile KernelRelocationAnchor = &KernelRelocationTarget;

static bool IsCanonicalBootArgumentAddress(uint64_t address)
{
	const uint64_t upper = address >> 48;
	return (address & (1ULL << 47)) ? upper == 0xFFFF : upper == 0;
}

extern "C" __declspec(dllexport) void KernelMain(void* boot_argument)
{
	if (boot_argument == nullptr)
	{
		for (;;) __halt();
	}

	// Validate the pointer's basic address form before reading even the
	// protocol signature. The full structure and all nested pointers are
	// validated by KernelStartV2 before any transition data is consumed.
	const uint64_t boot_argument_address =
		reinterpret_cast<uint64_t>(boot_argument);
	if ((boot_argument_address & (alignof(uint64_t) - 1)) != 0 ||
		boot_argument_address > UINT64_MAX - (sizeof(uint64_t) - 1) ||
		!IsCanonicalBootArgumentAddress(boot_argument_address) ||
		!IsCanonicalBootArgumentAddress(
			boot_argument_address + sizeof(uint64_t) - 1) ||
		(boot_argument_address >> 48) !=
			((boot_argument_address + sizeof(uint64_t) - 1) >> 48))
	{
		for (;;) __halt();
	}

	// Force a live read of the relocation anchor; the pointer itself is
	// relocated by the PE loader when the image base differs.
	if (KernelRelocationAnchor == nullptr)
	{
		for (;;) __halt();
	}

	const uint64_t boot_magic =
		*reinterpret_cast<const uint64_t*>(boot_argument);
	if (boot_magic != WINOS_BOOT_PROTOCOL_MAGIC)
	{
		for (;;) __halt();
	}

	KernelStartV2(
		reinterpret_cast<const WINOS_BOOT_INFO*>(boot_argument));
}
