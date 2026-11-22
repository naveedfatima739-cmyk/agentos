; Wrap the flat AP trampoline so C can copy it to physical 0x7000.
BITS 32
section .rodata

global ap_trampoline_start
global ap_trampoline_end

ap_trampoline_start:
    incbin "build/ap_trampoline.bin"
ap_trampoline_end:
