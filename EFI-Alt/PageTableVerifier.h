#ifndef WINOS_ALT_PAGE_TABLE_VERIFIER_H
#define WINOS_ALT_PAGE_TABLE_VERIFIER_H

#include "PageTableBuilder.h"

typedef struct WINOS_ALT_X64_FORBIDDEN_RANGE {
    UINT64 VirtualBase;
    UINT64 Length;
} WINOS_ALT_X64_FORBIDDEN_RANGE;

typedef struct WINOS_ALT_X64_PAGE_TABLE_VERIFY_REQUEST {
    const WINOS_ALT_X64_PAGE_TABLE_BUILD_REQUEST* BuildRequest;
    const WINOS_ALT_X64_PAGE_TABLE_BUILD_RESULT* BuildResult;
    const WINOS_ALT_X64_FORBIDDEN_RANGE* ForbiddenRanges;
    size_t ForbiddenRangeCount;
    UINT8* OwnershipBitmap;
    UINTN OwnershipBitmapSize;
} WINOS_ALT_X64_PAGE_TABLE_VERIFY_REQUEST;

typedef enum WINOS_ALT_X64_VERIFY_STATUS {
    WINOS_ALT_X64_VERIFY_OK = 0,
    WINOS_ALT_X64_VERIFY_INVALID_ARGUMENT,
    WINOS_ALT_X64_VERIFY_INVALID_PLAN,
    WINOS_ALT_X64_VERIFY_INVALID_ROOT,
    WINOS_ALT_X64_VERIFY_INVALID_STORE,
    WINOS_ALT_X64_VERIFY_INVALID_FORBIDDEN_RANGE,
    WINOS_ALT_X64_VERIFY_MISSING_MAPPING,
    WINOS_ALT_X64_VERIFY_UNEXPECTED_MAPPING,
    WINOS_ALT_X64_VERIFY_PERMISSION_MISMATCH,
    WINOS_ALT_X64_VERIFY_INVALID_HIERARCHY,
    WINOS_ALT_X64_VERIFY_INVALID_OWNERSHIP,
    WINOS_ALT_X64_VERIFY_GUARD_MAPPED
} WINOS_ALT_X64_VERIFY_STATUS;

/*
 * Independent, read-only walk of a completed producer hierarchy.
 * The verifier does not call builder helpers or modify page-table memory.
 * Caller supplies a scratch bitmap for unique external-table ownership.
 * All table pages are accessed through their validated identity addresses.
 */
WINOS_ALT_X64_VERIFY_STATUS WinOSAltVerifyPageTableHierarchy(
    const WINOS_ALT_X64_PAGE_TABLE_VERIFY_REQUEST* Request);

#endif
