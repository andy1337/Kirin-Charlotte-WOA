// SPDX-License-Identifier: BSD-2-Clause-Patent
// v80: read clock controls only. Do not touch gated PCIe/UART banks, change
// power/reset, enumerate PCIe, consume UART FIFOs, or enable DMA here.
// Proven addresses: connectivity-v80/running.dts, clk-char-cs.c and the
// UART reset-controller-reg property. These are AP clock-provider banks.
#ifndef BKY_RADIO_PROBE_H
#define BKY_RADIO_PROBE_H
#include "pcie-jun-apb.h"
#include "pcie-jun-fnpll.h"
#include "pcie-jun-kphy.h"
#include "pcie-jun-link.h"
#include "pcie-jun-smmu-probe.h"
#include "pcie-jun-dma-probe.h"
#include <Library/BkyFfaLib.h>

STATIC UINT32
BkyRadioClockRead (CONST CHAR8 *Name, UINTN Address)
{
  UINT32 Value;
  DEBUG ((DEBUG_WARN, "BKY RADIO v80 read begin: %a address=%lx\n", Name, (UINT64)Address));
  Value = MmioRead32 (Address);
  DEBUG ((DEBUG_WARN, "BKY RADIO v80 read end: %a value=%08x\n", Name, Value));
  return Value;
}

STATIC VOID
BkyRadioProbe (VOID)
{
  UINT32 UartGate, UartReset, PcieGate;
  DEBUG ((DEBUG_WARN, "BKY RADIO v80 clock snapshot begin; no hardware writes\n"));
  UartGate = BkyRadioClockRead ("UART4_GATE", 0xFFB85028);
  UartReset = BkyRadioClockRead ("UART4_RESET", 0xFFB85080);
  BkyRadioClockRead ("UARTH_MUX", 0xFFB850AC);
  BkyRadioClockRead ("UARTH_DIV", 0xFFB850B0);
  BkyRadioClockRead ("UARTH_PARENT_GATE", 0xFFB850F4);
  BkyRadioClockRead ("HSDT0_GATE0", 0xEE262008);
  PcieGate = BkyRadioClockRead ("PCIE0_GATE1", 0xEE262018);
  DEBUG ((DEBUG_WARN,
    "BKY RADIO v80 leaf conditions: uart4_gate=%u uart4_out_of_reset=%u pcie0_apb=%u pcie0_aclk=%u\n",
    (UartGate & BIT14) != 0, (UartReset & BIT14) == 0,
    (PcieGate & (BIT3 | BIT4)) == (BIT3 | BIT4), (PcieGate & BIT5) != 0));
  DEBUG ((DEBUG_WARN, "BKY RADIO v80 snapshot complete; radio banks unaccessed, no Windows radio claim\n"));
}

STATIC unsigned int
BkyRadioApbRead (VOID *Context, unsigned int Address)
{
  (VOID)Context;
  return BkyRadioClockRead ("PCIE0_APB_V81", Address);
}

STATIC VOID
BkyRadioApbWrite (VOID *Context, unsigned int Address, unsigned int Value)
{
  (VOID)Context;
  ASSERT (Address == 0xEE262010 || Address == 0xEE262014 ||
          Address == 0xEE262060 || Address == 0xEE262064);
  DEBUG ((DEBUG_WARN, "BKY RADIO v81 write begin: address=%x value=%08x\n", Address, Value));
  MmioWrite32 (Address, Value);
  DEBUG ((DEBUG_WARN, "BKY RADIO v81 write complete\n"));
}

STATIC VOID
BkyRadioApbDelay (VOID *Context, unsigned int Microseconds)
{
  (VOID)Context;
  MicroSecondDelay (Microseconds);
}

