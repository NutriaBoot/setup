/** @file
  Storage handling: load through HII Config Routing, edit copy vs. saved copy,
  question value get/set, submit with per-storage result, defaults, and the
  data side of EFI_FORM_BROWSER2_PROTOCOL.BrowserCallback.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "FormBrowser.h"

STATIC
CHAR16 *
CatStrings (
  IN CONST CHAR16  *A,
  IN CONST CHAR16  *B
  )
{
  UINTN   N;
  CHAR16  *R;

  N = StrLen (A) + StrLen (B) + 1;
  R = AllocateZeroPool (N * sizeof (CHAR16));
  if (R != NULL) {
    StrCpyS (R, N, A);
    StrCatS (R, N, B);
  }

  return R;
}

STATIC
CHAR16 *
BlockRequest (
  IN FB_STORAGE  *S
  )
{
  CHAR16  Tail[48];

  UnicodeSPrint (Tail, sizeof (Tail), L"&OFFSET=0&WIDTH=%04x", S->Size);
  return CatStrings (S->ConfigHdr, Tail);
}

/**
  Find "&Name=" in a <ConfigResp> and return an allocated copy of the value.
**/
STATIC
CHAR16 *
FindNameValue (
  IN CONST CHAR16  *Resp,
  IN CONST CHAR16  *Name
  )
{
  CONST CHAR16  *P;
  UINTN         Len;
  UINTN         N;
  CHAR16        *V;

  Len = StrLen (Name);
  for (P = Resp; P != NULL && *P != 0; P = StrStr (P + 1, L"&")) {
    if (*P == L'&') {
      P++;
    }

    if ((StrnCmp (P, Name, Len) == 0) && (P[Len] == L'=')) {
      P += Len + 1;
      for (N = 0; P[N] != 0 && P[N] != L'&'; N++) {
      }

      V = AllocateZeroPool ((N + 1) * sizeof (CHAR16));
      if (V != NULL) {
        CopyMem (V, P, N * sizeof (CHAR16));
      }

      return V;
    }

    if (P == Resp) {
      // keep scanning from the next '&'
    }
  }

  return NULL;
}

/**
  Routing returns <MultiConfigAltResp>: the current values followed by
  "&GUID=...&ALTCFG=..." sections with defaults. Keep only the first part.
**/
STATIC
VOID
CutAltCfg (
  IN OUT CHAR16  *Resp
  )
{
  CHAR16  *Alt;

  Alt = StrStr (Resp + 1, L"&GUID=");
  if (Alt != NULL) {
    *Alt = 0;
  }
}

/**
  Legacy EFI variable storage: read one question variable into Raw.
  A missing variable reads as zero bytes (the question shows zero / empty).
**/
STATIC
EFI_STATUS
LoadRawVariable (
  IN FB_STORAGE     *S,
  IN FB_NAME_VALUE  *Nv
  )
{
  EFI_STATUS  Status;
  UINTN       Size;

  if (Nv->Raw != NULL) {
    FreePool (Nv->Raw);
    Nv->Raw = NULL;
  }

  if (Nv->RawSaved != NULL) {
    FreePool (Nv->RawSaved);
    Nv->RawSaved = NULL;
  }

  Nv->RawSize      = 0;
  Nv->RawSavedSize = 0;
  Size             = 0;
  Status           = gRT->GetVariable (Nv->Name, &S->Guid, NULL, &Size, NULL);
  if (Status == EFI_NOT_FOUND) {
    return EFI_SUCCESS;
  }

  if (Status != EFI_BUFFER_TOO_SMALL) {
    return Status;
  }

  Nv->Raw      = AllocateZeroPool (Size);
  Nv->RawSaved = AllocateZeroPool (Size);
  if ((Nv->Raw == NULL) || (Nv->RawSaved == NULL)) {
    return EFI_OUT_OF_RESOURCES;
  }

  Status = gRT->GetVariable (Nv->Name, &S->Guid, NULL, &Size, Nv->Raw);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  CopyMem (Nv->RawSaved, Nv->Raw, Size);
  Nv->RawSize      = Size;
  Nv->RawSavedSize = Size;
  return EFI_SUCCESS;
}

