#include <Uefi.h>
#include <stddef.h>

#define WINOS_TEST_STATIC_ASSERT(Name, Expression) typedef char WinOSTestStaticAssert_##Name[(Expression) ? 1 : -1]

#define TEST_STACK_PAGES 64U
#define TEST_STACK_BYTES ((UINT64)TEST_STACK_PAGES * EFI_PAGE_SIZE)
#define MEMORY_MAP_DESCRIPTOR_SLACK 128U
#define MEMORY_MAP_BYTE_SLACK (64U * 1024U)
#define SENTINEL_MASK_ALL 0xFFU

typedef struct ALLOCATE_PAGES_CALL
{
    EFI_ALLOCATE_PAGES Function;       /* 0 */
    EFI_ALLOCATE_TYPE Type;            /* 8 */
    EFI_MEMORY_TYPE MemoryType;        /* 12 */
    UINTN Pages;                       /* 16 */
    EFI_PHYSICAL_ADDRESS* Memory;      /* 24 */
    UINT64 CallSiteRsp;                /* 32 */
    EFI_STATUS Status;                 /* 40 */
    UINT32 SentinelMask;               /* 48 */
    UINT32 Reserved;                   /* 52 */
} ALLOCATE_PAGES_CALL;

typedef struct GET_MEMORY_MAP_CALL
{
    EFI_GET_MEMORY_MAP Function;       /* 0 */
    UINTN* MemoryMapSize;              /* 8 */
    EFI_MEMORY_DESCRIPTOR* MemoryMap;  /* 16 */
    UINTN* MapKey;                     /* 24 */
    UINTN* DescriptorSize;             /* 32 */
    UINT32* DescriptorVersion;         /* 40 */
    UINT64 CallSiteRsp;                /* 48 */
    EFI_STATUS Status;                 /* 56 */
    UINT32 SentinelMask;               /* 64 */
    UINT32 Reserved;                   /* 68 */
} GET_MEMORY_MAP_CALL;

typedef struct ALT_STACK_TEST_CONTEXT
{
    EFI_BOOT_SERVICES* BootServices;   /* 0 */
    UINT64 StackBase;                  /* 8 */
    UINT64 StackTop;                   /* 16 */
} ALT_STACK_TEST_CONTEXT;

typedef struct ALT_STACK_TEST_RESULTS
{
    UINT32 OuterSentinelMask;          /* 0 */
    UINT32 AllocateSentinelMask;       /* 4 */
    UINT32 MapSizingSentinelMask;      /* 8 */
    UINT32 MapFinalSentinelMask;       /* 12 */
    UINT64 StackProbeAddress;          /* 16 */
    UINT64 WorkerCallSiteRsp;          /* 24 */
    UINT64 AllocateCallSiteRsp;        /* 32 */
    UINT64 MapSizingCallSiteRsp;       /* 40 */
    UINT64 MapFinalCallSiteRsp;        /* 48 */
    UINT64 StackBase;                  /* 56 */
    UINT64 StackTop;                   /* 64 */
    EFI_PHYSICAL_ADDRESS MapBuffer;    /* 72 */
    UINTN MapBufferPages;              /* 80 */
    UINTN MapSize;                     /* 88 */
    UINTN DescriptorSize;              /* 96 */
    UINTN MapKey;                      /* 104 */
    UINT32 DescriptorVersion;          /* 112 */
    UINT32 Reserved;                   /* 116 */
    EFI_STATUS AllocateStatus;         /* 120 */
    EFI_STATUS MapSizingStatus;        /* 128 */
    EFI_STATUS MapFinalStatus;         /* 136 */
} ALT_STACK_TEST_RESULTS;

typedef EFI_STATUS (EFIAPI *ALT_STACK_WORKER)(
    ALT_STACK_TEST_CONTEXT* Context,
    ALT_STACK_TEST_RESULTS* Results);

WINOS_TEST_STATIC_ASSERT(UINTNIs64Bit, sizeof(UINTN) == 8);
WINOS_TEST_STATIC_ASSERT(AllocateCallSize, sizeof(ALLOCATE_PAGES_CALL) == 56);
WINOS_TEST_STATIC_ASSERT(MapCallSize, sizeof(GET_MEMORY_MAP_CALL) == 72);
WINOS_TEST_STATIC_ASSERT(TestContextSize, sizeof(ALT_STACK_TEST_CONTEXT) == 24);
WINOS_TEST_STATIC_ASSERT(TestResultsSize, sizeof(ALT_STACK_TEST_RESULTS) == 144);

