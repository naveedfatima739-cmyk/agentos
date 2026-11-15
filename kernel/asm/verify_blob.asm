BITS 32
section .verify_blob

global verify_blob

; Filled at sign time with: magic(8) || n(256) || e(4) || sig(256) || zeros
verify_blob:
    incbin "build/verify.bin"