EFI_STATUS
FbLoadStorage (
  IN FB_FORMSET  *FormSet,
  IN FB_STORAGE  *S
  )
{
  EFI_STATUS  Status;
  CHAR16      *Request;
  CHAR16      *Results;
  EFI_STRING  Progress;
  UINTN       Len;
  UINTN       I;
  UINTN       N;

  if (S->Loaded) {
    return S->LoadFailed ? EFI_DEVICE_ERROR : EFI_SUCCESS;
  }

  S->Loaded = TRUE;
  Results   = NULL;
  switch (S->Type) {
    case FbStorageBuffer:
    case FbStorageEfiBuffer:
      Request = BlockRequest (S);
      if (Request == NULL) {
        Status = EFI_OUT_OF_RESOURCES;
        break;
      }

      Status = gFbConfigRouting->ExtractConfig (gFbConfigRouting, Request, &Progress, &Results);
      if (EFI_ERROR (Status) && (FormSet->ConfigAccess != NULL) && (S->Type == FbStorageBuffer)) {
        Status = FormSet->ConfigAccess->ExtractConfig (FormSet->ConfigAccess, Request, &Progress, &Results);
      }

      if (EFI_ERROR (Status)) {
        DEBUG ((DEBUG_ERROR, "FormBrowser: ExtractConfig %r: %s\n", Status, Request));
      }
      FreePool (Request);
      if (!EFI_ERROR (Status) && (Results != NULL)) {
        CutAltCfg (Results);
        Len    = S->Size;
        Status = gFbConfigRouting->ConfigToBlock (gFbConfigRouting, Results, S->Edit, &Len, &Progress);
        if (EFI_ERROR (Status)) {
          DEBUG ((DEBUG_ERROR, "FormBrowser: ConfigToBlock %r (size %d) at: %.60s\n", Status, S->Size, Progress));
        }

        FreePool (Results);
      } else if (S->Type == FbStorageEfiBuffer) {
        // Fall back to the variable itself.
        Len    = S->Size;
        Status = gRT->GetVariable (S->Name, &S->Guid, NULL, &Len, S->Edit);
        if (Status == EFI_NOT_FOUND) {
          ZeroMem (S->Edit, S->Size);
          Status = EFI_SUCCESS;
        }
      }

      if (!EFI_ERROR (Status)) {
        CopyMem (S->Saved, S->Edit, S->Size);
      }

      break;

    case FbStorageNameValue:
      Request = AllocateCopyPool (StrSize (S->ConfigHdr), S->ConfigHdr);
      for (I = 0; I < S->NvCount && Request != NULL; I++) {
        CHAR16  *Tmp  = CatStrings (Request, L"&");
        CHAR16  *Tmp2 = (Tmp != NULL) ? CatStrings (Tmp, S->Nv[I].Name) : NULL;
        FreePool (Request);
        if (Tmp != NULL) {
          FreePool (Tmp);
        }

        Request = Tmp2;
      }

      if (Request == NULL) {
        Status = EFI_OUT_OF_RESOURCES;
        break;
      }

      Status = gFbConfigRouting->ExtractConfig (gFbConfigRouting, Request, &Progress, &Results);
      if (EFI_ERROR (Status) && (FormSet->ConfigAccess != NULL)) {
        Status = FormSet->ConfigAccess->ExtractConfig (FormSet->ConfigAccess, Request, &Progress, &Results);
      }

      FreePool (Request);
      if (!EFI_ERROR (Status) && (Results != NULL)) {
        CutAltCfg (Results);
        N = 0;
        for (I = 0; I < S->NvCount; I++) {
          S->Nv[I].Value = FindNameValue (Results, S->Nv[I].Name);
          if (S->Nv[I].Value == NULL) {
            S->Nv[I].Value = AllocateCopyPool (sizeof (L"0"), L"0");
          } else {
            N++;
          }

          S->Nv[I].Saved = AllocateCopyPool (StrSize (S->Nv[I].Value), S->Nv[I].Value);
        }

        FreePool (Results);
      }

      break;

    case FbStorageEfiVariable:
      // Pre-UEFI 2.3.1 storage: every question has its own variable.
      Status = EFI_SUCCESS;
      for (I = 0; I < S->NvCount && !EFI_ERROR (Status); I++) {
        Status = LoadRawVariable (S, &S->Nv[I]);
      }

      break;

    default:
      Status = EFI_UNSUPPORTED;
      break;
  }

  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "FormBrowser: load varstore %s %g failed: %r\n", S->Name != NULL ? S->Name : L"(nv)", &S->Guid, Status));
    S->LoadFailed = TRUE;
  }

  return Status;
}

EFI_STATUS
FbLoadAllStorages (
  IN FB_FORMSET  *FormSet
  )
{
  LIST_ENTRY  *L;
  EFI_STATUS  Status;

  Status = EFI_SUCCESS;
  for (L = GetFirstNode (&FormSet->Storages); !IsNull (&FormSet->Storages, L); L = GetNextNode (&FormSet->Storages, L)) {
    if (EFI_ERROR (FbLoadStorage (FormSet, FB_STORAGE_FROM_LINK (L)))) {
      Status = EFI_DEVICE_ERROR;
    }
  }

  return Status;
}

STATIC
UINT64
ReadBits (
  IN UINT8   *Buf,
  IN UINTN   BitOffset,
  IN UINTN   BitWidth
  )
{
  UINT64  V;
  UINTN   I;

  V = 0;
  for (I = 0; I < BitWidth; I++) {
    if ((Buf[(BitOffset + I) / 8] >> ((BitOffset + I) % 8)) & 1) {
      V |= LShiftU64 (1, I);
    }
  }

  return V;
}

STATIC
VOID
WriteBits (
  IN UINT8   *Buf,
  IN UINTN   BitOffset,
  IN UINTN   BitWidth,
  IN UINT64  V
  )
{
  UINTN  I;
  UINTN  B;

  for (I = 0; I < BitWidth; I++) {
    B = BitOffset + I;
    if ((RShiftU64 (V, I) & 1) != 0) {
      Buf[B / 8] |= (UINT8)(1 << (B % 8));
    } else {
      Buf[B / 8] &= (UINT8) ~(1 << (B % 8));
    }
  }
}

STATIC
BOOLEAN
IsStringQuestion (
  IN FB_STATEMENT  *St
  )
{
  return (BOOLEAN)(St->Op == EFI_IFR_STRING_OP || St->Op == EFI_IFR_PASSWORD_OP);
}

