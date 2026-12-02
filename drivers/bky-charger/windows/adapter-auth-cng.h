/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_ADAPTER_AUTH_CNG_H
#define BKY_ADAPTER_AUTH_CNG_H
#include <ntddk.h>
#include <bcrypt.h>
#include "../adapter-auth.h"

/* Place in the real device's nonpaged context. All calls are serialized by
 * the whole-protocol owner at PASSIVE_LEVEL, outside the shared I2C lock.
 * Zero-initialize once, load in D0 entry, close after stopping auth workers.
 * No CNG operation runs at ISR/DPC or while a charger watchdog is unserviced.
 * The fixed driver-directory provision file is private data extracted from
 * the user's factory package. Installing it is a separate deployment step.
 * The integrity digest detects corruption, not a substitute for package ACLs
 * or the signature/catalog of the eventual deployment package. */
typedef struct {
    BCRYPT_ALG_HANDLE Algorithm;
    UCHAR Keys[2][32];
    BOOLEAN Ready;
} BKY_ADAPTER_AUTH_CNG;

_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS BkyAdapterAuthInitialize(BKY_ADAPTER_AUTH_CNG *);
_IRQL_requires_(PASSIVE_LEVEL)
VOID BkyAdapterAuthUninitialize(BKY_ADAPTER_AUTH_CNG *);
_IRQL_requires_(PASSIVE_LEVEL)
int BkyAdapterAuthVerify(void *,const uint8_t *,size_t);
_IRQL_requires_(PASSIVE_LEVEL)
int BkyAdapterAuthRandom(void *,uint8_t *,size_t);
#endif