WINOS_TEST_STATIC_ASSERT(AllocateFunctionOffset, offsetof(ALLOCATE_PAGES_CALL, Function) == 0);
WINOS_TEST_STATIC_ASSERT(AllocateTypeOffset, offsetof(ALLOCATE_PAGES_CALL, Type) == 8);
WINOS_TEST_STATIC_ASSERT(AllocateMemoryTypeOffset, offsetof(ALLOCATE_PAGES_CALL, MemoryType) == 12);
WINOS_TEST_STATIC_ASSERT(AllocatePagesOffset, offsetof(ALLOCATE_PAGES_CALL, Pages) == 16);
WINOS_TEST_STATIC_ASSERT(AllocateMemoryOffset, offsetof(ALLOCATE_PAGES_CALL, Memory) == 24);
WINOS_TEST_STATIC_ASSERT(AllocateCallSiteOffset, offsetof(ALLOCATE_PAGES_CALL, CallSiteRsp) == 32);
WINOS_TEST_STATIC_ASSERT(AllocateStatusOffset, offsetof(ALLOCATE_PAGES_CALL, Status) == 40);
WINOS_TEST_STATIC_ASSERT(AllocateMaskOffset, offsetof(ALLOCATE_PAGES_CALL, SentinelMask) == 48);

WINOS_TEST_STATIC_ASSERT(MapFunctionOffset, offsetof(GET_MEMORY_MAP_CALL, Function) == 0);
WINOS_TEST_STATIC_ASSERT(MapSizePointerOffset, offsetof(GET_MEMORY_MAP_CALL, MemoryMapSize) == 8);
WINOS_TEST_STATIC_ASSERT(MapBufferPointerOffset, offsetof(GET_MEMORY_MAP_CALL, MemoryMap) == 16);
WINOS_TEST_STATIC_ASSERT(MapKeyPointerOffset, offsetof(GET_MEMORY_MAP_CALL, MapKey) == 24);
WINOS_TEST_STATIC_ASSERT(MapDescriptorSizePointerOffset, offsetof(GET_MEMORY_MAP_CALL, DescriptorSize) == 32);
WINOS_TEST_STATIC_ASSERT(MapVersionPointerOffset, offsetof(GET_MEMORY_MAP_CALL, DescriptorVersion) == 40);
WINOS_TEST_STATIC_ASSERT(MapCallSiteOffset, offsetof(GET_MEMORY_MAP_CALL, CallSiteRsp) == 48);
WINOS_TEST_STATIC_ASSERT(MapStatusOffset, offsetof(GET_MEMORY_MAP_CALL, Status) == 56);
WINOS_TEST_STATIC_ASSERT(MapMaskOffset, offsetof(GET_MEMORY_MAP_CALL, SentinelMask) == 64);

WINOS_TEST_STATIC_ASSERT(ResultsOuterMaskOffset, offsetof(ALT_STACK_TEST_RESULTS, OuterSentinelMask) == 0);
WINOS_TEST_STATIC_ASSERT(ResultsWorkerCallSiteOffset, offsetof(ALT_STACK_TEST_RESULTS, WorkerCallSiteRsp) == 24);
WINOS_TEST_STATIC_ASSERT(ResultsMapBufferOffset, offsetof(ALT_STACK_TEST_RESULTS, MapBuffer) == 72);

extern EFI_STATUS EFIAPI CallAllocatePagesChecked(ALLOCATE_PAGES_CALL* Call);
extern EFI_STATUS EFIAPI CallGetMemoryMapChecked(GET_MEMORY_MAP_CALL* Call);
extern EFI_STATUS EFIAPI RunOnOwnedStack(
    ALT_STACK_TEST_CONTEXT* Context,
    UINT64 StackTop,
    ALT_STACK_TEST_RESULTS* Results,
    ALT_STACK_WORKER Worker);

static VOID ZeroBytes(VOID* Buffer, UINTN Size)
{
    volatile UINT8* bytes = (volatile UINT8*)Buffer;
    while (Size != 0)
    {
        *bytes++ = 0;
        --Size;
    }
}

static BOOLEAN IsCallAreaInsideStack(
    UINT64 CallSiteRsp,
    UINT64 RequiredBytes,
    UINT64 StackBase,
    UINT64 StackTop)
{
    if ((CallSiteRsp & 0xFULL) != 0 ||
        StackBase > (~(UINT64)0) - sizeof(UINT64) ||
        CallSiteRsp < StackBase + sizeof(UINT64) ||
        CallSiteRsp > StackTop ||
        RequiredBytes > StackTop - CallSiteRsp)
    {
        return FALSE;
    }

    return TRUE;
}