/**
  Convert bytes of a question to its EFI_HII_VALUE.
**/
STATIC
EFI_STATUS
BytesToValue (
  IN  FB_STATEMENT   *St,
  IN  UINT8          *Src,
  OUT EFI_HII_VALUE  *V
  )
{
  FbFreeValue (V);
  ZeroMem (&V->Value, sizeof (V->Value));
  if (IsStringQuestion (St)) {
    V->Type      = EFI_IFR_TYPE_STRING;
    V->BufferLen = (UINT16)(St->Width + sizeof (CHAR16));
    V->Buffer    = AllocateZeroPool (V->BufferLen);
    if (V->Buffer == NULL) {
      return EFI_OUT_OF_RESOURCES;
    }

    CopyMem (V->Buffer, Src, St->Width);
    return EFI_SUCCESS;
  }

  if (St->Op == EFI_IFR_ORDERED_LIST_OP) {
    V->Type      = EFI_IFR_TYPE_BUFFER;
    V->BufferLen = St->Width;
    V->Buffer    = AllocateCopyPool (St->Width, Src);
    return (V->Buffer != NULL) ? EFI_SUCCESS : EFI_OUT_OF_RESOURCES;
  }

  if (St->Width > sizeof (V->Value)) {
    return EFI_UNSUPPORTED;
  }

  V->Type = (St->ValueType != 0) ? St->ValueType : St->Value.Type;
  if (St->Op == EFI_IFR_DATE_OP) {
    V->Type = EFI_IFR_TYPE_DATE;
  } else if (St->Op == EFI_IFR_TIME_OP) {
    V->Type = EFI_IFR_TYPE_TIME;
  } else if (St->Op == EFI_IFR_REF_OP) {
    V->Type = EFI_IFR_TYPE_REF;
  } else if (St->Op == EFI_IFR_CHECKBOX_OP) {
    V->Type = EFI_IFR_TYPE_BOOLEAN;
  }

  CopyMem (&V->Value, Src, St->Width);
  if (V->Type == EFI_IFR_TYPE_BOOLEAN) {
    V->Value.b = (BOOLEAN)(V->Value.u8 != 0);
  }

  return EFI_SUCCESS;
}

STATIC
VOID
ValueToBytes (
  IN  FB_STATEMENT   *St,
  IN  EFI_HII_VALUE  *V,
  OUT UINT8          *Dst
  )
{
  if (IsStringQuestion (St) || (St->Op == EFI_IFR_ORDERED_LIST_OP)) {
    ZeroMem (Dst, St->Width);
    if (V->Buffer != NULL) {
      CopyMem (Dst, V->Buffer, MIN (V->BufferLen, St->Width));
    }

    return;
  }

  CopyMem (Dst, &V->Value, MIN (St->Width, sizeof (V->Value)));
}

/**
  Hex string of a name/value pair <-> value. Numbers are big-endian hex text;
  strings are 4 hex digits per CHAR16.
**/
STATIC
EFI_STATUS
NvToValue (
  IN  FB_STATEMENT   *St,
  IN  CONST CHAR16   *Hex,
  OUT EFI_HII_VALUE  *V
  )
{
  UINTN   Len;
  UINTN   I;
  CHAR16  Ch[5];

  FbFreeValue (V);
  ZeroMem (&V->Value, sizeof (V->Value));
  if (IsStringQuestion (St)) {
    Len          = StrLen (Hex) / 4;
    V->Type      = EFI_IFR_TYPE_STRING;
    V->BufferLen = (UINT16)(MAX (Len + 1, (UINTN)St->MaxSize + 1) * sizeof (CHAR16));
    V->Buffer    = AllocateZeroPool (V->BufferLen);
    if (V->Buffer == NULL) {
      return EFI_OUT_OF_RESOURCES;
    }

    Ch[4] = 0;
    for (I = 0; I < Len; I++) {
      CopyMem (Ch, Hex + I * 4, 4 * sizeof (CHAR16));
      ((CHAR16 *)V->Buffer)[I] = (CHAR16)StrHexToUintn (Ch);
    }

    return EFI_SUCCESS;
  }

  if ((St->Op == EFI_IFR_ORDERED_LIST_OP) || (St->Width > 8)) {
    return EFI_UNSUPPORTED;
  }

  FbSetU64 (V, (St->Op == EFI_IFR_CHECKBOX_OP) ? EFI_IFR_TYPE_BOOLEAN : St->ValueType, StrHexToUint64 (Hex));
  if ((St->Op == EFI_IFR_DATE_OP) || (St->Op == EFI_IFR_TIME_OP)) {
    UINT64  X = StrHexToUint64 (Hex);
    V->Type = (St->Op == EFI_IFR_DATE_OP) ? EFI_IFR_TYPE_DATE : EFI_IFR_TYPE_TIME;
    CopyMem (&V->Value, &X, St->Width);
  }

  return EFI_SUCCESS;
}

STATIC
CHAR16 *
ValueToNv (
  IN FB_STATEMENT   *St,
  IN EFI_HII_VALUE  *V
  )
{
  CHAR16  *Hex;
  UINTN   Len;
  UINTN   I;
  UINT64  X;

  if (IsStringQuestion (St)) {
    Len = (V->Buffer != NULL) ? StrLen ((CHAR16 *)V->Buffer) : 0;
    Hex = AllocateZeroPool ((Len * 4 + 1) * sizeof (CHAR16));
    if (Hex != NULL) {
      for (I = 0; I < Len; I++) {
        UnicodeSPrint (Hex + I * 4, 5 * sizeof (CHAR16), L"%04x", ((CHAR16 *)V->Buffer)[I]);
      }
    }

    return Hex;
  }

  X = 0;
  CopyMem (&X, &V->Value, MIN (St->Width, sizeof (X)));
  Hex = AllocateZeroPool (40);
  if (Hex != NULL) {
    UnicodeSPrint (Hex, 40, L"%0*lx", (UINTN)St->Width * 2, X);
  }

  return Hex;
}

STATIC
FB_NAME_VALUE *
FindNv (
  IN FB_FORMSET    *FormSet,
  IN FB_STATEMENT  *St
  )
{
  CHAR16  *Name;
  UINTN   I;

  Name = HiiGetString (FormSet->HiiHandle, St->VarName, NULL);
  if (Name == NULL) {
    return NULL;
  }

  for (I = 0; I < St->Storage->NvCount; I++) {
    if (StrCmp (St->Storage->Nv[I].Name, Name) == 0) {
      FreePool (Name);
      return &St->Storage->Nv[I];
    }
  }

  FreePool (Name);
  return NULL;
}

