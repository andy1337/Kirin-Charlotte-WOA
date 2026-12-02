# BKY Hi1105 Bluetooth transport components

Shared transport components now also have an experimental ARM64 KMDF BTHX
driver in `windows/`, with `BkyBluetooth.inf` and a normally development-signed
package. Windows v90/r5 hardware testing passed controller startup and radio
enumeration; pairing and audio are not claimed. UEFI v88 independently ran the original Hi1105 firmware, received its
492-byte self-calibration and a valid HCI event. This is distinct from the older
native eRecovery tests through Huawei's driver.

`bfgx-codec.c` converts standard HCI packets to/from Huawei's UART multiplexing:

```
7e | channel:u8 | total_length:le16 | payload | 7e
```

Channel 1 contains an H4 type byte followed by HCI data. Channel 0 carries
platform control/initialization/sleep acknowledgements; it is delivered separately.
HCI command/event/ACL lengths are checked. This version advertises no SCO/ISO.
Payload bytes equal to `7e` are ordinary bytes, not escape characters.

`bky_bt_encode()` accepts the BTHX representation: packet type separate from the
command/ACL data. On RX the caller must strip the first payload byte into BTHX
`Type`, and set `DataLen` to the remaining length. Callbacks must consume or copy
their data synchronously. The parser owns one fixed buffer and is serialized by
its caller; it is not a queue or a reentrant dispatcher.

`uart-v500-pio.c` implements bounded, nonblocking FIFO pumps and 8N1 RTS/CTS setup.
It uses UARTv500 offsets, **not PL011 offsets**. `CONFIG_UART_FIFO_OFFSET_DIFF` is
disabled on the actual kernel; RX/TX offsets are `0x10/0x0c`. Configuration uses
high-half write masks. It refuses another DMA owner, an active UART transfer or
unread RX data. It does not terminate DMA, clear error interrupts, reset a device,
change a clock or discard incoming data. An owning driver must handle those
lifetime and recovery operations explicitly.

The vendor runtime uses 8 Mbps, despite the INI's 4 Mbps entry. eRecovery's clock
tree reports 167116800 Hz for UART4; 16x fractional encoding gives `0x00140001`
(7957942 baud). **UEFI v80 found a different initial mux setting: the 19.2 MHz
source is selected. Do not use the runtime divisor before establishing the clock.**

Build and run functional checks:

```sh
python3 tools/build-bky-connectivity.py --output artifacts/connectivity-toolchain/NEW
```

The build runs ASan/UBSan host tests and emits ARM64 Windows COFF objects plus
`BkyRadioTransport.lib`. It does not emit a `.sys`. The HCI fixture comes from
`artifacts/session3/connectivity-v80/native-hci-query.jsonl`; its outer BFGX frame
is derived from vendor source, not an actual raw UART capture.

The v89 UEFI gate requires successful exact HCI Reset, Version and Features
completions after calibration. Only then may it retain the chip and publish
ACPI BKY0004. The Windows driver maps only the dedicated UART4 page, creates a
`MS_BTHX_BTHMINI` compatible child, and handles BTHX version/capability/read/write
IOCTLs with bounded event/ACL queues. A 1 ms timer is the sole RX completion
owner. No firmware reload, power-loss recovery, idle/wake, SCO/ISO, DMA or audio
endpoint is implemented. The BTHX-v1 contract requires SCO bypass/max1; this
selects the sideband route and does not enable an audio endpoint. The UART
codec intentionally carries only command/event/ACL packets.

The first real Windows test (v89/r3) loaded the FDO, verified the UART and bound
BthMini, but blocked in its AddDevice callback before sending HCI. Its child
PDO queue had default power management enabled: BthMini synchronously queries
version/capabilities before child D0. Microsoft explicitly requires this queue
to be non-power-managed. r5 fixes that ownership dependency and the capabilities
contract. v90 PE, with the same v89 boot, then passed real Windows initialization:
BthMini received HCI completions, BluetoothGetRadioInfo succeeded (manufacturer
010f, LMP subversion 8319), and inquiry completed with zero discoverable peers.
BthMini, BthEnum, BthLEEnum, RFCOMM and BthPan all report Started/problem0.
The driver remained running for several minutes. No paired connection, sustained
ACL traffic, audio, sleep/resume or post-error recovery has been validated.
See `artifacts/session3/connectivity-v90/result.json` and its actual KD log.

Host builds: `tools/build-bky-bluetooth.py`,
`tools/build-bky-bluetooth-check.py`, `tools/prepare-bky-bluetooth-media.py`.
The PE package preserves v79 BCD/kernel/touch/UFS/policy and uses normal catalog
signing and validation. The checker logs actual PnP problems, radio API results
and a bounded inquiry without pairing or collecting device addresses.

See [the bring-up record](../../docs/WINDOWS-CONNECTIVITY-BRINGUP.md).