static EFI_STATUS EFIAPI StackWorker(
    ALT_STACK_TEST_CONTEXT* Context,
    ALT_STACK_TEST_RESULTS* Results)
{
    if (Context == NULL || Results == NULL)
    {
        return EFI_INVALID_PARAMETER;
    }

    volatile UINT8 stack_probe = 0;
    Results->StackProbeAddress = (UINT64)(UINTN)&stack_probe;

    if (Context->BootServices == NULL ||
        Results->StackProbeAddress < Context->StackBase ||
        Results->StackProbeAddress >= Context->StackTop)
    {
        return EFI_ABORTED;
    }

    UINTN map_size = 0;
    UINTN map_key = 0;
    UINTN descriptor_size = 0;
    UINT32 descriptor_version = 0;

    GET_MEMORY_MAP_CALL sizing_call;
    ZeroBytes(&sizing_call, sizeof(sizing_call));
    sizing_call.Function = Context->BootServices->GetMemoryMap;
    sizing_call.MemoryMapSize = &map_size;
    sizing_call.MemoryMap = NULL;
    sizing_call.MapKey = &map_key;
    sizing_call.DescriptorSize = &descriptor_size;
    sizing_call.DescriptorVersion = &descriptor_version;

    const EFI_STATUS sizing_return_status =
        CallGetMemoryMapChecked(&sizing_call);
    Results->MapSizingCallSiteRsp = sizing_call.CallSiteRsp;
    Results->MapSizingSentinelMask = sizing_call.SentinelMask;
    Results->MapSizingStatus = sizing_call.Status;
    Results->MapSize = map_size;
    Results->DescriptorSize = descriptor_size;
    Results->DescriptorVersion = descriptor_version;
    Results->MapKey = map_key;

    if (sizing_return_status != sizing_call.Status ||
        sizing_call.Status != EFI_BUFFER_TOO_SMALL ||
        descriptor_size < sizeof(EFI_MEMORY_DESCRIPTOR) ||
        descriptor_version != 1U ||
        map_size == 0 ||
        Results->MapSizingSentinelMask != SENTINEL_MASK_ALL ||
        !IsCallAreaInsideStack(
            sizing_call.CallSiteRsp, 0x38,
            Context->StackBase, Context->StackTop))
    {
        return EFI_ABORTED;
    }

    const UINTN sizing_descriptor_size = descriptor_size;
    const UINT32 sizing_descriptor_version = descriptor_version;
    const UINTN max_uintn = ~(UINTN)0;
    if (descriptor_size > (max_uintn - map_size) / MEMORY_MAP_DESCRIPTOR_SLACK)
    {
        return EFI_OUT_OF_RESOURCES;
    }

    UINTN capacity = map_size +
        descriptor_size * MEMORY_MAP_DESCRIPTOR_SLACK;
    if (capacity > max_uintn - MEMORY_MAP_BYTE_SLACK)
    {
        return EFI_OUT_OF_RESOURCES;
    }
    capacity += MEMORY_MAP_BYTE_SLACK;

    if (capacity > max_uintn - (EFI_PAGE_SIZE - 1))
    {
        return EFI_OUT_OF_RESOURCES;
    }

    const UINTN map_pages = (capacity + EFI_PAGE_SIZE - 1) / EFI_PAGE_SIZE;
    if (map_pages == 0)
    {
        return EFI_OUT_OF_RESOURCES;
    }

    EFI_PHYSICAL_ADDRESS map_buffer = 0;
    ALLOCATE_PAGES_CALL allocate_call;
    ZeroBytes(&allocate_call, sizeof(allocate_call));
    allocate_call.Function = Context->BootServices->AllocatePages;
    allocate_call.Type = AllocateAnyPages;
    allocate_call.MemoryType = EfiLoaderData;
    allocate_call.Pages = map_pages;
    allocate_call.Memory = &map_buffer;

    const EFI_STATUS allocate_return_status =
        CallAllocatePagesChecked(&allocate_call);
    Results->AllocateCallSiteRsp = allocate_call.CallSiteRsp;
    Results->AllocateSentinelMask = allocate_call.SentinelMask;
    Results->AllocateStatus = allocate_call.Status;
    Results->MapBuffer = map_buffer;
    Results->MapBufferPages = map_pages;

    if (allocate_return_status != allocate_call.Status ||
        allocate_call.Status != EFI_SUCCESS ||
        map_buffer == 0 ||
        Results->AllocateSentinelMask != SENTINEL_MASK_ALL ||
        !IsCallAreaInsideStack(
            allocate_call.CallSiteRsp, 0x28,
            Context->StackBase, Context->StackTop))
    {
        return EFI_ABORTED;
    }

    map_size = capacity;
    GET_MEMORY_MAP_CALL final_call;
    ZeroBytes(&final_call, sizeof(final_call));
    final_call.Function = Context->BootServices->GetMemoryMap;
    final_call.MemoryMapSize = &map_size;
    final_call.MemoryMap = (EFI_MEMORY_DESCRIPTOR*)(UINTN)map_buffer;
    final_call.MapKey = &map_key;
    final_call.DescriptorSize = &descriptor_size;
    final_call.DescriptorVersion = &descriptor_version;

    const EFI_STATUS final_return_status =
        CallGetMemoryMapChecked(&final_call);
    Results->MapFinalCallSiteRsp = final_call.CallSiteRsp;
    Results->MapFinalSentinelMask = final_call.SentinelMask;
    Results->MapFinalStatus = final_call.Status;
    Results->MapSize = map_size;
    Results->DescriptorSize = descriptor_size;
    Results->DescriptorVersion = descriptor_version;
    Results->MapKey = map_key;

    if (final_return_status != final_call.Status ||
        final_call.Status != EFI_SUCCESS ||
        descriptor_version != sizing_descriptor_version ||
        descriptor_size != sizing_descriptor_size ||
        descriptor_version != 1U ||
        descriptor_size < sizeof(EFI_MEMORY_DESCRIPTOR) ||
        map_size > capacity ||
        Results->MapFinalSentinelMask != SENTINEL_MASK_ALL ||
        !IsCallAreaInsideStack(
            final_call.CallSiteRsp, 0x38,
            Context->StackBase, Context->StackTop))
    {
        return EFI_ABORTED;
    }

    return EFI_SUCCESS;
}

