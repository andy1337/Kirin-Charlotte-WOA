// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Library/BkyFfaLib.h>
#include <Library/ArmSmcLib.h>

#define FFA_ERROR       0x84000060U
#define FFA_SUCCESS     0x84000061U
#define FFA_INTERRUPT   0x84000062U
#define FFA_VERSION     0x84000063U
#define FFA_FEATURES    0x84000064U
#define FFA_ID_GET      0x84000069U
#define FFA_RUN         0x8400006DU
#define FFA_DIRECT_REQ  0x8400006FU
#define FFA_DIRECT_RESP 0x84000070U
#define USB_TZPC_FID    0xC3002504U
#define MAX_RESUMES     16

STATIC
EFI_STATUS
ResponseError (BKY_FFA_CONTEXT *Context, CONST ARM_SMC_ARGS *Args)
{
  if ((UINT32)Args->Arg0 != FFA_ERROR) {
    return EFI_PROTOCOL_ERROR;
  }
  Context->LastError = (INT32)(UINT32)Args->Arg2;
  switch (Context->LastError) {
    case -1: return EFI_UNSUPPORTED;
    case -2: return EFI_INVALID_PARAMETER;
    case -3: return EFI_OUT_OF_RESOURCES;
    case -4:
    case -7: return EFI_NOT_READY;
    case -6: return EFI_ACCESS_DENIED;
    default: return EFI_DEVICE_ERROR;
  }
}

EFI_STATUS
BkyFfaInitialize (BKY_FFA_CONTEXT *Context, UINT16 Destination)
{
  ARM_SMC_ARGS Args = {0};
  if (Context == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  *Context = (BKY_FFA_CONTEXT){0};
  if ((Destination & 0x8000) == 0 || Destination == 0xFFFF) {
    return EFI_INVALID_PARAMETER;
  }
  Args.Arg0 = FFA_VERSION;
  Args.Arg1 = 0x00010001; // Negotiate FF-A 1.1; FF-A 1.0 also supports this path.
  ArmCallSmc (&Args);
  if (((UINT32)Args.Arg0 >> 16) != 1) {
    return EFI_UNSUPPORTED;
  }
  Args = (ARM_SMC_ARGS){0};
  Args.Arg0 = FFA_FEATURES;
  Args.Arg1 = FFA_DIRECT_REQ;
  ArmCallSmc (&Args);
  if ((UINT32)Args.Arg0 != FFA_SUCCESS) {
    return ResponseError (Context, &Args);
  }
  Args = (ARM_SMC_ARGS){0};
  Args.Arg0 = FFA_ID_GET;
  ArmCallSmc (&Args);
  if ((UINT32)Args.Arg0 != FFA_SUCCESS) {
    return ResponseError (Context, &Args);
  }
  if ((UINT32)Args.Arg2 > 0x7FFF) {
    return EFI_PROTOCOL_ERROR; // This implementation is for a normal-world caller.
  }
  Context->Source = (UINT16)Args.Arg2;
  Context->Destination = Destination;
  Context->Ready = TRUE;
  return EFI_SUCCESS;
}

STATIC EFI_STATUS
BkyFfaRegisterRequest (BKY_FFA_CONTEXT *Context, UINT32 Fid, UINT32 Argument, UINT32 Reply[5])
{
  ARM_SMC_ARGS Args = {0};
  UINTN Count;
  UINT32 Target;
  if (Context == NULL || Reply == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  if (!Context->Ready) {
    return EFI_NOT_READY;
  }
  Context->LastError = 0;
  Args.Arg0 = FFA_DIRECT_REQ;
  Args.Arg1 = ((UINT32)Context->Source << 16) | Context->Destination;
  Args.Arg3 = Fid;
  Args.Arg4 = Argument;
  ArmCallSmc (&Args);
  for (Count = 0; (UINT32)Args.Arg0 == FFA_INTERRUPT; Count++) {
    Target = (UINT32)Args.Arg1;
    if ((Target >> 16) != Context->Destination) {
      Context->Ready = FALSE;
      return EFI_PROTOCOL_ERROR;
    }
    if (Count == MAX_RESUMES) {
      Context->Ready = FALSE;
      return EFI_TIMEOUT;
    }
    Args = (ARM_SMC_ARGS){0};
    Args.Arg0 = FFA_RUN;
    Args.Arg1 = Target;
    ArmCallSmc (&Args);
  }
  if ((UINT32)Args.Arg0 == FFA_ERROR) {
    return ResponseError (Context, &Args);
  }
  if ((UINT32)Args.Arg0 != FFA_DIRECT_RESP ||
      (UINT32)Args.Arg1 != (((UINT32)Context->Destination << 16) | Context->Source) ||
      (UINT32)Args.Arg2 != 0) {
    Context->Ready = FALSE;
    return EFI_PROTOCOL_ERROR;
  }
  Reply[0] = (UINT32)Args.Arg3;
  Reply[1] = (UINT32)Args.Arg4;
  Reply[2] = (UINT32)Args.Arg5;
  Reply[3] = (UINT32)Args.Arg6;
  Reply[4] = (UINT32)Args.Arg7;
  return EFI_SUCCESS;
}

EFI_STATUS BkyFfaUsbTzpc (BKY_FFA_CONTEXT *Context, UINT32 Reply[5])
{
  return BkyFfaRegisterRequest (Context, USB_TZPC_FID, 0, Reply);
}
EFI_STATUS BkyFfaPcie0Registers (BKY_FFA_CONTEXT *Context, UINT32 Reply[5])
{
  // ffa_msg_id.h: make_fid(FID_PCIE_GROUP=0x27,0x02). Arg4=RC0.
  return BkyFfaRegisterRequest (Context, 0xC3002702U, 0, Reply);
}
EFI_STATUS BkyFfaPcie0SmmuRegisters (BKY_FFA_CONTEXT *Context, UINT32 Reply[5])
{
  // Original mm_smmu_nonsec_tcuctl(SMMU_PCIE0=3); register ownership only.
  // Does not request TBU/MID bypass or disable address translation.
  return BkyFfaRegisterRequest (Context, 0xC3001E00U, 3, Reply);
}
