/* SPDX-License-Identifier: GPL-2.0-only
 * PCIe0 SMMUv3 stage-1 tables for a dedicated, bounded DMA pool.
 * SID14/SSID0 only; all other streams abort. Pool excludes table/queue pages.
 * Native descriptor fields: platform_smmu_v3.h and mm_smmu_lpae.c.
 * Caller owns zeroed/reserved physical RAM, cache maintenance and lifecycle.
 */
#ifndef BKY_PCIE_JUN_DMA_TABLES_H
#define BKY_PCIE_JUN_DMA_TABLES_H
typedef unsigned long long bky_dma_u64;
#define BKY_DMA_TABLE_BYTES 0x7000u
#define BKY_DMA_POOL_BYTES 0x100000u
#define BKY_DMA_IOVA 0x80000000u
struct bky_dma_tables {bky_dma_u64 words[BKY_DMA_TABLE_BYTES/8];};
static int bky_dma_build_tables(struct bky_dma_tables *t,bky_dma_u64 table_pa,bky_dma_u64 pool_pa)
{
    if(!t || (table_pa&4095) || (pool_pa&4095) ||
       !table_pa || !pool_pa || table_pa>0x10000000000ull-BKY_DMA_TABLE_BYTES ||
       pool_pa>0x10000000000ull-BKY_DMA_POOL_BYTES ||
       (table_pa<pool_pa+BKY_DMA_POOL_BYTES && pool_pa<table_pa+BKY_DMA_TABLE_BYTES))return -90;
    for(unsigned i=0;i<BKY_DMA_TABLE_BYTES/8;i++)t->words[i]=0;
    // All 64 hardware stream IDs are explicitly configured to abort.
    for(unsigned sid=0;sid<64;sid++)t->words[sid*8]=1;
    bky_dma_u64 *ste=t->words+14*8,*cd=t->words+0x1000/8;
    bky_dma_u64 *l1=t->words+0x2000/8,*l2=t->words+0x3000/8,*l3=t->words+0x4000/8;
    // Native TCU driver forces a 64-entry linear CD table. PCIe routing
    // supplies SSID-valid=1 with SSID0; S1CDMax=0 rejects that request.
    ste[0]=(table_pa+0x1000)|0xbu|(6ull<<59);
    // IDR0.STALL_MODEL=1: this TCU has no stall model. Match the native
    // platform driver; S1STALLD must remain zero on this implementation.
    // Match native S1DSS=0: use the supplied SSID. Only CD0 is valid;
    // all other 63 contexts remain zero/invalid, with no bypass mode.
    ste[1]=0;
    cd[0]=32ull|(1ull<<30)|(1ull<<31)|(2ull<<32)|(1ull<<41)|
          (1ull<<45)|(1ull<<46)|(1ull<<47)|(1ull<<48);
    cd[1]=(table_pa+0x2000)|2; // TTBR0, disable hardware access-flag updates
    cd[3]=0x44; // Normal noncacheable payload (MAIR index0)
    l1[BKY_DMA_IOVA>>30]=(table_pa+0x3000)|3;
    l2[(BKY_DMA_IOVA>>21)&511]=(table_pa+0x4000)|3;
    for(unsigned i=0;i<BKY_DMA_POOL_BYTES/4096;i++)
        l3[i]=(pool_pa+(bky_dma_u64)i*4096)|0x443ull; // page, AF, RW at EL0/EL1
    // Table-walk attributes are NC and nonshareable. Queues initially zero.
    return 0;
}
#endif
