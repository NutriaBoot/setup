/** @file
  SetupTestDxe - HII test driver for Form Browser acceptance tests.

  Covers efivarstore / buffer varstore / name-value varstore, callbacks
  (rejecting change, password protocol, dynamic form update), save failure
  of one storage, and conditions. Every state change is logged with the
  prefix "SETUPTEST" on the debug port so tests can verify it.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Guid/MdeModuleHii.h>
#include <Guid/GlobalVariable.h>
#include <Protocol/HiiConfigAccess.h>
#include <Protocol/HiiConfigRouting.h>
#include <Protocol/DevicePath.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/PrintLib.h>
#include <Library/HiiLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include "SetupTestData.h"

extern UINT8  SetupTestVfrBin[];

STATIC EFI_GUID  mGuid = SETUP_TEST_FORMSET_GUID;

#pragma pack(1)
typedef struct {
  VENDOR_DEVICE_PATH          Vendor;
  EFI_DEVICE_PATH_PROTOCOL    End;
} TEST_DP;
#pragma pack()

STATIC TEST_DP  mDp = {
  { { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, { (UINT8)sizeof (VENDOR_DEVICE_PATH), 0 } }, SETUP_TEST_FORMSET_GUID },
  { END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE, { END_DEVICE_PATH_LENGTH, 0 } }
};

STATIC EFI_HANDLE                       mHandle;
STATIC EFI_HII_HANDLE                   mHii;
STATIC EFI_HII_CONFIG_ROUTING_PROTOCOL  *mRouting;
STATIC SETUP_TEST_BUF                   mBuf  = { 5 };
STATIC UINT8                            mNvA  = 9;
STATIC CHAR16                           mPw[16];
STATIC UINTN                            mPwState;
STATIC UINTN                            mDynCount;

#define VAR_ATTR  (EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_NON_VOLATILE)

STATIC
VOID
LogData (
  IN CONST CHAR8  *Tag
  )
{
  SETUP_TEST_DATA  D;
  UINTN            Size;

  Size = sizeof (D);
  ZeroMem (&D, sizeof (D));
  gRT->GetVariable (L"SetupTestData", &mGuid, NULL, &Size, &D);
  D.Str[15] = 0;
  DEBUG ((
    DEBUG_ERROR,
    "SETUPTEST %a check=%d choice=%d num=%d str=%s order=%d%d%d%d dep=%d locked=%d date=%04d%02d%02d time=%02d%02d%02d buf=%d nva=%d pwlen=%d\n",
    Tag, D.Check, D.Choice, D.Num, D.Str, D.Order[0], D.Order[1], D.Order[2], D.Order[3], D.Dep, D.Locked,
    D.Date.Year, D.Date.Month, D.Date.Day, D.Time.Hour, D.Time.Minute, D.Time.Second, mBuf.BufVal, mNvA, StrLen (mPw)
    ));
  {
    UINT8  Legacy;

    Legacy = 0;
    Size   = sizeof (Legacy);
    gRT->GetVariable (L"SetupTestLegacy", &mGuid, NULL, &Size, &Legacy);
    DEBUG ((DEBUG_ERROR, "SETUPTEST %a-expr settarget=%d legacy=%d\n", Tag, D.SetTarget, Legacy));
  }
  {
    UINT16  Order[32];
    CHAR8   Text[32 * 5 + 1];
    UINTN   I;

    Size = sizeof (Order);
    if (EFI_ERROR (gRT->GetVariable (L"BootOrder", &gEfiGlobalVariableGuid, NULL, &Size, Order))) {
      Size = 0;
    }

    Text[0] = 0;
    for (I = 0; I < Size / sizeof (UINT16); I++) {
      AsciiSPrint (Text + AsciiStrLen (Text), sizeof (Text) - AsciiStrLen (Text), (I == 0) ? "%04x" : ",%04x", Order[I]);
    }

    DEBUG ((DEBUG_ERROR, "SETUPTEST %a-bootorder order=%a\n", Tag, Text));
  }
}

STATIC
EFI_STATUS
EFIAPI
ExtractConfig (
  IN  CONST EFI_HII_CONFIG_ACCESS_PROTOCOL  *This,
  IN  CONST EFI_STRING                      Request,
  OUT EFI_STRING                            *Progress,
  OUT EFI_STRING                            *Results
  )
{
  EFI_STRING  Hdr;
  UINTN       Len;

  if ((Progress == NULL) || (Results == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  *Progress = Request;
  if (Request == NULL) {
    return EFI_NOT_FOUND;
  }

  if (HiiIsConfigHdrMatch (Request, &mGuid, L"SetupTestBuf")) {
    return mRouting->BlockToConfig (mRouting, Request, (UINT8 *)&mBuf, sizeof (mBuf), Results, Progress);
  }

  if (HiiIsConfigHdrMatch (Request, &mGuid, NULL) && (StrStr (Request, L"&NvA") != NULL)) {
    Hdr = HiiConstructConfigHdr (&mGuid, NULL, mHandle);
    if (Hdr == NULL) {
      return EFI_OUT_OF_RESOURCES;
    }

    Len      = StrLen (Hdr) + 16;
    *Results = AllocateZeroPool (Len * sizeof (CHAR16));
    if (*Results == NULL) {
      FreePool (Hdr);
      return EFI_OUT_OF_RESOURCES;
    }

    UnicodeSPrint (*Results, Len * sizeof (CHAR16), L"%s&NvA=%02x", Hdr, mNvA);
    FreePool (Hdr);
    *Progress = Request + StrLen (Request);
    return EFI_SUCCESS;
  }

  return EFI_NOT_FOUND;
}

STATIC
EFI_STATUS
EFIAPI
RouteConfig (
  IN  CONST EFI_HII_CONFIG_ACCESS_PROTOCOL  *This,
  IN  CONST EFI_STRING                      Config,
  OUT EFI_STRING                            *Progress
  )
{
  SETUP_TEST_BUF  New;
  UINTN           Size;
  EFI_STATUS      Status;
  CHAR16          *P;

  if ((Config == NULL) || (Progress == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  *Progress = Config;
  if (HiiIsConfigHdrMatch (Config, &mGuid, L"SetupTestBuf")) {
    CopyMem (&New, &mBuf, sizeof (New));
    Size   = sizeof (New);
    Status = mRouting->ConfigToBlock (mRouting, Config, (UINT8 *)&New, &Size, Progress);
    if (EFI_ERROR (Status)) {
      return Status;
    }

    if (New.BufVal == 13) {
      DEBUG ((DEBUG_ERROR, "SETUPTEST route-buf rejected value=13\n"));
      return EFI_DEVICE_ERROR;
    }

    CopyMem (&mBuf, &New, sizeof (mBuf));
    gRT->SetVariable (L"SetupTestBuf", &mGuid, VAR_ATTR, sizeof (mBuf), &mBuf);
    DEBUG ((DEBUG_ERROR, "SETUPTEST route-buf value=%d\n", mBuf.BufVal));
    return EFI_SUCCESS;
  }

  P = StrStr (Config, L"&NvA=");
  if (HiiIsConfigHdrMatch (Config, &mGuid, NULL) && (P != NULL)) {
    mNvA = (UINT8)StrHexToUintn (P + 5);
    gRT->SetVariable (L"SetupTestNv", &mGuid, VAR_ATTR, sizeof (mNvA), &mNvA);
    DEBUG ((DEBUG_ERROR, "SETUPTEST route-nv value=%d\n", mNvA));
    *Progress = Config + StrLen (Config);
    return EFI_SUCCESS;
  }

  return EFI_NOT_FOUND;
}

STATIC
VOID
AddDynamicLine (
  VOID
  )
{
  VOID                *Start;
  VOID                *End;
  EFI_IFR_GUID_LABEL  *L;
  UINTN               I;
  CHAR16              Text[32];
  EFI_STRING_ID       Id;

  Start = HiiAllocateOpCodeHandle ();
  End   = HiiAllocateOpCodeHandle ();
  L     = (EFI_IFR_GUID_LABEL *)HiiCreateGuidOpCode (Start, &gEfiIfrTianoGuid, NULL, sizeof (EFI_IFR_GUID_LABEL));
  L->ExtendOpCode = EFI_IFR_EXTEND_OP_LABEL;
  L->Number       = LABEL_DYN_START;
  L               = (EFI_IFR_GUID_LABEL *)HiiCreateGuidOpCode (End, &gEfiIfrTianoGuid, NULL, sizeof (EFI_IFR_GUID_LABEL));
  L->ExtendOpCode = EFI_IFR_EXTEND_OP_LABEL;
  L->Number       = LABEL_DYN_END;
  mDynCount++;
  for (I = 0; I < mDynCount; I++) {
    UnicodeSPrint (Text, sizeof (Text), L"Dynamic line %d", I + 1);
    Id = HiiSetString (mHii, 0, Text, NULL);
    HiiCreateTextOpCode (Start, Id, STRING_TOKEN (STR_EMPTY), 0);
  }

  HiiUpdateForm (mHii, &mGuid, FORM_CALLBACK, Start, End);
  HiiFreeOpCodeHandle (Start);
  HiiFreeOpCodeHandle (End);
  DEBUG ((DEBUG_ERROR, "SETUPTEST dynamic lines=%d\n", mDynCount));
}

STATIC
EFI_STATUS
EFIAPI
Callback (
  IN  CONST EFI_HII_CONFIG_ACCESS_PROTOCOL  *This,
  IN  EFI_BROWSER_ACTION                    Action,
  IN  EFI_QUESTION_ID                       QuestionId,
  IN  UINT8                                 Type,
  IN  EFI_IFR_TYPE_VALUE                    *Value,
  OUT EFI_BROWSER_ACTION_REQUEST            *ActionRequest
  )
{
  CHAR16  *S;

  switch (QuestionId) {
    case QID_REJECT:
      if (Action == EFI_BROWSER_ACTION_CHANGING) {
        DEBUG ((DEBUG_ERROR, "SETUPTEST reject-changing\n"));
        return EFI_INVALID_PARAMETER;
      }

      return EFI_UNSUPPORTED;

    case QID_UPDATE:
      if (Action == EFI_BROWSER_ACTION_CHANGED) {
        AddDynamicLine ();
        return EFI_SUCCESS;
      }

      return EFI_UNSUPPORTED;

    case QID_PASSWORD:
      if (Action != EFI_BROWSER_ACTION_CHANGING) {
        return EFI_UNSUPPORTED;
      }

      if (Value->string == 0) {
        mPwState = 0;
        return EFI_SUCCESS;
      }

      S = HiiGetString (mHii, Value->string, NULL);
      if (S == NULL) {
        return EFI_NOT_READY;
      }

      if (mPwState == 0) {
        if (mPw[0] == 0) {
          mPwState = 1;                 // no old password
          FreePool (S);
          return (*S == 0) ? EFI_SUCCESS : EFI_SUCCESS;
        }

        if (*S == 0) {
          FreePool (S);
          return EFI_ALREADY_STARTED;   // old password required
        }

        if (StrCmp (S, mPw) == 0) {
          mPwState = 1;
          FreePool (S);
          return EFI_SUCCESS;
        }

        FreePool (S);
        DEBUG ((DEBUG_ERROR, "SETUPTEST pw-wrong\n"));
        return EFI_NOT_READY;
      }

      // mPwState == 1: new password
      StrnCpyS (mPw, ARRAY_SIZE (mPw), S, ARRAY_SIZE (mPw) - 1);
      mPwState = 0;
      FreePool (S);
      gRT->SetVariable (L"SetupTestPw", &mGuid, VAR_ATTR, StrSize (mPw), mPw);
      DEBUG ((DEBUG_ERROR, "SETUPTEST pw-set len=%d\n", StrLen (mPw)));
      return EFI_SUCCESS;

    default:
      return EFI_UNSUPPORTED;
  }
}

STATIC EFI_HII_CONFIG_ACCESS_PROTOCOL  mAccess = { ExtractConfig, RouteConfig, Callback };

/**
  Add a pre-UEFI 2.3.1 EFI variable storage (EFI_IFR_VARSTORE_EFI without
  Size/Name: every question names its own variable) and a numeric question
  using it. VfrCompile can no longer emit this form, so it is built here.
**/
STATIC
VOID
AddLegacyStorage (
  VOID
  )
{
  VOID                *Start;
  VOID                *End;
  EFI_IFR_GUID_LABEL  *L;

  #pragma pack(1)
  struct {
    EFI_IFR_OP_HEADER    Header;
    EFI_VARSTORE_ID      VarStoreId;
    EFI_GUID             Guid;
    UINT32               Attributes;
  } Vs;
  #pragma pack()

  Start = HiiAllocateOpCodeHandle ();
  End   = HiiAllocateOpCodeHandle ();
  if ((Start == NULL) || (End == NULL)) {
    return;
  }

  L               = (EFI_IFR_GUID_LABEL *)HiiCreateGuidOpCode (Start, &gEfiIfrTianoGuid, NULL, sizeof (EFI_IFR_GUID_LABEL));
  L->ExtendOpCode = EFI_IFR_EXTEND_OP_LABEL;
  L->Number       = LABEL_LEGACY_START;
  L               = (EFI_IFR_GUID_LABEL *)HiiCreateGuidOpCode (End, &gEfiIfrTianoGuid, NULL, sizeof (EFI_IFR_GUID_LABEL));
  L->ExtendOpCode = EFI_IFR_EXTEND_OP_LABEL;
  L->Number       = LABEL_LEGACY_END;

  ZeroMem (&Vs, sizeof (Vs));
  Vs.Header.OpCode = EFI_IFR_VARSTORE_EFI_OP;
  Vs.Header.Length = (UINT8)sizeof (Vs);
  Vs.VarStoreId    = VARSTORE_LEGACY;
  CopyGuid (&Vs.Guid, &mGuid);
  Vs.Attributes = VAR_ATTR;
  HiiCreateRawOpCodes (Start, (UINT8 *)&Vs, sizeof (Vs));
  HiiCreateNumericOpCode (
    Start,
    QID_LEGACY,
    VARSTORE_LEGACY,
    STRING_TOKEN (STR_LEGACY_NAME),         // VarStoreInfo.VarName: the variable
    STRING_TOKEN (STR_LEGACY),
    STRING_TOKEN (STR_EMPTY),
    0,
    EFI_IFR_NUMERIC_SIZE_1 | EFI_IFR_DISPLAY_UINT_DEC,
    0,
    200,
    1,
    NULL
    );
  HiiUpdateForm (mHii, &mGuid, FORM_EXPR, Start, End);
  HiiFreeOpCodeHandle (Start);
  HiiFreeOpCodeHandle (End);
}