EFI_STATUS
FbGetQuestionValue (
  IN FB_FORMSET    *FormSet,
  IN FB_STATEMENT  *St
  )
{
  EFI_STATUS     Status;
  FB_STORAGE     *S;
  EFI_TIME       Time;
  FB_NAME_VALUE  *Nv;
  UINT64         X;

  St->ValueValid = FALSE;
  if (!St->IsQuestion || St->Unsupported) {
    return EFI_UNSUPPORTED;
  }

  S = St->Storage;
  if (S == NULL) {
    if ((St->Op == EFI_IFR_DATE_OP) || (St->Op == EFI_IFR_TIME_OP)) {
      Status = gRT->GetTime (&Time, NULL);
      if (EFI_ERROR (Status)) {
        return Status;
      }

      ZeroMem (&St->Value.Value, sizeof (St->Value.Value));
      if (St->Op == EFI_IFR_DATE_OP) {
        St->Value.Type             = EFI_IFR_TYPE_DATE;
        St->Value.Value.date.Year  = Time.Year;
        St->Value.Value.date.Month = Time.Month;
        St->Value.Value.date.Day   = Time.Day;
      } else {
        St->Value.Type               = EFI_IFR_TYPE_TIME;
        St->Value.Value.time.Hour    = Time.Hour;
        St->Value.Value.time.Minute  = Time.Minute;
        St->Value.Value.time.Second  = Time.Second;
      }

      St->ValueValid = TRUE;
      return EFI_SUCCESS;
    }

    // Value lives only in the browser (callback questions, actions, refs).
    if (IsStringQuestion (St) && (St->Value.Buffer == NULL)) {
      St->Value.BufferLen = (UINT16)((St->MaxSize + 1) * sizeof (CHAR16));
      St->Value.Buffer    = AllocateZeroPool (St->Value.BufferLen);
    }

    if (St->Op == EFI_IFR_ORDERED_LIST_OP) {
      return EFI_UNSUPPORTED;     // ordered list needs storage
    }

    St->ValueValid = TRUE;
    return EFI_SUCCESS;
  }

  if (EFI_ERROR (FbLoadStorage (FormSet, S))) {
    return EFI_DEVICE_ERROR;
  }

  switch (S->Type) {
    case FbStorageBuffer:
    case FbStorageEfiBuffer:
      if (St->BitField) {
        X = ReadBits (S->Edit, St->VarOffset, St->Width);
        FbFreeValue (&St->Value);
        FbSetU64 (&St->Value, (St->Op == EFI_IFR_CHECKBOX_OP) ? EFI_IFR_TYPE_BOOLEAN : EFI_IFR_TYPE_NUM_SIZE_32, X);
        Status = EFI_SUCCESS;
      } else {
        Status = BytesToValue (St, S->Edit + St->VarOffset, &St->Value);
      }

      break;
    case FbStorageNameValue:
      Nv = FindNv (FormSet, St);
      Status = (Nv != NULL && Nv->Value != NULL) ? NvToValue (St, Nv->Value, &St->Value) : EFI_NOT_FOUND;
      break;
    case FbStorageEfiVariable:
      Nv = FindNv (FormSet, St);
      if ((Nv == NULL) || St->BitField || (St->Width == 0)) {
        Status = (Nv == NULL) ? EFI_NOT_FOUND : EFI_UNSUPPORTED;
        break;
      }

      {
        UINT8  *Tmp = AllocateZeroPool (St->Width);
        if (Tmp == NULL) {
          Status = EFI_OUT_OF_RESOURCES;
          break;
        }

        if (Nv->Raw != NULL) {
          CopyMem (Tmp, Nv->Raw, MIN (Nv->RawSize, St->Width));
        }

        Status = BytesToValue (St, Tmp, &St->Value);
        FreePool (Tmp);
      }

      break;
    default:
      Status = EFI_UNSUPPORTED;
      break;
  }

  St->ValueValid = (BOOLEAN) !EFI_ERROR (Status);
  return Status;
}

