/** @file
  IFR expression evaluator (RPN over the raw IFR bytes).

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "FormBrowser.h"

#define STACK_MAX  64
#define HDR(P)     ((EFI_IFR_OP_HEADER *)(P))
#define OPLEN(P)   (HDR (P)->Length)

VOID
FbFreeValue (
  IN EFI_HII_VALUE  *V
  )
{
  if ((V->Buffer != NULL) && (V->BufferLen != 0xFFFF)) {
    FreePool (V->Buffer);
  }

  V->Buffer    = NULL;
  V->BufferLen = 0;
}

UINT64
FbValueToU64 (
  IN EFI_HII_VALUE  *V
  )
{
  switch (V->Type) {
    case EFI_IFR_TYPE_NUM_SIZE_8:  return V->Value.u8;
    case EFI_IFR_TYPE_NUM_SIZE_16: return V->Value.u16;
    case EFI_IFR_TYPE_NUM_SIZE_32: return V->Value.u32;
    case EFI_IFR_TYPE_NUM_SIZE_64: return V->Value.u64;
    case EFI_IFR_TYPE_BOOLEAN:     return V->Value.b ? 1 : 0;
    case EFI_IFR_TYPE_DATE:        return *(UINT32 *)&V->Value.date;
    case EFI_IFR_TYPE_TIME:        return *(UINT32 *)&V->Value.time & 0xFFFFFF;
    default:                       return 0;
  }
}

VOID
FbSetU64 (
  IN OUT EFI_HII_VALUE  *V,
  IN     UINT8          Type,
  IN     UINT64         X
  )
{
  ZeroMem (&V->Value, sizeof (V->Value));
  V->Type = Type;
  switch (Type) {
    case EFI_IFR_TYPE_NUM_SIZE_8:  V->Value.u8 = (UINT8)X;
      break;
    case EFI_IFR_TYPE_NUM_SIZE_16: V->Value.u16 = (UINT16)X;
      break;
    case EFI_IFR_TYPE_NUM_SIZE_32: V->Value.u32 = (UINT32)X;
      break;
    case EFI_IFR_TYPE_BOOLEAN:     V->Value.b = (BOOLEAN)(X != 0);
      break;
    default:                       V->Type = EFI_IFR_TYPE_NUM_SIZE_64;
      V->Value.u64 = X;
      break;
  }
}

STATIC
BOOLEAN
IsNum (
  IN EFI_HII_VALUE  *V
  )
{
  return (BOOLEAN)(V->Type <= EFI_IFR_TYPE_NUM_SIZE_64);
}

/**
  Return an allocated copy of a string value (string id or owned buffer).
**/
STATIC
CHAR16 *
ValueString (
  IN FB_FORMSET     *FormSet,
  IN EFI_HII_VALUE  *V
  )
{
  CHAR16  Buf[32];

  if (V->Type == EFI_IFR_TYPE_STRING) {
    if (V->Buffer != NULL) {
      return AllocateCopyPool (StrSize ((CHAR16 *)V->Buffer), V->Buffer);
    }

    return FbGetString (FormSet, V->Value.string);
  }

  if (IsNum (V)) {
    UnicodeSPrint (Buf, sizeof (Buf), L"%ld", FbValueToU64 (V));
    return AllocateCopyPool (StrSize (Buf), Buf);
  }

  if (V->Type == EFI_IFR_TYPE_BOOLEAN) {
    return AllocateCopyPool (StrSize (V->Value.b ? L"True" : L"False"), V->Value.b ? L"True" : L"False");
  }

  return NULL;
}

STATIC
VOID
SetOwnedString (
  OUT EFI_HII_VALUE  *V,
  IN  CHAR16         *S
  )
{
  ZeroMem (V, sizeof (*V));
  V->Type      = EFI_IFR_TYPE_STRING;
  V->Buffer    = (UINT8 *)S;
  V->BufferLen = (UINT16)MIN (StrSize (S), 0xFFFE);
}

STATIC
VOID
CopyValue (
  OUT EFI_HII_VALUE  *Dst,
  IN  EFI_HII_VALUE  *Src
  )
{
  CopyMem (Dst, Src, sizeof (*Dst));
  if ((Src->Buffer != NULL) && (Src->BufferLen > 0)) {
    Dst->Buffer = AllocateCopyPool (Src->BufferLen, Src->Buffer);
    if (Dst->Buffer == NULL) {
      Dst->BufferLen = 0;
    }
  } else {
    Dst->Buffer    = NULL;
    Dst->BufferLen = 0;
  }
}

INTN
FbCompareValue (
  IN  EFI_HII_VALUE  *A,
  IN  EFI_HII_VALUE  *B,
  OUT BOOLEAN        *Ok
  )
{
  UINT64  X;
  UINT64  Y;
  UINTN   L;
  INTN    R;

  *Ok = TRUE;
  if ((IsNum (A) || (A->Type == EFI_IFR_TYPE_BOOLEAN)) && (IsNum (B) || (B->Type == EFI_IFR_TYPE_BOOLEAN))) {
    X = FbValueToU64 (A);
    Y = FbValueToU64 (B);
    return (X < Y) ? -1 : ((X > Y) ? 1 : 0);
  }

  if ((A->Type == EFI_IFR_TYPE_STRING) && (B->Type == EFI_IFR_TYPE_STRING)) {
    CHAR16  *Sa = ValueString (gFbSession != NULL ? gFbSession->CurrentFormSet : NULL, A);
    CHAR16  *Sb = ValueString (gFbSession != NULL ? gFbSession->CurrentFormSet : NULL, B);
    if ((Sa == NULL) || (Sb == NULL)) {
      *Ok = FALSE;
      R   = 0;
    } else {
      R = StrCmp (Sa, Sb);
    }

    if (Sa != NULL) {
      FreePool (Sa);
    }

    if (Sb != NULL) {
      FreePool (Sb);
    }

    return R;
  }

  if ((A->Type == B->Type) && ((A->Type == EFI_IFR_TYPE_BUFFER) || (A->Type == EFI_IFR_TYPE_DATE) ||
                               (A->Type == EFI_IFR_TYPE_TIME) || (A->Type == EFI_IFR_TYPE_REF)))
  {
    if (A->Type != EFI_IFR_TYPE_BUFFER) {
      return CompareMem (&A->Value, &B->Value, sizeof (A->Value));
    }

    L = MIN (A->BufferLen, B->BufferLen);
    R = (L > 0) ? CompareMem (A->Buffer, B->Buffer, L) : 0;
    if (R == 0) {
      R = (INTN)A->BufferLen - (INTN)B->BufferLen;
    }

    return R;
  }

  *Ok = FALSE;
  return 0;
}

typedef struct {
  EFI_HII_VALUE    V[STACK_MAX];
  UINTN            N;
  BOOLEAN          Err;
} VSTACK;

STATIC
VOID
Push (
  IN VSTACK         *S,
  IN EFI_HII_VALUE  *V
  )
{
  if (S->N >= STACK_MAX) {
    S->Err = TRUE;
    FbFreeValue (V);
    return;
  }

  CopyMem (&S->V[S->N++], V, sizeof (*V));
}

STATIC
VOID
PushU64 (
  IN VSTACK  *S,
  IN UINT8   Type,
  IN UINT64  X
  )
{
  EFI_HII_VALUE  V;

  ZeroMem (&V, sizeof (V));
  FbSetU64 (&V, Type, X);
  Push (S, &V);
}

STATIC
VOID
PushBool (
  IN VSTACK   *S,
  IN BOOLEAN  B
  )
{
  PushU64 (S, EFI_IFR_TYPE_BOOLEAN, B ? 1 : 0);
}

STATIC
BOOLEAN
Pop (
  IN  VSTACK         *S,
  OUT EFI_HII_VALUE  *V
  )
{
  if (S->N == 0) {
    S->Err = TRUE;
    ZeroMem (V, sizeof (*V));
    V->Type = EFI_IFR_TYPE_UNDEFINED;
    return FALSE;
  }

  CopyMem (V, &S->V[--S->N], sizeof (*V));
  return TRUE;
}