STATIC VOID
BkyRadioApbProbe (VOID)
{
  struct bky_pcie_apb_io Io = {NULL, BkyRadioApbRead, BkyRadioApbWrite, BkyRadioApbDelay};
  struct bky_pcie_apb_result Result;
  INTN Status;
  DEBUG ((DEBUG_WARN, "BKY RADIO v81 APB-only probe begin; link/DMA/EP untouched\n"));
  Status = bky_pcie_apb_probe (&Io, &Result);
  DEBUG ((DEBUG_WARN,
    "BKY RADIO v81 APB result=%d reads=%u restored=%u gate=%08x/%08x reset=%08x/%08x\n",
    Status, Result.controller_reads, Result.restored, Result.gate_before,
    Result.gate_after, Result.reset_before, Result.reset_after));
}
STATIC unsigned int BkyRadioFnpllRead (VOID *Context, unsigned int Address)
{
  (VOID)Context;
  return MmioRead32 (Address);
}
STATIC VOID BkyRadioFnpllWrite (VOID *Context, unsigned int Address, unsigned int Value)
{
  BOOLEAN Allowed = Address == 0xEE262010 || Address == 0xEE262014 ||
    Address == 0xEE262060 || Address == 0xEE262064 ||
    Address == 0xEE262190 || Address == 0xEE262194;
  (VOID)Context;
  for (UINTN I = 0; I < ARRAY_SIZE (bky_fnpll_config); I++)
    if (Address == 0xEE263000 + bky_fnpll_config[I][0]) Allowed = TRUE;
  ASSERT (Allowed);
  MmioWrite32 (Address, Value);
}
STATIC VOID BkyRadioFnpllProbe (VOID)
{
  struct bky_pcie_apb_io Io = {NULL, BkyRadioFnpllRead, BkyRadioFnpllWrite, BkyRadioApbDelay};
  struct bky_fnpll_result R;
  INTN Status;
  DEBUG ((DEBUG_WARN, "BKY RADIO v91 FNPLL cold probe begin; native 100MHz sequence and initial PHY reads\n"));
  Status = bky_pcie_fnpll_probe (&Io, &R);
  DEBUG ((DEBUG_WARN, "BKY RADIO v91 FNPLL result=%d locked=%u lock-us=%u status=%08x configured=%u restored=%u mismatches=%u\n",
    Status, R.locked, R.lock_us, R.lock_status, R.configured, R.restored, R.restore_mismatches));
  DEBUG ((DEBUG_WARN, "BKY RADIO v91 FNPLL resources gate=%08x/%08x reset=%08x/%08x ctrl=%08x/%08x fcw=%08x/%08x PHY-apb=%08x/%08x PCS=%08x\n",
    R.gate_before, R.gate_after, R.reset_before, R.reset_after, R.control_before, R.control_after,
    R.fcw_before, R.fcw_after, R.phy_apb[0], R.phy_apb[1], R.phy_status));
}
STATIC VOID BkyRadioKphyWrite (VOID *Context, unsigned int Address, unsigned int Value)
{
  BOOLEAN Allowed = Address == 0xEE262300 || Address == 0xFB21B170 ||
    Address == 0xFB21B174 || Address == 0xEE0A2000 || Address == 0xEE0A2004;
  (VOID)Context;
  CONST UINT32 ApbOffsets[] = {0, 0x1C, 0x30, 0x54, 0x58, 0x64};
  for (UINTN I = 0; I < ARRAY_SIZE (ApbOffsets); I++)
    if (Address == 0xEE0A3000 + ApbOffsets[I]) Allowed = TRUE;
  for (UINTN I = 0; I < ARRAY_SIZE (bky_kphy_v1); I++)
    if (Address == 0xEE0A0000 + bky_kphy_v1[I][0]) Allowed = TRUE;
  if (!Allowed) {
    BkyRadioFnpllWrite (Context, Address, Value);
    return;
  }
  DEBUG ((DEBUG_WARN, "BKY RADIO v92 PHY write address=%08x value=%08x\n", Address, Value));
  MmioWrite32 (Address, Value);
}
STATIC VOID BkyRadioKphyProbe (VOID)
{
  struct bky_pcie_apb_io Io = {NULL, BkyRadioFnpllRead, BkyRadioKphyWrite, BkyRadioApbDelay};
  struct bky_fnpll_result Pll;
  struct bky_kphy_result Phy = {0};
  INTN Status;
  DEBUG ((DEBUG_WARN, "BKY RADIO v92 KPHY cold probe begin; endpoint/NoC/DBI/DMA untouched\n"));
  Status = bky_pcie_fnpll_run (&Io, &Pll, bky_pcie_kphy_session, &Phy);
  DEBUG ((DEBUG_WARN, "BKY RADIO v92 KPHY result=%d stage=%u table=%u ready=%u ready-us=%u PCS=%08x PIPE=%08x digital-PLL=%08x\n",
    Status, Phy.stage, Phy.table_writes, Phy.ready, Phy.ready_us, Phy.pcs, Phy.pipe, Phy.pll));
  DEBUG ((DEBUG_WARN, "BKY RADIO v92 restore PHY=%u mismatches=%u PLL=%u gate=%08x/%08x reset=%08x/%08x AUX=%08x/%08x mux=%08x\n",
    Phy.restored, Phy.mismatches, Pll.restored, Phy.gate_before, Phy.gate_after,
    Phy.reset_before, Phy.reset_after, Phy.aux_before, Phy.aux_after, Phy.aux_mux));
}
STATIC unsigned int BkyRadioLinkRead (VOID *Context, unsigned int Address)
{
  UINT32 Value;
  (VOID)Context;
  if ((Address >= 0xF8000000 && Address < 0xF8402000) || Address >= 0xF9000000)
    DEBUG ((DEBUG_WARN, "BKY RADIO v93 PCI read begin=%08x\n", Address));
  Value = MmioRead32 (Address);
  if ((Address >= 0xF8000000 && Address < 0xF8402000) || Address >= 0xF9000000)
    DEBUG ((DEBUG_WARN, "BKY RADIO v93 PCI read end=%08x value=%08x\n", Address, Value));
  return Value;
}
STATIC VOID BkyRadioLinkWrite (VOID *Context, unsigned int Address, unsigned int Value)
{
  CONST UINT32 Addresses[] = {
    0xFFB81380, 0xFF8010B0, 0xFF8000B0, 0xFB229760, 0xFB228760,
    0xFF806004, 0xFF806040, 0xFB22E004, 0xFB22E040,
    0xEE0A3050, 0xEE0A305C, 0xEE0A209C, 0xEE0A1550, 0xEE0A1554,
    0xEE0A1558, 0xEE0A1B44, 0xEE0A1408, 0xEE0A3078,
    0xF8000710, 0xF800080C, 0xF8000018, 0xEE0A301C
  };
  BOOLEAN Allowed = FALSE;
  (VOID)Context;
  if (Address >= 0xF8800000 && Address < 0xF9000000 && !(Address & 3)) {
    MmioWrite32 (Address, Value);
    return;
  }
  for (UINTN I = 0; I < ARRAY_SIZE (Addresses); I++)
    if (Address == Addresses[I]) Allowed = TRUE;
  // The discovered standard PCIe capability's Link Control2 only.
  if (Address >= 0xF8000070 && Address <= 0xF800012C && !(Address & 3)) Allowed = TRUE;
  if (Address >= 0xF8300000 && Address <= 0xF8300018 && !(Address & 3)) Allowed = TRUE;
  if (Address >= 0xF8300200 && Address <= 0xF8300218 && !(Address & 3)) Allowed = TRUE;
  if (Address >= 0xF9000100 && Address <= 0xF9000F18 && !(Address & 3) &&
      ((Address - 0xF9000100) % 0x200) <= 0x18) Allowed = TRUE;
  if (Address >= 0xF8400010 && Address <= 0xF8400024 && !(Address & 3)) Allowed = TRUE;
  if (Address == 0xF8000020 || Address == 0xF8000004 || Address == 0xF8400004) {
    if (Address != 0xF8000020) ASSERT (!(Value & 4));
    Allowed = TRUE;
  }
  if (!Allowed) {BkyRadioKphyWrite (Context, Address, Value); return;}
  DEBUG ((DEBUG_WARN, "BKY RADIO v93 PCI write address=%08x value=%08x\n", Address, Value));
  MmioWrite32 (Address, Value);
}
#include "pcie-hi1105-pio.h"
#include "pcie-hi1105-firmware.h"
STATIC EFI_STATUS BkyRadioReadFile (UINTN Which, VOID **Data, UINTN Expected);
STATIC VOID BkyRadioWifiWrite16 (VOID *Context, unsigned Address, unsigned Value)
{
  unsigned ClDo, Wake, Peripheral, Clock;
  (VOID)Context;
  if (!bky_wifi_translate (0x50002120, 2, &ClDo) ||
      !bky_wifi_translate (0x500022A8, 2, &Wake) ||
      !bky_wifi_translate (0x40040020, 2, &Peripheral) ||
      !bky_wifi_translate (0x40041040, 2, &Clock) ||
      !((Address == ClDo && Value == 0x7700) ||
        (Address == Wake && Value == 0xffff) ||
        (Address == Peripheral && (Value == 0xf || Value == 5)) ||
        (Address == Clock && Value == 0x7f))) {
    ASSERT (FALSE);
    return;
  }
  DEBUG ((DEBUG_WARN, "BKY RADIO v96 Wi-Fi register16 host=%08x value=%04x\n", Address, Value));
  MmioWrite16 (Address, (UINT16)Value);
}
STATIC VOID BkyRadioWifiProgress (VOID *Context, unsigned Stage, unsigned Value)
{
  (VOID)Context;
  BkyServiceInheritedApWatchdog ();
  DEBUG ((DEBUG_WARN, "BKY RADIO v96 Wi-Fi progress stage=%u detail=%08x\n", Stage, Value));
}
STATIC int BkyRadioWifiLoad (CONST struct bky_pcie_apb_io *Io, VOID *Context)
{
  VOID *Itcm = NULL, *Exception = NULL, *Calibration = NULL;
  struct bky_wifi_firmware Fw = {0};
  INTN Result = -70;
  if (EFI_ERROR (BkyRadioReadFile (3, &Itcm, 523304)) ||
      EFI_ERROR (BkyRadioReadFile (4, &Exception, 415696)) ||
      EFI_ERROR (BkyRadioReadFile (2, &Calibration, 2120))) goto Done;
  Fw.itcm = Itcm; Fw.itcm_bytes = 523304;
  Fw.exception = Exception; Fw.exception_bytes = 415696;
  Fw.calibration = Calibration; Fw.calibration_bytes = 2120;
  Fw.write16 = BkyRadioWifiWrite16; Fw.progress = BkyRadioWifiProgress;
  Fw.deferred_wcpu_setup = 1;
  Fw.retain = 1;
  Result = bky_wifi_firmware_run (Io, &Fw, Context);
  DEBUG ((DEBUG_WARN, "BKY RADIO deferred WCPU setup writes=%u result=%d\n",
    ((struct bky_wifi_result *)Context)->deferred_wcpu_setup, (INT32)Result));
Done:
  if (Itcm) FreePool (Itcm);
  if (Exception) FreePool (Exception);
  if (Calibration) FreePool (Calibration);
  DEBUG ((DEBUG_WARN, "BKY RADIO v96 Wi-Fi firmware result=%d\n", Result));
  return Result;
}
struct bky_link_probe {
  struct bky_kphy_result Phy;
  struct bky_link_result Link;
  struct bky_pcie_pio_result Pio;
  struct bky_wifi_result Wifi;
};
STATIC int BkyRadioPioSession (CONST struct bky_pcie_apb_io *Io, VOID *Context)
{
  struct bky_link_probe *R = Context;
  return bky_pcie_pio_run (Io, &R->Pio, BkyRadioWifiLoad, &R->Wifi);
}
STATIC int BkyRadioRegisterAccess (CONST struct bky_pcie_apb_io *Io, VOID *Context)
{
  BKY_FFA_CONTEXT Ffa;
  UINT32 Reply[5] = {0};
  EFI_STATUS Status;
  (VOID)Io; (VOID)Context;
  Status = BkyFfaInitialize (&Ffa, 0x8004); // captured PLATDRV partition, same as USB
  DEBUG ((DEBUG_WARN, "BKY RADIO v94 PCIe platform initialize=%r\n", Status));
  if (EFI_ERROR (Status)) return -41;
  DEBUG ((DEBUG_WARN, "BKY RADIO v94 PCIe register access request begin: fid=C3002702 RC0\n"));
  Status = BkyFfaPcie0Registers (&Ffa, Reply);
  DEBUG ((DEBUG_WARN, "BKY RADIO v94 PCIe register access status=%r error=%d reply=%08x/%08x/%08x/%08x/%08x\n",
    Status, Ffa.LastError, Reply[0], Reply[1], Reply[2], Reply[3], Reply[4]));
  return EFI_ERROR (Status) || Reply[0] != 0 ? -42 : 0;
}
STATIC int BkyRadioLinkSession (CONST struct bky_pcie_apb_io *Io, VOID *Context)
{
  struct bky_link_probe *R = Context;
  return bky_pcie_link_run (Io, &R->Link, BkyRadioRegisterAccess, NULL,
                           BkyRadioPioSession, R);
}
STATIC int BkyRadioLinkPhy (CONST struct bky_pcie_apb_io *Io, VOID *Context)
{
  struct bky_link_probe *R = Context;
  return bky_pcie_kphy_run (Io, &R->Phy, BkyRadioLinkSession, R);
}
STATIC unsigned BkyRadioSmmuRead (VOID *Context, unsigned Address)
{
  (VOID)Context;
  return BkyRadioClockRead ("PCIE0_TCU_V99", Address);
}
STATIC VOID BkyRadioSmmuWrite (VOID *Context, unsigned Address, unsigned Value)
{
  (VOID)Context;
  ASSERT (Address == 0xEE230000);
  DEBUG ((DEBUG_WARN, "BKY RADIO v99 TCU native LP clock request address=%08x value=%08x\n", Address, Value));
  MmioWrite32 (Address, Value);
}
STATIC VOID BkyRadioDmaWrite (VOID *Context, unsigned Address, unsigned Value)
{
  (VOID)Context;
  ASSERT ((Address >= 0xEE200000 && Address < 0xEE240000) ||
    Address == 0xEE080000 || Address == 0xEE264610 || Address == 0xEE264614);
  DEBUG ((DEBUG_WARN,"BKY RADIO v101 DMA-control write=%08x value=%08x\n",Address,Value));
  MmioWrite32 (Address,Value);
}
STATIC VOID BkyRadioDmaWrite64 (VOID *Context, unsigned Address, bky_dma_u64 Value)
{
  (VOID)Context;
  ASSERT (Address == 0xEE200080 || Address == 0xEE200090 || Address == 0xEE2000A0);
  DEBUG ((DEBUG_WARN,"BKY RADIO v101 DMA-control write64=%08x value=%Lx\n",Address,(UINT64)Value));
  MmioWrite64 (Address,(UINT64)Value);
}
STATIC VOID BkyRadioDmaSync (VOID *Context, VOID *Memory, unsigned Bytes)
{
  (VOID)Context;
  WriteBackInvalidateDataCacheRange (Memory,Bytes);MemoryFence ();
}
#include "pcie-hi1105-hcc-probe.h"
STATIC VOID BkyRadioHccWrite (VOID *Context,unsigned Address,unsigned Value)
{
  (VOID)Context;
  ASSERT ((Address>=0xF8800000 && Address<0xF8DA2000) ||
    Address==0xF8000004 || Address==0xF8400004);
  if(Address==0xF8000004 || Address==0xF8400004)
    DEBUG((DEBUG_WARN,"BKY RADIO v103 HCC PCI command=%08x value=%08x\n",Address,Value));
  MmioWrite32(Address,Value);
}
STATIC int BkyRadioHccTransfer (VOID *Context,bky_dma_u64 Pool,unsigned Bytes,unsigned Iova)
{
  struct bky_hcc_io Io={{NULL,BkyRadioFnpllRead,BkyRadioHccWrite,BkyRadioApbDelay},BkyRadioDmaSync};
  struct bky_hcc_result *R=Context;
  DEBUG((DEBUG_WARN,"BKY RADIO v103 HCC bounded loop begin: pool=%Lx IOVA=%x bytes=%x; SID14/SSID0 domain live\n",(UINT64)Pool,Iova,Bytes));
  INTN Status=bky_hcc_probe(&Io,(unsigned char *)(UINTN)Pool,Bytes,Iova,R);
  DEBUG((DEBUG_WARN,"BKY RADIO v103 HCC result=%d stage=%u published=%u BME=%u/restored%u TX-rd=%x/wr=%x RX-rd=%x packets=%u loop=%u stop=%u wait-ms=%u guard=%u error=%x event=%x\n",
    Status,R->stage,R->published,R->bme_enabled,R->bme_restored,R->tx_rd,R->tx_wr,R->rx_rd,R->packets,R->loop_received,R->stop_received,R->wait_ms,R->guard_ok,R->gerror,R->event_prod));
  for(UINTN I=0;I<8;I++) DEBUG((DEBUG_WARN,"BKY RADIO v103 HCC RX[%u] header=%08x\n",(UINT32)I,R->headers[I]));
  return (int)Status;
}
STATIC VOID BkyRadioDmaProbe (VOID)
{
  CONST UINTN Pages=EFI_SIZE_TO_PAGES(BKY_DMA_TABLE_BYTES+BKY_DMA_POOL_BYTES);
  EFI_PHYSICAL_ADDRESS Memory=0xD41FFFFF;EFI_STATUS Status;INTN Result;
  struct bky_hcc_result Hcc={0};
  CONST BOOLEAN WindowsHandoff=TRUE;
  struct bky_dma_io Io={{&Hcc,BkyRadioFnpllRead,BkyRadioDmaWrite,BkyRadioApbDelay},BkyRadioDmaWrite64,BkyRadioDmaSync,
    WindowsHandoff?NULL:BkyRadioHccTransfer,WindowsHandoff?1:0};
  struct bky_dma_probe_result R;
  Status=gBS->AllocatePages(AllocateMaxAddress,EfiReservedMemoryType,Pages,&Memory);
  if(EFI_ERROR(Status)){DEBUG((DEBUG_WARN,"BKY RADIO v101 DMA pool allocation=%r\n",Status));return;}
  if(Memory<0xD0200000 || Memory>0xD4200000-EFI_PAGES_TO_SIZE(Pages)) {
    gBS->FreePages(Memory,Pages);DEBUG((DEBUG_WARN,"BKY RADIO v101 DMA pool outside proven heap\n"));return;
  }
  ZeroMem((VOID *)(UINTN)Memory,EFI_PAGES_TO_SIZE(Pages));
  DEBUG((DEBUG_WARN,"BKY RADIO v101 DMA translation probe begin: table=%Lx pool=%Lx bytes=%x SID14/SSID0 IOVA=%x; endpoint BME stays0\n",
    Memory,Memory+BKY_DMA_TABLE_BYTES,BKY_DMA_POOL_BYTES,BKY_DMA_IOVA));
  Result=bky_dma_probe(&Io,(struct bky_dma_tables *)(UINTN)Memory,Memory,Memory+BKY_DMA_TABLE_BYTES,&R);
  if(Result==BKY_PCIE_RETAINED && R.retained) {
    mBkyWifiDmaReady=TRUE;mBkyWifiDmaPool=Memory+BKY_DMA_TABLE_BYTES;
    DEBUG((DEBUG_WARN,"BKY RADIO v107 protected domain retained for Windows: pool=%Lx IOVA=%x SID14/CD0 only, BME=0, no HCC packets published\n",
      mBkyWifiDmaPool,BKY_DMA_IOVA));return;
  }
  DEBUG((DEBUG_WARN,"BKY RADIO v101 DMA result=%d stage=%u queue-consumed=%u translation=%u TBU-connected=%u restored=%u restore-error=%u\n",
    Result,R.stage,R.queue_consumed,R.translation_enabled,R.tbu_connected,R.restored,R.restore_error));
  DEBUG((DEBUG_WARN,"BKY RADIO v101 DMA state LP=%08x/%08x cmd-cons=%08x GERROR=%08x/%08x event-prod=%08x TBU-ACK=%08x route=%08x/%08x\n",
    R.lp_before,R.lp_after,R.cmd_cons,R.gerror,R.gerrorn,R.event_prod,R.tbu_ack,R.route_aw,R.route_ar));
  DEBUG((DEBUG_WARN,"BKY RADIO v102 DMA queue readback base=%08x%08x prod=%08x enable-ack=%08x\n",
    R.queue_base[1],R.queue_base[0],R.queue_prod,R.enable_ack));
  if(R.restore_error) DEBUG((DEBUG_WARN,"BKY RADIO v104 DMA restore mismatch address=%08x observed=%08x\n",R.restore_address,R.restore_observed));
  DEBUG((DEBUG_WARN,"BKY RADIO v105 stopped-domain event producer remains latched=%x until reset; writable controls restored=%u\n",R.event_prod_latched,R.restored));
  if(R.event_prod) {
    volatile UINT64 *Event=(volatile UINT64 *)(UINTN)(Memory+0x6000);
    DEBUG((DEBUG_WARN,"BKY RADIO v103 DMA first event=%Lx/%Lx/%Lx/%Lx\n",Event[0],Event[1],Event[2],Event[3]));
  }
  if(R.restored && !Hcc.published){gBS->FreePages(Memory,Pages);DEBUG((DEBUG_WARN,"BKY RADIO v101 DMA probe pages released after stopped queues/disconnected TBU\n"));}
  else if(R.restored) DEBUG((DEBUG_WARN,"BKY RADIO v103 exposed HCC buffers remain reserved until reset; BME off and TBU disconnected\n"));
  else DEBUG((DEBUG_ERROR,"BKY RADIO v101 DMA probe pages PINNED until reset; restoration unconfirmed\n"));
}
STATIC VOID BkyRadioSmmuProbe (VOID)
{
  BKY_FFA_CONTEXT Ffa;UINT32 Reply[5] = {0};EFI_STATUS Status;
  struct bky_pcie_apb_io Io = {NULL,BkyRadioSmmuRead,BkyRadioSmmuWrite,BkyRadioApbDelay};
  struct bky_smmu_probe_result R;INTN Result;
  Status = BkyFfaInitialize (&Ffa, 0x8004);
  if (EFI_ERROR (Status)) {DEBUG ((DEBUG_WARN,"BKY RADIO v99 TCU platform init=%r\n",Status));return;}
  DEBUG ((DEBUG_WARN,"BKY RADIO v99 TCU register assignment begin: native fid=C3001E00 smmuid=3\n"));
  Status = BkyFfaPcie0SmmuRegisters (&Ffa, Reply);
  DEBUG ((DEBUG_WARN,"BKY RADIO v99 TCU register assignment status=%r reply=%08x/%08x/%08x/%08x/%08x\n",
    Status,Reply[0],Reply[1],Reply[2],Reply[3],Reply[4]));
  if (EFI_ERROR (Status) || Reply[0]) return;
  Result = bky_smmu_probe (&Io, &R);
  DEBUG ((DEBUG_WARN,"BKY RADIO v99 TCU result=%d stage=%u restored=%u LP=%08x/%08x ACK=%08x/%08x clock-us=%u\n",
    Result,R.stage,R.restored,R.lp_before,R.lp_after,R.ack_before,R.ack_after,R.clock_us));
  DEBUG ((DEBUG_WARN,"BKY RADIO v99 TCU IDR=%08x/%08x/%08x CR=%08x/%08x/%08x/%08x GBPA=%08x GERROR=%08x\n",
    R.idr0,R.idr1,R.idr5,R.cr0,R.cr0ack,R.cr1,R.cr2,R.gbpa,R.gerror));
  DEBUG ((DEBUG_WARN,"BKY RADIO v99 TCU STRTAB=%08x/%08x/%08x CMDQ=%08x/%08x/%08x/%08x TBU=%08x/%08x; DMA remains disabled\n",
    R.strtab[0],R.strtab[1],R.strtab[2],R.cmdq[0],R.cmdq[1],R.cmdq[2],R.cmdq[3],R.tbu[0],R.tbu[1]));
  if(!Result && R.restored) BkyRadioDmaProbe ();
}
STATIC VOID BkyRadioLinkProbe (VOID)
{
  struct bky_pcie_apb_io Io = {NULL, BkyRadioLinkRead, BkyRadioLinkWrite, BkyRadioApbDelay};
  struct bky_fnpll_result Pll;
  struct bky_link_probe R = {0};
  INTN Status;
  DEBUG ((DEBUG_WARN, "BKY RADIO v93 PCIe cold link probe begin; BFGX retained, no bus mastering/SMMU/DMA\n"));
  Status = bky_pcie_fnpll_run (&Io, &Pll, BkyRadioLinkPhy, &R);
  mBkyWifiReady = Status == BKY_PCIE_RETAINED && R.Wifi.ready &&
    R.Wifi.message.ack && R.Wifi.retained && R.Pio.retained &&
    R.Link.retained && R.Phy.retained && Pll.retained;
  if (mBkyWifiReady) {
    DEBUG ((DEBUG_WARN, "BKY RADIO v98 Wi-Fi retained for Windows: PLL/PHY/link/BAR/iATU and firmware ACK verified; BME=0, no DMA\n"));
    DEBUG ((DEBUG_WARN, "BKY RADIO v98 live RC-command=%08x EP-command=%08x link=%08x\n",
      MmioRead32 (0xF8000004), MmioRead32 (0xF8400004), MmioRead32 (0xEE0A3400)));
  }
  DEBUG ((DEBUG_WARN, "BKY RADIO v93 link result=%d PHY-ready=%u stage=%u up=%u ms=%u RC=%08x EP=%08x command=%08x/%08x\n",
    Status, R.Phy.ready, R.Link.stage, R.Link.link_up, R.Link.link_ms, R.Link.rc_id,
    R.Link.ep_id, R.Link.rc_command, R.Link.ep_command));
  DEBUG ((DEBUG_WARN, "BKY RADIO v93 states=%08x/%08x/%08x debug=%08x/%08x cap=%x link-status=%08x ATU=%u\n",
    R.Link.state0, R.Link.state4, R.Link.state5, R.Link.debug0, R.Link.debug1,
    R.Link.pcie_cap, R.Link.link_status, R.Link.atu_enabled));
  DEBUG ((DEBUG_WARN, "BKY RADIO v93 restore link=%u mismatches=%u PHY=%u PLL=%u NoC=%08x/%08x GPIO=%08x/%08x PERST=%08x/%08x\n",
    R.Link.restored, R.Link.mismatches, R.Phy.restored, Pll.restored, R.Link.noc_before,
    R.Link.noc_after, R.Link.power_before, R.Link.power_after, R.Link.perst_before, R.Link.perst_after));
  DEBUG ((DEBUG_WARN, "BKY RADIO v94 access-granted=%u TCU/TBU-reset=%08x/%08x; original platform grant remains until reset\n",
    R.Link.register_access_granted, R.Link.reset_before, R.Link.reset_after));
  DEBUG ((DEBUG_WARN, "BKY RADIO v95 PIO stage=%u revision=%u BAR0-mask=%08x size=%x BAR2-mask=%08x size=%x ROM-valid=%u restored=%u mismatches=%u\n",
    R.Pio.stage, R.Pio.revision, R.Pio.bar0_mask, R.Pio.bar0_size,
    R.Pio.bar2_mask, R.Pio.bar2_size, R.Pio.rom_valid, R.Pio.restored, R.Pio.mismatches));
  {
    CHAR8 Text[65];
    for (UINTN I = 0; I < 64; I++) {
      UINT8 Ch = (UINT8)(R.Pio.rom[I / 4] >> ((I % 4) * 8));
      Text[I] = Ch == 0 ? 0 : (Ch >= 32 && Ch < 127 ? (CHAR8)Ch : '.');
    }
    Text[64] = 0;
    DEBUG ((DEBUG_WARN, "BKY RADIO v95 PIO ROM=%a\n", Text));
  }
  DEBUG ((DEBUG_WARN, "BKY RADIO v96 Wi-Fi stage=%u written=%u verified=%u shared=%08x/%08x wait-ms=%u ready=%u restored=%u mismatches=%u\n",
    R.Wifi.stage, R.Wifi.bytes_written, R.Wifi.bytes_verified, R.Wifi.shared_before,
    R.Wifi.shared_address, R.Wifi.wait_ms, R.Wifi.ready, R.Wifi.restored, R.Wifi.mismatches));
  for (UINTN I = 0; I < ARRAY_SIZE (R.Wifi.shared); I += 4)
    DEBUG ((DEBUG_WARN, "BKY RADIO v96 Wi-Fi shared[%u]=%08x/%08x/%08x/%08x\n",
      (UINT32)I, R.Wifi.shared[I], R.Wifi.shared[I + 1], R.Wifi.shared[I + 2], R.Wifi.shared[I + 3]));
  DEBUG ((DEBUG_WARN, "BKY RADIO v97 Wi-Fi HOST_READY sent=%u ack=%u wait-ms=%u messages=%u\n",
    R.Wifi.message.sent, R.Wifi.message.ack, R.Wifi.message.wait_ms, R.Wifi.message.count));
  for (UINTN I = 0; I < 11; I++) {
    unsigned *Ring = R.Wifi.message.rings + I * 8;
    DEBUG ((DEBUG_WARN, "BKY RADIO v97 Wi-Fi ring[%u] id=%u rd=%x wr=%x size=%x item=%08x base=%08x%08x\n",
      (UINT32)I, Ring[0], Ring[2], Ring[3], Ring[4], Ring[5], Ring[7], Ring[6]));
  }
  for (UINTN I = 0; I < R.Wifi.message.count; I++)
    DEBUG ((DEBUG_WARN, "BKY RADIO v97 Wi-Fi message[%u]=%08x\n", (UINT32)I, R.Wifi.message.messages[I]));
  if (mBkyWifiReady) BkyRadioSmmuProbe ();
}
#endif
