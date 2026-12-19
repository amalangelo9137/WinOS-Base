#include <Uefi.h>
#include <stdio.h>
#include <string.h>

#include "EbsOrchestration.h"
#include "X64PageTables.h"
#include "FinalMemoryMap.h"

#define TEST_PAGE_SIZE 4096ULL
#define TEST_PHYSICAL_LIMIT 0x0000800000000000ULL
#define TEST_ARENA_BASE 0x0000000010000000ULL
#define TEST_STORE_BASE 0x0000000020000000ULL
#define TEST_MAP_KEY_BASE 0x1000U
#define TEST_MAX_DESCRIPTORS 4

__declspec(align(4096)) static UINT8 gMapBuffer[TEST_PAGE_SIZE];
__declspec(align(16)) static WINOS_ALT_X64_EXTERNAL_TABLE_PAGE gInventory[32];
static EFI_MEMORY_DESCRIPTOR gDescriptors[TEST_MAX_DESCRIPTORS];

static WINOS_ALT_BOOTSTRAP_ARENA gArena;
static WINOS_ALT_EXTERNAL_TABLE_STORE_ALLOCATION gStore;
static UINTN gMapCalls;
static UINTN gExitCalls;
static UINTN gSnapshotCalls;
static UINTN gSnapshotFailureAt;
static UINTN gStaleResponses;
static UINTN gCallTrace[16];
static UINTN gTraceCount;
static BOOLEAN gFirmwareLatchObserved;
static BOOLEAN gForceBufferTooSmall;
static BOOLEAN gForceBadVersion;
static BOOLEAN gForceBadReservation;
static BOOLEAN gForceBadMapBufferReservation;
static BOOLEAN gOmitMapBufferReservation;
static BOOLEAN gOmitArenaReservation;
static BOOLEAN gOmitStoreReservation;
static BOOLEAN gForceMalformedMapSize;
static VOID* gObservedMapPointers[8];
static UINTN gObservedMapCapacities[8];
static EFI_STATUS gOtherExitStatus;
static UINTN gExpectedMapKey;
static WINOS_ALT_MAP_BUFFER_ALLOCATION* gObservedBufferRecord;
static BOOLEAN gBufferWasFrozenBeforeEveryExit;
static int gFailures;

#define TRACE_GET_MAP 1U
#define TRACE_EXIT 2U

#define CHECK(Name, Expression) do { \
    if (Expression) printf("PASS: %s\n", Name); \
    else { printf("FAIL: %s\n", Name); ++gFailures; } \
} while (0)

