#include "X64PageTables.h"

#define WINOS_ALT_X64_PML4_MASK 0x1FFULL
#define WINOS_ALT_X64_PDPT_PATH_MASK 0x3FFFFULL
#define WINOS_ALT_X64_PD_PATH_MASK 0x7FFFFFFULL

typedef struct WINOS_ALT_X64_INDEX_INTERVAL {
    uint64_t First;
    uint64_t Last;
} WINOS_ALT_X64_INDEX_INTERVAL;

static bool WinOSAltX64IsCanonical(uint64_t Address)
{
    const uint64_t upper = Address >> 48;
    const uint64_t expected = ((Address >> 47) & 1ULL) ? 0xFFFFULL : 0ULL;
    return upper == expected;
}

static bool WinOSAltX64IsCanonicalRange(uint64_t Base, uint64_t Length)
{
    uint64_t last;

    if (Length == 0 || Base > UINT64_MAX - (Length - 1ULL))
        return false;

    last = Base + Length - 1ULL;
    if (!WinOSAltX64IsCanonical(Base) || !WinOSAltX64IsCanonical(last))
        return false;

    /* A single mapping range may not cross the canonical-address hole. */
    return ((Base >> 47) & 1ULL) == ((last >> 47) & 1ULL);
}

static bool WinOSAltX64RangesOverlap(uint64_t ABase, uint64_t ALength,
                                     uint64_t BBase, uint64_t BLength)
{
    const uint64_t ALast = ABase + ALength - 1ULL;
    const uint64_t BLast = BBase + BLength - 1ULL;
    return ABase <= BLast && BBase <= ALast;
}

static bool WinOSAltX64PhysicalRangesOverlap(
    const WINOS_ALT_X64_MAPPING_RANGE* A,
    const WINOS_ALT_X64_MAPPING_RANGE* B)
{
    const uint64_t a_last = A->PhysicalBase + A->Length - 1ULL;
    const uint64_t b_last = B->PhysicalBase + B->Length - 1ULL;
    return A->PhysicalBase <= b_last && B->PhysicalBase <= a_last;
}

static bool WinOSAltX64OverlapsAgree(
    const WINOS_ALT_X64_MAPPING_RANGE* A,
    const WINOS_ALT_X64_MAPPING_RANGE* B)
{
    uint64_t overlap_base;
    uint64_t a_physical;
    uint64_t b_physical;

    if (A->LeafFlags != B->LeafFlags)
        return false;

    overlap_base = A->VirtualBase > B->VirtualBase ?
        A->VirtualBase : B->VirtualBase;

    if (A->PhysicalBase > UINT64_MAX - (overlap_base - A->VirtualBase) ||
        B->PhysicalBase > UINT64_MAX - (overlap_base - B->VirtualBase))
        return false;

    a_physical = A->PhysicalBase + (overlap_base - A->VirtualBase);
    b_physical = B->PhysicalBase + (overlap_base - B->VirtualBase);
    return a_physical == b_physical;
}

static void WinOSAltX64SortIntervals(
    WINOS_ALT_X64_INDEX_INTERVAL* Intervals,
    size_t Count)
{
    size_t i;

    for (i = 1; i < Count; ++i) {
        WINOS_ALT_X64_INDEX_INTERVAL value = Intervals[i];
        size_t j = i;

        while (j != 0 && Intervals[j - 1].First > value.First) {
            Intervals[j] = Intervals[j - 1];
            --j;
        }

        Intervals[j] = value;
    }
}

static bool WinOSAltX64CountDistinctIntervals(
    WINOS_ALT_X64_INDEX_INTERVAL* Intervals,
    size_t Count,
    uint64_t* Result)
{
    size_t i;
    uint64_t total = 0;
    uint64_t current_first;
    uint64_t current_last;

    if (Intervals == NULL || Result == NULL || Count == 0)
        return false;

    WinOSAltX64SortIntervals(Intervals, Count);
    current_first = Intervals[0].First;
    current_last = Intervals[0].Last;

    for (i = 1; i < Count; ++i) {
        const uint64_t next_first = Intervals[i].First;
        const uint64_t next_last = Intervals[i].Last;
        const bool touches =
            next_first <= current_last ||
            (current_last != UINT64_MAX && next_first == current_last + 1ULL);

        if (touches) {
            if (next_last > current_last)
                current_last = next_last;
            continue;
        }

        if (current_last - current_first == UINT64_MAX ||
            total > UINT64_MAX - (current_last - current_first + 1ULL))
            return false;

        total += current_last - current_first + 1ULL;
        current_first = next_first;
        current_last = next_last;
    }

    if (current_last - current_first == UINT64_MAX ||
        total > UINT64_MAX - (current_last - current_first + 1ULL))
        return false;

    total += current_last - current_first + 1ULL;
    *Result = total;
    return true;
}

