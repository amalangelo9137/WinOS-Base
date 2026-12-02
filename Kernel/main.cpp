#include <intrin.h>
#include <cstdint>
#include "AJXS/AJXS.h"

// assets
#include "WinOSBaseAssets/WinOS-Logo.h"

// crucial internals like memory managers and descriptor tables
#include "CrucialInternals/PMM.h"
#include "CrucialInternals/VMM.h"

// shared between uefi app and kernel
#include "Shared.h"
#include "../Boot/WinOSBootProtocol.h"

#include "Graphics/Graphics.h"

extern "C" void InitGDT();
extern "C" void InitIDT();
extern "C" [[noreturn]] void KernelStartV2(
	const WINOS_BOOT_INFO* boot_info,
	uint64_t page_table_root_physical,
	uint64_t kernel_stack_top);

extern "C" BOOT_CONFIG* GlobalConfig = nullptr;

// logo res
constexpr auto LOGO_TARGET_WIDTH = 256;
constexpr auto LOGO_TARGET_HEIGHT = 256;
constexpr auto LOGO_SRC_WIDTH = 512;
constexpr auto LOGO_SRC_HEIGHT = 512;

PhysicalMemoryManager PMM;
VirtualMemoryManager VMM;

// Keep one absolute image-relative pointer in the PE data image. The linker
// must emit a DIR64 base-relocation entry for this initializer so the EFI
// loader can safely load the kernel away from its preferred ImageBase.
static volatile uint64_t KernelRelocationTarget = 0;
static volatile uint64_t* volatile KernelRelocationAnchor = &KernelRelocationTarget;

// Reads a 64-bit value from a CPU Model-Specific Register
static uint64_t ReadMSR(uint32_t msr) {
	return (uint64_t)__readmsr(msr);
}

// Writes a 64-bit value to a CPU Model-Specific Register
static void WriteMSR(uint32_t msr, uint64_t value) {
	__writemsr(msr, (unsigned __int64)value);
}

constexpr auto MTRR_CAP_MSR = 0xFE;
constexpr auto MTRR_DEF_TYPE_MSR = 0x2FF;
constexpr auto MTRR_PHYS_BASE_BASE = 0x200;
constexpr auto MTRR_PHYS_MASK_BASE = 0x201;

static void EnableWriteCombining(uint64_t phys_addr, uint64_t size) {
	uint64_t mtrr_cap = ReadMSR(MTRR_CAP_MSR);
	uint8_t variable_count = (uint8_t)(mtrr_cap & 0xFF);

	// MTRR alignment mask configuration
	uint64_t mask = ~(size - 1) & 0x000FFFFFFFFFF000ULL;

	for (uint8_t i = 0; i < variable_count; i++) {
		uint32_t base_msr = MTRR_PHYS_BASE_BASE + (i * 2);
		uint32_t mask_msr = MTRR_PHYS_MASK_BASE + (i * 2);

		uint64_t current_mask = ReadMSR(mask_msr);

		if ((current_mask & (1ULL << 11)) == 0) {
			_disable();

			uint64_t def_type = ReadMSR(MTRR_DEF_TYPE_MSR);
			WriteMSR(MTRR_DEF_TYPE_MSR, def_type & ~(1ULL << 11));

			// Type 0x01 = Write-Combining hardware attribute
			uint64_t base_value = (phys_addr & 0x000FFFFFFFFFF000ULL) | 0x01;
			WriteMSR(base_msr, base_value);

			uint64_t mask_value = mask | (1ULL << 11);
			WriteMSR(mask_msr, mask_value);

			WriteMSR(MTRR_DEF_TYPE_MSR, def_type | (1ULL << 11));

			_enable();
			return;
		}
	}
}