static EFI_STATUS EFIAPI MockGetMemoryMap(
    UINTN* MemoryMapSize,
    EFI_MEMORY_DESCRIPTOR* MemoryMap,
    UINTN* MapKey,
    UINTN* DescriptorSize,
    UINT32* DescriptorVersion)
{
    ++gMapCalls;
    if (gTraceCount < sizeof(gCallTrace) / sizeof(gCallTrace[0]))
        gCallTrace[gTraceCount++] = TRACE_GET_MAP;

    if (gFirmwareLatchObserved && MemoryMap == NULL)
        return EFI_INVALID_PARAMETER;

    if (gMapCalls <= 8) {
        gObservedMapPointers[gMapCalls - 1] = MemoryMap;
        gObservedMapCapacities[gMapCalls - 1] = *MemoryMapSize;
    }
    if (gForceBufferTooSmall || *MemoryMapSize < 3 * sizeof(EFI_MEMORY_DESCRIPTOR)) {
        *MemoryMapSize = 3 * sizeof(EFI_MEMORY_DESCRIPTOR);
        return EFI_BUFFER_TOO_SMALL;
    }

    memset(gDescriptors, 0, sizeof(gDescriptors));
    gDescriptors[0].Type = EfiLoaderData;
    gDescriptors[0].PhysicalStart = gArena.PhysicalBase;
    gDescriptors[0].NumberOfPages = gArena.AllocationPages;
    gDescriptors[1].Type = EfiLoaderData;
    gDescriptors[1].PhysicalStart = gStore.PhysicalBase;
    gDescriptors[1].NumberOfPages = gStore.AllocationPages;
    gDescriptors[2].Type = gForceBadMapBufferReservation
        ? EfiConventionalMemory : EfiLoaderData;
    gDescriptors[2].PhysicalStart = (EFI_PHYSICAL_ADDRESS)(UINTN)gMapBuffer;
    gDescriptors[2].NumberOfPages = 1;
    if (gForceBadReservation)
        gDescriptors[1].Type = EfiConventionalMemory;

    if (gOmitArenaReservation) {
        gDescriptors[0] = gDescriptors[1];
        gDescriptors[1] = gDescriptors[2];
        memcpy(MemoryMap, gDescriptors, 2 * sizeof(EFI_MEMORY_DESCRIPTOR));
        *MemoryMapSize = 2 * sizeof(EFI_MEMORY_DESCRIPTOR);
    } else if (gOmitStoreReservation) {
        gDescriptors[1] = gDescriptors[2];
        memcpy(MemoryMap, gDescriptors, 2 * sizeof(EFI_MEMORY_DESCRIPTOR));
        *MemoryMapSize = 2 * sizeof(EFI_MEMORY_DESCRIPTOR);
    } else if (gOmitMapBufferReservation) {
        memcpy(MemoryMap, gDescriptors, 2 * sizeof(EFI_MEMORY_DESCRIPTOR));
        *MemoryMapSize = 2 * sizeof(EFI_MEMORY_DESCRIPTOR);
    } else {
        memcpy(MemoryMap, gDescriptors, 3 * sizeof(EFI_MEMORY_DESCRIPTOR));
        *MemoryMapSize = 3 * sizeof(EFI_MEMORY_DESCRIPTOR);
    }
    if (gForceMalformedMapSize)
        --(*MemoryMapSize);
    *MapKey = TEST_MAP_KEY_BASE + gMapCalls;
    *DescriptorSize = sizeof(EFI_MEMORY_DESCRIPTOR);
    *DescriptorVersion = gForceBadVersion
        ? EFI_MEMORY_DESCRIPTOR_VERSION + 1
        : EFI_MEMORY_DESCRIPTOR_VERSION;
    gExpectedMapKey = *MapKey;
    return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI MockExitBootServices(
    EFI_HANDLE ImageHandle,
    UINTN MapKey)
{
    (void)ImageHandle;
    ++gExitCalls;
    gFirmwareLatchObserved = TRUE;
    if (gTraceCount < sizeof(gCallTrace) / sizeof(gCallTrace[0]))
        gCallTrace[gTraceCount++] = TRACE_EXIT;

    if (gObservedBufferRecord == NULL ||
        !gObservedBufferRecord->Active.ExitBootServicesAttempted)
        gBufferWasFrozenBeforeEveryExit = FALSE;
    if (MapKey != gExpectedMapKey)
        return EFI_INVALID_PARAMETER;

    if (gStaleResponses != 0) {
        --gStaleResponses;
        return EFI_INVALID_PARAMETER;
    }

    return gOtherExitStatus;
}

static EFI_STATUS EFIAPI MockValidateSnapshot(
    VOID* Context,
    const VOID* MemoryMap,
    UINTN MemoryMapSize,
    UINTN DescriptorSize,
    UINT32 DescriptorVersion)
{
    (void)Context;
    ++gSnapshotCalls;
    if (MemoryMap == NULL || MemoryMapSize == 0 ||
        DescriptorSize != sizeof(EFI_MEMORY_DESCRIPTOR) ||
        DescriptorVersion != EFI_MEMORY_DESCRIPTOR_VERSION)
        return EFI_COMPROMISED_DATA;
    return gSnapshotCalls == gSnapshotFailureAt && gSnapshotFailureAt != 0
        ? EFI_COMPROMISED_DATA : EFI_SUCCESS;
}

static BOOLEAN PrepareFixtures(void)
{
    WINOS_ALT_BOOTSTRAP_ARENA_PLAN arena_plan;
    WINOS_ALT_X64_MAPPING_RANGE range;
    WINOS_ALT_X64_TABLE_BUDGET budget;
    UINTN index;

    if (!WinOSAltPlanBootstrapArena(5000, 8, &arena_plan))
        return FALSE;

    memset(&gArena, 0, sizeof(gArena));
    gArena.PhysicalBase = TEST_ARENA_BASE;
    gArena.AllocationPages = (UINTN)arena_plan.TotalPages;
    gArena.Plan = arena_plan;

    memset(&range, 0, sizeof(range));
    range.VirtualBase = 0x00400000ULL;
    range.PhysicalBase = 0x00400000ULL;
    range.Length = TEST_PAGE_SIZE;
    range.LeafFlags = WINOS_ALT_X64_PTE_PRESENT |
        WINOS_ALT_X64_PTE_WRITABLE | WINOS_ALT_X64_PTE_NX;

    if (WinOSAltX64AnalyzeMappingPlan(
            &range, 1, TEST_PHYSICAL_LIMIT,
            WINOS_ALT_X64_RECURSIVE_INDEX, &budget) !=
        WINOS_ALT_X64_PLAN_OK)
        return FALSE;

    memset(&gStore, 0, sizeof(gStore));
    gStore.PhysicalBase = TEST_STORE_BASE;
    gStore.AllocationPages = (UINTN)budget.ExternalCapacityPages;
    gStore.PhysicalAddressLimitExclusive = TEST_PHYSICAL_LIMIT;
    gStore.Budget = budget;
    gStore.Inventory = gInventory;
    gStore.InventoryCapacity = sizeof(gInventory) / sizeof(gInventory[0]);

    if (gStore.AllocationPages > gStore.InventoryCapacity)
        return FALSE;

    for (index = 0; index < gStore.AllocationPages; ++index) {
        UINT64 address = TEST_STORE_BASE + index * TEST_PAGE_SIZE;
        gInventory[index].PhysicalAddress = address;
        gInventory[index].VirtualAddress = address;
    }

    return TRUE;
}

static void ResetMocks(void)
{
    memset(gMapBuffer, 0, sizeof(gMapBuffer));
    memset(gCallTrace, 0, sizeof(gCallTrace));
    gMapCalls = 0;
    gExitCalls = 0;
    gSnapshotCalls = 0;
    gSnapshotFailureAt = 0;
    gStaleResponses = 0;
    gTraceCount = 0;
    gFirmwareLatchObserved = FALSE;
    gForceBufferTooSmall = FALSE;
    gForceBadVersion = FALSE;
    gForceBadReservation = FALSE;
    gForceBadMapBufferReservation = FALSE;
    gOmitMapBufferReservation = FALSE;
    gOmitArenaReservation = FALSE;
    gOmitStoreReservation = FALSE;
    gForceMalformedMapSize = FALSE;
    memset(gObservedMapPointers, 0, sizeof(gObservedMapPointers));
    memset(gObservedMapCapacities, 0, sizeof(gObservedMapCapacities));
    gOtherExitStatus = EFI_SUCCESS;
    gExpectedMapKey = 0;
    gObservedBufferRecord = NULL;
    gBufferWasFrozenBeforeEveryExit = TRUE;
}

static void PrepareMapBuffer(WINOS_ALT_MAP_BUFFER_ALLOCATION* Buffer)
{
    WinOSAltMapBufferAllocationInitialize(Buffer);
    Buffer->Active.PhysicalBase = (EFI_PHYSICAL_ADDRESS)(UINTN)gMapBuffer;
    Buffer->Active.AllocationPages = 1;
    Buffer->Active.CapacityBytes = sizeof(gMapBuffer);
    Buffer->Active.DescriptorSize = sizeof(EFI_MEMORY_DESCRIPTOR);
    Buffer->Active.Owned = TRUE;
    Buffer->PhysicalAddressLimitExclusive = TEST_PHYSICAL_LIMIT;
    gObservedBufferRecord = Buffer;
}

static BOOLEAN TraceContainsOnlyMapAndExit(void)
{
    UINTN index;
    for (index = 0; index < gTraceCount; ++index) {
        if (gCallTrace[index] != TRACE_GET_MAP &&
            gCallTrace[index] != TRACE_EXIT)
            return FALSE;
    }
    return TRUE;
}

static BOOLEAN TraceHasMapExitAlternation(void)
{
    UINTN index;
    for (index = 0; index < gTraceCount; ++index) {
        if ((index & 1U) == 0 && gCallTrace[index] != TRACE_GET_MAP)
            return FALSE;
        if ((index & 1U) != 0 && gCallTrace[index] != TRACE_EXIT)
            return FALSE;
    }
    return TRUE;
}


static void TestFinalOwnedRangeValidation(void)
{
    __declspec(align(4096)) EFI_MEMORY_DESCRIPTOR map[4];
    WINOS_ALT_FINAL_OWNED_RANGE ranges[4];
    EFI_STATUS status;

    memset(map, 0, sizeof(map));
    ranges[0].PhysicalBase = 0x30000000ULL;
    ranges[0].AllocationPages = 2;
    ranges[0].ExpectedType = EfiLoaderData;
    ranges[1].PhysicalBase = 0x31000000ULL;
    ranges[1].AllocationPages = 66;
    ranges[1].ExpectedType = EfiLoaderData;
    ranges[2].PhysicalBase = 0x32000000ULL;
    ranges[2].AllocationPages = 8;
    ranges[2].ExpectedType = EfiLoaderData;
    ranges[3].PhysicalBase = 0x33000000ULL;
    ranges[3].AllocationPages = 16;
    ranges[3].ExpectedType = EfiLoaderCode;

    for (UINTN index = 0; index < 4; ++index) {
        map[index].Type = ranges[index].ExpectedType;
        map[index].PhysicalStart = ranges[index].PhysicalBase;
        map[index].NumberOfPages = ranges[index].AllocationPages;
    }

    status = WinOSAltValidateFinalMemoryMapOwnedRanges(
        map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR),
        ranges, 4, &gArena, &gStore);
    CHECK("final owned ranges accept exact typed reservations", status == EFI_SUCCESS);

    map[3].Type = EfiLoaderData;
    status = WinOSAltValidateFinalMemoryMapOwnedRanges(
        map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR),
        ranges, 4, &gArena, &gStore);
    CHECK("final owned ranges reject wrong descriptor type", status == EFI_COMPROMISED_DATA);
    map[3].Type = EfiLoaderCode;

    status = WinOSAltValidateFinalMemoryMapOwnedRanges(
        map, 3 * sizeof(EFI_MEMORY_DESCRIPTOR), sizeof(EFI_MEMORY_DESCRIPTOR),
        ranges, 4, &gArena, &gStore);
    CHECK("final owned ranges reject missing allocation", status == EFI_NOT_FOUND);

    map[1].PhysicalStart += TEST_PAGE_SIZE;
    status = WinOSAltValidateFinalMemoryMapOwnedRanges(
        map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR),
        ranges, 4, &gArena, &gStore);
    CHECK("final owned ranges reject partial descriptor coverage", status == EFI_COMPROMISED_DATA);
    map[1].PhysicalStart = ranges[1].PhysicalBase;

    ranges[2].PhysicalBase = ranges[1].PhysicalBase + TEST_PAGE_SIZE;
    status = WinOSAltValidateFinalMemoryMapOwnedRanges(
        map, sizeof(map), sizeof(EFI_MEMORY_DESCRIPTOR),
        ranges, 4, &gArena, &gStore);
    CHECK("final owned ranges reject overlapping ownership records", status == EFI_COMPROMISED_DATA);
}

