OPTION CASEMAP:NONE

.code

PUBLIC WinOSAltEnterTransitionStack

; EFI_STATUS EFIAPI WinOSAltEnterTransitionStack(
;   UINT64 StackTop, RCX
;   WINOS_ALT_STACK_ENTRY Entry, RDX
;   VOID* Context, R8
;   UINT64* OldFirmwareStackPointerOut, R9)
;
; Reversible stack transition for the isolated EFI-Alt checkpoint.
; Save the firmware RSP both to persistent producer storage and in a private
; slot on the transition stack. The private slot is outside the 32-byte
; outgoing shadow area and survives the continuation call.
;
; The 64-byte frame preserves 16-byte call-site alignment, provides the
; required 32-byte shadow area, and reserves storage at [rsp+30h]. The
; continuation observes RSP == 8 mod 16. After it returns, restore the exact
; firmware RSP and return its EFI_STATUS to UefiMain. The continuation is C
; code and must not unwind across this assembly boundary.

WinOSAltEnterTransitionStack PROC
    test    rcx, rcx
    jz      WinOSAltTransitionFatal
    test    rdx, rdx
    jz      WinOSAltTransitionFatal
    test    r9, r9
    jz      WinOSAltTransitionFatal

    mov     qword ptr [r9], rsp
    mov     r10, rsp
    mov     r11, rdx
    mov     rax, r8

    mov     rsp, rcx
    and     rsp, -16
    sub     rsp, 40h
    mov     qword ptr [rsp+30h], r10

    mov     rcx, rax
    call    r11

    mov     r10, qword ptr [rsp+30h]
    mov     rsp, r10
    ret

WinOSAltTransitionFatal:
    cli
    hlt
    jmp     short WinOSAltTransitionFatal
WinOSAltEnterTransitionStack ENDP

END