extern "C" __declspec(dllexport) void KernelMain(void* boot_argument) {
	if (boot_argument == nullptr) {
		for (;;) __halt();
	}

	// Recognize both protocol signatures so an older v2 handoff is rejected
	// explicitly instead of being mistaken for the legacy BOOT_CONFIG layout.
	const uint64_t boot_magic =
		*reinterpret_cast<const uint64_t*>(boot_argument);
	if (boot_magic == WINOS_BOOT_PROTOCOL_MAGIC ||
		boot_magic == WINOS_BOOT_PROTOCOL_MAGIC_V2) {
		const auto* boot_info =
			reinterpret_cast<const WINOS_BOOT_INFO*>(boot_argument);
		if (boot_magic != WINOS_BOOT_PROTOCOL_MAGIC ||
			boot_info->Version != WINOS_BOOT_PROTOCOL_VERSION ||
			boot_info->HeaderSize < sizeof(WINOS_BOOT_INFO) ||
			boot_info->Architecture != WINOS_BOOT_ARCH_X86_64 ||
			boot_info->ArchitectureDataAddress == 0 ||
			boot_info->ArchitectureDataSize < sizeof(WINOS_BOOT_X86_64_STATE)) {
			for (;;) __halt();
		}

		const auto* state =
			reinterpret_cast<const WINOS_BOOT_X86_64_STATE*>(
				boot_info->ArchitectureDataAddress);
		if (state->KernelStackBase == 0 || state->KernelStackSize == 0 ||
			state->KernelStackBase > UINT64_MAX - state->KernelStackSize) {
			for (;;) __halt();
		}
		KernelStartV2(boot_info, state->PageTableRootPhysicalAddress,
			state->KernelStackBase + state->KernelStackSize);
	}

	BOOT_CONFIG* config = static_cast<BOOT_CONFIG*>(boot_argument);

	// Force a live read of the relocation anchor; the pointer itself is
	// relocated by the PE loader when the image base differs.
	if (KernelRelocationAnchor == nullptr) {
		for (;;) __halt();
	}
	GlobalConfig = config;

	// Initialize core memory managers. Do not continue with an invalid
	// physical-memory map: every later allocation depends on this state.
	if (!PMM.Initialize(config->MemMap, config->MemMapSize, config->MemMapDescriptorSize)) {
		for (;;) __halt();
	}
	VMM.Initialize();

	WinOS::Graphics::Initialize(config);
	const auto& framebuffer = WinOS::Graphics::GetFramebuffer();

	// Framebuffer configuration tracking variables
	uint64_t* fb_base = (uint64_t*)config->GOPExports.FBAddress;
	uint64_t fb_size = config->GOPExports.FBSize;

	// Round size up to power-of-two for physical MTRR register alignment validation
	uint64_t mtrr_size = 1ULL;
	while (mtrr_size < fb_size) {
		mtrr_size <<= 1;
	}
	EnableWriteCombining(config->GOPExports.FBAddress, mtrr_size);

	// Remap the virtual page descriptors to apply Write-Through cache flags
	for (uint64_t offset = 0; offset < fb_size; offset += 4096) {
		void* addr = fb_base + offset;
		VMM.MapMemoryEx(addr, addr, PT_WRITE_THROUGH);
	}

	// draw logo
	for (int y = 0; y < LOGO_TARGET_HEIGHT; y++) {
		for (int x = 0; x < LOGO_TARGET_WIDTH; x++) {
			int src_x = (x * LOGO_SRC_WIDTH) / LOGO_TARGET_WIDTH;
			int src_y = (y * LOGO_SRC_HEIGHT) / LOGO_TARGET_HEIGHT;

			uint32_t color = WinOS_Logo[src_y * LOGO_SRC_WIDTH + src_x];
			if (color == 0x00000000) continue;

			int target_x = ((config->GOPExports.HorizontalResolution / 2) - (LOGO_TARGET_WIDTH / 2)) + x;
			int target_y = ((config->GOPExports.VerticalResolution / 2) - (LOGO_TARGET_HEIGHT / 2)) + y;

			if (target_x >= 0 && target_x < config->GOPExports.HorizontalResolution && target_y >= 0 && target_y < config->GOPExports.VerticalResolution) {
				framebuffer.Address[target_y * framebuffer.PixelsPerScanLine + target_x] = color;
			}
		}
	}

	while (true) {
	}
}