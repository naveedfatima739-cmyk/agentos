; ============================================================
; AgentOS AP bootstrap trampoline.
;
; Flat binary, copied to physical 0x00007000 before the SIPI. QEMU starts
; an application processor in real mode at CS:IP = 0700:0000 (SIPI vector
; 0x07), so this code is the AP's first instruction. It enables A20, loads
; a private flat GDT, enters 32-bit protected mode, turns paging on with
; the kernel page directory, loads the kernel IDT, installs its own TSS,
; and calls smp_ap_main().
;
; The trampoline has its own 4-entry GDT because the BSP's GDT lives above
; 1 MiB and is not safely reachable from real mode. Entries 1/2 mirror the
; kernel's flat ring0 code/data selectors (0x08/0x10), entry 3 is a TSS
; (0x18) whose base the BSP patches before sending the SIPI.
;
; Patch offsets — keep in sync with kernel/smp.c:
;   0x0218  8-byte TSS descriptor (base patched by BSP)
;   0x0230  kernel page directory physical address
;   0x0234  this AP's stack top
;   0x0238  address of smp_ap_main()
;   0x023C  address of the kernel's 6-byte IDT pointer
; ============================================================
BITS 16
org 0x7000

ap_trampoline_start:
    cli
    cld
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x6FF0              ; below the trampoline page

    ; Enable A20 through the keyboard controller port (idempotent).
    in  al, 0x92
    or  al, 0x02
    out 0x92, al

    lgdt [ap_gdt_ptr]

    mov eax, cr0
    or  eax, 0x00000001
    mov cr0, eax
    jmp dword 0x0008:ap_pmode

BITS 32
ap_pmode:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax

    mov eax, dword [0x7230]     ; kernel page directory
    mov cr3, eax
    mov eax, cr0
    or  eax, 0x80000000         ; CR0.PG
    mov cr0, eax

    mov eax, dword [0x723C]     ; &idtp
    lidt [eax]

    mov ax, 0x18                ; per-CPU TSS
    ltr ax

    mov esp, dword [0x7234]
    call dword [0x7238]         ; smp_ap_main()

ap_hang:
    hlt
    jmp ap_hang

ap_code_end:
    times (0x0200 - (ap_code_end - ap_trampoline_start)) db 0

ap_gdt:
    dq 0x0000000000000000       ; 0x00 null
    dq 0x00CF9A000000FFFF       ; 0x08 flat ring0 code
    dq 0x00CF92000000FFFF       ; 0x10 flat ring0 data
ap_tss_desc:
    dq 0x0000890000000067       ; 0x18 32-bit TSS, base patched by BSP
ap_gdt_end:

    times (0x0220 - ($ - ap_trampoline_start)) db 0
ap_gdt_ptr:
    dw ap_gdt_end - ap_gdt - 1
    dd 0x00007200

    times (0x0230 - ($ - ap_trampoline_start)) db 0
ap_patch_pd:    dd 0
ap_patch_stack: dd 0
ap_patch_entry: dd 0
ap_patch_idtp:  dd 0

    times (0x1000 - ($ - ap_trampoline_start)) db 0