EFI_STATUS
FbSetQuestionValue (
  IN FB_FORMSET     *FormSet,
  IN FB_STATEMENT   *St,
  IN EFI_HII_VALUE  *Value
  )
{
  EFI_STATUS     Status;
  FB_STORAGE     *S;
  EFI_TIME       Time;
  FB_NAME_VALUE  *Nv;
  CHAR16         *Hex;
  UINT8          *Tmp;

  if (!St->IsQuestion || St->Unsupported) {
    return EFI_UNSUPPORTED;
  }

  S = St->Storage;
  if (S == NULL) {
    if ((St->Op == EFI_IFR_DATE_OP) || (St->Op == EFI_IFR_TIME_OP)) {
      // Real time clock: applied immediately, like the reference browser.
      Status = gRT->GetTime (&Time, NULL);
      if (EFI_ERROR (Status)) {
        return Status;
      }

      if (St->Op == EFI_IFR_DATE_OP) {
        Time.Year  = Value->Value.date.Year;
        Time.Month = Value->Value.date.Month;
        Time.Day   = Value->Value.date.Day;
      } else {
        Time.Hour   = Value->Value.time.Hour;
        Time.Minute = Value->Value.time.Minute;
        Time.Second = Value->Value.time.Second;
      }

      Status = gRT->SetTime (&Time);
      if (EFI_ERROR (Status)) {
        return Status;
      }
    }
  } else {
    if (EFI_ERROR (FbLoadStorage (FormSet, S))) {
      return EFI_DEVICE_ERROR;
    }

    switch (S->Type) {
      case FbStorageBuffer:
      case FbStorageEfiBuffer:
        if (St->BitField) {
          WriteBits (S->Edit, St->VarOffset, St->Width, FbValueToU64 (Value));
        } else {
          Tmp = AllocateZeroPool (St->Width);
          if (Tmp == NULL) {
            return EFI_OUT_OF_RESOURCES;
          }

          ValueToBytes (St, Value, Tmp);
          CopyMem (S->Edit + St->VarOffset, Tmp, St->Width);
          FreePool (Tmp);
        }

        break;
      case FbStorageNameValue:
        Nv = FindNv (FormSet, St);
        if (Nv == NULL) {
          return EFI_NOT_FOUND;
        }

        Hex = ValueToNv (St, Value);
        if (Hex == NULL) {
          return EFI_OUT_OF_RESOURCES;
        }

        if (Nv->Value != NULL) {
          FreePool (Nv->Value);
        }

        Nv->Value = Hex;
        break;
      case FbStorageEfiVariable:
        Nv = FindNv (FormSet, St);
        if ((Nv == NULL) || St->BitField || (St->Width == 0)) {
          return (Nv == NULL) ? EFI_NOT_FOUND : EFI_UNSUPPORTED;
        }

        if (Nv->RawSize < St->Width) {
          Tmp = AllocateZeroPool (St->Width);
          if (Tmp == NULL) {
            return EFI_OUT_OF_RESOURCES;
          }

          if (Nv->Raw != NULL) {
            CopyMem (Tmp, Nv->Raw, Nv->RawSize);
            FreePool (Nv->Raw);
          }

          Nv->Raw     = Tmp;
          Nv->RawSize = St->Width;
        }

        ValueToBytes (St, Value, Nv->Raw);
        break;
      default:
        return EFI_UNSUPPORTED;
    }
  }

  if (&St->Value != Value) {
    FbFreeValue (&St->Value);
    CopyMem (&St->Value, Value, sizeof (EFI_HII_VALUE));
    if ((Value->Buffer != NULL) && (Value->BufferLen > 0)) {
      St->Value.Buffer = AllocateCopyPool (Value->BufferLen, Value->Buffer);
    }
  }

  // Re-read so the value reflects exactly what storage holds.
  if (S != NULL) {
    FbGetQuestionValue (FormSet, St);
  } else {
    St->ValueValid = TRUE;
  }

  return EFI_SUCCESS;
}

BOOLEAN
FbStorageDirty (
  IN FB_STORAGE  *S
  )
{
  UINTN  I;

  if (!S->Loaded || S->LoadFailed) {
    return FALSE;
  }

  switch (S->Type) {
    case FbStorageBuffer:
    case FbStorageEfiBuffer:
      return (BOOLEAN)(CompareMem (S->Edit, S->Saved, S->Size) != 0);
    case FbStorageNameValue:
      for (I = 0; I < S->NvCount; I++) {
        if ((S->Nv[I].Value != NULL) && (S->Nv[I].Saved != NULL) && (StrCmp (S->Nv[I].Value, S->Nv[I].Saved) != 0)) {
          return TRUE;
        }
      }

      return FALSE;
    case FbStorageEfiVariable:
      for (I = 0; I < S->NvCount; I++) {
        if ((S->Nv[I].RawSize != S->Nv[I].RawSavedSize) ||
            ((S->Nv[I].RawSize > 0) && (CompareMem (S->Nv[I].Raw, S->Nv[I].RawSaved, S->Nv[I].RawSize) != 0)))
        {
          return TRUE;
        }
      }

      return FALSE;
    default:
      return FALSE;
  }
}

BOOLEAN
FbFormSetDirty (
  IN FB_FORMSET  *FormSet
  )
{
  LIST_ENTRY  *L;

  for (L = GetFirstNode (&FormSet->Storages); !IsNull (&FormSet->Storages, L); L = GetNextNode (&FormSet->Storages, L)) {
    if (FbStorageDirty (FB_STORAGE_FROM_LINK (L))) {
      return TRUE;
    }
  }

  return FALSE;
}