STATIC
BOOLEAN
ToBool (
  IN  EFI_HII_VALUE  *V,
  OUT BOOLEAN        *B
  )
{
  if (V->Type == EFI_IFR_TYPE_BOOLEAN) {
    *B = V->Value.b;
    return TRUE;
  }

  if (IsNum (V)) {
    *B = (BOOLEAN)(FbValueToU64 (V) != 0);
    return TRUE;
  }

  return FALSE;
}

/**
  Fetch the value of a question referenced from an expression. Looks in the
  current formset first, then in the other formsets of the session.
**/
STATIC
EFI_STATUS
QuestionValue (
  IN  FB_FORMSET       *FormSet,
  IN  EFI_QUESTION_ID  Id,
  OUT EFI_HII_VALUE    *V
  )
{
  FB_STATEMENT  *Q;
  LIST_ENTRY    *L;

  Q = FbFindQuestion (FormSet, Id);
  if ((Q == NULL) && (gFbSession != NULL)) {
    for (L = GetFirstNode (&gFbSession->FormSets); !IsNull (&gFbSession->FormSets, L); L = GetNextNode (&gFbSession->FormSets, L)) {
      if (FB_FORMSET_FROM_LINK (L) != FormSet) {
        Q = FbFindQuestion (FB_FORMSET_FROM_LINK (L), Id);
        if (Q != NULL) {
          FormSet = FB_FORMSET_FROM_LINK (L);
          break;
        }
      }
    }
  }

  if (Q == NULL) {
    return EFI_NOT_FOUND;
  }

  if (!Q->ValueValid) {
    FbGetQuestionValue (FormSet, Q);
  }

  if (!Q->ValueValid) {
    return EFI_NOT_READY;
  }

  CopyValue (V, &Q->Value);
  return EFI_SUCCESS;
}

STATIC
VOID
PushUndefined (
  IN VSTACK  *S
  )
{
  EFI_HII_VALUE  V;

  ZeroMem (&V, sizeof (V));
  V.Type = EFI_IFR_TYPE_UNDEFINED;
  Push (S, &V);
}

/**
  End of one sub-expression starting at P (MAP pairs): a single opcode, or
  an opcode with the scope bit up to its matching EFI_IFR_END. NULL when
  malformed.
**/
STATIC
UINT8 *
SubExprEnd (
  IN UINT8  *P,
  IN UINT8  *End
  )
{
  UINTN  Depth;

  if ((P + sizeof (EFI_IFR_OP_HEADER) > End) || (OPLEN (P) < sizeof (EFI_IFR_OP_HEADER)) || (P + OPLEN (P) > End)) {
    return NULL;
  }

  if (!HDR (P)->Scope) {
    return P + OPLEN (P);
  }

  Depth = 1;
  P    += OPLEN (P);
  while (Depth > 0) {
    if ((P + sizeof (EFI_IFR_OP_HEADER) > End) || (OPLEN (P) < sizeof (EFI_IFR_OP_HEADER)) || (P + OPLEN (P) > End)) {
      return NULL;
    }

    if (HDR (P)->OpCode == EFI_IFR_END_OP) {
      Depth--;
    } else if (HDR (P)->Scope) {
      Depth++;
    }

    P += OPLEN (P);
  }

  return P;
}

STATIC
CHAR16
LowerChar (
  IN CHAR16  C
  )
{
  return ((C >= L'A') && (C <= L'Z')) ? (CHAR16)(C - L'A' + L'a') : C;
}

/**
  Case-insensitive pattern match with '*', '?' and '[...]' (ranges with
  '-'), the semantics of EFI_UNICODE_COLLATION_PROTOCOL.MetaiMatch used by
  EFI_IFR_MATCH.
**/
STATIC
BOOLEAN
MetaiMatch (
  IN CONST CHAR16  *Str,
  IN CONST CHAR16  *Pat,
  IN UINTN         Depth
  )
{
  CHAR16   C;
  CHAR16   Prev;
  BOOLEAN  Hit;

  if (Depth > 64) {
    return FALSE;
  }

  for ( ; ;) {
    switch (*Pat) {
      case 0:
        return (BOOLEAN)(*Str == 0);
      case L'*':
        Pat++;
        for ( ; ;) {
          if (MetaiMatch (Str, Pat, Depth + 1)) {
            return TRUE;
          }

          if (*Str == 0) {
            return FALSE;
          }

          Str++;
        }

      case L'?':
        if (*Str == 0) {
          return FALSE;
        }

        Str++;
        Pat++;
        break;
      case L'[':
        if (*Str == 0) {
          return FALSE;
        }

        C    = LowerChar (*Str);
        Hit  = FALSE;
        Prev = 0;
        Pat++;
        while ((*Pat != 0) && (*Pat != L']')) {
          if ((*Pat == L'-') && (Prev != 0) && (Pat[1] != 0) && (Pat[1] != L']')) {
            if ((C >= LowerChar (Prev)) && (C <= LowerChar (Pat[1]))) {
              Hit = TRUE;
            }

            Prev = 0;
            Pat += 2;
            continue;
          }

          Prev = *Pat;
          if (LowerChar (*Pat) == C) {
            Hit = TRUE;
          }

          Pat++;
        }

        if ((*Pat == 0) || !Hit) {
          return FALSE;
        }

        Pat++;
        Str++;
        break;
      default:
        if (LowerChar (*Str) != LowerChar (*Pat)) {
          return FALSE;
        }

        Str++;
        Pat++;
        break;
    }
  }
}

/**
  EFI_IFR_MATCH2: match with an EFI_REGULAR_EXPRESSION_PROTOCOL that supports
  the syntax. EFI_UNSUPPORTED when no such protocol exists.
**/
STATIC
EFI_STATUS
RegexMatch (
  IN  EFI_GUID  *Syntax,
  IN  CHAR16    *Str,
  IN  CHAR16    *Pat,
  OUT BOOLEAN   *Result
  )
{
  EFI_STATUS                       Status;
  EFI_HANDLE                       *Handles;
  UINTN                            Count;
  UINTN                            I;
  UINTN                            J;
  EFI_REGULAR_EXPRESSION_PROTOCOL  *Re;
  EFI_REGEX_SYNTAX_TYPE            *Types;
  UINTN                            Size;
  UINTN                            Captures;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiRegularExpressionProtocolGuid, NULL, &Count, &Handles))) {
    return EFI_UNSUPPORTED;
  }

  Status = EFI_UNSUPPORTED;
  for (I = 0; I < Count && Status == EFI_UNSUPPORTED; I++) {
    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiRegularExpressionProtocolGuid, (VOID **)&Re))) {
      continue;
    }

    Size  = 0;
    Types = NULL;
    if (Re->GetInfo (Re, &Size, NULL) != EFI_BUFFER_TOO_SMALL) {
      continue;
    }

    Types = AllocateZeroPool (Size);
    if ((Types == NULL) || EFI_ERROR (Re->GetInfo (Re, &Size, Types))) {
      if (Types != NULL) {
        FreePool (Types);
      }

      continue;
    }

    for (J = 0; J < Size / sizeof (EFI_GUID); J++) {
      if (CompareGuid (&Types[J], Syntax)) {
        Status = Re->MatchString (Re, Str, Pat, Syntax, Result, NULL, &Captures);
        if (Status == EFI_UNSUPPORTED) {
          Status = EFI_DEVICE_ERROR;      // listed but refused: not "absent"
        }

        break;
      }
    }

    FreePool (Types);
  }

  FreePool (Handles);
  return Status;
}

