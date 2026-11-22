# AgentOS kernel build (run inside WSL Ubuntu)
CC      := gcc
AS      := nasm
LD      := ld

SELFTEST  ?= 0
CRASHTEST ?= 0
TAMPER    ?= 0
CRYPTOTEST ?= 0
INTERACTIVE ?= 0

CFLAGS  := -m32 -std=gnu11 -ffreestanding -fno-pie -fno-stack-protector \
           -fno-builtin -mno-sse -mno-mmx -Wall -Wextra -O2 -I. \
           -DAGENTOS_SELFTEST=$(SELFTEST) -DAGENTOS_CRASH_TEST=$(CRASHTEST) -DAGENTOS_TAMPER=$(TAMPER) -DAGENTOS_CRYPTO_TEST=$(CRYPTOTEST) -DAGENTOS_SHELL=$(INTERACTIVE) -c
ASFLAGS := -f elf32
LDFLAGS := -m elf_i386 -T linker.ld -nostdlib

BUILD    := build
TARGET   := $(BUILD)/kernel.elf
DISK     := $(BUILD)/disk.img
USER_BIN := $(BUILD)/agent.bin

C_SOURCES   := $(wildcard *.c) kernel/kernel.c
# These two are built explicitly below: the trampoline is a flat binary,
# and its ELF wrapper must wait for that binary before incbin.
ASM_SOURCES := $(filter-out boot/ap_trampoline.asm asm/ap_trampoline_blob.asm,$(wildcard boot/*.asm asm/*.asm))

C_OBJECTS   := $(patsubst %.c,$(BUILD)/%.o,$(notdir $(C_SOURCES)))
ASM_OBJECTS := $(patsubst %.asm,$(BUILD)/%.o,$(notdir $(ASM_SOURCES)))
TRAMP_BIN   := $(BUILD)/ap_trampoline.bin
TRAMP_OBJ   := $(BUILD)/ap_trampoline_blob.o
OBJECTS     := $(ASM_OBJECTS) $(C_OBJECTS) $(TRAMP_OBJ)

all: $(TARGET)

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: %.c | $(BUILD)
	$(CC) $(CFLAGS) $< -o $@

$(BUILD)/%.o: kernel/%.c | $(BUILD)
	$(CC) $(CFLAGS) $< -o $@

$(BUILD)/%.o: boot/%.asm | $(BUILD)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD)/%.o: asm/%.asm | $(BUILD)
	$(AS) $(ASFLAGS) $< -o $@

# Flat ring3 test image, linked at its user virtual address.
# -O0 keeps NASM multi-pass jump sizing stable for this small blob.
$(USER_BIN): user/agent.asm | $(BUILD)
	$(AS) -O0 -f bin $< -o $@

# AP trampoline: flat binary copied to physical 0x7000, wrapped in an ELF
# object so C can reference the bytes (and patch offsets) at run time.
$(TRAMP_BIN): boot/ap_trampoline.asm | $(BUILD)
	$(AS) -f bin $< -o $@

$(TRAMP_OBJ): asm/ap_trampoline_blob.asm $(TRAMP_BIN) | $(BUILD)
	$(AS) $(ASFLAGS) $< -o $@

# Signed-image blob — MUST exist before link, and must rebuild when updated.
$(BUILD)/verify.bin: | $(BUILD)
	@if [ ! -f $(BUILD)/verify.bin ]; then dd if=/dev/zero of=$(BUILD)/verify.bin bs=4096 count=1 >/dev/null; fi

$(BUILD)/verify_blob.o: asm/verify_blob.asm $(BUILD)/verify.bin | $(BUILD)
	$(AS) $(ASFLAGS) $< -o $@

# The blob is embedded into the kernel; depend on the generated binary.
$(BUILD)/user_blob.o: asm/user_blob.asm $(USER_BIN) | $(BUILD)
	$(AS) $(ASFLAGS) $< -o $@

$(TARGET): $(OBJECTS) linker.ld
	$(LD) $(LDFLAGS) -o $@ $(OBJECTS)

run: $(TARGET)
	qemu-system-x86_64 -kernel $(TARGET) -display none -serial stdio -no-reboot -m 128M

# Signed-boot: two-pass build. Pass 1 produces an image with a zeroed blob;
# the signer fills build/verify.bin; pass 2 re-links with the real signature.
# Pass 2 is triggered automatically by the `sign` target.
sign:
	@mkdir -p $(BUILD)
	@# Pass 1: zeroed blob
	dd if=/dev/zero of=$(BUILD)/verify.bin bs=4096 count=1 >/dev/null 2>&1
	$(MAKE) $(TARGET) SELFTEST=$(SELFTEST) CRASHTEST=$(CRASHTEST) TAMPER=$(TAMPER) CRYPTOTEST=$(CRYPTOTEST) INTERACTIVE=$(INTERACTIVE)
	@# Sign the image excluding the blob region
	python3 ../tools/sign_image.py $(TARGET) $(BUILD)/verify.bin
	@# Pass 2: relink with the real signature embedded
	$(MAKE) $(TARGET) SELFTEST=$(SELFTEST) CRASHTEST=$(CRASHTEST) TAMPER=$(TAMPER) CRYPTOTEST=$(CRYPTOTEST) INTERACTIVE=$(INTERACTIVE)
	@echo "signed image ready: $(TARGET)"

run-signed: sign
	qemu-system-x86_64 -kernel $(TARGET) -display none -serial stdio -no-reboot -m 128M

# SMP: boot with two CPUs. The console `smp` command shows per-CPU state.
run-smp: $(TARGET)
	qemu-system-x86_64 -smp 2 -kernel $(TARGET) -display none -serial stdio -no-reboot -m 128M

# Headless SMP regression: 2 CPUs online, both taking LAPIC timer IRQs.
verify-smp: $(TARGET)
	bash ../tools/verify_smp.sh

run-vga: $(TARGET)
	qemu-system-x86_64 -kernel $(TARGET) -no-reboot -m 128M

# 16 MiB raw disk for MyFS (persists across runs until 'make clean')
$(DISK):
	qemu-img create -f raw $(DISK) 16M

disk: $(DISK)

run-disk: $(TARGET) $(DISK)
	qemu-system-x86_64 -kernel $(TARGET) -drive file=$(DISK),format=raw,if=ide \
		-display none -serial stdio -no-reboot -m 128M

run-disk-vga: $(TARGET) $(DISK)
	qemu-system-x86_64 -kernel $(TARGET) -drive file=$(DISK),format=raw,if=ide \
		-no-reboot -m 128M

# Full headless regression matrix (normal boot / SELFTEST / TAMPER / CRYPTOTEST
# / interactive FIFO). Run inside WSL Ubuntu: bash ../tools/verify_all.sh
verify:
	bash ../tools/verify_all.sh

clean:
	rm -rf $(BUILD)

.PHONY: all run run-vga run-smp verify-smp disk run-disk run-disk-vga verify sign run-signed clean