int main(void)
{
    WINOS_ALT_EBS_FIRMWARE_OPERATIONS operations;
    WINOS_ALT_MAP_BUFFER_ALLOCATION buffer;
    WINOS_ALT_EBS_ORCHESTRATION_RESULT result;
    EFI_STATUS status;

    CHECK("arena and external-store fixtures are valid", PrepareFixtures());
    TestFinalOwnedRangeValidation();
    operations.GetMemoryMap = MockGetMemoryMap;
    operations.ExitBootServices = MockExitBootServices;
    operations.ValidateSnapshot = MockValidateSnapshot;
    operations.ValidationContext = NULL;

    ResetMocks();
    PrepareMapBuffer(&buffer);
    gStaleResponses = 2;
    status = WinOSAltRunEbsOrchestration(
        (EFI_HANDLE)(UINTN)1, &operations, &buffer,
        &gArena, &gStore, 4, &result);
    CHECK("two stale keys followed by success completes", status == EFI_SUCCESS);
    CHECK("each stale response triggers a fresh map snapshot",
        gMapCalls == 3 && gExitCalls == 3 &&
        result.MapSnapshots == 3 && result.ExitAttempts == 3);
    CHECK("full snapshot validator runs before every EBS attempt",
        gSnapshotCalls == 3);
    CHECK("buffer is frozen before every ExitBootServices call",
        buffer.Active.ExitBootServicesAttempted &&
        gBufferWasFrozenBeforeEveryExit);
    CHECK("terminal state is exited",
        result.State.Outcome == WinOSAltEbsOutcomeExited &&
        result.State.Attempted);
    CHECK("post-latch trace contains only map and exit operations",
        TraceContainsOnlyMapAndExit());
    CHECK("retry trace strictly alternates map and exit",
        TraceHasMapExitAlternation());
    CHECK("all retries reuse the exact same map-buffer address and capacity",
        gObservedMapPointers[0] == gObservedMapPointers[1] &&
        gObservedMapPointers[1] == gObservedMapPointers[2] &&
        gObservedMapCapacities[0] == gObservedMapCapacities[1] &&
        gObservedMapCapacities[1] == gObservedMapCapacities[2]);

    ResetMocks();
    PrepareMapBuffer(&buffer);
    gStaleResponses = 5;
    status = WinOSAltRunEbsOrchestration(
        (EFI_HANDLE)(UINTN)1, &operations, &buffer,
        &gArena, &gStore, 2, &result);
    CHECK("retry budget is bounded", status == EFI_INVALID_PARAMETER);
    CHECK("bounded retry stops after configured attempts",
        gMapCalls == 2 && gExitCalls == 2 &&
        result.ExitAttempts == 2 &&
        result.State.Outcome == WinOSAltEbsOutcomeFailed);

    ResetMocks();
    PrepareMapBuffer(&buffer);
    gSnapshotFailureAt = 1;
    status = WinOSAltRunEbsOrchestration(
        (EFI_HANDLE)(UINTN)1, &operations, &buffer,
        &gArena, &gStore, 3, &result);
    CHECK("full producer snapshot failure blocks EBS",
        status == EFI_COMPROMISED_DATA);
    CHECK("snapshot failure occurs before first EBS attempt",
        gSnapshotCalls == 1 && gExitCalls == 0 &&
        !buffer.Active.ExitBootServicesAttempted);

    ResetMocks();
    PrepareMapBuffer(&buffer);
    gStaleResponses = 1;
    gSnapshotFailureAt = 2;
    status = WinOSAltRunEbsOrchestration(
        (EFI_HANDLE)(UINTN)1, &operations, &buffer,
        &gArena, &gStore, 3, &result);
    CHECK("snapshot is revalidated after a stale EBS key",
        status == EFI_COMPROMISED_DATA &&
        gMapCalls == 2 && gExitCalls == 1 && gSnapshotCalls == 2);
    CHECK("post-latch snapshot failure leaves the map buffer frozen",
        result.State.Attempted && buffer.Active.ExitBootServicesAttempted);

    ResetMocks();
    PrepareMapBuffer(&buffer);
    gForceBufferTooSmall = TRUE;
    status = WinOSAltRunEbsOrchestration(
        (EFI_HANDLE)(UINTN)1, &operations, &buffer,
        &gArena, &gStore, 3, &result);
    CHECK("insufficient map capacity fails closed", status == EFI_BUFFER_TOO_SMALL);
    CHECK("capacity failure never calls ExitBootServices",
        gMapCalls == 1 && gExitCalls == 0 && !buffer.Active.ExitBootServicesAttempted);

    ResetMocks();
    PrepareMapBuffer(&buffer);
    gForceBadVersion = TRUE;
    status = WinOSAltRunEbsOrchestration(
        (EFI_HANDLE)(UINTN)1, &operations, &buffer,
        &gArena, &gStore, 3, &result);
    CHECK("unknown descriptor version fails closed", status == EFI_COMPROMISED_DATA);
    CHECK("bad version never calls ExitBootServices", gExitCalls == 0);

    ResetMocks();
    PrepareMapBuffer(&buffer);
    gForceBadReservation = TRUE;
    status = WinOSAltRunEbsOrchestration(
        (EFI_HANDLE)(UINTN)1, &operations, &buffer,
        &gArena, &gStore, 3, &result);
    CHECK("wrong-type external-store reservation fails closed",
        status == EFI_COMPROMISED_DATA);
    CHECK("external-store reservation failure never calls EBS", gExitCalls == 0);

    ResetMocks();
    PrepareMapBuffer(&buffer);
    gOmitArenaReservation = TRUE;
    status = WinOSAltRunEbsOrchestration(
        (EFI_HANDLE)(UINTN)1, &operations, &buffer,
        &gArena, &gStore, 3, &result);
    CHECK("missing arena reservation fails closed", status == EFI_NOT_FOUND);
    CHECK("missing arena reservation never calls EBS", gExitCalls == 0);

    ResetMocks();
    PrepareMapBuffer(&buffer);
    gOmitStoreReservation = TRUE;
    status = WinOSAltRunEbsOrchestration(
        (EFI_HANDLE)(UINTN)1, &operations, &buffer,
        &gArena, &gStore, 3, &result);
    CHECK("missing external-store reservation fails closed", status == EFI_NOT_FOUND);
    CHECK("missing external-store reservation never calls EBS", gExitCalls == 0);

    ResetMocks();
    PrepareMapBuffer(&buffer);
    gForceMalformedMapSize = TRUE;
    status = WinOSAltRunEbsOrchestration(
        (EFI_HANDLE)(UINTN)1, &operations, &buffer,
        &gArena, &gStore, 3, &result);
    CHECK("malformed map byte count fails closed", status == EFI_COMPROMISED_DATA);
    CHECK("malformed map byte count never calls EBS", gExitCalls == 0);

    ResetMocks();
    PrepareMapBuffer(&buffer);
    gForceBadMapBufferReservation = TRUE;
    status = WinOSAltRunEbsOrchestration(
        (EFI_HANDLE)(UINTN)1, &operations, &buffer,
        &gArena, &gStore, 3, &result);
    CHECK("map buffer must itself be reserved as EfiLoaderData",
        status == EFI_COMPROMISED_DATA);
    CHECK("wrong-type map-buffer reservation blocks EBS", gExitCalls == 0);

    ResetMocks();
    PrepareMapBuffer(&buffer);
    gOmitMapBufferReservation = TRUE;
    status = WinOSAltRunEbsOrchestration(
        (EFI_HANDLE)(UINTN)1, &operations, &buffer,
        &gArena, &gStore, 3, &result);
    CHECK("missing map-buffer descriptor fails closed", status == EFI_NOT_FOUND);
    CHECK("missing map-buffer descriptor never calls EBS", gExitCalls == 0);

    ResetMocks();
    PrepareMapBuffer(&buffer);
    gOtherExitStatus = EFI_DEVICE_ERROR;
    status = WinOSAltRunEbsOrchestration(
        (EFI_HANDLE)(UINTN)1, &operations, &buffer,
        &gArena, &gStore, 3, &result);
    CHECK("non-retryable EBS error is terminal", status == EFI_DEVICE_ERROR);
    CHECK("non-retryable error does not request another map",
        gMapCalls == 1 && gExitCalls == 1 &&
        result.State.Outcome == WinOSAltEbsOutcomeFailed);

    ResetMocks();
    PrepareMapBuffer(&buffer);
    buffer.Active.PhysicalBase += 1;
    status = WinOSAltRunEbsOrchestration(
        (EFI_HANDLE)(UINTN)1, &operations, &buffer,
        &gArena, &gStore, 3, &result);
    CHECK("malformed map-buffer ownership fails preflight",
        status == EFI_INVALID_PARAMETER);
    CHECK("malformed map-buffer preflight makes no firmware calls",
        gMapCalls == 0 && gExitCalls == 0);

    ResetMocks();
    PrepareMapBuffer(&buffer);
    buffer.PendingCleanupOwned = TRUE;
    status = WinOSAltRunEbsOrchestration(
        (EFI_HANDLE)(UINTN)1, &operations, &buffer,
        &gArena, &gStore, 3, &result);
    CHECK("pending allocation cleanup blocks entry", status == EFI_INVALID_PARAMETER);
    CHECK("invalid precondition makes no firmware calls",
        gMapCalls == 0 && gExitCalls == 0);

    ResetMocks();
    PrepareMapBuffer(&buffer);
    buffer.Active.DescriptorSize += sizeof(UINT64);
    status = WinOSAltRunEbsOrchestration(
        (EFI_HANDLE)(UINTN)1, &operations, &buffer,
        &gArena, &gStore, 3, &result);
    CHECK("descriptor stride change fails closed",
        status == EFI_COMPROMISED_DATA);
    CHECK("stride failure never calls ExitBootServices", gExitCalls == 0);

    printf("EbsOrchestrationValidation: %s (%d failures)\n",
        gFailures == 0 ? "PASS" : "FAIL", gFailures);
    return gFailures == 0 ? 0 : 1;
}