STATIC
EFI_STATUS
SubmitStorage (
  IN FB_FORMSET  *FormSet,
  IN FB_STORAGE  *S
  )
{
  EFI_STATUS  Status;
  CHAR16      *Request;
  CHAR16      *Resp;
  CHAR16      *Tmp;
  EFI_STRING  Progress;
  UINTN       I;

  Resp = NULL;
  switch (S->Type) {
    case FbStorageBuffer:
    case FbStorageEfiBuffer:
      Request = BlockRequest (S);
      if (Request == NULL) {
        return EFI_OUT_OF_RESOURCES;
      }

      Status = gFbConfigRouting->BlockToConfig (gFbConfigRouting, Request, S->Edit, S->Size, &Resp, &Progress);
      FreePool (Request);
      if (EFI_ERROR (Status)) {
        return Status;
      }

      Status = gFbConfigRouting->RouteConfig (gFbConfigRouting, Resp, &Progress);
      if (EFI_ERROR (Status) && (S->Type == FbStorageBuffer) && (FormSet->ConfigAccess != NULL)) {
        Status = FormSet->ConfigAccess->RouteConfig (FormSet->ConfigAccess, Resp, &Progress);
      }

      if (EFI_ERROR (Status) && (S->Type == FbStorageEfiBuffer)) {
        Status = gRT->SetVariable (S->Name, &S->Guid, S->Attributes, S->Size, S->Edit);
      }

      FreePool (Resp);
      if (!EFI_ERROR (Status)) {
        CopyMem (S->Saved, S->Edit, S->Size);
      }

      return Status;

    case FbStorageNameValue:
      Resp = AllocateCopyPool (StrSize (S->ConfigHdr), S->ConfigHdr);
      for (I = 0; I < S->NvCount && Resp != NULL; I++) {
        CHAR16  Part[8];
        Tmp = CatStrings (Resp, L"&");
        FreePool (Resp);
        Resp = (Tmp != NULL) ? CatStrings (Tmp, S->Nv[I].Name) : NULL;
        if (Tmp != NULL) {
          FreePool (Tmp);
        }

        if (Resp == NULL) {
          break;
        }

        StrCpyS (Part, ARRAY_SIZE (Part), L"=");
        Tmp = CatStrings (Resp, Part);
        FreePool (Resp);
        Resp = (Tmp != NULL) ? CatStrings (Tmp, S->Nv[I].Value != NULL ? S->Nv[I].Value : L"0") : NULL;
        if (Tmp != NULL) {
          FreePool (Tmp);
        }
      }

      if (Resp == NULL) {
        return EFI_OUT_OF_RESOURCES;
      }

      Status = gFbConfigRouting->RouteConfig (gFbConfigRouting, Resp, &Progress);
      if (EFI_ERROR (Status) && (FormSet->ConfigAccess != NULL)) {
        Status = FormSet->ConfigAccess->RouteConfig (FormSet->ConfigAccess, Resp, &Progress);
      }

      FreePool (Resp);
      if (!EFI_ERROR (Status)) {
        for (I = 0; I < S->NvCount; I++) {
          if (S->Nv[I].Saved != NULL) {
            FreePool (S->Nv[I].Saved);
          }

          S->Nv[I].Saved = AllocateCopyPool (StrSize (S->Nv[I].Value), S->Nv[I].Value);
        }
      }

      return Status;

    case FbStorageEfiVariable:
      Status = EFI_SUCCESS;
      for (I = 0; I < S->NvCount; I++) {
        FB_NAME_VALUE  *Nv = &S->Nv[I];
        UINT8          *Copy;
        if ((Nv->RawSize == Nv->RawSavedSize) && ((Nv->RawSize == 0) || (CompareMem (Nv->Raw, Nv->RawSaved, Nv->RawSize) == 0))) {
          continue;
        }

        if (EFI_ERROR (gRT->SetVariable (Nv->Name, &S->Guid,
                         (S->Attributes != 0) ? S->Attributes : (EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS),
                         Nv->RawSize, Nv->Raw)))
        {
          Status = EFI_DEVICE_ERROR;      // keep going: report, save the rest
          continue;
        }

        Copy = AllocateCopyPool (Nv->RawSize, Nv->Raw);
        if (Copy != NULL) {
          if (Nv->RawSaved != NULL) {
            FreePool (Nv->RawSaved);
          }

          Nv->RawSaved     = Copy;
          Nv->RawSavedSize = Nv->RawSize;
        }
      }

      return Status;

    default:
      return EFI_UNSUPPORTED;
  }
}

EFI_STATUS
FbSubmitFormSet (
  IN  FB_FORMSET  *FormSet,
  OUT CHAR16      **FailedNames
  )
{
  LIST_ENTRY  *L;
  FB_STORAGE  *S;
  EFI_STATUS  Status;
  EFI_STATUS  Result;
  CHAR16      *Names;
  CHAR16      *Tmp;

  Result = EFI_SUCCESS;
  Names  = NULL;
  for (L = GetFirstNode (&FormSet->Storages); !IsNull (&FormSet->Storages, L); L = GetNextNode (&FormSet->Storages, L)) {
    S = FB_STORAGE_FROM_LINK (L);
    if (!FbStorageDirty (S)) {
      continue;
    }

    Status = SubmitStorage (FormSet, S);
    DEBUG ((DEBUG_INFO, "FormBrowser: submit %s %g: %r\n", S->Name != NULL ? S->Name : L"(nv)", &S->Guid, Status));
    if (EFI_ERROR (Status)) {
      Result = Status;
      Tmp    = CatStrings ((Names != NULL) ? Names : L"", (Names != NULL) ? L", " : L"");
      if (Names != NULL) {
        FreePool (Names);
      }

      Names = (Tmp != NULL) ? CatStrings (Tmp, (S->Name != NULL) ? S->Name : L"(name/value)") : NULL;
      if (Tmp != NULL) {
        FreePool (Tmp);
      }
    }
  }

  if (FailedNames != NULL) {
    *FailedNames = Names;
  } else if (Names != NULL) {
    FreePool (Names);
  }

  return Result;
}

VOID
FbDiscardFormSet (
  IN FB_FORMSET  *FormSet
  )
{
  LIST_ENTRY    *L;
  LIST_ENTRY    *Ls;
  FB_STORAGE    *S;
  UINTN         I;

  for (L = GetFirstNode (&FormSet->Storages); !IsNull (&FormSet->Storages, L); L = GetNextNode (&FormSet->Storages, L)) {
    S = FB_STORAGE_FROM_LINK (L);
    if (!S->Loaded || S->LoadFailed) {
      continue;
    }

    if ((S->Type == FbStorageBuffer) || (S->Type == FbStorageEfiBuffer)) {
      CopyMem (S->Edit, S->Saved, S->Size);
    } else if (S->Type == FbStorageNameValue) {
      for (I = 0; I < S->NvCount; I++) {
        if (S->Nv[I].Value != NULL) {
          FreePool (S->Nv[I].Value);
        }

        S->Nv[I].Value = AllocateCopyPool (StrSize (S->Nv[I].Saved), S->Nv[I].Saved);
      }
    } else if (S->Type == FbStorageEfiVariable) {
      for (I = 0; I < S->NvCount; I++) {
        FB_NAME_VALUE  *Nv = &S->Nv[I];
        if (Nv->Raw != NULL) {
          FreePool (Nv->Raw);
        }

        Nv->Raw     = (Nv->RawSavedSize > 0) ? AllocateCopyPool (Nv->RawSavedSize, Nv->RawSaved) : NULL;
        Nv->RawSize = (Nv->Raw != NULL) ? Nv->RawSavedSize : 0;
      }
    }
  }

  // Refresh cached question values.
  for (L = GetFirstNode (&FormSet->Forms); !IsNull (&FormSet->Forms, L); L = GetNextNode (&FormSet->Forms, L)) {
    FB_FORM  *F = FB_FORM_FROM_LINK (L);
    for (Ls = GetFirstNode (&F->Statements); !IsNull (&F->Statements, Ls); Ls = GetNextNode (&F->Statements, Ls)) {
      FB_STATEMENT  *St = FB_STATEMENT_FROM_LINK (Ls);
      if (St->IsQuestion && (St->Storage != NULL)) {
        FbGetQuestionValue (FormSet, St);
      }
    }
  }
}

