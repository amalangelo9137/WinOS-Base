OPTION CASEMAP:NONE

.code

PUBLIC WinOSAltEnterTransitionStack

; VOID EFIAPI WinOSAltEnterTransitionStack(
;   UINT64 StackTop, RCX
;   WINOS_ALT_STACK_ENTRY Entry, RDX
;   VOID* Context, R8
;   UINT64* OldFirmwareStackPointerOut, R9)
;
; One-way transition used after the producer has allocated and validated its
; owned stack. The old RSP is saved to persistent producer storage before the
; switch. No instruction after the switch references the old stack.
;
; The new stack top is page-aligned by the allocator. Align defensively, then
; reserve exactly the 32-byte Microsoft x64 shadow area. RSP is 16-byte
; aligned immediately before CALL; the callee observes RSP == 8 mod 16.
;
; This is deliberately not an unwind boundary. The continuation must not
; throw, unwind, or return. A return is treated as a fatal producer error.

WinOSAltEnterTransitionStack PROC
    test    rcx, rcx
    jz      WinOSAltTransitionFatal
    test    rdx, rdx
    jz      WinOSAltTransitionFatal
    test    r9, r9
    jz      WinOSAltTransitionFatal

    mov     qword ptr [r9], rsp

    mov     r10, rcx
    mov     r11, rdx
    mov     rax, r8

    mov     rsp, r10
    and     rsp, -16
    sub     rsp, 20h

    mov     rcx, rax
    call    r11

WinOSAltTransitionReturned:
WinOSAltTransitionFatal:
    cli
    hlt
    jmp     short WinOSAltTransitionFatal
WinOSAltEnterTransitionStack ENDP

END
