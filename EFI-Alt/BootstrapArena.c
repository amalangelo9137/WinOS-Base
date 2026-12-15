#include "BootstrapArena.h"

bool WinOSAltPlanBootstrapArena(
    uint64_t BitmapLogicalSize,
    uint64_t PageTablePoolPages,
    WINOS_ALT_BOOTSTRAP_ARENA_PLAN* Plan)
{
    WINOS_ALT_BOOTSTRAP_ARENA_PLAN result = { 0 };
    uint64_t bitmap_backing;
    uint64_t pool_size;

    if (Plan == 0 || BitmapLogicalSize == 0 || PageTablePoolPages == 0)
        return false;

    if (BitmapLogicalSize >
        UINT64_MAX - (WINOS_ALT_BOOTSTRAP_ARENA_PAGE_SIZE - 1ULL))
        return false;

    bitmap_backing =
        (BitmapLogicalSize + WINOS_ALT_BOOTSTRAP_ARENA_PAGE_SIZE - 1ULL) &
        ~(WINOS_ALT_BOOTSTRAP_ARENA_PAGE_SIZE - 1ULL);

    if (PageTablePoolPages >
        UINT64_MAX / WINOS_ALT_BOOTSTRAP_ARENA_PAGE_SIZE)
        return false;

    pool_size =
        PageTablePoolPages * WINOS_ALT_BOOTSTRAP_ARENA_PAGE_SIZE;

    if (bitmap_backing > UINT64_MAX - pool_size)
        return false;

    result.BitmapOffset = 0;
    result.BitmapSize = BitmapLogicalSize;
    result.BitmapBackingSize = bitmap_backing;
    result.PageTablePoolOffset = bitmap_backing;
    result.PageTablePoolSize = pool_size;
    result.TotalSize = bitmap_backing + pool_size;
    result.TotalPages = result.TotalSize /
        WINOS_ALT_BOOTSTRAP_ARENA_PAGE_SIZE;

    *Plan = result;
    return true;
}