/**
  Compute the default of one question. Returns EFI_NOT_FOUND when none.
**/
STATIC
EFI_STATUS
QuestionDefault (
  IN  FB_FORMSET     *FormSet,
  IN  FB_STATEMENT   *St,
  IN  UINT16         DefaultId,
  OUT EFI_HII_VALUE  *V
  )
{
  EFI_STATUS                  Status;
  EFI_BROWSER_ACTION_REQUEST  Req;
  UINTN                       I;
  UINTN                       N;

  ZeroMem (V, sizeof (*V));
  // 1. Driver callback
  if (((St->QuestionFlags & EFI_IFR_FLAG_CALLBACK) != 0) && (FormSet->ConfigAccess != NULL) &&
      (St->Op != EFI_IFR_ORDERED_LIST_OP) && !IsStringQuestion (St))
  {
    CopyMem (V, &St->Value, sizeof (*V));
    V->Buffer    = NULL;
    V->BufferLen = 0;
    Status       = FbCallback (FormSet, (EFI_BROWSER_ACTION)(EFI_BROWSER_ACTION_DEFAULT_STANDARD + DefaultId), St, V, &Req);
    if (!EFI_ERROR (Status)) {
      return EFI_SUCCESS;
    }
  }

  // 2. IFR defaults
  for (I = 0; I < St->DefaultCount; I++) {
    if (St->Defaults[I].DefaultId != DefaultId) {
      continue;
    }

    if (St->Defaults[I].Expr.Start != NULL) {
      Status = FbEvaluate (FormSet, St->Form, St, &St->Defaults[I].Expr, V);
      if (EFI_ERROR (Status)) {
        return Status;
      }
    } else {
      CopyMem (V, &St->Defaults[I].Value, sizeof (*V));
      if ((V->Buffer != NULL) && (V->BufferLen > 0)) {
        V->Buffer = AllocateCopyPool (V->BufferLen, V->Buffer);
      }
    }

    // Normalize numeric default to the question type.
    if ((St->Op == EFI_IFR_NUMERIC_OP) || (St->Op == EFI_IFR_ONE_OF_OP)) {
      FbSetU64 (V, St->ValueType, FbValueToU64 (V));
    } else if (St->Op == EFI_IFR_CHECKBOX_OP) {
      FbSetU64 (V, EFI_IFR_TYPE_BOOLEAN, FbValueToU64 (V));
    } else if ((St->Op == EFI_IFR_ORDERED_LIST_OP) && (V->Type == EFI_IFR_TYPE_BUFFER)) {
      UINT8  *B = AllocateZeroPool (St->Width);
      if (B != NULL) {
        CopyMem (B, V->Buffer, MIN (St->Width, V->BufferLen));
      }

      FbFreeValue (V);
      V->Type      = EFI_IFR_TYPE_BUFFER;
      V->Buffer    = B;
      V->BufferLen = St->Width;
    }

    return EFI_SUCCESS;
  }

  // 3. Ordered list without a default: options in IFR order.
  if ((St->Op == EFI_IFR_ORDERED_LIST_OP) && (St->OptionCount > 0) && (DefaultId == EFI_HII_DEFAULT_CLASS_STANDARD)) {
    UINT16  W = (UINT16)(St->Width / MAX (St->MaxContainers, 1));
    V->Type      = EFI_IFR_TYPE_BUFFER;
    V->BufferLen = St->Width;
    V->Buffer    = AllocateZeroPool (St->Width);
    if (V->Buffer == NULL) {
      return EFI_OUT_OF_RESOURCES;
    }

    for (N = 0, I = 0; I < St->OptionCount && N < St->MaxContainers; I++, N++) {
      CopyMem (V->Buffer + N * W, &St->Options[I].Value.Value, W);
    }

    return EFI_SUCCESS;
  }

  return EFI_NOT_FOUND;
}

EFI_STATUS
FbLoadDefaults (
  IN FB_FORMSET  *FormSet,
  IN UINT16      DefaultId
  )
{
  LIST_ENTRY     *L;
  LIST_ENTRY     *Ls;
  FB_FORM        *F;
  FB_STATEMENT   *St;
  EFI_HII_VALUE  V;
  EFI_STATUS     Result;

  Result = EFI_SUCCESS;
  for (L = GetFirstNode (&FormSet->Forms); !IsNull (&FormSet->Forms, L); L = GetNextNode (&FormSet->Forms, L)) {
    F = FB_FORM_FROM_LINK (L);
    for (Ls = GetFirstNode (&F->Statements); !IsNull (&F->Statements, Ls); Ls = GetNextNode (&F->Statements, Ls)) {
      St = FB_STATEMENT_FROM_LINK (Ls);
      if (!St->IsQuestion || St->Unsupported || (St->Op == EFI_IFR_ACTION_OP) || (St->Op == EFI_IFR_REF_OP) ||
          (St->Op == EFI_IFR_PASSWORD_OP))
      {
        continue;
      }

      // Never touch the real time clock as a "default".
      if (((St->Op == EFI_IFR_DATE_OP) || (St->Op == EFI_IFR_TIME_OP)) && (St->Storage == NULL)) {
        continue;
      }

      if (EFI_ERROR (QuestionDefault (FormSet, St, DefaultId, &V))) {
        continue;
      }

      if (EFI_ERROR (FbSetQuestionValue (FormSet, St, &V))) {
        Result = EFI_DEVICE_ERROR;
      }

      FbFreeValue (&V);
    }
  }

  return Result;
}

