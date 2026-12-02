/* SPDX-License-Identifier: MIT */
#include "bfgx-codec.h"

void bky_bfgx_init(struct bky_bfgx_parser *p)
{
    if (!p) return;
    p->used = p->expected = p->frames = p->rejected = 0;
}

static int hci_valid(bky_bt_u8 type, const bky_bt_u8 *data, bky_bt_u32 n, int rx)
{
    if (!data) return 0;
    if (type == 1 && !rx) return n >= 3 && n == 3u + data[2];
    if (type == 4 && rx) return n >= 2 && n == 2u + data[1];
    if (type == 2) return n >= 4 && n == 4u + data[2] + ((bky_bt_u32)data[3] << 8);
    return 0; /* This first BTHX transport does not advertise SCO or ISO. */
}

int bky_bt_h4_valid(const bky_bt_u8 *h4, bky_bt_u32 n, int rx)
{
    return h4 && n && hci_valid(h4[0], h4 + 1, n - 1, rx);
}

int bky_bt_encode(bky_bt_u8 type, const bky_bt_u8 *data, bky_bt_u32 n,
                  bky_bt_u8 *frame, bky_bt_u32 capacity, bky_bt_u32 *written)
{
    if (written) *written = 0;
    if (!written || !frame || n >= BKY_BFGX_BT_TX_H4_BYTES ||
        !hci_valid(type, data, n, 0) || capacity < n + 6) return -1;
    bky_bt_u32 total = n + 6;
    frame[0] = 0x7e; frame[1] = 1;
    frame[2] = (bky_bt_u8)total; frame[3] = (bky_bt_u8)(total >> 8);
    frame[4] = type;
    for (bky_bt_u32 i = 0; i < n; ++i) frame[5 + i] = data[i];
    frame[total - 1] = 0x7e;
    *written = total; return 0;
}

void bky_bfgx_feed(struct bky_bfgx_parser *p, const bky_bt_u8 *data,
                   bky_bt_u32 n, bky_bfgx_receive receive, void *context)
{
    if (!p || (!data && n) || !receive) return;
    for (bky_bt_u32 i = 0; i < n; ++i) {
        bky_bt_u8 c = data[i];
        if (!p->used && c != 0x7e) continue;
        p->frame[p->used++] = c;
        if (p->used == 4) {
            p->expected = (bky_bt_u32)p->frame[2] | ((bky_bt_u32)p->frame[3] << 8);
            if (p->expected < 5 || p->expected > BKY_BFGX_RX_BYTES || p->frame[1] >= 0x16 ||
                (p->frame[1] == 1 && p->expected > BKY_BFGX_BT_RX_BYTES)) {
                ++p->rejected; p->used = p->expected = 0;
                if (c == 0x7e) p->frame[p->used++] = c;
                continue;
            }
        }
        if (!p->expected || p->used != p->expected) continue;
        bky_bt_u32 payload = p->expected - 5;
        if (c != 0x7e || (p->frame[1] == 1 && !bky_bt_h4_valid(p->frame + 4, payload, 1))) {
            ++p->rejected;
        } else {
            ++p->frames;
            receive(context, p->frame[1], p->frame + 4, payload);
        }
        p->used = p->expected = 0;
    }
}
