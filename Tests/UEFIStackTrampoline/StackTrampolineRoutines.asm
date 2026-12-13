OPTION CASEMAP:NONE

.code

PUBLIC RunOnOwnedStack
PUBLIC CallAllocatePagesChecked
PUBLIC CallGetMemoryMapChecked

; Sentinel values are deliberately distinct so a single damaged nonvolatile
; register can be identified by the corresponding result bit.
SENT_RBX EQU 1111222233334444h
SENT_RBP EQU 2222333344445555h
SENT_RDI EQU 3333444455556666h
SENT_RSI EQU 4444555566667777h
SENT_R12 EQU 5555666677778888h
SENT_R13 EQU 6666777788889999h
SENT_R14 EQU 777788889999AAAAh
SENT_R15 EQU 88889999AAAABBBBh

; EFI_STATUS EFIAPI RunOnOwnedStack(
;   Context RCX, StackTop RDX, Results R8, Worker R9)
;
; Test-only trampoline: it switches to an allocated stack, invokes Worker,
; verifies the nonvolatile-register sentinels, then restores the firmware
; stack so UefiMain can report and free the allocations. It is intentionally
; not an exception/unwind boundary; no exception or stack unwind may cross
; the switched-stack interval.
RunOnOwnedStack PROC
    push    rbp
    push    rbx
    push    rdi
    push    rsi
    push    r12
    push    r13
    push    r14
    push    r15

    mov     rax, rsp
    mov     rsp, rdx
    and     rsp, -16
    sub     rsp, 40h

    mov     qword ptr [rsp+20h], rax
    mov     qword ptr [rsp+28h], rcx
    mov     qword ptr [rsp+30h], r8
    mov     qword ptr [rsp+38h], r9

    mov     r10, qword ptr [rsp+30h]
    mov     qword ptr [r10+18h], rsp

    mov     rbx, SENT_RBX
    mov     rbp, SENT_RBP
    mov     rdi, SENT_RDI
    mov     rsi, SENT_RSI
    mov     r12, SENT_R12
    mov     r13, SENT_R13
    mov     r14, SENT_R14
    mov     r15, SENT_R15

    mov     rcx, qword ptr [rsp+28h]
    mov     rdx, qword ptr [rsp+30h]
    mov     rax, qword ptr [rsp+38h]
    call    rax

    mov     r10, rax
    xor     r11d, r11d

    mov     rax, SENT_RBX
    cmp     rbx, rax
    jne     short outer_rbp
    or      r11d, 01h
outer_rbp:
    mov     rax, SENT_RBP
    cmp     rbp, rax
    jne     short outer_rdi
    or      r11d, 02h
outer_rdi:
    mov     rax, SENT_RDI
    cmp     rdi, rax
    jne     short outer_rsi
    or      r11d, 04h
outer_rsi:
    mov     rax, SENT_RSI
    cmp     rsi, rax
    jne     short outer_r12
    or      r11d, 08h
outer_r12:
    mov     rax, SENT_R12
    cmp     r12, rax
    jne     short outer_r13
    or      r11d, 10h
outer_r13:
    mov     rax, SENT_R13
    cmp     r13, rax
    jne     short outer_r14
    or      r11d, 20h
outer_r14:
    mov     rax, SENT_R14
    cmp     r14, rax
    jne     short outer_r15
    or      r11d, 40h
outer_r15:
    mov     rax, SENT_R15
    cmp     r15, rax
    jne     short outer_store
    or      r11d, 80h
outer_store:
    mov     rax, qword ptr [rsp+30h]
    mov     dword ptr [rax], r11d

    mov     rax, qword ptr [rsp+20h]
    mov     rsp, rax

    pop     r15
    pop     r14
    pop     r13
    pop     r12
    pop     rsi
    pop     rdi
    pop     rbx
    pop     rbp

    mov     rax, r10
    ret
RunOnOwnedStack ENDP

; EFI_STATUS EFIAPI CallAllocatePagesChecked(ALLOCATE_PAGES_CALL* Call)
;
; ALLOCATE_PAGES_CALL offsets:
; Function 0, Type 8, MemoryType 12, Pages 16, Memory 24,
; CallSiteRsp 32, Status 40, SentinelMask 48.
; Entry RSP is 8 mod 16. Eight saved nonvolatile registers retain that
; alignment; SUB 28h makes caller RSP 16-byte aligned before CALL.
; The 28h frame is 32-byte shadow space plus the saved context pointer.
CallAllocatePagesChecked PROC FRAME
    push    rbp
    .pushreg rbp
    push    rbx
    .pushreg rbx
    push    rdi
    .pushreg rdi
    push    rsi
    .pushreg rsi
    push    r12
    .pushreg r12
    push    r13
    .pushreg r13
    push    r14
    .pushreg r14
    push    r15
    .pushreg r15
    sub     rsp, 28h
    .allocstack 28h
    .endprolog

    mov     qword ptr [rsp+20h], rcx
    mov     r10, qword ptr [rsp+20h]
    mov     qword ptr [r10+20h], rsp

    mov     rax, qword ptr [r10]
    mov     ecx, dword ptr [r10+08h]
    mov     edx, dword ptr [r10+0Ch]
    mov     r8, qword ptr [r10+10h]
    mov     r9, qword ptr [r10+18h]

    mov     rbx, SENT_RBX
    mov     rbp, SENT_RBP
    mov     rdi, SENT_RDI
    mov     rsi, SENT_RSI
    mov     r12, SENT_R12
    mov     r13, SENT_R13
    mov     r14, SENT_R14
    mov     r15, SENT_R15

    call    rax

    mov     r10, qword ptr [rsp+20h]
    mov     qword ptr [r10+28h], rax
    xor     r11d, r11d

    mov     rax, SENT_RBX
    cmp     rbx, rax
    jne     short alloc_rbp
    or      r11d, 01h
