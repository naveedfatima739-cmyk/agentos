; ============================================================
; AgentOS interrupt stubs
;   32 CPU exceptions + 16 hardware IRQs, all funnel into
;   a single C handler: isr_handler(registers_t *r)
; ============================================================
BITS 32

extern isr_handler

section .text

; ---- Exceptions without an error code: push dummy 0 ----
%macro ISR_NOERRCODE 1
global isr%1
isr%1:
    push dword 0
    push dword %1
    jmp isr_common_stub
%endmacro

; ---- Exceptions where the CPU already pushed an error code ----
%macro ISR_ERRCODE 1
global isr%1
isr%1:
    push dword %1
    jmp isr_common_stub
%endmacro

%assign i 0
%rep 32
    %if i == 8 || i == 10 || i == 11 || i == 12 || i == 13 || i == 14 || i == 17 || i == 21 || i == 29 || i == 30
        ISR_ERRCODE i
    %else
        ISR_NOERRCODE i
    %endif
%assign i i+1
%endrep

; ---- Hardware IRQs 0..15 -> vectors 32..47 ----
%macro IRQ 1
global irq%1
irq%1:
    push dword 0
    push dword (%1 + 32)
    jmp isr_common_stub
%endmacro

%assign i 0
%rep 16
    IRQ i
%assign i i+1
%endrep

; ---- Local APIC timer on APs (vector 0x40) ----
global smp_timer_stub
smp_timer_stub:
    push dword 0
    push dword 0x40
    jmp isr_common_stub

; ---- Syscall gate (int 0x80) ----
global syscall_stub
syscall_stub:
    push dword 0
    push dword 0x80
    jmp isr_common_stub

; ---- Common trampoline ----
isr_common_stub:
    pusha                    ; edi..eax (8 regs)

    mov ax, ds
    push eax                 ; save data segment (low 16 bits)

    mov ax, 0x10             ; kernel data selector
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    push esp                 ; registers_t *r
    call isr_handler
    add esp, 4

    pop eax                  ; restore data segment
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    popa
    add esp, 8               ; drop int_no + err_code
    iret

; ---- Stub address tables (consumed by idt.c) ----
section .data
global isr_stub_table
isr_stub_table:
%assign i 0
%rep 32
    dd isr%+i
%assign i i+1
%endrep

global irq_stub_table
irq_stub_table:
%assign i 0
%rep 16
    dd irq%+i
%assign i i+1
%endrep