bool WinOSAltX64CalculateBootstrapPoolPages(
    const WINOS_ALT_X64_TABLE_BUDGET* Budget,
    uint64_t AdditionalReservePages,
    uint64_t* TotalPages)
{
    if (Budget == NULL || TotalPages == NULL ||
        Budget->BootstrapPoolMinimumPages == 0 ||
        Budget->BootstrapPoolMinimumPages >
            UINT64_MAX - AdditionalReservePages)
        return false;

    *TotalPages =
        Budget->BootstrapPoolMinimumPages + AdditionalReservePages;
    return true;
}

WINOS_ALT_X64_PLAN_STATUS WinOSAltX64AnalyzeMappingPlan(
    const WINOS_ALT_X64_MAPPING_RANGE* Ranges,
    size_t RangeCount,
    uint64_t PhysicalAddressLimitExclusive,
    uint32_t RecursiveIndex,
    WINOS_ALT_X64_TABLE_BUDGET* Budget)
{
    WINOS_ALT_X64_INDEX_INTERVAL pml4_intervals[WINOS_ALT_X64_MAX_MAPPING_RANGES];
    WINOS_ALT_X64_INDEX_INTERVAL pdpt_intervals[WINOS_ALT_X64_MAX_MAPPING_RANGES];
    WINOS_ALT_X64_INDEX_INTERVAL pd_intervals[WINOS_ALT_X64_MAX_MAPPING_RANGES];
    WINOS_ALT_X64_TABLE_BUDGET result = { 0 };
    size_t i;
    size_t j;
    uint64_t external_required;
    uint64_t reserve;

    if (Ranges == NULL || Budget == NULL || RangeCount == 0 ||
        PhysicalAddressLimitExclusive < WINOS_ALT_X64_PAGE_SIZE ||
        (PhysicalAddressLimitExclusive & (WINOS_ALT_X64_PAGE_SIZE - 1ULL)) != 0 ||
        RecursiveIndex == 0 || RecursiveIndex > 511)
        return WINOS_ALT_X64_PLAN_INVALID_ARGUMENT;

    if (RangeCount > WINOS_ALT_X64_MAX_MAPPING_RANGES)
        return WINOS_ALT_X64_PLAN_TOO_MANY_RANGES;

    for (i = 0; i < RangeCount; ++i) {
        const WINOS_ALT_X64_MAPPING_RANGE* range = &Ranges[i];
        uint64_t physical_end;
        uint64_t pml4_first;
        uint64_t pml4_last;
        uint64_t pdpt_first;
        uint64_t pdpt_last;
        uint64_t pd_first;
        uint64_t pd_last;

        if (range->Length == 0)
            return WINOS_ALT_X64_PLAN_INVALID_LENGTH;

        if ((range->VirtualBase & (WINOS_ALT_X64_PAGE_SIZE - 1ULL)) != 0 ||
            (range->PhysicalBase & (WINOS_ALT_X64_PAGE_SIZE - 1ULL)) != 0 ||
            (range->Length & (WINOS_ALT_X64_PAGE_SIZE - 1ULL)) != 0)
            return WINOS_ALT_X64_PLAN_UNALIGNED_RANGE;

        if (range->VirtualBase > UINT64_MAX - (range->Length - 1ULL) ||
            range->PhysicalBase > UINT64_MAX - range->Length)
            return WINOS_ALT_X64_PLAN_ADDRESS_OVERFLOW;

        if (!WinOSAltX64IsCanonicalRange(range->VirtualBase, range->Length))
            return WINOS_ALT_X64_PLAN_NONCANONICAL_RANGE;

        physical_end = range->PhysicalBase + range->Length;
        if (physical_end > PhysicalAddressLimitExclusive)
            return WINOS_ALT_X64_PLAN_PHYSICAL_LIMIT_EXCEEDED;

        if ((range->LeafFlags & ~WINOS_ALT_X64_PTE_ALLOWED) != 0 ||
            (range->LeafFlags & WINOS_ALT_X64_PTE_PRESENT) == 0)
            return WINOS_ALT_X64_PLAN_INVALID_FLAGS;

        if ((range->LeafFlags & WINOS_ALT_X64_PTE_USER) != 0)
            return WINOS_ALT_X64_PLAN_USER_MAPPING_UNSUPPORTED;

        if ((range->LeafFlags & WINOS_ALT_X64_PTE_WRITABLE) != 0 &&
            (range->LeafFlags & WINOS_ALT_X64_PTE_NX) == 0)
            return WINOS_ALT_X64_PLAN_WRITABLE_EXECUTABLE;

        pml4_first = (range->VirtualBase >> 39) & WINOS_ALT_X64_PML4_MASK;
        pml4_last = ((range->VirtualBase + range->Length - 1ULL) >> 39) &
            WINOS_ALT_X64_PML4_MASK;

        /*
         * The mapping interval is contiguous and canonical, so the wrapped
         * 9-bit index interval test is sufficient to detect slot 509.
         */
        if (pml4_first <= RecursiveIndex && pml4_last >= RecursiveIndex)
            return WINOS_ALT_X64_PLAN_RECURSIVE_SLOT_CONFLICT;

        pdpt_first = (range->VirtualBase >> 30) & WINOS_ALT_X64_PDPT_PATH_MASK;
        pdpt_last = ((range->VirtualBase + range->Length - 1ULL) >> 30) &
            WINOS_ALT_X64_PDPT_PATH_MASK;
        pd_first = (range->VirtualBase >> 21) & WINOS_ALT_X64_PD_PATH_MASK;
        pd_last = ((range->VirtualBase + range->Length - 1ULL) >> 21) &
            WINOS_ALT_X64_PD_PATH_MASK;

        pml4_intervals[i].First = pml4_first;
        pml4_intervals[i].Last = pml4_last;
        pdpt_intervals[i].First = pdpt_first;
        pdpt_intervals[i].Last = pdpt_last;
        pd_intervals[i].First = pd_first;
        pd_intervals[i].Last = pd_last;

        for (j = 0; j < i; ++j) {
            if (WinOSAltX64RangesOverlap(
                    range->VirtualBase, range->Length,
                    Ranges[j].VirtualBase, Ranges[j].Length) &&
                !WinOSAltX64OverlapsAgree(range, &Ranges[j]))
                return WINOS_ALT_X64_PLAN_CONFLICTING_VIRTUAL_MAPPING;

            /*
             * A physical page may have multiple virtual aliases only when
             * every alias preserves the exact leaf policy. In particular,
             * this prevents one alias being writable while another is
             * executable, and prevents cache-attribute disagreement.
             */
            if (WinOSAltX64PhysicalRangesOverlap(range, &Ranges[j]) &&
                range->LeafFlags != Ranges[j].LeafFlags)
                return WINOS_ALT_X64_PLAN_CONFLICTING_PHYSICAL_ALIAS;
        }
    }

    if (!WinOSAltX64CountDistinctIntervals(
            pml4_intervals, RangeCount, &result.PdptPagesRequired) ||
        !WinOSAltX64CountDistinctIntervals(
            pdpt_intervals, RangeCount, &result.PdPagesRequired) ||
        !WinOSAltX64CountDistinctIntervals(
            pd_intervals, RangeCount, &result.PtPagesRequired))
        return WINOS_ALT_X64_PLAN_CAPACITY_OVERFLOW;

    result.Pml4EntriesUsed = result.PdptPagesRequired;
    result.RootPagesRequired = 1ULL;

    if (result.PdptPagesRequired > UINT64_MAX - result.PdPagesRequired ||
        result.PdptPagesRequired + result.PdPagesRequired >
            UINT64_MAX - result.PtPagesRequired)
        return WINOS_ALT_X64_PLAN_CAPACITY_OVERFLOW;

    external_required =
        result.PdptPagesRequired +
        result.PdPagesRequired +
        result.PtPagesRequired;

    /* ceil(external_required / 4), with a minimum reserve of four pages. */
    reserve = external_required / 4ULL;
    if ((external_required % 4ULL) != 0)
        ++reserve;
    if (reserve < 4ULL)
        reserve = 4ULL;

    if (external_required > UINT64_MAX - reserve ||
        external_required > UINT64_MAX - result.RootPagesRequired)
        return WINOS_ALT_X64_PLAN_CAPACITY_OVERFLOW;

    result.ExternalPagesRequired = external_required;
    result.ExternalReservePages = reserve;
    result.ExternalCapacityPages = external_required + reserve;

    /*
     * The current kernel CloneTable path allocates one destination page for
     * every non-root producer table. Its candidate PML4 consumes one page.
     * This is the minimum pool needed to clone the incoming hierarchy; a
     * separate future-growth reserve must be added by the final pool policy.
     */
    result.KernelClonePagesRequired = external_required;
    /*
     * Bootstrap pool minimum = 2 pages (producer root + candidate kernel root)
     * + external_required pages (one clone destination per non-root producer table).
     * The producer root is donated to the pool by the boot protocol; the
     * candidate kernel root is allocated separately by AllocateTable which
     * skips the producer root physical page.
     */
    result.BootstrapPoolMinimumPages = 2 + external_required;

    *Budget = result;
    return WINOS_ALT_X64_PLAN_OK;
}
