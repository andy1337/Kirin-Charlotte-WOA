/* SPDX-License-Identifier: MIT */
#ifndef BKY_BFGX_CODEC_H
#define BKY_BFGX_CODEC_H

/* Huawei length-delimited UART multiplexing, not plain Bluetooth H4.
 * No power, firmware download, device access or allocation in this module.
 * Callers serialize feed; callbacks consume/copy data before returning.
 */
#define BKY_BFGX_RX_BYTES 4102u
#define BKY_BFGX_BT_RX_BYTES 1500u
#define BKY_BFGX_BT_TX_H4_BYTES 3000u

typedef unsigned char bky_bt_u8;
typedef unsigned int bky_bt_u32;
typedef void (*bky_bfgx_receive)(void *context, bky_bt_u8 channel,
                               const bky_bt_u8 *payload, bky_bt_u32 length);
struct bky_bfgx_parser {
    bky_bt_u8 frame[BKY_BFGX_RX_BYTES];
    bky_bt_u32 used, expected, frames, rejected;
};

void bky_bfgx_init(struct bky_bfgx_parser *parser);
int bky_bt_h4_valid(const bky_bt_u8 *h4, bky_bt_u32 bytes, int receive);
int bky_bt_encode(bky_bt_u8 hci_type, const bky_bt_u8 *data, bky_bt_u32 bytes,
                  bky_bt_u8 *frame, bky_bt_u32 capacity, bky_bt_u32 *written);
void bky_bfgx_feed(struct bky_bfgx_parser *parser, const bky_bt_u8 *data,
                   bky_bt_u32 bytes, bky_bfgx_receive receive, void *context);
#endif
