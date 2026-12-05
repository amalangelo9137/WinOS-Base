#include "Graphics.h"

namespace WinOS::Graphics
{
	static Framebuffer gFramebuffer{};

	static bool IsContiguousMask(uint32_t mask)
	{
		if (mask == 0)
			return false;

		while ((mask & 1U) == 0)
			mask >>= 1;

		return (mask & (mask + 1U)) == 0;
	}

	bool Initialize(const WINOS_FRAMEBUFFER& descriptor)
	{
		constexpr uint32_t RequiredFlags =
			WINOS_FRAMEBUFFER_PRESENT |
			WINOS_FRAMEBUFFER_MAPPED |
			WINOS_FRAMEBUFFER_WRITABLE;

		if (descriptor.Flags != RequiredFlags || descriptor.Reserved != 0 ||
			descriptor.PhysicalAddress == 0 || descriptor.VirtualAddress == 0 ||
			(descriptor.PhysicalAddress & 3) != 0 ||
			(descriptor.VirtualAddress & 3) != 0 ||
			descriptor.Width == 0 || descriptor.Height == 0 ||
			descriptor.PixelsPerScanLine < descriptor.Width ||
			descriptor.Size == 0 ||
			descriptor.PhysicalAddress > UINT64_MAX - descriptor.Size ||
			descriptor.VirtualAddress > UINT64_MAX - descriptor.Size)
			return false;

		if (descriptor.PixelsPerScanLine > UINT64_MAX / descriptor.Height)
			return false;
		const uint64_t pixelCount =
			static_cast<uint64_t>(descriptor.PixelsPerScanLine) * descriptor.Height;
		if (pixelCount > UINT64_MAX / sizeof(uint32_t) ||
			descriptor.Size < pixelCount * sizeof(uint32_t))
			return false;

		PixelFormat format;
		switch (descriptor.PixelFormat)
		{
		case WINOS_PIXEL_FORMAT_RGB_RESERVED_8:
			format = PixelFormat::RGB8Bit;
			break;
		case WINOS_PIXEL_FORMAT_BGR_RESERVED_8:
			format = PixelFormat::BGR8Bit;
			break;
		case WINOS_PIXEL_FORMAT_BIT_MASK:
			format = PixelFormat::BitMask;
			break;
		default:
			return false;
		}

		PixelBitmask bitmask{
			descriptor.RedMask,
			descriptor.GreenMask,
			descriptor.BlueMask,
			descriptor.ReservedMask
		};
		if (format == PixelFormat::BitMask)
		{
			if (!IsContiguousMask(bitmask.RMask) ||
				!IsContiguousMask(bitmask.GMask) ||
				!IsContiguousMask(bitmask.BMask) ||
				(bitmask.ResMask != 0 && !IsContiguousMask(bitmask.ResMask)) ||
				(bitmask.RMask & bitmask.GMask) != 0 ||
				(bitmask.RMask & bitmask.BMask) != 0 ||
				(bitmask.GMask & bitmask.BMask) != 0 ||
				(bitmask.ResMask & (bitmask.RMask | bitmask.GMask | bitmask.BMask)) != 0)
				return false;
		}
		else if (bitmask.RMask != 0 || bitmask.GMask != 0 ||
			bitmask.BMask != 0 || bitmask.ResMask != 0)
		{
			return false;
		}

		Framebuffer candidate{
			reinterpret_cast<uint32_t*>(descriptor.VirtualAddress),
			descriptor.Size,
			descriptor.Width,
			descriptor.Height,
			descriptor.PixelsPerScanLine,
			format,
			bitmask
		};
		gFramebuffer = candidate;
		return true;
	}

	const Framebuffer& GetFramebuffer()
	{
		return gFramebuffer;
	}

	static uint32_t PackChannel(uint8_t channel, uint32_t mask)
	{
		if (mask == 0) return 0;

		uint32_t shift = 0;
		while (((mask >> shift) & 1) == 0)
			++shift;

		uint32_t maxValue = mask >> shift;
		uint32_t value = (channel * maxValue + 127) / 255;

		return (value << shift) & mask;
	}

	static uint32_t ConvertColor(Color color)
	{
		uint8_t r = (color >> 16) & 0xFF;
		uint8_t g = (color >> 8) & 0xFF;
		uint8_t b = color & 0xFF;

		switch (gFramebuffer.PixelFormat)
		{
		case PixelFormat::RGB8Bit:
			return (r << 0) | (g << 8) | (b << 16);

		case PixelFormat::BGR8Bit:
			return (b << 0) | (g << 8) | (r << 16);

		case PixelFormat::BitMask:
			return
				PackChannel(r, gFramebuffer.PixelBitmask.RMask) |
				PackChannel(g, gFramebuffer.PixelBitmask.GMask) |
				PackChannel(b, gFramebuffer.PixelBitmask.BMask);

		default:
			return 0;
		}
	}

	bool WritePixel(uint32_t x, uint32_t y, Color color)
	{
		// Ensure framebuffer is initialized
		if (gFramebuffer.Address == nullptr)
			return false;

		// Bounds check
		if (x >= gFramebuffer.Width || y >= gFramebuffer.Height)
			return false;

		// Calculate pixel offset
		uint64_t offset =
			(uint64_t)y * gFramebuffer.PixelsPerScanLine + x;

		// Prevent out-of-bounds memory access
		if (offset >= gFramebuffer.Size / sizeof(uint32_t))
			return false;

		// Write converted pixel
		gFramebuffer.Address[offset] = ConvertColor(color);

		return true;
	}
}