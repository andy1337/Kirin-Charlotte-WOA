// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Library/SerialPortLib.h>
// Boot-only diagnostics that survive MDEPKG_NDEBUG in RELEASE builds.
// Never link/call this physical RAM logger from a Runtime Services module.
STATIC VOID BkyPlatformTrace(CONST CHAR8 *Format, ...)
{
  CHAR8 Buffer[384]; VA_LIST Args; UINTN Length;
  VA_START(Args,Format);
  Length=AsciiVSPrint(Buffer,sizeof(Buffer),Format,Args);
  VA_END(Args);
  SerialPortWrite((UINT8 *)Buffer,Length);
}
