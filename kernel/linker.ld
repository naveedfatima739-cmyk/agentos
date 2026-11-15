/* AgentOS linker script — 32-bit, load at 1 MiB */
ENTRY(_start)

SECTIONS
{
    . = 1M;

    /* PROGBITS only before .verify_blob, so the in-memory image and the
     * file are byte-identical over [__image_start, __verify_blob_start). */
    __image_start = .;

    .text :
    {
        *(.multiboot)
        *(.text)
    }

    .rodata :
    {
        *(.rodata*)
    }

    /* Static, link-time constant data lives here (ISR/IRQ stub tables);
     * all mutable kernel state is in zeroed .bss. The image-integrity and
     * signed-boot regions span [__image_start, __verify_blob_start) and are
     * only valid because this section's contents never change at run time. */
    __data_start = .;

    .data :
    {
        *(.data)
    }

    __data_end = .;

    /* Signed-image blob appended last: holding the RSA signature over
     * everything before this section. 4096 bytes, filled at sign time. */
    .verify_blob :
    {
        __verify_blob_start = .;
        KEEP(*(.verify_blob))
        . = ALIGN(4K);
        __verify_blob_end = .;
    }

    .bss :
    {
        __bss_start = .;
        *(COMMON)
        *(.bss)
        __bss_end = .;
    }
}