STATIC
UINT16
TypeWidth (
  IN UINT8  Type
  )
{
  switch (Type) {
    case EFI_IFR_TYPE_NUM_SIZE_8:  return 1;
    case EFI_IFR_TYPE_NUM_SIZE_16: return 2;
    case EFI_IFR_TYPE_NUM_SIZE_32: return 4;
    case EFI_IFR_TYPE_NUM_SIZE_64: return 8;
    case EFI_IFR_TYPE_BOOLEAN:     return 1;
    case EFI_IFR_TYPE_DATE:        return sizeof (EFI_HII_DATE);
    case EFI_IFR_TYPE_TIME:        return sizeof (EFI_HII_TIME);
    default:                       return 0;
  }
}

/**
  Re-read the cached values of every question kept in Storage, after
  EFI_IFR_SET changed it behind their back.
**/
STATIC
VOID
RefreshStorageQuestions (
  IN FB_FORMSET  *FormSet,
  IN FB_STORAGE  *Storage
  )
{
  LIST_ENTRY    *L;
  LIST_ENTRY    *Ls;
  FB_STATEMENT  *St;

  for (L = GetFirstNode (&FormSet->Forms); !IsNull (&FormSet->Forms, L); L = GetNextNode (&FormSet->Forms, L)) {
    FB_FORM  *F = FB_FORM_FROM_LINK (L);
    for (Ls = GetFirstNode (&F->Statements); !IsNull (&F->Statements, Ls); Ls = GetNextNode (&F->Statements, Ls)) {
      St = FB_STATEMENT_FROM_LINK (Ls);
      if (St->IsQuestion && (St->Storage == Storage)) {
        FbGetQuestionValue (FormSet, St);
      }
    }
  }
}

/**
  EFI_IFR_GET / EFI_IFR_SET: read or write a value of a varstore (or a
  date/time field of the real time clock when VarStoreId is 0) through a
  temporary question, so all storage kinds share one code path.
  For SET, *Value is the value to store; for GET it receives the value.
**/
STATIC
EFI_STATUS
VarStoreAccess (
  IN     FB_FORMSET     *FormSet,
  IN     UINT8          *P,
  IN     BOOLEAN        IsSet,
  IN OUT EFI_HII_VALUE  *Value
  )
{
  EFI_IFR_GET    *G;
  FB_STATEMENT   T;
  EFI_STATUS     Status;
  EFI_TIME       Time;
  EFI_HII_VALUE  V;
  UINT64         X;

  if (OPLEN (P) < sizeof (EFI_IFR_GET)) {
    return EFI_VOLUME_CORRUPTED;
  }

  G = (EFI_IFR_GET *)P;           // EFI_IFR_SET has the same layout
  ZeroMem (&T, sizeof (T));
  T.Signature  = FB_STATEMENT_SIGNATURE;
  T.IsQuestion = TRUE;
  T.VarStoreId = ReadUnaligned16 (&G->VarStoreId);
  T.VarOffset  = ReadUnaligned16 (&G->VarStoreInfo.VarOffset);
  T.VarName    = T.VarOffset;
  T.ValueType  = G->VarStoreType;
  T.Width      = TypeWidth (G->VarStoreType);

  if (T.VarStoreId == 0) {
    // Real time clock fields (offsets as in EFI_HII_DATE / EFI_HII_TIME).
    if ((G->VarStoreType != EFI_IFR_TYPE_DATE) && (G->VarStoreType != EFI_IFR_TYPE_TIME)) {
      return EFI_UNSUPPORTED;
    }

    Status = gRT->GetTime (&Time, NULL);
    if (EFI_ERROR (Status)) {
      return Status;
    }

    X = IsSet ? FbValueToU64 (Value) : 0;
    if (G->VarStoreType == EFI_IFR_TYPE_DATE) {
      switch (T.VarOffset) {
        case 0:  if (IsSet) {
            Time.Year = (UINT16)X;
          } else {
            X = Time.Year;
          }

          break;
        case 2:  if (IsSet) {
            Time.Month = (UINT8)X;
          } else {
            X = Time.Month;
          }

          break;
        case 3:  if (IsSet) {
            Time.Day = (UINT8)X;
          } else {
            X = Time.Day;
          }

          break;
        default: return EFI_INVALID_PARAMETER;
      }
    } else {
      switch (T.VarOffset) {
        case 0:  if (IsSet) {
            Time.Hour = (UINT8)X;
          } else {
            X = Time.Hour;
          }

          break;
        case 1:  if (IsSet) {
            Time.Minute = (UINT8)X;
          } else {
            X = Time.Minute;
          }

          break;
        case 2:  if (IsSet) {
            Time.Second = (UINT8)X;
          } else {
            X = Time.Second;
          }

          break;
        default: return EFI_INVALID_PARAMETER;
      }
    }

    if (IsSet) {
      return gRT->SetTime (&Time);
    }

    ZeroMem (Value, sizeof (*Value));
    FbSetU64 (Value, ((G->VarStoreType == EFI_IFR_TYPE_DATE) && (T.VarOffset == 0)) ? EFI_IFR_TYPE_NUM_SIZE_16 : EFI_IFR_TYPE_NUM_SIZE_8, X);
    return EFI_SUCCESS;
  }

  T.Storage = FbFindStorage (FormSet, T.VarStoreId);
  if (T.Storage == NULL) {
    return EFI_NOT_FOUND;
  }

  switch (G->VarStoreType) {
    case EFI_IFR_TYPE_NUM_SIZE_8:
    case EFI_IFR_TYPE_NUM_SIZE_16:
    case EFI_IFR_TYPE_NUM_SIZE_32:
    case EFI_IFR_TYPE_NUM_SIZE_64:
      T.Op = EFI_IFR_NUMERIC_OP;
      break;
    case EFI_IFR_TYPE_BOOLEAN:
      T.Op = EFI_IFR_CHECKBOX_OP;
      break;
    case EFI_IFR_TYPE_DATE:
      T.Op = EFI_IFR_DATE_OP;
      break;
    case EFI_IFR_TYPE_TIME:
      T.Op = EFI_IFR_TIME_OP;
      break;
    case EFI_IFR_TYPE_STRING:
      // Only name/value storages carry a self-delimited string.
      if (T.Storage->Type != FbStorageNameValue) {
        return EFI_UNSUPPORTED;
      }

      T.Op      = EFI_IFR_STRING_OP;
      T.MaxSize = 0xFF;
      T.Width   = 0x1FE;
      break;
    default:
      return EFI_UNSUPPORTED;
  }

  if (((T.Storage->Type == FbStorageBuffer) || (T.Storage->Type == FbStorageEfiBuffer)) &&
      ((UINTN)T.VarOffset + T.Width > T.Storage->Size))
  {
    return EFI_INVALID_PARAMETER;
  }

  if (!IsSet) {
    Status = FbGetQuestionValue (FormSet, &T);
    if (EFI_ERROR (Status)) {
      FbFreeValue (&T.Value);
      return Status;
    }

    CopyMem (Value, &T.Value, sizeof (*Value));      // takes the buffer
    return EFI_SUCCESS;
  }

  // SET: normalize the value to the storage type.
  ZeroMem (&V, sizeof (V));
  if (T.Op == EFI_IFR_STRING_OP) {
    if (Value->Type != EFI_IFR_TYPE_STRING) {
      return EFI_UNSUPPORTED;
    }

    CopyValue (&V, Value);
    if (V.Buffer == NULL) {
      CHAR16  *Str = FbGetString (FormSet, Value->Value.string);
      if (Str == NULL) {
        return EFI_NOT_FOUND;
      }

      SetOwnedString (&V, Str);
    }
  } else if ((T.Op == EFI_IFR_DATE_OP) || (T.Op == EFI_IFR_TIME_OP)) {
    if (Value->Type != G->VarStoreType) {
      return EFI_UNSUPPORTED;
    }

    CopyMem (&V, Value, sizeof (V));
    V.Buffer    = NULL;
    V.BufferLen = 0;
  } else if (IsNum (Value) || (Value->Type == EFI_IFR_TYPE_BOOLEAN)) {
    FbSetU64 (&V, G->VarStoreType, FbValueToU64 (Value));
  } else {
    return EFI_UNSUPPORTED;
  }

  Status = FbSetQuestionValue (FormSet, &T, &V);
  FbFreeValue (&V);
  FbFreeValue (&T.Value);
  if (!EFI_ERROR (Status)) {
    RefreshStorageQuestions (FormSet, T.Storage);
  }

  return Status;
}

