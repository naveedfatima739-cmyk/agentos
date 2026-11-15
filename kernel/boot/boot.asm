; ============================================================
; AgentOS boot entry (Multiboot 1)
; Loaded by QEMU -kernel / GRUB at 1 MiB
; ============================================================
BITS 32

; ---- Multiboot header (must be in first 8 KiB) ----
section .multiboot
align 4
    dd 0x1BADB002          ; magic
    dd 0x00000003          ; flags: page align + memory info
    dd -(0x1BADB002 + 3)   ; checksum

; ---- Entry point ----
section .text
global _start
extern kernel_main
extern __bss_start
extern __bss_end

_start:
    cli

    ; ---- zero .bss (C guarantees static storage starts zeroed) ----
    mov edi, __bss_start
    mov ecx, __bss_end
    sub ecx, edi
    xor eax, eax
    rep stosb

    mov esp, stack_top     ; own stack
    mov ebp, esp

    call kernel_main       ; never returns

.hang:
    hlt
    jmp .hang

; ---- Stack ----
section .bss
align 16
stack_bottom:
    resb 16384             ; 16 KiB stack
stack_top:
