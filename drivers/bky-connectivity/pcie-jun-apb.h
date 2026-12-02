/* SPDX-License-Identifier: MIT
 * BKY PCIe0 APB-only bring-up and rollback. Huawei pcie-jun.c enables PHY
 * and controller APB clocks, then deasserts DT assert_info <0x60 0x300>.
 * This does not train a link, power an endpoint, access DBI/PHY, program an
 * IOMMU or enable DMA. It requires initially gated, reset APB resources.
 * PERRSTSTAT0=0x68 is also defined in vendor clk_suspend_resume.h.
 */
#ifndef BKY_PCIE_JUN_APB_H
#define BKY_PCIE_JUN_APB_H
#define BKY_PCIE_RETAINED 2 /* explicit successful hardware ownership handoff */
struct bky_pcie_apb_io {
    void *context;
    unsigned int (*read)(void *context, unsigned int address);
    void (*write)(void *context, unsigned int address, unsigned int value);
    void (*delay_us)(void *context, unsigned int microseconds);
};

struct bky_pcie_apb_result {
    unsigned int gate_before, reset_before, gate_enabled, reset_released;
    unsigned int control[4], gate_after, reset_after;
    unsigned int clocks_touched, reset_touched, controller_reads, restored;
};

/* Zero=APB snapshot and rollback passed; one=ownership guard skipped;
 * negative=probe failure. Always inspect restored before subsequent work.
 * Address callbacks must permit only the six fixed clock/reset registers
 * and four APB control registers below, with proper device memory ordering.
 */
static int bky_pcie_apb_probe(const struct bky_pcie_apb_io *io,
                             struct bky_pcie_apb_result *r)
{
    const unsigned int crg = 0xee262000u, apb = 0xee0a3000u;
    const unsigned int offsets[4] = {0, 4, 0x30, 0x78};
    int result = 0;
    unsigned int i;
    if (!io || !io->read || !io->write || !io->delay_us || !r) return -1;
    *r = (struct bky_pcie_apb_result){0};
    r->gate_before = io->read(io->context, crg + 0x18);
    r->reset_before = io->read(io->context, crg + 0x68);
    if (r->gate_before == ~0u || r->reset_before == ~0u ||
        (r->gate_before & 0x18u) || (r->reset_before & 0x300u) != 0x300u)
        return 1;
    r->clocks_touched = 1;
    io->write(io->context, crg + 0x10, 0x18);
    r->gate_enabled = io->read(io->context, crg + 0x18);
    if ((r->gate_enabled & 0x18u) != 0x18u) { result = -2; goto rollback; }
    r->reset_touched = 1;
    io->write(io->context, crg + 0x64, 0x300);
    r->reset_released = io->read(io->context, crg + 0x68);
    if (r->reset_released & 0x300u) { result = -3; goto rollback; }
    io->delay_us(io->context, 10);
    for (i = 0; i < 4; ++i) {
        r->control[i] = io->read(io->context, apb + offsets[i]);
        ++r->controller_reads;
        if (r->control[i] == ~0u) { result = -4; break; }
    }
rollback:
    if (r->reset_touched) io->write(io->context, crg + 0x60, 0x300);
    r->reset_after = io->read(io->context, crg + 0x68);
    if ((r->reset_after & 0x300u) != 0x300u) return -5;
    io->write(io->context, crg + 0x14, 0x18);
    r->gate_after = io->read(io->context, crg + 0x18);
    r->restored = ((r->gate_after ^ r->gate_before) & 0x18u) == 0 &&
                  ((r->reset_after ^ r->reset_before) & 0x300u) == 0;
    return r->restored ? result : -5;
}
#endif