STATIC
BOOLEAN
SameDevicePath (
  IN EFI_DEVICE_PATH_PROTOCOL  *A,
  IN EFI_DEVICE_PATH_PROTOCOL  *B
  )
{
  UINTN  Sa;

  if ((A == NULL) || (B == NULL)) {
    return FALSE;
  }

  Sa = GetDevicePathSize (A);
  return (BOOLEAN)((Sa == GetDevicePathSize (B)) && (CompareMem (A, B, Sa) == 0));
}

/**
  EFI_IFR_QUESTION_REF3 with a device path and/or formset GUID: the value of
  a question of another formset, identified by the device path of the driver
  that published it and/or by its formset GUID. Formsets of the running
  session are used first (they hold edited values); otherwise the formset
  is parsed from the HII database for this one read.
**/
STATIC
EFI_STATUS
ForeignQuestionValue (
  IN  FB_FORMSET                *FormSet,
  IN  EFI_DEVICE_PATH_PROTOCOL  *DevicePath OPTIONAL,
  IN  EFI_GUID                  *Guid OPTIONAL,
  IN  EFI_QUESTION_ID           Id,
  OUT EFI_HII_VALUE             *V
  )
{
  LIST_ENTRY                *L;
  FB_FORMSET                *Fs;
  FB_STATEMENT              *Q;
  EFI_HII_HANDLE            *Handles;
  EFI_HANDLE                Driver;
  EFI_DEVICE_PATH_PROTOCOL  *Dp;
  EFI_STATUS                Status;
  UINTN                     I;

  if (gFbSession != NULL) {
    for (L = GetFirstNode (&gFbSession->FormSets); !IsNull (&gFbSession->FormSets, L); L = GetNextNode (&gFbSession->FormSets, L)) {
      Fs = FB_FORMSET_FROM_LINK (L);
      if (((DevicePath == NULL) || SameDevicePath (Fs->DevicePath, DevicePath)) &&
          ((Guid == NULL) || CompareGuid (&Fs->Guid, Guid)))
      {
        Q = FbFindQuestion (Fs, Id);
        if (Q != NULL) {
          if (!Q->ValueValid) {
            FbGetQuestionValue (Fs, Q);
          }

          if (!Q->ValueValid) {
            return EFI_NOT_READY;
          }

          CopyValue (V, &Q->Value);
          return EFI_SUCCESS;
        }
      }
    }
  }

  Handles = HiiGetHiiHandles (NULL);
  if (Handles == NULL) {
    return EFI_NOT_FOUND;
  }

  Status = EFI_NOT_FOUND;
  for (I = 0; Handles[I] != NULL && Status == EFI_NOT_FOUND; I++) {
    if ((FormSet != NULL) && (Handles[I] == FormSet->HiiHandle) && (DevicePath == NULL) && (Guid == NULL)) {
      continue;
    }

    if (DevicePath != NULL) {
      Driver = NULL;
      if (EFI_ERROR (gFbHiiDatabase->GetPackageListHandle (gFbHiiDatabase, Handles[I], &Driver)) || (Driver == NULL) ||
          EFI_ERROR (gBS->HandleProtocol (Driver, &gEfiDevicePathProtocolGuid, (VOID **)&Dp)) ||
          !SameDevicePath (Dp, DevicePath))
      {
        continue;
      }
    }

    if (EFI_ERROR (FbParseFormSet (Handles[I], Guid, &Fs))) {
      continue;
    }

    Q = FbFindQuestion (Fs, Id);
    if (Q != NULL) {
      FbGetQuestionValue (Fs, Q);
      if (Q->ValueValid) {
        CopyValue (V, &Q->Value);
        Status = EFI_SUCCESS;
      } else {
        Status = EFI_NOT_READY;
      }
    }

    FbFreeFormSet (Fs);
  }

  FreePool (Handles);
  return Status;
}

STATIC
UINT64
Arith (
  IN  UINT8    Op,
  IN  UINT64   A,
  IN  UINT64   B,
  OUT BOOLEAN  *Err
  )
{
  switch (Op) {
    case EFI_IFR_ADD_OP:         return A + B;
    case EFI_IFR_SUBTRACT_OP:    return A - B;
    case EFI_IFR_MULTIPLY_OP:    return MultU64x64 (A, B);
    case EFI_IFR_DIVIDE_OP:
      if (B == 0) {
        *Err = TRUE;
        return 0;
      }

      return DivU64x64Remainder (A, B, NULL);
    case EFI_IFR_MODULO_OP:
      if (B == 0) {
        *Err = TRUE;
        return 0;
      }

      {
        UINT64  Rem;
        DivU64x64Remainder (A, B, &Rem);
        return Rem;
      }

    case EFI_IFR_BITWISE_AND_OP: return A & B;
    case EFI_IFR_BITWISE_OR_OP:  return A | B;
    case EFI_IFR_SHIFT_LEFT_OP:  return (B >= 64) ? 0 : LShiftU64 (A, (UINTN)B);
    case EFI_IFR_SHIFT_RIGHT_OP: return (B >= 64) ? 0 : RShiftU64 (A, (UINTN)B);
    default:
      *Err = TRUE;
      return 0;
  }
}

STATIC
UINT8
WiderType (
  IN EFI_HII_VALUE  *A,
  IN EFI_HII_VALUE  *B
  )
{
  UINT8  Ta;
  UINT8  Tb;

  Ta = IsNum (A) ? A->Type : EFI_IFR_TYPE_NUM_SIZE_64;
  Tb = IsNum (B) ? B->Type : EFI_IFR_TYPE_NUM_SIZE_64;
  return MAX (Ta, Tb);
}

STATIC
EFI_STATUS
EvalRange (
  IN  FB_FORMSET     *FormSet,
  IN  FB_FORM        *Form,
  IN  FB_STATEMENT   *This OPTIONAL,
  IN  UINT8          *P,
  IN  UINT8          *End,
  IN  UINTN          Depth,
  OUT EFI_HII_VALUE  *Result
  );

STATIC
EFI_STATUS
EvalRule (
  IN  FB_FORMSET     *FormSet,
  IN  FB_FORM        *Form,
  IN  FB_STATEMENT   *This OPTIONAL,
  IN  UINT8          RuleId,
  IN  UINTN          Depth,
  OUT EFI_HII_VALUE  *Result
  )
{
  UINTN  I;

  if (Form == NULL) {
    return EFI_NOT_FOUND;
  }

  for (I = 0; I < Form->RuleCount; I++) {
    if (Form->RuleId[I] == RuleId) {
      return EvalRange (FormSet, Form, This, Form->Rule[I].Start, Form->Rule[I].End, Depth + 1, Result);
    }
  }

  return EFI_NOT_FOUND;
}