STATIC
FB_STORAGE *
LookupStorage (
  IN  FB_FORMSET      *Preferred,
  IN  CONST EFI_GUID  *Guid OPTIONAL,
  IN  CONST CHAR16    *Name OPTIONAL,
  OUT FB_FORMSET      **Owner
  )
{
  LIST_ENTRY  *Lf;
  LIST_ENTRY  *L;
  FB_FORMSET  *Fs;
  FB_STORAGE  *S;
  UINTN       Pass;

  for (Pass = 0; Pass < 2; Pass++) {
    for (Lf = GetFirstNode (&gFbSession->FormSets); !IsNull (&gFbSession->FormSets, Lf); Lf = GetNextNode (&gFbSession->FormSets, Lf)) {
      Fs = FB_FORMSET_FROM_LINK (Lf);
      if ((Pass == 0) != (Fs == Preferred)) {
        continue;
      }

      for (L = GetFirstNode (&Fs->Storages); !IsNull (&Fs->Storages, L); L = GetNextNode (&Fs->Storages, L)) {
        S = FB_STORAGE_FROM_LINK (L);
        if ((Guid == NULL) && (Name == NULL)) {
          *Owner = Fs;
          return S;     // first storage of the current formset
        }

        if ((Guid != NULL) && !CompareGuid (Guid, &S->Guid)) {
          continue;
        }

        if ((Name != NULL) && ((S->Name == NULL) || (StrCmp (Name, S->Name) != 0))) {
          continue;
        }

        *Owner = Fs;
        return S;
      }
    }
  }

  return NULL;
}

EFI_STATUS
FbBrowserCallbackData (
  IN     FB_FORMSET      *FormSet,
  IN OUT UINTN           *Size,
  IN OUT EFI_STRING      Results,
  IN     BOOLEAN         Retrieve,
  IN     CONST EFI_GUID  *Guid OPTIONAL,
  IN     CONST CHAR16    *Name OPTIONAL
  )
{
  EFI_STATUS  Status;
  FB_STORAGE  *S;
  FB_FORMSET  *Owner;
  CHAR16      *Request;
  CHAR16      *Resp;
  CHAR16      *Body;
  CHAR16      *Full;
  EFI_STRING  Progress;
  UINTN       Len;
  UINTN       Need;
  LIST_ENTRY  *L;
  LIST_ENTRY  *Ls;

  if (gFbSession == NULL) {
    return EFI_NOT_FOUND;
  }

  S = LookupStorage (FormSet, Guid, Name, &Owner);
  if (S == NULL) {
    return EFI_NOT_FOUND;
  }

  if (EFI_ERROR (FbLoadStorage (Owner, S))) {
    return EFI_DEVICE_ERROR;
  }

  if ((S->Type != FbStorageBuffer) && (S->Type != FbStorageEfiBuffer)) {
    return EFI_UNSUPPORTED;
  }

  if (Retrieve) {
    Request = BlockRequest (S);
    if (Request == NULL) {
      return EFI_OUT_OF_RESOURCES;
    }

    Status = gFbConfigRouting->BlockToConfig (gFbConfigRouting, Request, S->Edit, S->Size, &Resp, &Progress);
    FreePool (Request);
    if (EFI_ERROR (Status)) {
      return Status;
    }

    Body = StrStr (Resp, L"&OFFSET=");
    Body = (Body != NULL) ? Body + 1 : Resp;
    Need = StrSize (Body);
    if ((*Size < Need) || (Results == NULL)) {
      *Size = Need;
      FreePool (Resp);
      return EFI_BUFFER_TOO_SMALL;
    }

    CopyMem (Results, Body, Need);
    *Size = Need;
    FreePool (Resp);
    return EFI_SUCCESS;
  }

  if (Results == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Len  = StrLen (S->ConfigHdr) + StrLen (Results) + 2;
  Full = AllocateZeroPool (Len * sizeof (CHAR16));
  if (Full == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  StrCpyS (Full, Len, S->ConfigHdr);
  StrCatS (Full, Len, L"&");
  StrCatS (Full, Len, Results);
  Len    = S->Size;
  Status = gFbConfigRouting->ConfigToBlock (gFbConfigRouting, Full, S->Edit, &Len, &Progress);
  FreePool (Full);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  // Invalidate cached values of questions on this storage.
  for (L = GetFirstNode (&Owner->Forms); !IsNull (&Owner->Forms, L); L = GetNextNode (&Owner->Forms, L)) {
    FB_FORM  *F = FB_FORM_FROM_LINK (L);
    for (Ls = GetFirstNode (&F->Statements); !IsNull (&F->Statements, Ls); Ls = GetNextNode (&F->Statements, Ls)) {
      FB_STATEMENT  *St = FB_STATEMENT_FROM_LINK (Ls);
      if (St->Storage == S) {
        FbGetQuestionValue (Owner, St);
      }
    }
  }

  return EFI_SUCCESS;
}
