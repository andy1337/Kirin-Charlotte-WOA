#include <Library/MemoryMapLib.h>

// BKY-W20N (MatePad Air 2024, Kirin T90). Evidence: artifacts/memory-evidence
// .json (66 reserved-memory nodes) and the captured device tree.
//
// RAM: the 0xD0000000..0xD4260000 window sits inside the reserved-memory-free
// gap 0xCA380000..0xE0000000 of the first 3.5 GiB bank, away from the 0x80000000
// bootloader staging area seen with the stock initrd. It must stay in sync with
// KirinPkg.dsc.inc and KirinPkg/BootShim/BootShim.S.
//
// MMIO: GIC, USB, storage/display and the narrowly scoped touch diagnostic
// banks. Mapping touch resources does not start a controller or claim IRQs.
STATIC
EFI_MEMORY_REGION_DESCRIPTOR
gMemoryDescriptor[] = {
  // Name, Address, Length, HobOption, ResourceType, ResourceAttribute, MemoryType, ArmAttribute
#include "FullMemory.inc"

  // Firmware RAM (first DDR bank, 0x00000000 + 0xE0000000)
  {"UEFI FD",        0xD0000000, 0x00200000, AddMem, SYS_MEM, SYS_MEM_CAP, BsData, WRITE_BACK},
  {"DXE Heap",       0xD0200000, 0x04000000, AddMem, SYS_MEM, SYS_MEM_CAP, Conv,   WRITE_BACK},
  {"UEFI Stack",     0xD4200000, 0x00040000, AddMem, SYS_MEM, SYS_MEM_CAP, BsData, WRITE_BACK},
  {"Entry Evidence", 0xD4240000, 0x00001000, AddMem, SYS_MEM, SYS_MEM_CAP, Reserv, WRITE_BACK},
  {"Log Ring",       0xD4250000, 0x00010000, AddMem, SYS_MEM, SYS_MEM_CAP, Reserv, WRITE_BACK},

  // Kernel ramoops console zone (DT pstore-mem +0x60000). The firmware mirrors
  // its log here so the next Linux boot collects the evidence after a crash.
  {"PStore Console", 0x2FCA0000, 0x00080000, AddMem, SYS_MEM, SYS_MEM_CAP, Reserv, WRITE_BACK},
  // Existing vendor RAM log, inside fka-mem no-map reservation. Preserve its
  // current/previous streams and append only if the header is validated.
  {"Bootloader Log", 0x10900000, 0x00040000, AddMem, SYS_MEM, SYS_MEM_CAP, Reserv, UNCACHED_UNBUFFERED},

  // v28 DM scene0: physical logo reservation, uncompressed 2800x1840 ABGR.
  // Reserved normal uncached RAM. Avoid generic SEC framebuffer-clear aliases.
  {"BKY Scanout",    0x34380000, 0x013A8000, AddMem, SYS_MEM, SYS_MEM_CAP, Reserv, UNCACHED_UNBUFFERED},

  // v36 observed loader-owned UTRL RAM; reserve, read only, never allocate/clear.
  {"HUFS Loader UTRL", 0x4AFA1000, 0x00001000, AddMem, SYS_MEM, SYS_MEM_CAP, Reserv, UNCACHED_UNBUFFERED},

  // Captured HUFS host resource0; read-only diagnostic only, no DMA ownership.
  {"HUFS Host", 0xFA500000, 0x00080000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},

  // GIC v3: distributor 0xFF000000, redistributors 0xFF040000 (12 x 0x20000)
  {"GICD",           0xFF000000, 0x00010000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"GICR",           0xFF040000, 0x00180000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},

  // Captured watchdog0 DT aperture. Diagnostic reads only, no reset/clock writes.
  {"AP WDT",         0xFF4E1000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},

  // v56 read-only inherited touch snapshot; DT SPI3, GPIO5/6/11, mux,
  // peripheral hardware lock. SCTRL clock status uses USB SYSCTRL below.
  {"Touch SPI3",     0xFB21F000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"Touch Pinmux",   0xFB228000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"Touch CS GPIO",  0xFB22A000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"Touch IRQ GPIO", 0xFB22E000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"Touch Reset",    0xEFB06000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"Touch Bus Lock", 0xFF7CB000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},

  // USB bring-up banks (BkyUsbRegLib allowlist, captured DT)
  {"USB MISC",       0xEFA02000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"USB COMBO",      0xEFA40000, 0x00008000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"USB HSDT1",      0xEFB02000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"USB2 EYE",       0xEFAB0000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"DWC3",           0xEFC00000, 0x00100000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"SPMI",           0xFB210000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"USB SYSCTRL",    0xFB21B000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"SYSQIC",         0xFB913000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"PMC",            0xFFB81000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"MAIN CRG",       0xFFB85000, 0x00010000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"RADIO HSDT0 CRG", 0xEE262000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"RADIO PCIE PLL",  0xEE263000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"RADIO PCIE TCU",  0xEE200000, 0x00060000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"RADIO PCIE TBU",  0xEE080000, 0x00002000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"RADIO HSDT0 SCTRL",0xEE264000,0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"RADIO PCIE0 PHY", 0xEE0A0000, 0x00003000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"RADIO PCIE0 APB", 0xEE0A3000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"RADIO PCIE0 DBI", 0xF8000000, 0x00400000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"RADIO PCIE0 CFG", 0xF8400000, 0x00002000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"RADIO EP BAR0",   0xF8800000, 0x00800000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"RADIO EP IATU",   0xF9000000, 0x00004000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"RADIO WLAN PAD",  0xFB229000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"RADIO IOC MUX",  0xFF800000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"RADIO PINCTRL",  0xFF801000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"RADIO GPIO1",    0xFF806000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"RADIO UART4",    0xFF881000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE}
};

VOID
GetMemoryMap (
  OUT EFI_MEMORY_REGION_DESCRIPTOR **MemoryDescriptor,
  OUT UINT8                         *MemoryDescriptorCount)
{
  // Pass Data
  *MemoryDescriptor      = gMemoryDescriptor;
  *MemoryDescriptorCount = ARRAY_SIZE (gMemoryDescriptor);
}
