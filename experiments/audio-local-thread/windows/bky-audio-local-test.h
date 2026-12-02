/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_AUDIO_LOCAL_TEST_H
#define BKY_AUDIO_LOCAL_TEST_H
#include <ntddk.h>
#include <wdf.h>
#define BKY_AUDIO_LOCAL_TEST_VERSION 3u
#define BKY_AUDIO_LOCAL_TEST_MEMORY 0x01u
#define BKY_AUDIO_LOCAL_TEST_EVENTS 0x02u
#define BKY_AUDIO_LOCAL_TEST_KEYED_EVENTS 0x04u
#define BKY_AUDIO_LOCAL_TEST_PUMP_WAKE 0x08u
#define BKY_AUDIO_LOCAL_TEST_PUMP_RESCHEDULE 0x10u
#define BKY_AUDIO_LOCAL_TEST_PUMP_JOIN 0x20u
#define BKY_AUDIO_LOCAL_TEST_EXPECTED_MASK 0x3fu
struct bky_audio_local_test_result { NTSTATUS Status;ULONG PassedMask; };
/* OS memory/event/system-thread primitives only. Synthetic normal-world drain,
 * NOT owned notification memory or an always-TRUE secure ownership validator.
 * Never registers/calls TEE, maps DSP/MMIO, connects IRQs, enables a PA or creates
 * an endpoint. PASSIVE_LEVEL only. All started threads are joined before return.
 * Unexpected join failure preserves context AND execution here (no unload). */
struct bky_audio_local_test_result BkyAudioRunLocalTest(VOID);
NTSTATUS BkyAudioRecordLocalTest(WDFDRIVER Driver,
    const struct bky_audio_local_test_result *Result);
#endif
