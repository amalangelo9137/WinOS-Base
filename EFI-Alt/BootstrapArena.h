#ifndef WINOS_ALT_BOOTSTRAP_ARENA_H
#define WINOS_ALT_BOOTSTRAP_ARENA_H

#include <stdbool.h>
#include <stdint.h>

#define WINOS_ALT_BOOTSTRAP_ARENA_PAGE_SIZE 4096ULL

typedef struct WINOS_ALT_BOOTSTRAP_ARENA_PLAN {
    uint64_t BitmapOffset;
    uint64_t BitmapSize;
    uint64_t BitmapBackingSize;
    uint64_t PageTablePoolOffset;
    uint64_t PageTablePoolSize;
    uint64_t TotalSize;
    uint64_t TotalPages;
} WINOS_ALT_BOOTSTRAP_ARENA_PLAN;

/*
 * Calculate one contiguous arena layout. The bitmap's logical size is kept
 * distinct from its page-rounded backing. The pool begins immediately after
 * that backing, so the two subranges are page-aligned and disjoint.
 *
 * This is a pure planner: it does not allocate pages or inspect EFI memory
 * descriptors. The caller must allocate TotalPages contiguous pages and
 * reserve the entire allocation as non-USABLE in the final memory map.
 */
bool WinOSAltPlanBootstrapArena(
    uint64_t BitmapLogicalSize,
    uint64_t PageTablePoolPages,
    WINOS_ALT_BOOTSTRAP_ARENA_PLAN* Plan);

#endif
