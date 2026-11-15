; ============================================================
; AgentOS context switch + new-task trampoline
; ============================================================
BITS 32

section .text

; ------------------------------------------------------------
; void switch_context(uint32_t *old_esp, uint32_t new_esp)
;
;   [esp+4] = &prev->esp
;   [esp+8] =  next->esp
;
; Saved frame layout (low -> high):
;   eflags, edi, esi, ebx, ebp, return address
; ------------------------------------------------------------
global switch_context
switch_context:
    mov eax, [esp + 4]
    mov edx, [esp + 8]

    push ebp
    push ebx
    push esi
    push edi
    pushfd

    mov [eax], esp      ; save outgoing stack pointer
    mov esp, edx        ; switch to incoming stack

    popfd
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret

; ------------------------------------------------------------
; First-run trampoline: entered via the seeded return address.
; ------------------------------------------------------------
global task_entry_trampoline
extern task_start_current

task_entry_trampoline:
    call task_start_current
.hang:
    hlt
    jmp .hang
