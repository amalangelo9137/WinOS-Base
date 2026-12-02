OPTION CASEMAP:NONE

EXTERN KernelMainV2:PROC

.code

; RCX = WINOS_BOOT_INFO*
; RDX = exclusive top of the dedicated kernel stack
; Never returns. Establishes Windows x64 call alignment and shadow space.
WinOSX64EnterKernelStack PROC
    mov     rax, rcx
    mov     rsp, rdx
    and     rsp, -16
    sub     rsp, 20h
    mov     rcx, rax
    call    KernelMainV2

WinOSX64StackHalt:
    cli
    hlt
    jmp     WinOSX64StackHalt
WinOSX64EnterKernelStack ENDP

END