alloc_rbp:
    mov     rax, SENT_RBP
    cmp     rbp, rax
    jne     short alloc_rdi
    or      r11d, 02h
alloc_rdi:
    mov     rax, SENT_RDI
    cmp     rdi, rax
    jne     short alloc_rsi
    or      r11d, 04h
alloc_rsi:
    mov     rax, SENT_RSI
    cmp     rsi, rax
    jne     short alloc_r12
    or      r11d, 08h
alloc_r12:
    mov     rax, SENT_R12
    cmp     r12, rax
    jne     short alloc_r13
    or      r11d, 10h
alloc_r13:
    mov     rax, SENT_R13
    cmp     r13, rax
    jne     short alloc_r14
    or      r11d, 20h
alloc_r14:
    mov     rax, SENT_R14
    cmp     r14, rax
    jne     short alloc_r15
    or      r11d, 40h
alloc_r15:
    mov     rax, SENT_R15
    cmp     r15, rax
    jne     short alloc_store
    or      r11d, 80h
alloc_store:
    mov     dword ptr [r10+30h], r11d
    mov     rax, qword ptr [r10+28h]

    add     rsp, 28h
    pop     r15
    pop     r14
    pop     r13
    pop     r12
    pop     rsi
    pop     rdi
    pop     rbx
    pop     rbp
    ret
CallAllocatePagesChecked ENDP

; EFI_STATUS EFIAPI CallGetMemoryMapChecked(GET_MEMORY_MAP_CALL* Call)
;
; GET_MEMORY_MAP_CALL offsets:
; Function 0, MemoryMapSize 8, MemoryMap 16, MapKey 24,
; DescriptorSize 32, DescriptorVersion 40, CallSiteRsp 48,
; Status 56, SentinelMask 64.
;
; The fifth EFI argument (DescriptorVersion) is placed at caller RSP+20h.
; Entry RSP is 8 mod 16. Eight saved nonvolatile registers retain that
; alignment; SUB 38h makes caller RSP 16-byte aligned before CALL.
; The 38h frame contains 32-byte shadow space, the fifth argument, and
; local context/function-pointer slots. The callee sees entry RSP == 8 mod 16.
CallGetMemoryMapChecked PROC FRAME
    push    rbp
    .pushreg rbp
    push    rbx
    .pushreg rbx
    push    rdi
    .pushreg rdi
    push    rsi
    .pushreg rsi
    push    r12
    .pushreg r12
    push    r13
    .pushreg r13
    push    r14
    .pushreg r14
    push    r15
    .pushreg r15
    sub     rsp, 38h
    .allocstack 38h
    .endprolog

    mov     qword ptr [rsp+28h], rcx
    mov     r10, qword ptr [rsp+28h]
    mov     qword ptr [r10+30h], rsp

    mov     rax, qword ptr [r10+28h]
    mov     qword ptr [rsp+20h], rax
    mov     rax, qword ptr [r10]
    mov     rcx, qword ptr [r10+08h]
    mov     rdx, qword ptr [r10+10h]
    mov     r8, qword ptr [r10+18h]
    mov     r9, qword ptr [r10+20h]
    mov     qword ptr [rsp+30h], rax

    mov     rbx, SENT_RBX
    mov     rbp, SENT_RBP
    mov     rdi, SENT_RDI
    mov     rsi, SENT_RSI
    mov     r12, SENT_R12
    mov     r13, SENT_R13
    mov     r14, SENT_R14
    mov     r15, SENT_R15

    call    qword ptr [rsp+30h]

    mov     r10, qword ptr [rsp+28h]
    mov     qword ptr [r10+38h], rax
    xor     r11d, r11d

    mov     rax, SENT_RBX
    cmp     rbx, rax
    jne     short map_rbp
    or      r11d, 01h
map_rbp:
    mov     rax, SENT_RBP
    cmp     rbp, rax
    jne     short map_rdi
    or      r11d, 02h
map_rdi:
    mov     rax, SENT_RDI
    cmp     rdi, rax
    jne     short map_rsi
    or      r11d, 04h
map_rsi:
    mov     rax, SENT_RSI
    cmp     rsi, rax
    jne     short map_r12
    or      r11d, 08h
map_r12:
    mov     rax, SENT_R12
    cmp     r12, rax
    jne     short map_r13
    or      r11d, 10h
map_r13:
    mov     rax, SENT_R13
    cmp     r13, rax
    jne     short map_r14
    or      r11d, 20h
map_r14:
    mov     rax, SENT_R14
    cmp     r14, rax
    jne     short map_r15
    or      r11d, 40h
map_r15:
    mov     rax, SENT_R15
    cmp     r15, rax
    jne     short map_store
    or      r11d, 80h
map_store:
    mov     dword ptr [r10+40h], r11d
    mov     rax, qword ptr [r10+38h]

    add     rsp, 38h
    pop     r15
    pop     r14
    pop     r13
    pop     r12
    pop     rsi
    pop     rdi
    pop     rbx
    pop     rbp
    ret
CallGetMemoryMapChecked ENDP

END
