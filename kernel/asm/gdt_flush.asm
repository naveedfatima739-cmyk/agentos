; ============================================================
; AgentOS — load the GDT and reload all segment selectors
; ============================================================
BITS 32

global gdt_flush

section .text
gdt_flush:
    mov eax, [esp + 4]     ; pointer to gdt_ptr
    lgdt [eax]

    mov ax, 0x10           ; data selector (index 2, ring0)
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax

    jmp 0x08:.reload_cs    ; far jump to reload CS with code selector
.reload_cs:
    ret
