.code

extern KeyboardHandler : proc
extern MouseHandler : proc
extern ExceptionDispatch : proc

; Load the packed 10-byte IDTR. Interrupt enabling is controlled by the caller.
public LoadIDT
LoadIDT proc
    lidt fword ptr [rcx]
    ret
LoadIDT endp

; CPU exceptions enter with a normalized stack:
;   [RSP + 0] = vector number
;   [RSP + 8] = error code (zero when the CPU did not push one)
; The common entry saves all general-purpose registers and passes a pointer
; to the normalized frame to ExceptionDispatch. IRETQ is used only when the
; dispatcher verifies an explicitly armed expected page fault.
EXCEPTION_SAVE_REGS macro
    push rax
    push rcx
    push rdx
    push rbx
    push rbp
    push rsi
    push rdi
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
endm


public ExceptionISR0
ExceptionISR0 proc
    push 0 ; Synthetic error code
    push 0 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR0 endp

public ExceptionISR1
ExceptionISR1 proc
    push 0 ; Synthetic error code
    push 1 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR1 endp

public ExceptionISR2
ExceptionISR2 proc
    push 0 ; Synthetic error code
    push 2 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR2 endp

public ExceptionISR3
ExceptionISR3 proc
    push 0 ; Synthetic error code
    push 3 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR3 endp

public ExceptionISR4
ExceptionISR4 proc
    push 0 ; Synthetic error code
    push 4 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR4 endp

public ExceptionISR5
ExceptionISR5 proc
    push 0 ; Synthetic error code
    push 5 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR5 endp

public ExceptionISR6
ExceptionISR6 proc
    push 0 ; Synthetic error code
    push 6 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR6 endp

public ExceptionISR7
ExceptionISR7 proc
    push 0 ; Synthetic error code
    push 7 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR7 endp

public ExceptionISR8
ExceptionISR8 proc
    push 8 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR8 endp

public ExceptionISR9
ExceptionISR9 proc
    push 0 ; Synthetic error code
    push 9 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR9 endp

public ExceptionISR10
ExceptionISR10 proc
    push 10 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR10 endp

public ExceptionISR11
ExceptionISR11 proc
    push 11 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR11 endp

public ExceptionISR12
ExceptionISR12 proc
    push 12 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR12 endp

public ExceptionISR13
ExceptionISR13 proc
    push 13 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR13 endp

public ExceptionISR14
ExceptionISR14 proc
    push 14 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR14 endp

public ExceptionISR15
ExceptionISR15 proc
    push 0 ; Synthetic error code
    push 15 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR15 endp

public ExceptionISR16
ExceptionISR16 proc
    push 0 ; Synthetic error code
    push 16 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR16 endp

public ExceptionISR17
ExceptionISR17 proc
    push 17 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR17 endp

public ExceptionISR18
ExceptionISR18 proc
    push 0 ; Synthetic error code
    push 18 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR18 endp

public ExceptionISR19
ExceptionISR19 proc
    push 0 ; Synthetic error code
    push 19 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR19 endp

public ExceptionISR20
ExceptionISR20 proc
    push 0 ; Synthetic error code
    push 20 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR20 endp

public ExceptionISR21
ExceptionISR21 proc
    push 21 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR21 endp

public ExceptionISR22
ExceptionISR22 proc
    push 0 ; Synthetic error code
    push 22 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR22 endp

public ExceptionISR23
ExceptionISR23 proc
    push 0 ; Synthetic error code
    push 23 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR23 endp

public ExceptionISR24
ExceptionISR24 proc
    push 0 ; Synthetic error code
    push 24 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR24 endp

public ExceptionISR25
ExceptionISR25 proc
    push 0 ; Synthetic error code
    push 25 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR25 endp

public ExceptionISR26
ExceptionISR26 proc
    push 0 ; Synthetic error code
    push 26 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR26 endp

public ExceptionISR27
ExceptionISR27 proc
    push 0 ; Synthetic error code
    push 27 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR27 endp

public ExceptionISR28
ExceptionISR28 proc
    push 0 ; Synthetic error code
    push 28 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR28 endp

public ExceptionISR29
ExceptionISR29 proc
    push 29 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR29 endp

public ExceptionISR30
ExceptionISR30 proc
    push 30 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR30 endp

public ExceptionISR31
ExceptionISR31 proc
    push 0 ; Synthetic error code
    push 31 ; Exception vector
    jmp ExceptionCommonEntry
ExceptionISR31 endp

; Common exception entry. Stack layout matches ExceptionContext in IDT.h.
ExceptionCommonEntry proc
    cli
    EXCEPTION_SAVE_REGS

    ; Keep the frame pointer in a nonvolatile register saved in the frame.
    mov r12, rsp

    ; The x64 ABI requires DF clear on function entry. The original
    ; RFLAGS remains preserved in the hardware exception frame.
    cld

    ; Align the call stack and reserve the Windows x64 shadow space.
    and rsp, -16
    sub rsp, 32
    mov rcx, r12
    call ExceptionDispatch
    test al, al
    jz ExceptionHaltLoop

    ; Only an explicitly armed, verified test page fault may resume.
    mov rsp, r12
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdi
    pop rsi
    pop rbp
    pop rbx
    pop rdx
    pop rcx
    pop rax
    add rsp, 16 ; Discard normalized vector and error code.
    iretq

ExceptionHaltLoop:
    cli
    hlt
    jmp ExceptionHaltLoop
ExceptionCommonEntry endp

; Controlled permission-fault probes. The recovery procedures are selected
; only by the armed expected-page-fault dispatcher.
public TriggerWriteProtectionFault
TriggerWriteProtectionFault proc
    mov byte ptr [rcx], 0A5h
    jmp WriteProtectionFaultRecovery
TriggerWriteProtectionFault endp

public WriteProtectionFaultRecovery
WriteProtectionFaultRecovery proc
    ret
WriteProtectionFaultRecovery endp

public TriggerNxExecutionFault
TriggerNxExecutionFault proc
    call rcx
    jmp NxExecutionFaultRecovery
TriggerNxExecutionFault endp

public NxExecutionFaultRecovery
NxExecutionFaultRecovery proc
    ret
NxExecutionFaultRecovery endp

; --- EXISTING EXTERNAL IRQ STUBS (unchanged behavior) ---
SAVE_REGS macro
    push rax
    push rcx
    push rdx
    push r8
    push r9
    push r10
    push r11
endm

RESTORE_REGS macro
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdx
    pop rcx
    pop rax
endm

; ISR 33 - Keyboard (IRQ 1)
public isr33
isr33 proc
    SAVE_REGS
    sub rsp, 32
    call KeyboardHandler
    add rsp, 32
    mov al, 20h
    out 20h, al
    RESTORE_REGS
    iretq
isr33 endp

; ISR 44 - Mouse (IRQ 12)
public isr44
isr44 proc
    SAVE_REGS
    sub rsp, 32
    call MouseHandler
    add rsp, 32
    mov al, 20h
    out 0A0h, al
    out 20h, al
    RESTORE_REGS
    iretq
isr44 endp

end
