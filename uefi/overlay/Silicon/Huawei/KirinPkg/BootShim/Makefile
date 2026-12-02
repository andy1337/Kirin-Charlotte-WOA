# BKY BootShim build. Constants must match Platforms/Huawei/bkyPkg/bky.dsc
# (KirinPkg.dsc.inc) and the FD_BASE/FD_SIZE passed to the platform build.
ARCH              = arm64
TARGET            = aarch64-linux-gnu
CC                = $(TARGET)-gcc
LD                = $(TARGET)-ld
OBJCOPY           = $(TARGET)-objcopy
CAPTURE_ENTRY     = ../Boot/CaptureEntry.S
FD_BASE          ?= 0xD0000000
FD_SIZE          ?= 0x200000
EVIDENCE_BASE    ?= 0xD4240000
DEFS              = -DFD_BASE=$(FD_BASE) -DFD_SIZE=$(FD_SIZE) -DEVIDENCE_BASE=$(EVIDENCE_BASE)

all: BootShim.elf BootShim.bin

BootShim.bin: BootShim.elf
	$(OBJCOPY) -O binary $< $@

BootShim.elf: BootShim.S EarlyLog.S $(CAPTURE_ENTRY)
	$(CC) $(DEFS) -c BootShim.S -o BootShim.o
	$(LD) -Ttext=0x0 -n -e _Head --build-id=none BootShim.o -o $@

clean:
	rm -f BootShim.o CaptureEntry.o BootShim.elf BootShim.bin

.PHONY: all clean
