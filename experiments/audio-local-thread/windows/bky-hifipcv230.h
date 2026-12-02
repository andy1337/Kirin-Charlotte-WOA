/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_HIFIPCV230_H
#define BKY_HIFIPCV230_H

/* BKY live DT: ipc@FF870000, ipc_version=1 (BOY), capability=12.
 * Register layout follows the supplied ipc_mailbox_dev.h. These constants
 * describe addresses only; they do not imply Windows clock, IRQ or DSP
 * ownership and must not be used to touch the controller before that exists. */
#define BKY_HIIPCV230_BASE             0xFF870000ull
#define BKY_HIIPCV230_BYTES            0x00010000u
#define BKY_HIIPCV230_CHANNEL_STRIDE   0x00000080u
#define BKY_HIIPCV230_LOCK_OFFSET      0x0000A000u
#define BKY_HIIPCV230_UNLOCK_KEY       0x1ACCE551u
#define BKY_HIIPCV230_DATA_WORDS       12u

#define BKY_HIIPCV230_SOURCE           0x00u
#define BKY_HIIPCV230_DSET             0x04u
#define BKY_HIIPCV230_DCLR             0x08u
#define BKY_HIIPCV230_DSTATUS          0x0Cu
#define BKY_HIIPCV230_MODE             0x10u
#define BKY_HIIPCV230_IMASK            0x14u
#define BKY_HIIPCV230_ICLR             0x18u
#define BKY_HIIPCV230_SEND             0x1Cu
#define BKY_HIIPCV230_DATA(i)          (0x20u + 4u * (i))
#define BKY_HIIPCV230_CHANNEL(i)       (BKY_HIIPCV230_CHANNEL_STRIDE * (i))

#define BKY_HIFI_RX_CHANNEL            2u
#define BKY_HIFI_TX_CHANNEL            32u
#define BKY_HIFI_RX_SOURCE_BIT         3u
#define BKY_HIFI_RX_DEST_BIT           0u
#define BKY_HIFI_TX_SOURCE_BIT         0u
#define BKY_HIFI_TX_DEST_BIT           3u

/* DT interrupt specifiers are deliberately not encoded as Windows GSIs.
 * The eventual WDF interrupt must use translated ACPI resources. */
#endif
