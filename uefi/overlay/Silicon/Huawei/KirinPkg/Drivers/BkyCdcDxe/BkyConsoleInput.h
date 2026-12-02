// SPDX-License-Identifier: BSD-2-Clause-Patent
// Fixed ASCII line parser. Overflow/control bytes discard the entire line.
typedef struct {
  CHAR8 Line[64];
  UINTN Used;
  BOOLEAN Discard;
} BKY_CONSOLE_INPUT;
typedef enum { BkyInputNone, BkyInputHelp, BkyInputVersion, BkyInputStatus,
               BkyInputPing, BkyInputConsole, BkyInputReboot, BkyInputUnknown, BkyInputRejected } BKY_INPUT_COMMAND;
STATIC BOOLEAN
BkyInputEquals (CONST CHAR8 *Left, CONST CHAR8 *Right)
{
  while (*Left != 0 && *Left == *Right) { Left++; Right++; }
  return *Left == *Right;
}
STATIC BKY_INPUT_COMMAND
BkyInputByte (BKY_CONSOLE_INPUT *Input, UINT8 Byte)
{
  BKY_INPUT_COMMAND Command;
  if (Byte == '\r' || Byte == '\n') {
    if (Input->Discard) { Command = BkyInputRejected; }
    else if (Input->Used == 0) { return BkyInputNone; }
    else {
      Input->Line[Input->Used] = 0;
      if (BkyInputEquals (Input->Line, "help")) { Command = BkyInputHelp; }
      else if (BkyInputEquals (Input->Line, "version")) { Command = BkyInputVersion; }
      else if (BkyInputEquals (Input->Line, "status")) { Command = BkyInputStatus; }
      else if (BkyInputEquals (Input->Line, "console")) { Command = BkyInputConsole; }
      else if (BkyInputEquals (Input->Line, "ping")) { Command = BkyInputPing; }
      else if (BkyInputEquals (Input->Line, "reboot")) { Command = BkyInputReboot; }
      else { Command = BkyInputUnknown; }
    }
    Input->Used = 0; Input->Discard = FALSE;
    return Command;
  }
  if (Input->Discard) { return BkyInputNone; }
  if (Byte == 8 || Byte == 127) {
    if (Input->Used != 0) { Input->Used--; }
    return BkyInputNone;
  }
  if (Byte < 32 || Byte > 126 || Input->Used >= sizeof (Input->Line) - 1) {
    Input->Discard = TRUE;
    return BkyInputNone;
  }
  Input->Line[Input->Used++] = (CHAR8)Byte;
  return BkyInputNone;
}