EFI_STATUS
EFIAPI
SetupTestDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS       Status;
  SETUP_TEST_DATA  D;
  UINTN            Size;

  Status = gBS->LocateProtocol (&gEfiHiiConfigRoutingProtocolGuid, NULL, (VOID **)&mRouting);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Size = sizeof (D);
  if (gRT->GetVariable (L"SetupTestData", &mGuid, NULL, &Size, &D) == EFI_NOT_FOUND) {
    ZeroMem (&D, sizeof (D));
    D.Check      = 1;
    D.Choice     = 1;
    D.Num        = 100;
    CopyMem (D.Str, L"abc", sizeof (L"abc"));
    D.Order[0]   = 1;
    D.Order[1]   = 2;
    D.Order[2]   = 3;
    D.Order[3]   = 4;
    D.Dep        = 7;
    D.Date.Year  = 2020;
    D.Date.Month = 1;
    D.Date.Day   = 2;
    D.Time.Hour  = 1;
    D.Time.Minute = 2;
    D.Time.Second = 3;
    gRT->SetVariable (L"SetupTestData", &mGuid, VAR_ATTR, sizeof (D), &D);
  }

  Size = sizeof (mBuf);
  gRT->GetVariable (L"SetupTestBuf", &mGuid, NULL, &Size, &mBuf);
  Size = sizeof (mNvA);
  gRT->GetVariable (L"SetupTestNv", &mGuid, NULL, &Size, &mNvA);
  Size = sizeof (mPw);
  gRT->GetVariable (L"SetupTestPw", &mGuid, NULL, &Size, mPw);
  mPw[ARRAY_SIZE (mPw) - 1] = 0;

  Status = gBS->InstallMultipleProtocolInterfaces (&mHandle, &gEfiDevicePathProtocolGuid, &mDp, &gEfiHiiConfigAccessProtocolGuid, &mAccess, NULL);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  mHii = HiiAddPackages (&mGuid, mHandle, SetupTestVfrBin, SetupTestDxeStrings, NULL);
  if (mHii != NULL) {
    AddLegacyStorage ();
  }

  LogData ("boot");
  return (mHii != NULL) ? EFI_SUCCESS : EFI_OUT_OF_RESOURCES;
}