STATIC
EFI_STATUS
EvalRange (
  IN  FB_FORMSET     *FormSet,
  IN  FB_FORM        *Form,
  IN  FB_STATEMENT   *This OPTIONAL,
  IN  UINT8          *P,
  IN  UINT8          *End,
  IN  UINTN          Depth,
  OUT EFI_HII_VALUE  *Result
  )
{
  VSTACK         *S;
  EFI_HII_VALUE  A;
  EFI_HII_VALUE  B;
  EFI_HII_VALUE  C;
  EFI_HII_VALUE  R;
  UINT8          Op;
  BOOLEAN        Ba;
  BOOLEAN        Bb;
  BOOLEAN        Ok;
  BOOLEAN        Err;
  EFI_STATUS     Status;
  CHAR16         *Sa;
  CHAR16         *Sb;
  UINTN          I;
  UINT64         X;
  UINT8          *Next;

  Next = NULL;
  ZeroMem (Result, sizeof (*Result));
  Result->Type = EFI_IFR_TYPE_UNDEFINED;
  if ((Depth > 8) || (P == NULL) || (P >= End)) {
    return EFI_INVALID_PARAMETER;
  }

  S = AllocateZeroPool (sizeof (VSTACK));
  if (S == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Status = EFI_SUCCESS;
  while ((P < End) && !S->Err && !EFI_ERROR (Status)) {
    if ((OPLEN (P) < sizeof (EFI_IFR_OP_HEADER)) || (P + OPLEN (P) > End)) {
      Status = EFI_VOLUME_CORRUPTED;
      break;
    }

    Op  = HDR (P)->OpCode;
    Err = FALSE;
    ZeroMem (&R, sizeof (R));
    switch (Op) {
      //
      // Constants
      //
      case EFI_IFR_TRUE_OP:  PushBool (S, TRUE);
        break;
      case EFI_IFR_FALSE_OP: PushBool (S, FALSE);
        break;
      case EFI_IFR_ONE_OP:   PushU64 (S, EFI_IFR_TYPE_NUM_SIZE_8, 1);
        break;
      case EFI_IFR_ZERO_OP:  PushU64 (S, EFI_IFR_TYPE_NUM_SIZE_8, 0);
        break;
      case EFI_IFR_ONES_OP:  PushU64 (S, EFI_IFR_TYPE_NUM_SIZE_64, MAX_UINT64);
        break;
      case EFI_IFR_UINT8_OP:  PushU64 (S, EFI_IFR_TYPE_NUM_SIZE_8, (OPLEN (P) >= sizeof (EFI_IFR_UINT8)) ? ((EFI_IFR_UINT8 *)P)->Value : 0);
        break;
      case EFI_IFR_UINT16_OP: PushU64 (S, EFI_IFR_TYPE_NUM_SIZE_16, (OPLEN (P) >= sizeof (EFI_IFR_UINT16)) ? ReadUnaligned16 (&((EFI_IFR_UINT16 *)P)->Value) : 0);
        break;
      case EFI_IFR_UINT32_OP: PushU64 (S, EFI_IFR_TYPE_NUM_SIZE_32, (OPLEN (P) >= sizeof (EFI_IFR_UINT32)) ? ReadUnaligned32 (&((EFI_IFR_UINT32 *)P)->Value) : 0);
        break;
      case EFI_IFR_UINT64_OP: PushU64 (S, EFI_IFR_TYPE_NUM_SIZE_64, (OPLEN (P) >= sizeof (EFI_IFR_UINT64)) ? ReadUnaligned64 (&((EFI_IFR_UINT64 *)P)->Value) : 0);
        break;
      case EFI_IFR_VERSION_OP: PushU64 (S, EFI_IFR_TYPE_NUM_SIZE_16, 0x0210);
        break;
      case EFI_IFR_UNDEFINED_OP:
        Status = EFI_UNSUPPORTED;
        break;
      case EFI_IFR_STRING_REF1_OP:
        R.Type         = EFI_IFR_TYPE_STRING;
        R.Value.string = (OPLEN (P) >= sizeof (EFI_IFR_STRING_REF1)) ? ((EFI_IFR_STRING_REF1 *)P)->StringId : 0;
        Push (S, &R);
        break;
      case EFI_IFR_THIS_OP:
        if ((This == NULL) || !This->ValueValid) {
          Status = EFI_NOT_READY;
          break;
        }

        CopyValue (&R, &This->Value);
        Push (S, &R);
        break;

      //
      // Question references
      //
      case EFI_IFR_EQ_ID_VAL_OP:
        if (OPLEN (P) < sizeof (EFI_IFR_EQ_ID_VAL)) {
          Status = EFI_VOLUME_CORRUPTED;
          break;
        }

        Status = QuestionValue (FormSet, ((EFI_IFR_EQ_ID_VAL *)P)->QuestionId, &A);
        if (!EFI_ERROR (Status)) {
          PushBool (S, (BOOLEAN)(FbValueToU64 (&A) == ((EFI_IFR_EQ_ID_VAL *)P)->Value));
          FbFreeValue (&A);
        }

        break;
      case EFI_IFR_EQ_ID_ID_OP:
        if (OPLEN (P) < sizeof (EFI_IFR_EQ_ID_ID)) {
          Status = EFI_VOLUME_CORRUPTED;
          break;
        }

        Status = QuestionValue (FormSet, ((EFI_IFR_EQ_ID_ID *)P)->QuestionId1, &A);
        if (!EFI_ERROR (Status)) {
          Status = QuestionValue (FormSet, ((EFI_IFR_EQ_ID_ID *)P)->QuestionId2, &B);
          if (!EFI_ERROR (Status)) {
            I = (UINTN)FbCompareValue (&A, &B, &Ok);
            if (!Ok) {
              Status = EFI_UNSUPPORTED;
            } else {
              PushBool (S, (BOOLEAN)(I == 0));
            }

            FbFreeValue (&B);
          }

          FbFreeValue (&A);
        }

        break;
      case EFI_IFR_EQ_ID_VAL_LIST_OP:
        if (OPLEN (P) < OFFSET_OF (EFI_IFR_EQ_ID_VAL_LIST, ValueList)) {
          Status = EFI_VOLUME_CORRUPTED;
          break;
        }

        {
          EFI_IFR_EQ_ID_VAL_LIST  *Vl = (EFI_IFR_EQ_ID_VAL_LIST *)P;
          if (OFFSET_OF (EFI_IFR_EQ_ID_VAL_LIST, ValueList) + (UINTN)Vl->ListLength * sizeof (UINT16) > OPLEN (P)) {
            Status = EFI_VOLUME_CORRUPTED;
            break;
          }

          Status = QuestionValue (FormSet, Vl->QuestionId, &A);
          if (!EFI_ERROR (Status)) {
            X  = FbValueToU64 (&A);
            Ba = FALSE;
            for (I = 0; I < Vl->ListLength; I++) {
              if (X == ReadUnaligned16 (&Vl->ValueList[I])) {
                Ba = TRUE;
              }
            }

            PushBool (S, Ba);
            FbFreeValue (&A);
          }
        }

        break;
      case EFI_IFR_QUESTION_REF1_OP:
        if (OPLEN (P) < sizeof (EFI_IFR_QUESTION_REF1)) {
          Status = EFI_VOLUME_CORRUPTED;
          break;
        }

        Status = QuestionValue (FormSet, ((EFI_IFR_QUESTION_REF1 *)P)->QuestionId, &R);
        if (!EFI_ERROR (Status)) {
          Push (S, &R);
        }

        break;
      case EFI_IFR_QUESTION_REF2_OP:
      case EFI_IFR_QUESTION_REF3_OP:
        if ((Op == EFI_IFR_QUESTION_REF3_OP) && (OPLEN (P) >= sizeof (EFI_IFR_QUESTION_REF3_2))) {
          // Device path and/or formset GUID forms.
          EFI_STRING_ID             DpId;
          EFI_GUID                  *Guid;
          CHAR16                    *DpText;
          EFI_DEVICE_PATH_PROTOCOL  *Dp;

          DpId = ReadUnaligned16 (&((EFI_IFR_QUESTION_REF3_2 *)P)->DevicePath);
          Guid = NULL;
          if ((OPLEN (P) >= sizeof (EFI_IFR_QUESTION_REF3_3)) && !IsZeroGuid (&((EFI_IFR_QUESTION_REF3_3 *)P)->Guid)) {
            Guid = &((EFI_IFR_QUESTION_REF3_3 *)P)->Guid;
          }

          Pop (S, &A);
          if (!IsNum (&A) || (FbValueToU64 (&A) > 0xFFFF)) {
            FbFreeValue (&A);
            PushUndefined (S);
            break;
          }

          Dp = NULL;
          if (DpId != 0) {
            DpText = FbGetString (FormSet, DpId);
            Dp     = ((DpText != NULL) && (DpText[0] != 0)) ? ConvertTextToDevicePath (DpText) : NULL;
            if (DpText != NULL) {
              FreePool (DpText);
            }

            if (Dp == NULL) {
              PushUndefined (S);
              break;
            }
          }

          if ((Dp == NULL) && (Guid == NULL)) {
            Status = QuestionValue (FormSet, (EFI_QUESTION_ID)FbValueToU64 (&A), &R);
          } else {
            Status = ForeignQuestionValue (FormSet, Dp, Guid, (EFI_QUESTION_ID)FbValueToU64 (&A), &R);
          }

          if (Dp != NULL) {
            FreePool (Dp);
          }

          if (EFI_ERROR (Status)) {
            Status = EFI_SUCCESS;
            PushUndefined (S);
          } else {
            Push (S, &R);
          }

          break;
        }

        Pop (S, &A);
        if (!IsNum (&A)) {
          Status = EFI_UNSUPPORTED;
          FbFreeValue (&A);
          break;
        }

        Status = QuestionValue (FormSet, (EFI_QUESTION_ID)FbValueToU64 (&A), &R);
        if (!EFI_ERROR (Status)) {
          Push (S, &R);
        }

        break;
      case EFI_IFR_RULE_REF_OP:
        if (OPLEN (P) < sizeof (EFI_IFR_RULE_REF)) {
          Status = EFI_VOLUME_CORRUPTED;
          break;
        }

        Status = EvalRule (FormSet, Form, This, ((EFI_IFR_RULE_REF *)P)->RuleId, Depth, &R);
        if (!EFI_ERROR (Status)) {
          Push (S, &R);
        }

        break;
      case EFI_IFR_STRING_REF2_OP:
        Pop (S, &A);
        if (!IsNum (&A)) {
          Status = EFI_UNSUPPORTED;
          break;
        }

        R.Type         = EFI_IFR_TYPE_STRING;
        R.Value.string = (EFI_STRING_ID)FbValueToU64 (&A);
        Push (S, &R);
        break;
      case EFI_IFR_SECURITY_OP:
        // No user identity manager: no restrictions apply.
        PushBool (S, TRUE);
        break;

      //
      // Unary
      //
      case EFI_IFR_NOT_OP:
        Pop (S, &A);
        if (!ToBool (&A, &Ba)) {
          Status = EFI_UNSUPPORTED;
        } else {
          PushBool (S, (BOOLEAN) !Ba);
        }

        FbFreeValue (&A);
        break;
      case EFI_IFR_BITWISE_NOT_OP:
        Pop (S, &A);
        if (!IsNum (&A)) {
          Status = EFI_UNSUPPORTED;
        } else {
          PushU64 (S, EFI_IFR_TYPE_NUM_SIZE_64, ~FbValueToU64 (&A));
        }

        break;
      case EFI_IFR_TO_BOOLEAN_OP:
        Pop (S, &A);
        if (A.Type == EFI_IFR_TYPE_STRING) {
          Sa = ValueString (FormSet, &A);
          PushBool (S, (BOOLEAN)((Sa != NULL) && (StrLen (Sa) == 4) &&
                                 ((Sa[0] | 0x20) == L't') && ((Sa[1] | 0x20) == L'r') &&
                                 ((Sa[2] | 0x20) == L'u') && ((Sa[3] | 0x20) == L'e')));
          if (Sa != NULL) {
            FreePool (Sa);
          }
        } else if (ToBool (&A, &Ba)) {
          PushBool (S, Ba);
        } else if (A.Type == EFI_IFR_TYPE_BUFFER) {
          Ba = FALSE;
          for (I = 0; I < A.BufferLen; I++) {
            Ba = (BOOLEAN)(Ba || (A.Buffer[I] != 0));
          }

          PushBool (S, Ba);
        } else {
          Status = EFI_UNSUPPORTED;
        }

        FbFreeValue (&A);
        break;
      case EFI_IFR_TO_UINT_OP:
        Pop (S, &A);
        if (A.Type == EFI_IFR_TYPE_STRING) {
          Sa = ValueString (FormSet, &A);
          if (Sa == NULL) {
            Status = EFI_UNSUPPORTED;
          } else {
            PushU64 (S, EFI_IFR_TYPE_NUM_SIZE_64, ((Sa[0] == L'0') && ((Sa[1] == L'x') || (Sa[1] == L'X'))) ? StrHexToUint64 (Sa) : StrDecimalToUint64 (Sa));
            FreePool (Sa);
          }
        } else if (IsNum (&A) || (A.Type == EFI_IFR_TYPE_BOOLEAN)) {
          PushU64 (S, EFI_IFR_TYPE_NUM_SIZE_64, FbValueToU64 (&A));
        } else {
          Status = EFI_UNSUPPORTED;
        }

        FbFreeValue (&A);
        break;
      case EFI_IFR_TO_STRING_OP:
        Pop (S, &A);
        Sa = ValueString (FormSet, &A);
        FbFreeValue (&A);
        if (Sa == NULL) {
          Status = EFI_UNSUPPORTED;
        } else {
          SetOwnedString (&R, Sa);
          Push (S, &R);
        }

        break;
      case EFI_IFR_TO_LOWER_OP:
      case EFI_IFR_TO_UPPER_OP:
        Pop (S, &A);
        Sa = ValueString (FormSet, &A);
        FbFreeValue (&A);
        if ((Sa == NULL) || (A.Type != EFI_IFR_TYPE_STRING)) {
          Status = EFI_UNSUPPORTED;
          if (Sa != NULL) {
            FreePool (Sa);
          }

          break;
        }

        for (I = 0; Sa[I] != 0; I++) {
          if ((Op == EFI_IFR_TO_LOWER_OP) && (Sa[I] >= L'A') && (Sa[I] <= L'Z')) {
            Sa[I] = Sa[I] - L'A' + L'a';
          } else if ((Op == EFI_IFR_TO_UPPER_OP) && (Sa[I] >= L'a') && (Sa[I] <= L'z')) {
            Sa[I] = Sa[I] - L'a' + L'A';
          }
        }

        SetOwnedString (&R, Sa);
        Push (S, &R);
        break;
      case EFI_IFR_LENGTH_OP:
        Pop (S, &A);
        if (A.Type == EFI_IFR_TYPE_STRING) {
          Sa = ValueString (FormSet, &A);
          PushU64 (S, EFI_IFR_TYPE_NUM_SIZE_64, (Sa != NULL) ? StrLen (Sa) : 0);
          if (Sa != NULL) {
            FreePool (Sa);
          }
        } else if (A.Type == EFI_IFR_TYPE_BUFFER) {
          PushU64 (S, EFI_IFR_TYPE_NUM_SIZE_64, A.BufferLen);
        } else {
          Status = EFI_UNSUPPORTED;
        }

        FbFreeValue (&A);
        break;
      case EFI_IFR_DUP_OP:
        if (S->N == 0) {
          Status = EFI_VOLUME_CORRUPTED;
          break;
        }

        CopyValue (&R, &S->V[S->N - 1]);
        Push (S, &R);
        break;

      //
      // Binary
      //
      case EFI_IFR_AND_OP:
      case EFI_IFR_OR_OP:
        Pop (S, &B);
        Pop (S, &A);
        if (!ToBool (&A, &Ba) || !ToBool (&B, &Bb)) {
          Status = EFI_UNSUPPORTED;
        } else {
          PushBool (S, (Op == EFI_IFR_AND_OP) ? (BOOLEAN)(Ba && Bb) : (BOOLEAN)(Ba || Bb));
        }

        FbFreeValue (&A);
        FbFreeValue (&B);
        break;
      case EFI_IFR_EQUAL_OP:
      case EFI_IFR_NOT_EQUAL_OP:
      case EFI_IFR_GREATER_THAN_OP:
      case EFI_IFR_GREATER_EQUAL_OP:
      case EFI_IFR_LESS_THAN_OP:
      case EFI_IFR_LESS_EQUAL_OP:
        Pop (S, &B);
        Pop (S, &A);
        I = (UINTN)FbCompareValue (&A, &B, &Ok);
        if (!Ok) {
          Status = EFI_UNSUPPORTED;
        } else {
          INTN  Cmp = (INTN)I;
          switch (Op) {
            case EFI_IFR_EQUAL_OP:         Ba = (BOOLEAN)(Cmp == 0);
              break;
            case EFI_IFR_NOT_EQUAL_OP:     Ba = (BOOLEAN)(Cmp != 0);
              break;
            case EFI_IFR_GREATER_THAN_OP:  Ba = (BOOLEAN)(Cmp > 0);
              break;
            case EFI_IFR_GREATER_EQUAL_OP: Ba = (BOOLEAN)(Cmp >= 0);
              break;
            case EFI_IFR_LESS_THAN_OP:     Ba = (BOOLEAN)(Cmp < 0);
              break;
            default:                       Ba = (BOOLEAN)(Cmp <= 0);
              break;
          }

          PushBool (S, Ba);
        }

        FbFreeValue (&A);
        FbFreeValue (&B);
        break;
      case EFI_IFR_ADD_OP:
      case EFI_IFR_SUBTRACT_OP:
      case EFI_IFR_MULTIPLY_OP:
      case EFI_IFR_DIVIDE_OP:
      case EFI_IFR_MODULO_OP:
      case EFI_IFR_BITWISE_AND_OP:
      case EFI_IFR_BITWISE_OR_OP:
      case EFI_IFR_SHIFT_LEFT_OP:
      case EFI_IFR_SHIFT_RIGHT_OP:
        Pop (S, &B);
        Pop (S, &A);
        if ((!IsNum (&A) && (A.Type != EFI_IFR_TYPE_BOOLEAN)) || (!IsNum (&B) && (B.Type != EFI_IFR_TYPE_BOOLEAN))) {
          Status = EFI_UNSUPPORTED;
        } else {
          X = Arith (Op, FbValueToU64 (&A), FbValueToU64 (&B), &Err);
          if (Err) {
            Status = EFI_UNSUPPORTED;
          } else {
            PushU64 (S, WiderType (&A, &B), X);
          }
        }

        break;
      case EFI_IFR_CATENATE_OP:
        Pop (S, &B);
        Pop (S, &A);
        if ((A.Type == EFI_IFR_TYPE_BUFFER) && (B.Type == EFI_IFR_TYPE_BUFFER)) {
          R.Type      = EFI_IFR_TYPE_BUFFER;
          R.BufferLen = A.BufferLen + B.BufferLen;
          R.Buffer    = AllocateZeroPool (R.BufferLen + 1);
          if (R.Buffer != NULL) {
            CopyMem (R.Buffer, A.Buffer, A.BufferLen);
            CopyMem (R.Buffer + A.BufferLen, B.Buffer, B.BufferLen);
            Push (S, &R);
          } else {
            Status = EFI_OUT_OF_RESOURCES;
          }
        } else {
          Sa = ValueString (FormSet, &A);
          Sb = ValueString (FormSet, &B);
          if ((Sa == NULL) || (Sb == NULL)) {
            Status = EFI_UNSUPPORTED;
          } else {
            CHAR16  *Cat = AllocateZeroPool (StrSize (Sa) + StrSize (Sb));
            if (Cat != NULL) {
              StrCpyS (Cat, (StrSize (Sa) + StrSize (Sb)) / sizeof (CHAR16), Sa);
              StrCatS (Cat, (StrSize (Sa) + StrSize (Sb)) / sizeof (CHAR16), Sb);
              SetOwnedString (&R, Cat);
              Push (S, &R);
            }
          }

          if (Sa != NULL) {
            FreePool (Sa);
          }

          if (Sb != NULL) {
            FreePool (Sb);
          }
        }

        FbFreeValue (&A);
        FbFreeValue (&B);
        break;
      case EFI_IFR_MATCH_OP:
      case EFI_IFR_MATCH2_OP:
        // Operand order as the EDK II reference browser: top = string,
        // below = pattern.
        Pop (S, &A);
        Pop (S, &B);
        if ((A.Type != EFI_IFR_TYPE_STRING) || (B.Type != EFI_IFR_TYPE_STRING)) {
          PushUndefined (S);
        } else if ((Op == EFI_IFR_MATCH2_OP) && (OPLEN (P) < sizeof (EFI_IFR_MATCH2))) {
          Status = EFI_VOLUME_CORRUPTED;
        } else {
          Sa = ValueString (FormSet, &A);
          Sb = ValueString (FormSet, &B);
          if ((Sa == NULL) || (Sb == NULL)) {
            Status = EFI_NOT_FOUND;
          } else if (Op == EFI_IFR_MATCH_OP) {
            PushBool (S, MetaiMatch (Sa, Sb, 0));
          } else {
            EFI_GUID  Syntax;
            CopyGuid (&Syntax, &((EFI_IFR_MATCH2 *)P)->SyntaxType);
            Status = RegexMatch (&Syntax, Sa, Sb, &Ba);
            if (Status == EFI_UNSUPPORTED) {
              Status = EFI_SUCCESS;           // no engine for this syntax
              PushUndefined (S);
            } else if (!EFI_ERROR (Status)) {
              PushBool (S, Ba);
            }
          }

          if (Sa != NULL) {
            FreePool (Sa);
          }

          if (Sb != NULL) {
            FreePool (Sb);
          }
        }

        FbFreeValue (&A);
        FbFreeValue (&B);
        break;

      //
      // Ternary
      //
      case EFI_IFR_CONDITIONAL_OP:
        Pop (S, &C);      // false value
        Pop (S, &B);      // true value
        Pop (S, &A);      // condition
        if (!ToBool (&A, &Ba)) {
          Status = EFI_UNSUPPORTED;
          FbFreeValue (&B);
          FbFreeValue (&C);
        } else if (Ba) {
          Push (S, &B);
          FbFreeValue (&C);
        } else {
          Push (S, &C);
          FbFreeValue (&B);
        }

        FbFreeValue (&A);
        break;
      case EFI_IFR_MID_OP:
        Pop (S, &C);      // length
        Pop (S, &B);      // position
        Pop (S, &A);      // string
        if (!IsNum (&B) || !IsNum (&C)) {
          Status = EFI_UNSUPPORTED;
        } else if (A.Type == EFI_IFR_TYPE_STRING) {
          Sa = ValueString (FormSet, &A);
          if (Sa == NULL) {
            Status = EFI_UNSUPPORTED;
          } else {
            UINTN  Len  = StrLen (Sa);
            UINTN  Base = (UINTN)MIN (FbValueToU64 (&B), Len);
            UINTN  Cnt  = (UINTN)MIN (FbValueToU64 (&C), Len - Base);
            CHAR16 *M   = AllocateZeroPool ((Cnt + 1) * sizeof (CHAR16));
            if (M != NULL) {
              CopyMem (M, Sa + Base, Cnt * sizeof (CHAR16));
              SetOwnedString (&R, M);
              Push (S, &R);
            }

            FreePool (Sa);
          }
        } else {
          Status = EFI_UNSUPPORTED;
        }

        FbFreeValue (&A);
        break;
      case EFI_IFR_FIND_OP:
        Pop (S, &C);      // index
        Pop (S, &B);      // string to search
        Pop (S, &A);      // string to search in
        Sa = ValueString (FormSet, &A);
        Sb = ValueString (FormSet, &B);
        if ((Sa == NULL) || (Sb == NULL) || !IsNum (&C)) {
          Status = EFI_UNSUPPORTED;
        } else {
          UINTN   Start = (UINTN)FbValueToU64 (&C);
          CHAR16  *Hit  = (Start <= StrLen (Sa)) ? StrStr (Sa + Start, Sb) : NULL;
          PushU64 (S, EFI_IFR_TYPE_NUM_SIZE_64, (Hit != NULL) ? (UINT64)(Hit - Sa) : MAX_UINT64);
        }

        if (Sa != NULL) {
          FreePool (Sa);
        }

        if (Sb != NULL) {
          FreePool (Sb);
        }

        FbFreeValue (&A);
        FbFreeValue (&B);
        break;
      case EFI_IFR_TOKEN_OP:
        Pop (S, &C);      // index of the token
        Pop (S, &B);      // delimiter
        Pop (S, &A);      // string
        if (!IsNum (&C) || (A.Type != EFI_IFR_TYPE_STRING) || (B.Type != EFI_IFR_TYPE_STRING)) {
          PushUndefined (S);
        } else {
          Sa = ValueString (FormSet, &A);
          Sb = ValueString (FormSet, &B);
          if ((Sa == NULL) || (Sb == NULL)) {
            Status = EFI_NOT_FOUND;
          } else {
            CHAR16  *Sub = Sa;
            CHAR16  *Hit;
            X = FbValueToU64 (&C);
            while ((X > 0) && (Sub != NULL)) {
              Sub = StrStr (Sub, Sb);
              if (Sub != NULL) {
                Sub += StrLen (Sb);
              }

              X--;
            }

            if (Sub == NULL) {
              Sub = L"";
            } else if ((Sb[0] != 0) && ((Hit = StrStr (Sub, Sb)) != NULL)) {
              *Hit = 0;
            } else if (Sb[0] == 0) {
              Sub = L"";          // empty delimiter: empty tokens
            }

            Sub = AllocateCopyPool (StrSize (Sub), Sub);
            if (Sub == NULL) {
              Status = EFI_OUT_OF_RESOURCES;
            } else {
              SetOwnedString (&R, Sub);
              Push (S, &R);
            }
          }

          if (Sa != NULL) {
            FreePool (Sa);
          }

          if (Sb != NULL) {
            FreePool (Sb);
          }
        }

        FbFreeValue (&A);
        FbFreeValue (&B);
        break;

      case EFI_IFR_SPAN_OP:
        Pop (S, &C);      // start index
        Pop (S, &B);      // charset: pairs of low/high characters
        Pop (S, &A);      // string
        if ((OPLEN (P) < sizeof (EFI_IFR_SPAN)) || !IsNum (&C) || (A.Type != EFI_IFR_TYPE_STRING) || (B.Type != EFI_IFR_TYPE_STRING)) {
          PushUndefined (S);
        } else {
          Sa = ValueString (FormSet, &A);
          Sb = ValueString (FormSet, &B);
          if ((Sa == NULL) || (Sb == NULL)) {
            Status = EFI_NOT_FOUND;
          } else if (FbValueToU64 (&C) >= StrLen (Sa)) {
            PushUndefined (S);
          } else {
            UINT8    Flags = ((EFI_IFR_SPAN *)P)->Flags;
            CHAR16   *Ch   = Sa + (UINTN)FbValueToU64 (&C);
            BOOLEAN  Found = FALSE;
            BOOLEAN  In;
            while ((*Ch != 0) && !Found) {
              In = FALSE;
              for (I = 0; (Sb[I] != 0) && (Sb[I + 1] != 0); I += 2) {
                if ((*Ch >= Sb[I]) && (*Ch <= Sb[I + 1])) {
                  In = TRUE;
                  break;
                }
              }

              Found = (Flags == EFI_IFR_FLAGS_FIRST_MATCHING) ? In : (BOOLEAN) !In;
              if (!Found) {
                Ch++;
              }
            }

            PushU64 (S, EFI_IFR_TYPE_NUM_SIZE_64, (UINT64)(Ch - Sa));
          }

          if (Sa != NULL) {
            FreePool (Sa);
          }

          if (Sb != NULL) {
            FreePool (Sb);
          }
        }

        FbFreeValue (&A);
        FbFreeValue (&B);
        break;

      case EFI_IFR_MAP_OP:
        // Pairs of (match expression, result expression) in the MAP scope;
        // the first match whose value equals the operand gives the result.
        Pop (S, &A);
        {
          UINT8          *MapEnd;
          UINT8          *Q;
          UINT8          *E1;
          UINT8          *E2;
          EFI_HII_VALUE  M;
          BOOLEAN        Done;

          MapEnd = SubExprEnd (P, End);
          if ((MapEnd == NULL) || !HDR (P)->Scope) {
            Status = EFI_VOLUME_CORRUPTED;
            FbFreeValue (&A);
            break;
          }

          Done = FALSE;
          Q    = P + OPLEN (P);
          while (!Done && !EFI_ERROR (Status) && (Q < MapEnd) && (HDR (Q)->OpCode != EFI_IFR_END_OP)) {
            E1 = SubExprEnd (Q, MapEnd);
            E2 = (E1 != NULL) ? SubExprEnd (E1, MapEnd) : NULL;
            if ((E2 == NULL) || (HDR (E1)->OpCode == EFI_IFR_END_OP)) {
              Status = EFI_VOLUME_CORRUPTED;
              break;
            }

            Status = EvalRange (FormSet, Form, This, Q, E1, Depth + 1, &M);
            if (EFI_ERROR (Status)) {
              break;
            }

            I = (UINTN)FbCompareValue (&A, &M, &Ok);
            FbFreeValue (&M);
            if (Ok && (I == 0)) {
              Status = EvalRange (FormSet, Form, This, E1, E2, Depth + 1, &R);
              if (!EFI_ERROR (Status)) {
                Push (S, &R);
              }

              Done = TRUE;
            }

            Q = E2;
          }

          if (!Done && !EFI_ERROR (Status)) {
            PushUndefined (S);      // no match
          }

          Next = MapEnd;
        }

        FbFreeValue (&A);
        break;

      case EFI_IFR_GET_OP:
        Status = VarStoreAccess (FormSet, P, FALSE, &R);
        if (EFI_ERROR (Status)) {
          Status = EFI_SUCCESS;
          PushUndefined (S);
        } else {
          Push (S, &R);
        }

        break;

      case EFI_IFR_SET_OP:
        Pop (S, &A);
        PushBool (S, (BOOLEAN) !EFI_ERROR (VarStoreAccess (FormSet, P, TRUE, &A)));
        FbFreeValue (&A);
        break;

      case EFI_IFR_END_OP:
        break;

      default:
        Status = EFI_UNSUPPORTED;
        break;
    }

    P    = (Next != NULL) ? Next : P + OPLEN (P);
    Next = NULL;
  }

  if (!EFI_ERROR (Status) && !S->Err && (S->N == 1)) {
    CopyMem (Result, &S->V[0], sizeof (*Result));
    S->N = 0;
  } else if (!EFI_ERROR (Status)) {
    Status = EFI_VOLUME_CORRUPTED;
  }

  while (S->N > 0) {
    FbFreeValue (&S->V[--S->N]);
  }

  FreePool (S);
  return Status;
}

EFI_STATUS
FbEvaluate (
  IN  FB_FORMSET     *FormSet,
  IN  FB_FORM        *Form,
  IN  FB_STATEMENT   *This OPTIONAL,
  IN  FB_EXPR        *Expr,
  OUT EFI_HII_VALUE  *Result
  )
{
  return EvalRange (FormSet, Form, This, Expr->Start, Expr->End, 0, Result);
}

BOOLEAN
FbEvalBool (
  IN  FB_FORMSET    *FormSet,
  IN  FB_FORM       *Form,
  IN  FB_STATEMENT  *This OPTIONAL,
  IN  FB_EXPR       *Expr,
  OUT BOOLEAN       *Error
  )
{
  EFI_HII_VALUE  V;
  BOOLEAN        B;

  *Error = FALSE;
  if (EFI_ERROR (FbEvaluate (FormSet, Form, This, Expr, &V)) || !ToBool (&V, &B)) {
    FbFreeValue (&V);
    *Error = TRUE;
    return FALSE;
  }

  FbFreeValue (&V);
  return B;
}