static VOID Output(EFI_SYSTEM_TABLE* SystemTable, CONST CHAR16* Message)
{
    if (SystemTable != NULL && SystemTable->ConOut != NULL &&
        SystemTable->ConOut->OutputString != NULL)
    {
        SystemTable->ConOut->OutputString(SystemTable->ConOut, (CHAR16*)Message);
    }
}

static VOID OutputHex(
    EFI_SYSTEM_TABLE* SystemTable,
    CONST CHAR16* Label,
    UINT64 Value)
{
    static CONST CHAR16 digits[] = L"0123456789ABCDEF";
    CHAR16 text[21];

    Output(SystemTable, Label);
    text[0] = L'0';
    text[1] = L'x';
    for (UINTN i = 0; i < 16; ++i)
    {
        const UINTN shift = (15U - i) * 4U;
        text[2 + i] = digits[(Value >> shift) & 0xFULL];
    }
    text[18] = L'\r';
    text[19] = L'\n';
    text[20] = L'\0';
    Output(SystemTable, text);
}

static VOID OutputDiagnostics(
    EFI_SYSTEM_TABLE* SystemTable,
    const ALT_STACK_TEST_RESULTS* Results)
{
    OutputHex(SystemTable, L"Stack base: ", Results->StackBase);
    OutputHex(SystemTable, L"Stack top: ", Results->StackTop);
    OutputHex(SystemTable, L"Worker call-site RSP: ", Results->WorkerCallSiteRsp);
    OutputHex(SystemTable, L"AllocatePages call-site RSP: ", Results->AllocateCallSiteRsp);
    OutputHex(SystemTable, L"GetMemoryMap sizing call-site RSP: ", Results->MapSizingCallSiteRsp);
    OutputHex(SystemTable, L"GetMemoryMap final call-site RSP: ", Results->MapFinalCallSiteRsp);
    OutputHex(SystemTable, L"Worker stack probe: ", Results->StackProbeAddress);
    OutputHex(SystemTable, L"Map size: ", Results->MapSize);
    OutputHex(SystemTable, L"Descriptor size: ", Results->DescriptorSize);
    OutputHex(SystemTable, L"Descriptor version: ", Results->DescriptorVersion);
    OutputHex(SystemTable, L"Map buffer: ", Results->MapBuffer);
    OutputHex(SystemTable, L"Map buffer pages: ", Results->MapBufferPages);
    OutputHex(SystemTable, L"AllocatePages status: ", Results->AllocateStatus);
    OutputHex(SystemTable, L"GetMemoryMap sizing status: ", Results->MapSizingStatus);
    OutputHex(SystemTable, L"GetMemoryMap final status: ", Results->MapFinalStatus);
    OutputHex(SystemTable, L"Outer sentinel mask: ", Results->OuterSentinelMask);
    OutputHex(SystemTable, L"AllocatePages sentinel mask: ", Results->AllocateSentinelMask);
    OutputHex(SystemTable, L"GetMemoryMap sizing sentinel mask: ", Results->MapSizingSentinelMask);
    OutputHex(SystemTable, L"GetMemoryMap final sentinel mask: ", Results->MapFinalSentinelMask);
}

