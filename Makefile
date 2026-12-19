


VERSION := 1.0
ISO     := previx_V$(VERSION).iso
BUILD   := build

CC      := gcc
LD      := ld
OBJCOPY := objcopy
NASM    := nasm
GENISO  := genisoimage
PYTHON  := python3
QEMU    ?= qemu-system-x86_64

EFI_CC      := x86_64-w64-mingw32-gcc
EFI_CFLAGS  := -ffreestanding -fno-builtin -fno-stack-protector -mno-red-zone \
               -mno-mmx -mno-sse -mno-sse2 -mno-stack-arg-probe \
               -fno-asynchronous-unwind-tables -fno-unwind-tables -O2 \
               -Wall -Wextra -nostdlib -Wl,--subsystem,10 -e efi_main

OVMF_CODE ?= /usr/share/OVMF/OVMF_CODE_4M.fd
OVMF_VARS ?= /usr/share/OVMF/OVMF_VARS_4M.fd

CFLAGS  := -std=gnu11 -O2 -g0 \
           -ffreestanding -fno-builtin -fno-stack-protector \
           -fno-pic -fno-pie -mcmodel=small -mno-red-zone -mno-mmx -mno-sse -mno-sse2 \
           -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-exceptions \
           -Wall -Wextra -Wno-unused-parameter -Wno-unused-variable -Wno-unused-but-set-variable \
           -I kernel/include -I $(BUILD)
LDFLAGS := -m elf_x86_64 -T kernel/linker.ld -nostdlib -z max-page-size=0x1000 --no-warn-rwx-segments

ASM_SRC := kernel/entry.asm kernel/interrupts.asm kernel/switch.asm
C_SRC   := $(sort $(wildcard kernel/src/*.c))
OBJS    := $(patsubst kernel/%.asm,$(BUILD)/%.o,$(ASM_SRC)) \
           $(patsubst kernel/src/%.c,$(BUILD)/%.o,$(C_SRC))

.PHONY: all iso clean run run-uefi check

all: $(ISO)

$(BUILD):
	mkdir -p $(BUILD) iso_root

$(BUILD)/%.o: kernel/%.asm | $(BUILD)
	$(NASM) -f elf64 $< -o $@

$(BUILD)/%.o: kernel/src/%.c $(BUILD)/embed_blobs.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/kernel.elf: $(OBJS) kernel/linker.ld
	$(LD) $(LDFLAGS) -o $@ $(OBJS)

$(BUILD)/kernel.bin: $(BUILD)/kernel.elf
	$(OBJCOPY) -O binary $< $@

$(BUILD)/stage1.bin: boot/stage1.asm | $(BUILD)
	$(NASM) -f bin $< -o $@
	@test $$(stat -c%s $@) -eq 512 || (echo "stage1 is not 512 bytes"; exit 1)

$(BUILD)/stage2.bin: boot/stage2.asm | $(BUILD)
	$(NASM) -f bin $< -o $@
	@test $$(stat -c%s $@) -le 1536 || (echo "stage2 is larger than 1536 bytes"; exit 1)

$(BUILD)/bootx64.efi: uefi/bootx64.c | $(BUILD)
	$(EFI_CC) $(EFI_CFLAGS) -o $@ $<

$(BUILD)/embed_blobs.h: $(BUILD)/stage1.bin $(BUILD)/stage2.bin $(BUILD)/bootx64.efi scripts/embed.py
	$(PYTHON) scripts/embed.py $@ stage1=$(BUILD)/stage1.bin stage2=$(BUILD)/stage2.bin bootx64=$(BUILD)/bootx64.efi

$(BUILD)/boot.img: $(BUILD)/stage1.bin $(BUILD)/stage2.bin $(BUILD)/kernel.bin scripts/mkimage.py
	$(PYTHON) scripts/mkimage.py $(BUILD)/stage1.bin $(BUILD)/stage2.bin $(BUILD)/kernel.bin $@

$(BUILD)/efi.img: $(BUILD)/bootx64.efi $(BUILD)/kernel.bin scripts/mkefiimg.py
	$(PYTHON) scripts/mkefiimg.py $(BUILD)/bootx64.efi $(BUILD)/kernel.bin $@

$(ISO): $(BUILD)/boot.img $(BUILD)/efi.img $(BUILD)/bootx64.efi $(BUILD)/kernel.bin
	rm -rf iso_root
	mkdir -p iso_root/EFI/BOOT iso_root/PrefixOS
	cp $(BUILD)/boot.img iso_root/boot.img
	cp $(BUILD)/efi.img iso_root/efi.img
	cp $(BUILD)/bootx64.efi iso_root/EFI/BOOT/BOOTX64.EFI
	cp $(BUILD)/kernel.bin iso_root/PrefixOS/kernel.bin
	$(GENISO) -quiet -R -J -V PREFIXOS_V1_0 -A "PrefixOS $(VERSION)" \
		-b boot.img -c boot.cat -no-emul-boot -boot-load-size 4 -boot-info-table \
		-eltorito-alt-boot -e efi.img -no-emul-boot \
		-o $@ iso_root
	@echo "Built $@ ($$(stat -c%s $@) bytes)"

iso: $(ISO)

run: $(ISO)
	$(QEMU) -cdrom $(ISO) -m 256M -boot d -nic user,model=rtl8139

run-uefi: $(ISO)
	cp $(OVMF_VARS) $(BUILD)/ovmf_vars.fd
	$(QEMU) -machine q35 -m 256M -nic user,model=rtl8139 \
		-drive if=pflash,format=raw,readonly=on,file=$(OVMF_CODE) \
		-drive if=pflash,format=raw,file=$(BUILD)/ovmf_vars.fd \
		-cdrom $(ISO) -boot d

clean:
	rm -rf $(BUILD) iso_root $(ISO)

check: $(BUILD)/kernel.bin $(BUILD)/boot.img $(BUILD)/efi.img
	@echo "kernel.bin: $$(stat -c%s $(BUILD)/kernel.bin) bytes"
	@echo "stage1:     $$(stat -c%s $(BUILD)/stage1.bin) bytes"
	@echo "stage2:     $$(stat -c%s $(BUILD)/stage2.bin) bytes"
	@echo "boot.img:   $$(stat -c%s $(BUILD)/boot.img) bytes"
	@echo "efi.img:    $$(stat -c%s $(BUILD)/efi.img) bytes"
	@echo "bootx64:    $$(stat -c%s $(BUILD)/bootx64.efi) bytes"
	@isoinfo -d -i $(ISO) 2>/dev/null | grep -i "El Torito" || true
