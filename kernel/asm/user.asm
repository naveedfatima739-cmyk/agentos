; ============================================================
; AgentOS — enter ring3
;   void user_enter(uint32_t entry, uint32_t stack, uint32_t arg)
; ============================================================
BITS 32

section .text
global user_enter

user_enter:
    mov ecx, [esp + 4]     ; user entry VA
    mov edx, [esp + 8]     ; user stack VA
    mov eax, [esp + 12]    ; argument -> EAX in ring3

    mov bx, 0x23           ; ring3 data selector
    mov ds, bx
    mov es, bx
    mov fs, bx
    mov gs, bx

    push dword 0x23        ; SS
    push edx               ; ESP
    push dword 0x202       ; EFLAGS: IF=1
    push dword 0x1B        ; CS (ring3 code)
    push ecx               ; EIP
    iret

.hang:
    cli
    hlt
    jmp .hang