/* This isolated test has no EDK2 library constructors or module glue. The PE loader
 * enters this function directly; all firmware services come from SystemTable. */
EFI_STATUS EFIAPI EfiMain(
    EFI_HANDLE ImageHandle,
    EFI_SYSTEM_TABLE* SystemTable)
{
    (void)ImageHandle;

    if (SystemTable == NULL || SystemTable->BootServices == NULL)
    {
        return EFI_INVALID_PARAMETER;
    }

    EFI_BOOT_SERVICES* boot_services = SystemTable->BootServices;
    Output(SystemTable, L"WinOS isolated x64 stack trampoline test\r\n");

    EFI_PHYSICAL_ADDRESS stack_base = 0;
    EFI_STATUS status = boot_services->AllocatePages(
        AllocateAnyPages,
        EfiLoaderData,
        TEST_STACK_PAGES,
        &stack_base);

    if (EFI_ERROR(status) || stack_base == 0)
    {
        Output(SystemTable, L"FAIL: could not allocate owned test stack\r\n");
        return EFI_OUT_OF_RESOURCES;
    }

    if (stack_base > (~(UINT64)0) - TEST_STACK_BYTES)
    {
        (void)boot_services->FreePages(stack_base, TEST_STACK_PAGES);
        Output(SystemTable, L"FAIL: owned test stack range overflow\r\n");
        return EFI_INVALID_PARAMETER;
    }

    ALT_STACK_TEST_CONTEXT context;
    ZeroBytes(&context, sizeof(context));
    context.BootServices = boot_services;
    context.StackBase = stack_base;
    context.StackTop = stack_base + TEST_STACK_BYTES;

    ALT_STACK_TEST_RESULTS results;
    ZeroBytes(&results, sizeof(results));
    results.StackBase = context.StackBase;
    results.StackTop = context.StackTop;

    status = RunOnOwnedStack(
        &context,
        context.StackTop,
        &results,
        StackWorker);

    BOOLEAN passed =
        status == EFI_SUCCESS &&
        results.OuterSentinelMask == SENTINEL_MASK_ALL &&
        results.AllocateSentinelMask == SENTINEL_MASK_ALL &&
        results.MapSizingSentinelMask == SENTINEL_MASK_ALL &&
        results.MapFinalSentinelMask == SENTINEL_MASK_ALL &&
        IsCallAreaInsideStack(
            results.WorkerCallSiteRsp, 0x40,
            context.StackBase, context.StackTop) &&
        IsCallAreaInsideStack(
            results.AllocateCallSiteRsp, 0x28,
            context.StackBase, context.StackTop) &&
        IsCallAreaInsideStack(
            results.MapSizingCallSiteRsp, 0x38,
            context.StackBase, context.StackTop) &&
        IsCallAreaInsideStack(
            results.MapFinalCallSiteRsp, 0x38,
            context.StackBase, context.StackTop) &&
        results.StackProbeAddress >= context.StackBase &&
        results.StackProbeAddress < context.StackTop;

    if (results.MapBuffer != 0 && results.MapBufferPages != 0)
    {
        EFI_STATUS free_map_status = boot_services->FreePages(
            results.MapBuffer, results.MapBufferPages);
        if (EFI_ERROR(free_map_status))
        {
            passed = FALSE;
        }
    }

    EFI_STATUS free_stack_status = boot_services->FreePages(
        stack_base, TEST_STACK_PAGES);
    if (EFI_ERROR(free_stack_status))
    {
        passed = FALSE;
    }

    OutputDiagnostics(SystemTable, &results);

    if (!passed)
    {
        Output(SystemTable, L"FAIL: stack, ABI, register, or memory-map check\r\n");
        return EFI_ABORTED;
    }

    Output(SystemTable, L"PASS: switched-stack AllocatePages and GetMemoryMap\r\n");
    Output(SystemTable, L"PASS: 16-byte call-site alignment and shadow space\r\n");
    Output(SystemTable, L"PASS: RBX/RBP/RDI/RSI/R12-R15 preserved\r\n");
    Output(SystemTable, L"PASS: 256 KiB owned stack remained active for firmware calls\r\n");
    return EFI_SUCCESS;
}

#undef WINOS_TEST_STATIC_ASSERT
