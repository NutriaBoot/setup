/** @file
  IFR parser: builds the formset / form / statement model from the HII
  database. Every opcode is length- and bounds-checked; anything the browser
  cannot handle safely is marked Unsupported instead of being guessed.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "FormBrowser.h"

#define HDR(P)     ((EFI_IFR_OP_HEADER *)(P))
#define OPLEN(P)   (HDR (P)->Length)

typedef struct {
  UINT8           Op;
  FB_STATEMENT    *Question;     ///< question owning this scope
  BOOLEAN         CondPushed;    ///< scope pushed a condition
  BOOLEAN         BitScope;      ///< EDK II bit varstore GUID scope
  BOOLEAN         Option;        ///< one-of-option scope
  BOOLEAN         Default;       ///< default scope (value from expression)
} SCOPE;

#define MAX_SCOPE  64

/**
  TRUE when Op is an expression opcode (may appear in RPN expressions).
**/
STATIC
BOOLEAN
IsExprOp (
  IN UINT8  Op
  )
{
  if ((Op >= EFI_IFR_EQ_ID_VAL_OP) && (Op <= EFI_IFR_NOT_OP)) {
    return TRUE;
  }

  if ((Op == EFI_IFR_TO_LOWER_OP) || (Op == EFI_IFR_TO_UPPER_OP) || (Op == EFI_IFR_MAP_OP) ||
      (Op == EFI_IFR_VERSION_OP) || (Op == EFI_IFR_MATCH_OP) || (Op == EFI_IFR_GET_OP) ||
      (Op == EFI_IFR_SET_OP) || (Op == EFI_IFR_SPAN_OP) || (Op == EFI_IFR_CATENATE_OP) ||
      (Op == EFI_IFR_SECURITY_OP) || (Op == EFI_IFR_MATCH2_OP))
  {
    return TRUE;
  }

  return (BOOLEAN)((Op >= EFI_IFR_EQUAL_OP) && (Op <= EFI_IFR_THIS_OP));
}

/**
  Skip one complete expression (sequence of expression opcodes, including
  nested scopes such as MAP). Returns the first byte after it, or NULL when
  the data is malformed.
**/
STATIC
UINT8 *
SkipExpression (
  IN UINT8  *P,
  IN UINT8  *End
  )
{
  UINTN  Depth;

  while (P + sizeof (EFI_IFR_OP_HEADER) <= End) {
    if ((OPLEN (P) < sizeof (EFI_IFR_OP_HEADER)) || (P + OPLEN (P) > End)) {
      return NULL;
    }

    if (!IsExprOp (HDR (P)->OpCode)) {
      return P;
    }

    if (HDR (P)->Scope) {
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

      continue;
    }

    P += OPLEN (P);
  }

  return P;
}

STATIC
VOID
MarkUnsupported (
  IN FB_FORMSET    *FormSet,
  IN FB_STATEMENT  *St,
  IN CONST CHAR16  *Why
  )
{
  if (St == NULL) {
    return;
  }

  St->Unsupported = TRUE;
  if (St->UnsupportedWhy == NULL) {
    St->UnsupportedWhy = AllocateCopyPool (StrSize (Why), Why);
  }

  FormSet->HasUnsupported = TRUE;
}

FB_FORM *
FbFindForm (
  IN FB_FORMSET   *FormSet,
  IN EFI_FORM_ID  FormId
  )
{
  LIST_ENTRY  *L;

  for (L = GetFirstNode (&FormSet->Forms); !IsNull (&FormSet->Forms, L); L = GetNextNode (&FormSet->Forms, L)) {
    if (FB_FORM_FROM_LINK (L)->FormId == FormId) {
      return FB_FORM_FROM_LINK (L);
    }
  }

  return NULL;
}

FB_STATEMENT *
FbFindQuestion (
  IN FB_FORMSET       *FormSet,
  IN EFI_QUESTION_ID  QuestionId
  )
{
  LIST_ENTRY    *L;
  LIST_ENTRY    *S;
  FB_FORM       *F;
  FB_STATEMENT  *St;

  for (L = GetFirstNode (&FormSet->Forms); !IsNull (&FormSet->Forms, L); L = GetNextNode (&FormSet->Forms, L)) {
    F = FB_FORM_FROM_LINK (L);
    for (S = GetFirstNode (&F->Statements); !IsNull (&F->Statements, S); S = GetNextNode (&F->Statements, S)) {
      St = FB_STATEMENT_FROM_LINK (S);
      if (St->IsQuestion && (St->QuestionId == QuestionId)) {
        return St;
      }
    }
  }

  return NULL;
}

FB_STORAGE *
FbFindStorage (
  IN FB_FORMSET       *FormSet,
  IN EFI_VARSTORE_ID  Id
  )
{
  LIST_ENTRY  *L;

  for (L = GetFirstNode (&FormSet->Storages); !IsNull (&FormSet->Storages, L); L = GetNextNode (&FormSet->Storages, L)) {
    if (FB_STORAGE_FROM_LINK (L)->VarStoreId == Id) {
      return FB_STORAGE_FROM_LINK (L);
    }
  }

  return NULL;
}

STATIC
CHAR16 *
AsciiNameToUnicode (
  IN CONST CHAR8  *Name,
  IN UINTN        MaxLen
  )
{
  UINTN   Len;
  CHAR16  *U;

  for (Len = 0; Len < MaxLen && Name[Len] != 0; Len++) {
  }

  U = AllocateZeroPool ((Len + 1) * sizeof (CHAR16));
  if (U != NULL) {
    for (MaxLen = 0; MaxLen < Len; MaxLen++) {
      U[MaxLen] = (CHAR16)Name[MaxLen];
    }
  }

  return U;
}

STATIC
FB_STORAGE *
NewStorage (
  IN FB_FORMSET       *FormSet,
  IN FB_STORAGE_TYPE  Type,
  IN EFI_VARSTORE_ID  Id,
  IN EFI_GUID         *Guid,
  IN CHAR16           *Name,
  IN UINT16           Size,
  IN UINT32           Attributes
  )
{
  FB_STORAGE  *S;

  S = AllocateZeroPool (sizeof (FB_STORAGE));
  if (S == NULL) {
    return NULL;
  }

  S->Signature  = FB_STORAGE_SIGNATURE;
  S->Type       = Type;
  S->VarStoreId = Id;
  CopyGuid (&S->Guid, Guid);
  S->Name       = Name;
  S->Size       = Size;
  S->Attributes = Attributes;
  if ((Type == FbStorageBuffer) || (Type == FbStorageEfiBuffer)) {
    S->Edit  = AllocateZeroPool (Size + 1);
    S->Saved = AllocateZeroPool (Size + 1);
    S->Valid = AllocateZeroPool (Size + 1);
  }

  S->ConfigHdr = HiiConstructConfigHdr (&S->Guid, (Type == FbStorageNameValue) ? NULL : S->Name, FormSet->DriverHandle);
  InsertTailList (&FormSet->Storages, &S->Link);
  return S;
}

STATIC
VOID
AddNameValue (
  IN FB_STORAGE  *S,
  IN CHAR16      *Name
  )
{
  FB_NAME_VALUE  *N;
  UINTN          I;

  for (I = 0; I < S->NvCount; I++) {
    if (StrCmp (S->Nv[I].Name, Name) == 0) {
      FreePool (Name);
      return;
    }
  }

  N = ReallocatePool (S->NvCount * sizeof (FB_NAME_VALUE), (S->NvCount + 1) * sizeof (FB_NAME_VALUE), S->Nv);
  if (N == NULL) {
    FreePool (Name);
    return;
  }

  S->Nv = N;
  ZeroMem (&S->Nv[S->NvCount], sizeof (FB_NAME_VALUE));
  S->Nv[S->NvCount].Name = Name;
  S->NvCount++;
}

STATIC
UINT8
NumericType (
  IN UINT8  Flags
  )
{
  switch (Flags & EFI_IFR_NUMERIC_SIZE) {
    case EFI_IFR_NUMERIC_SIZE_1: return EFI_IFR_TYPE_NUM_SIZE_8;
    case EFI_IFR_NUMERIC_SIZE_2: return EFI_IFR_TYPE_NUM_SIZE_16;
    case EFI_IFR_NUMERIC_SIZE_4: return EFI_IFR_TYPE_NUM_SIZE_32;
    default: return EFI_IFR_TYPE_NUM_SIZE_64;
  }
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
    case EFI_IFR_TYPE_TIME:        return sizeof (EFI_HII_TIME);
    case EFI_IFR_TYPE_DATE:        return sizeof (EFI_HII_DATE);
    case EFI_IFR_TYPE_STRING:      return 2;
    case EFI_IFR_TYPE_REF:         return sizeof (EFI_HII_REF);
    default:                       return 0;
  }
}

STATIC
VOID
ReadTypedValue (
  IN  UINT8          Type,
  IN  UINT8          *Data,
  IN  UINTN          Avail,
  OUT EFI_HII_VALUE  *V
  )
{
  UINTN  W;

  ZeroMem (V, sizeof (*V));
  V->Type = Type;
  W       = TypeWidth (Type);
  if ((W > 0) && (W <= Avail) && (W <= sizeof (V->Value))) {
    CopyMem (&V->Value, Data, W);
  }
}

STATIC
FB_STATEMENT *
NewStatement (
  IN FB_FORMSET  *FormSet,
  IN FB_FORM     *Form,
  IN UINT8       *P,
  IN FB_COND     *Conds,
  IN UINT32      CondCount
  )
{
  FB_STATEMENT          *St;
  EFI_IFR_STATEMENT_HEADER  *Sh;

  St = AllocateZeroPool (sizeof (FB_STATEMENT));
  if (St == NULL) {
    return NULL;
  }

  St->Signature = FB_STATEMENT_SIGNATURE;
  St->Form      = Form;
  St->OpCode    = P;
  St->Op        = HDR (P)->OpCode;
  if (OPLEN (P) >= sizeof (EFI_IFR_OP_HEADER) + sizeof (EFI_IFR_STATEMENT_HEADER)) {
    Sh         = (EFI_IFR_STATEMENT_HEADER *)(P + sizeof (EFI_IFR_OP_HEADER));
    St->Prompt = Sh->Prompt;
    St->Help   = Sh->Help;
  }

  St->CondCount = MIN (CondCount, FB_MAX_COND);
  CopyMem (St->Cond, Conds, St->CondCount * sizeof (FB_COND));
  if (CondCount > FB_MAX_COND) {
    MarkUnsupported (FormSet, St, L"Condition nesting too deep");
  }

  InsertTailList (&Form->Statements, &St->Link);
  return St;
}

STATIC
VOID
InitQuestion (
  IN FB_FORMSET    *FormSet,
  IN FB_STATEMENT  *St,
  IN UINT8         *P,
  IN UINTN         MinLen,
  IN BOOLEAN       BitScope
  )
{
  EFI_IFR_QUESTION_HEADER  *Q;
  FB_STORAGE               *S;
  CHAR16                   *Name;

  if (OPLEN (P) < MinLen) {
    MarkUnsupported (FormSet, St, L"Truncated question opcode");
    return;
  }

  Q                 = (EFI_IFR_QUESTION_HEADER *)(P + sizeof (EFI_IFR_OP_HEADER));
  St->IsQuestion    = TRUE;
  St->QuestionId    = Q->QuestionId;
  St->VarStoreId    = Q->VarStoreId;
  St->QuestionFlags = Q->Flags;
  St->VarOffset     = Q->VarStoreInfo.VarOffset;
  St->VarName       = Q->VarStoreInfo.VarName;
  St->BitField      = BitScope;
  if (St->VarStoreId != 0) {
    S = FbFindStorage (FormSet, St->VarStoreId);
    if (S == NULL) {
      MarkUnsupported (FormSet, St, L"Question refers to an undefined varstore");
      return;
    }

    St->Storage = S;
    if ((S->Type == FbStorageNameValue) || (S->Type == FbStorageEfiVariable)) {
      // Name/value: the entry name. Legacy EFI variable storage: the name of
      // the question's own variable.
      Name = HiiGetString (FormSet->HiiHandle, St->VarName, NULL);
      if ((Name == NULL) || (Name[0] == 0)) {
        if (Name != NULL) {
          FreePool (Name);
        }

        MarkUnsupported (FormSet, St, L"Name/value question without a name");
        return;
      }

      AddNameValue (S, Name);
    }
  }
}

/**
  Validate storage coverage of a buffer question and mark valid bytes.
**/
STATIC
VOID
CheckStorageRange (
  IN FB_FORMSET    *FormSet,
  IN FB_STATEMENT  *St
  )
{
  UINTN  First;
  UINTN  Last;
  UINTN  I;

  if ((St->Storage == NULL) || ((St->Storage->Type != FbStorageBuffer) && (St->Storage->Type != FbStorageEfiBuffer))) {
    return;
  }

  if (St->Width == 0) {
    MarkUnsupported (FormSet, St, L"Zero storage width");
    return;
  }

  if (St->BitField) {
    First = St->VarOffset / 8;
    Last  = (St->VarOffset + St->Width - 1) / 8;
  } else {
    First = St->VarOffset;
    Last  = (UINTN)St->VarOffset + St->Width - 1;
  }

  if (Last >= St->Storage->Size) {
    MarkUnsupported (FormSet, St, L"Question exceeds its varstore");
    return;
  }

  for (I = First; I <= Last; I++) {
    St->Storage->Valid[I] = 1;
  }
}

STATIC
VOID
AddOption (
  IN FB_FORMSET    *FormSet,
  IN FB_STATEMENT  *St,
  IN UINT8         *P,
  IN FB_COND       *Conds,
  IN UINT32        CondCount
  )
{
  EFI_IFR_ONE_OF_OPTION  *O;
  FB_OPTION              *N;
  FB_OPTION              *Opt;

  if (OPLEN (P) < OFFSET_OF (EFI_IFR_ONE_OF_OPTION, Value)) {
    MarkUnsupported (FormSet, St, L"Truncated option");
    return;
  }

  O = (EFI_IFR_ONE_OF_OPTION *)P;
  N = ReallocatePool (St->OptionCount * sizeof (FB_OPTION), (St->OptionCount + 1) * sizeof (FB_OPTION), St->Options);
  if (N == NULL) {
    return;
  }

  St->Options = N;
  Opt         = &St->Options[St->OptionCount++];
  ZeroMem (Opt, sizeof (*Opt));
  Opt->Text  = O->Option;
  Opt->Flags = O->Flags;
  ReadTypedValue (O->Type, (UINT8 *)&O->Value, OPLEN (P) - OFFSET_OF (EFI_IFR_ONE_OF_OPTION, Value), &Opt->Value);
  Opt->CondCount = MIN (CondCount, 4);
  CopyMem (Opt->Cond, Conds, Opt->CondCount * sizeof (FB_COND));
  if (CondCount > 4) {
    MarkUnsupported (FormSet, St, L"Option condition nesting too deep");
  }

  // Option-level defaults (one-of / ordered list)
  if ((O->Flags & (EFI_IFR_OPTION_DEFAULT | EFI_IFR_OPTION_DEFAULT_MFG)) != 0) {
    FB_DEFAULT  *D;
    UINTN       K;
    for (K = 0; K < 2; K++) {
      if ((O->Flags & ((K == 0) ? EFI_IFR_OPTION_DEFAULT : EFI_IFR_OPTION_DEFAULT_MFG)) == 0) {
        continue;
      }

      D = ReallocatePool (St->DefaultCount * sizeof (FB_DEFAULT), (St->DefaultCount + 1) * sizeof (FB_DEFAULT), St->Defaults);
      if (D == NULL) {
        return;
      }

      St->Defaults = D;
      ZeroMem (&D[St->DefaultCount], sizeof (FB_DEFAULT));
      D[St->DefaultCount].DefaultId = (K == 0) ? EFI_HII_DEFAULT_CLASS_STANDARD : EFI_HII_DEFAULT_CLASS_MANUFACTURING;
      CopyMem (&D[St->DefaultCount].Value, &Opt->Value, sizeof (EFI_HII_VALUE));
      St->DefaultCount++;
    }
  }
}

STATIC
FB_DEFAULT *
AddDefault (
  IN FB_STATEMENT  *St,
  IN UINT16        DefaultId
  )
{
  FB_DEFAULT  *D;

  D = ReallocatePool (St->DefaultCount * sizeof (FB_DEFAULT), (St->DefaultCount + 1) * sizeof (FB_DEFAULT), St->Defaults);
  if (D == NULL) {
    return NULL;
  }

  St->Defaults = D;
  D            = &St->Defaults[St->DefaultCount++];
  ZeroMem (D, sizeof (*D));
  D->DefaultId = DefaultId;
  return D;
}

STATIC
VOID
AddCheck (
  IN FB_STATEMENT   *St,
  IN FB_CHECK_KIND  Kind,
  IN EFI_STRING_ID  Error,
  IN UINT8          *ExprStart,
  IN UINT8          *ExprEnd
  )
{
  FB_CHECK  *C;

  C = ReallocatePool (St->CheckCount * sizeof (FB_CHECK), (St->CheckCount + 1) * sizeof (FB_CHECK), St->Checks);
  if (C == NULL) {
    return;
  }

  St->Checks           = C;
  C                    = &St->Checks[St->CheckCount++];
  C->Kind              = Kind;
  C->Error             = Error;
  C->Expr.Start        = ExprStart;
  C->Expr.End          = ExprEnd;
}

/**
  Parse the IFR of one formset (already copied to FormSet->Ifr).
**/
STATIC
EFI_STATUS
ParseIfr (
  IN FB_FORMSET  *FormSet
  )
{
  UINT8          *P;
  UINT8          *End;
  UINT8          *ExprEnd;
  SCOPE          Scope[MAX_SCOPE];
  UINTN          Depth;
  FB_COND        Conds[FB_MAX_COND + 8];
  UINT32         CondCount;
  UINT32         QuestionCondBase;
  FB_FORM        *Form;
  FB_STATEMENT   *Q;           ///< innermost open question
  FB_STATEMENT   *St;
  FB_DEFAULT     *Def;
  UINT8          Op;
  BOOLEAN        BitScope;
  UINTN          I;

  P         = FormSet->Ifr;
  End       = FormSet->Ifr + FormSet->IfrSize;
  Depth     = 0;
  CondCount = 0;
  Form      = NULL;
  Q         = NULL;
  QuestionCondBase = 0;
  Def       = NULL;

  while (P + sizeof (EFI_IFR_OP_HEADER) <= End) {
    if ((OPLEN (P) < sizeof (EFI_IFR_OP_HEADER)) || (P + OPLEN (P) > End)) {
      FormSet->ParseErrors++;
      return EFI_VOLUME_CORRUPTED;
    }

    Op       = HDR (P)->OpCode;
    St       = NULL;
    BitScope = FALSE;
    for (I = 0; I < Depth; I++) {
      if (Scope[I].BitScope) {
        BitScope = TRUE;
      }
    }

    switch (Op) {
      case EFI_IFR_FORM_SET_OP:
        if (OPLEN (P) >= OFFSET_OF (EFI_IFR_FORM_SET, Flags) + 1) {
          EFI_IFR_FORM_SET  *Fs = (EFI_IFR_FORM_SET *)P;
          CopyGuid (&FormSet->Guid, &Fs->Guid);
          FormSet->Title = Fs->FormSetTitle;
          FormSet->Help  = Fs->Help;
          FormSet->ClassGuidCount = 0;
          for (I = 0; I < (UINTN)(Fs->Flags & 0x3) && I < 3; I++) {
            if (OPLEN (P) >= sizeof (EFI_IFR_FORM_SET) + (I + 1) * sizeof (EFI_GUID)) {
              CopyGuid (&FormSet->ClassGuid[I], (EFI_GUID *)(P + sizeof (EFI_IFR_FORM_SET)) + I);
              FormSet->ClassGuidCount++;
            }
          }
        }

        break;

      case EFI_IFR_VARSTORE_OP:
        if (OPLEN (P) >= sizeof (EFI_IFR_VARSTORE)) {
          EFI_IFR_VARSTORE  *Vs = (EFI_IFR_VARSTORE *)P;
          NewStorage (FormSet, FbStorageBuffer, Vs->VarStoreId, &Vs->Guid,
                      AsciiNameToUnicode ((CHAR8 *)Vs->Name, OPLEN (P) - OFFSET_OF (EFI_IFR_VARSTORE, Name)),
                      Vs->Size, 0);
        } else {
          FormSet->ParseErrors++;
        }

        break;

      case EFI_IFR_VARSTORE_NAME_VALUE_OP:
        if (OPLEN (P) >= sizeof (EFI_IFR_VARSTORE_NAME_VALUE)) {
          EFI_IFR_VARSTORE_NAME_VALUE  *Nv = (EFI_IFR_VARSTORE_NAME_VALUE *)P;
          NewStorage (FormSet, FbStorageNameValue, Nv->VarStoreId, &Nv->Guid, NULL, 0, 0);
        } else {
          FormSet->ParseErrors++;
        }

        break;

      case EFI_IFR_VARSTORE_EFI_OP:
        if (OPLEN (P) >= sizeof (EFI_IFR_VARSTORE_EFI)) {
          EFI_IFR_VARSTORE_EFI  *Ve = (EFI_IFR_VARSTORE_EFI *)P;
          NewStorage (FormSet, FbStorageEfiBuffer, Ve->VarStoreId, &Ve->Guid,
                      AsciiNameToUnicode ((CHAR8 *)Ve->Name, OPLEN (P) - OFFSET_OF (EFI_IFR_VARSTORE_EFI, Name)),
                      Ve->Size, Ve->Attributes);
        } else if (OPLEN (P) >= OFFSET_OF (EFI_IFR_VARSTORE_EFI, Size)) {
          EFI_IFR_VARSTORE_EFI  *Ve = (EFI_IFR_VARSTORE_EFI *)P;
          NewStorage (FormSet, FbStorageEfiVariable, Ve->VarStoreId, &Ve->Guid, NULL, 0, Ve->Attributes);
        } else {
          FormSet->ParseErrors++;
        }

        break;

      case EFI_IFR_DEFAULTSTORE_OP:
        if ((OPLEN (P) >= sizeof (EFI_IFR_DEFAULTSTORE)) && (FormSet->DefaultIdCount < ARRAY_SIZE (FormSet->DefaultIds))) {
          FormSet->DefaultIds[FormSet->DefaultIdCount++] = ((EFI_IFR_DEFAULTSTORE *)P)->DefaultId;
        }

        break;

      case EFI_IFR_FORM_OP:
      case EFI_IFR_FORM_MAP_OP:
        if (OPLEN (P) < sizeof (EFI_IFR_OP_HEADER) + sizeof (EFI_FORM_ID)) {
          FormSet->ParseErrors++;
          break;
        }

        Form = AllocateZeroPool (sizeof (FB_FORM));
        if (Form == NULL) {
          return EFI_OUT_OF_RESOURCES;
        }

        Form->Signature = FB_FORM_SIGNATURE;
        Form->FormSet   = FormSet;
        InitializeListHead (&Form->Statements);
        if (Op == EFI_IFR_FORM_OP) {
          Form->FormId = ((EFI_IFR_FORM *)P)->FormId;
          Form->Title  = (OPLEN (P) >= sizeof (EFI_IFR_FORM)) ? ((EFI_IFR_FORM *)P)->FormTitle : 0;
        } else {
          Form->FormId = ((EFI_IFR_FORM_MAP *)P)->FormId;
          if (OPLEN (P) >= sizeof (EFI_IFR_FORM_MAP) + sizeof (EFI_IFR_FORM_MAP_METHOD)) {
            Form->Title = ((EFI_IFR_FORM_MAP_METHOD *)(P + sizeof (EFI_IFR_FORM_MAP)))->MethodTitle;
          }
        }

        Form->CondCount = MIN (CondCount, 4);
        CopyMem (Form->Cond, Conds, Form->CondCount * sizeof (FB_COND));
        InsertTailList (&FormSet->Forms, &Form->Link);
        break;

      case EFI_IFR_MODAL_TAG_OP:
        if (Form != NULL) {
          Form->Modal = TRUE;
        }

        break;

      case EFI_IFR_RULE_OP:
        ExprEnd = SkipExpression (P + OPLEN (P), End);
        if ((ExprEnd == NULL) || (Form == NULL) || (OPLEN (P) < sizeof (EFI_IFR_RULE))) {
          FormSet->ParseErrors++;
          break;
        }

        if (Form->RuleCount < ARRAY_SIZE (Form->Rule)) {
          Form->RuleId[Form->RuleCount]     = ((EFI_IFR_RULE *)P)->RuleId;
          Form->Rule[Form->RuleCount].Start = P + OPLEN (P);
          Form->Rule[Form->RuleCount].End   = ExprEnd;
          Form->RuleCount++;
        }

        // Push the scope and continue after the expression.
        if (Depth < MAX_SCOPE) {
          ZeroMem (&Scope[Depth], sizeof (SCOPE));
          Scope[Depth].Op = Op;
          Depth++;
        }

        P = ExprEnd;
        continue;

      case EFI_IFR_SUPPRESS_IF_OP:
      case EFI_IFR_GRAY_OUT_IF_OP:
      case EFI_IFR_DISABLE_IF_OP:
        ExprEnd = SkipExpression (P + OPLEN (P), End);
        if ((ExprEnd == NULL) || (Depth >= MAX_SCOPE)) {
          FormSet->ParseErrors++;
          return EFI_VOLUME_CORRUPTED;
        }

        if (CondCount < ARRAY_SIZE (Conds)) {
          Conds[CondCount].Kind       = (Op == EFI_IFR_SUPPRESS_IF_OP) ? FbCondSuppress : (Op == EFI_IFR_GRAY_OUT_IF_OP) ? FbCondGrayOut : FbCondDisable;
          Conds[CondCount].Expr.Start = P + OPLEN (P);
          Conds[CondCount].Expr.End   = ExprEnd;
        }

        CondCount++;
        ZeroMem (&Scope[Depth], sizeof (SCOPE));
        Scope[Depth].Op         = Op;
        Scope[Depth].CondPushed = TRUE;
        Scope[Depth].Question   = Q;
        Depth++;
        P = ExprEnd;
        continue;

      case EFI_IFR_INCONSISTENT_IF_OP:
      case EFI_IFR_NO_SUBMIT_IF_OP:
      case EFI_IFR_WARNING_IF_OP:
        ExprEnd = SkipExpression (P + OPLEN (P), End);
        if ((ExprEnd == NULL) || (Depth >= MAX_SCOPE)) {
          FormSet->ParseErrors++;
          return EFI_VOLUME_CORRUPTED;
        }

        if ((Q != NULL) && (OPLEN (P) >= sizeof (EFI_IFR_OP_HEADER) + sizeof (EFI_STRING_ID))) {
          AddCheck (
            Q,
            (Op == EFI_IFR_INCONSISTENT_IF_OP) ? FbCheckInconsistent : (Op == EFI_IFR_NO_SUBMIT_IF_OP) ? FbCheckNoSubmit : FbCheckWarning,
            *(EFI_STRING_ID *)(P + sizeof (EFI_IFR_OP_HEADER)),
            P + OPLEN (P),
            ExprEnd
            );
        }

        ZeroMem (&Scope[Depth], sizeof (SCOPE));
        Scope[Depth].Op       = Op;
        Scope[Depth].Question = Q;
        Depth++;
        P = ExprEnd;
        continue;

      case EFI_IFR_VALUE_OP:
      case EFI_IFR_READ_OP:
      case EFI_IFR_WRITE_OP:
        ExprEnd = SkipExpression (P + OPLEN (P), End);
        if ((ExprEnd == NULL) || (Depth >= MAX_SCOPE)) {
          FormSet->ParseErrors++;
          return EFI_VOLUME_CORRUPTED;
        }

        if ((Depth > 0) && Scope[Depth - 1].Default && (Def != NULL) && (Op == EFI_IFR_VALUE_OP)) {
          Def->Expr.Start = P + OPLEN (P);
          Def->Expr.End   = ExprEnd;
        } else if (Q != NULL) {
          FB_EXPR  *E = (Op == EFI_IFR_VALUE_OP) ? &Q->ValueExpr : (Op == EFI_IFR_READ_OP) ? &Q->ReadExpr : &Q->WriteExpr;
          E->Start = P + OPLEN (P);
          E->End   = ExprEnd;
        }

        ZeroMem (&Scope[Depth], sizeof (SCOPE));
        Scope[Depth].Op       = Op;
        Scope[Depth].Question = Q;
        Depth++;
        P = ExprEnd;
        continue;

      case EFI_IFR_DEFAULT_OP:
        Def = NULL;
        if ((Q != NULL) && (OPLEN (P) >= OFFSET_OF (EFI_IFR_DEFAULT, Value))) {
          EFI_IFR_DEFAULT  *D = (EFI_IFR_DEFAULT *)P;
          Def = AddDefault (Q, D->DefaultId);
          if ((Def != NULL) && !HDR (P)->Scope) {
            ReadTypedValue (D->Type, (UINT8 *)&D->Value, OPLEN (P) - OFFSET_OF (EFI_IFR_DEFAULT, Value), &Def->Value);
            if ((D->Type == EFI_IFR_TYPE_BUFFER) && (Q->Op == EFI_IFR_ORDERED_LIST_OP)) {
              Def->Value.BufferLen = (UINT16)(OPLEN (P) - OFFSET_OF (EFI_IFR_DEFAULT, Value));
              Def->Value.Buffer    = (UINT8 *)&D->Value;    // points into IFR, not owned
            }
          } else if (Def != NULL) {
            Def->Value.Type = D->Type;
          }
        }

        break;

      case EFI_IFR_REFRESH_OP:
        if ((Q != NULL) && (OPLEN (P) >= sizeof (EFI_IFR_REFRESH))) {
          Q->RefreshInterval = ((EFI_IFR_REFRESH *)P)->RefreshInterval;
        }

        break;

      case EFI_IFR_GUID_OP:
        // Only the EDK II bit-varstore scope changes semantics; other GUID
        // opcodes (labels, banners, class/subclass) are presentation hints.
        // SETUP_IFR_MONITOR_GUID places the live hardware monitor.
        if ((Form != NULL) && (OPLEN (P) >= sizeof (EFI_IFR_GUID)) &&
            CompareGuid (&((EFI_IFR_GUID *)P)->Guid, &gSetupIfrMonitorGuid))
        {
          St = NewStatement (FormSet, Form, P, Conds, CondCount);
          if (St == NULL) {
            return EFI_OUT_OF_RESOURCES;
          }

          St->Prompt  = 0;               // the header holds the GUID, not strings
          St->Help    = 0;
          St->Monitor = TRUE;
        }

        break;

      case EFI_IFR_ONE_OF_OPTION_OP:
        if (Q != NULL) {
          AddOption (FormSet, Q, P, &Conds[QuestionCondBase], (CondCount > QuestionCondBase) ? CondCount - QuestionCondBase : 0);
        }

        break;

      case EFI_IFR_SUBTITLE_OP:
      case EFI_IFR_TEXT_OP:
      case EFI_IFR_RESET_BUTTON_OP:
        if (Form == NULL) {
          FormSet->ParseErrors++;
          break;
        }

        St = NewStatement (FormSet, Form, P, Conds, CondCount);
        if (St == NULL) {
          return EFI_OUT_OF_RESOURCES;
        }

        if ((Op == EFI_IFR_SUBTITLE_OP) && (OPLEN (P) >= sizeof (EFI_IFR_SUBTITLE))) {
          St->Flags = ((EFI_IFR_SUBTITLE *)P)->Flags;
        } else if ((Op == EFI_IFR_TEXT_OP) && (OPLEN (P) >= sizeof (EFI_IFR_TEXT))) {
          St->TextTwo = ((EFI_IFR_TEXT *)P)->TextTwo;
        } else if ((Op == EFI_IFR_RESET_BUTTON_OP) && (OPLEN (P) >= sizeof (EFI_IFR_RESET_BUTTON))) {
          St->RefQuestionId = ((EFI_IFR_RESET_BUTTON *)P)->DefaultId;    // reuse: default id
        } else {
          MarkUnsupported (FormSet, St, L"Truncated statement");
        }

        break;

      case EFI_IFR_ACTION_OP:
      case EFI_IFR_REF_OP:
      case EFI_IFR_CHECKBOX_OP:
      case EFI_IFR_ONE_OF_OP:
      case EFI_IFR_NUMERIC_OP:
      case EFI_IFR_PASSWORD_OP:
      case EFI_IFR_STRING_OP:
      case EFI_IFR_ORDERED_LIST_OP:
      case EFI_IFR_DATE_OP:
      case EFI_IFR_TIME_OP:
        if (Form == NULL) {
          FormSet->ParseErrors++;
          break;
        }

        St = NewStatement (FormSet, Form, P, Conds, CondCount);
        if (St == NULL) {
          return EFI_OUT_OF_RESOURCES;
        }

        InitQuestion (FormSet, St, P, sizeof (EFI_IFR_OP_HEADER) + sizeof (EFI_IFR_QUESTION_HEADER), BitScope);
        switch (Op) {
          case EFI_IFR_ACTION_OP:
            St->Value.Type = EFI_IFR_TYPE_ACTION;
            break;

          case EFI_IFR_REF_OP:
            St->Value.Type = EFI_IFR_TYPE_REF;
            St->Width      = sizeof (EFI_HII_REF);
            if (OPLEN (P) >= sizeof (EFI_IFR_REF4)) {
              St->RefFormId     = ((EFI_IFR_REF4 *)P)->FormId;
              St->RefQuestionId = ((EFI_IFR_REF4 *)P)->QuestionId;
              CopyGuid (&St->RefFormSetId, &((EFI_IFR_REF4 *)P)->FormSetId);
              St->RefDevicePath = ((EFI_IFR_REF4 *)P)->DevicePath;
            } else if (OPLEN (P) >= sizeof (EFI_IFR_REF3)) {
              St->RefFormId     = ((EFI_IFR_REF3 *)P)->FormId;
              St->RefQuestionId = ((EFI_IFR_REF3 *)P)->QuestionId;
              CopyGuid (&St->RefFormSetId, &((EFI_IFR_REF3 *)P)->FormSetId);
            } else if (OPLEN (P) >= sizeof (EFI_IFR_REF2)) {
              St->RefFormId     = ((EFI_IFR_REF2 *)P)->FormId;
              St->RefQuestionId = ((EFI_IFR_REF2 *)P)->QuestionId;
            } else if (OPLEN (P) >= sizeof (EFI_IFR_REF)) {
              St->RefFormId = ((EFI_IFR_REF *)P)->FormId;
            } else {
              St->RefFromValue = TRUE;      // EFI_IFR_REF5
            }

            if (St->VarStoreId == 0) {
              St->Width = 0;
            }

            break;

          case EFI_IFR_CHECKBOX_OP:
            St->Value.Type = EFI_IFR_TYPE_BOOLEAN;
            St->ValueType  = EFI_IFR_TYPE_BOOLEAN;
            St->Width      = BitScope ? 1 : sizeof (BOOLEAN);
            if (OPLEN (P) >= sizeof (EFI_IFR_CHECKBOX)) {
              UINT8  Fl = ((EFI_IFR_CHECKBOX *)P)->Flags;
              Def = AddDefault (St, EFI_HII_DEFAULT_CLASS_STANDARD);
              if (Def != NULL) {
                Def->Value.Type    = EFI_IFR_TYPE_BOOLEAN;
                Def->Value.Value.b = (BOOLEAN)((Fl & EFI_IFR_CHECKBOX_DEFAULT) != 0);
              }

              Def = AddDefault (St, EFI_HII_DEFAULT_CLASS_MANUFACTURING);
              if (Def != NULL) {
                Def->Value.Type    = EFI_IFR_TYPE_BOOLEAN;
                Def->Value.Value.b = (BOOLEAN)((Fl & EFI_IFR_CHECKBOX_DEFAULT_MFG) != 0);
              }

              Def = NULL;
            }

            break;

          case EFI_IFR_ONE_OF_OP:
          case EFI_IFR_NUMERIC_OP:
            if (OPLEN (P) < sizeof (EFI_IFR_OP_HEADER) + sizeof (EFI_IFR_QUESTION_HEADER) + 1) {
              MarkUnsupported (FormSet, St, L"Truncated numeric");
              break;
            }

            {
              UINT8  *Data;
              UINTN  Avail;
              St->NumFlags = *(P + sizeof (EFI_IFR_OP_HEADER) + sizeof (EFI_IFR_QUESTION_HEADER));
              Data         = P + sizeof (EFI_IFR_OP_HEADER) + sizeof (EFI_IFR_QUESTION_HEADER) + 1;
              Avail        = OPLEN (P) - (Data - P);
              if (BitScope) {
                St->ValueType = EFI_IFR_TYPE_NUM_SIZE_32;
                St->Width     = St->NumFlags & EDKII_IFR_NUMERIC_SIZE_BIT;
                if (Avail >= 3 * sizeof (UINT32)) {
                  St->Min  = ReadUnaligned32 ((UINT32 *)Data);
                  St->Max  = ReadUnaligned32 ((UINT32 *)Data + 1);
                  St->Step = ReadUnaligned32 ((UINT32 *)Data + 2);
                }

                if ((St->Width == 0) || (St->Width > 32)) {
                  MarkUnsupported (FormSet, St, L"Invalid bit field width");
                }
              } else {
                St->ValueType = NumericType (St->NumFlags);
                St->Width     = TypeWidth (St->ValueType);
                switch (St->Width) {
                  case 1:
                    if (Avail >= 3) {
                      St->Min = Data[0];
                      St->Max = Data[1];
                      St->Step = Data[2];
                    }

                    break;
                  case 2:
                    if (Avail >= 6) {
                      St->Min = ReadUnaligned16 ((UINT16 *)Data);
                      St->Max = ReadUnaligned16 ((UINT16 *)Data + 1);
                      St->Step = ReadUnaligned16 ((UINT16 *)Data + 2);
                    }

                    break;
                  case 4:
                    if (Avail >= 12) {
                      St->Min = ReadUnaligned32 ((UINT32 *)Data);
                      St->Max = ReadUnaligned32 ((UINT32 *)Data + 1);
                      St->Step = ReadUnaligned32 ((UINT32 *)Data + 2);
                    }

                    break;
                  default:
                    if (Avail >= 24) {
                      St->Min = ReadUnaligned64 ((UINT64 *)Data);
                      St->Max = ReadUnaligned64 ((UINT64 *)Data + 1);
                      St->Step = ReadUnaligned64 ((UINT64 *)Data + 2);
                    }

                    break;
                }
              }

              St->Value.Type = St->ValueType;
            }

            break;

          case EFI_IFR_PASSWORD_OP:
            if (OPLEN (P) >= sizeof (EFI_IFR_PASSWORD)) {
              St->MinSize = (UINT8)MIN (((EFI_IFR_PASSWORD *)P)->MinSize, 255);
              St->MaxSize = (UINT8)MIN (((EFI_IFR_PASSWORD *)P)->MaxSize, 255);
            }

            St->Value.Type = EFI_IFR_TYPE_STRING;
            St->Width      = (UINT16)(St->MaxSize * sizeof (CHAR16));
            break;

          case EFI_IFR_STRING_OP:
            if (OPLEN (P) >= sizeof (EFI_IFR_STRING)) {
              St->MinSize = ((EFI_IFR_STRING *)P)->MinSize;
              St->MaxSize = ((EFI_IFR_STRING *)P)->MaxSize;
            }

            St->Value.Type = EFI_IFR_TYPE_STRING;
            St->Width      = (UINT16)(St->MaxSize * sizeof (CHAR16));
            break;

          case EFI_IFR_ORDERED_LIST_OP:
            if (OPLEN (P) >= sizeof (EFI_IFR_ORDERED_LIST)) {
              St->MaxContainers = ((EFI_IFR_ORDERED_LIST *)P)->MaxContainers;
            }

            St->Value.Type = EFI_IFR_TYPE_BUFFER;
            // Width is known once the option type is known (end of scope).
            break;

          case EFI_IFR_DATE_OP:
          case EFI_IFR_TIME_OP:
            if (OPLEN (P) >= sizeof (EFI_IFR_DATE)) {
              St->NumFlags = ((EFI_IFR_DATE *)P)->Flags;
            }

            St->Value.Type = (Op == EFI_IFR_DATE_OP) ? EFI_IFR_TYPE_DATE : EFI_IFR_TYPE_TIME;
            St->Width      = (Op == EFI_IFR_DATE_OP) ? sizeof (EFI_HII_DATE) : sizeof (EFI_HII_TIME);
            break;
        }

        break;

      case EFI_IFR_END_OP:
        if (Depth == 0) {
          FormSet->ParseErrors++;
          break;
        }

        Depth--;
        if (Scope[Depth].CondPushed && (CondCount > 0)) {
          CondCount--;
        }

        if (Scope[Depth].Default) {
          Def = NULL;
        }

        if ((Scope[Depth].Question != NULL) && (Scope[Depth].Question == Q) &&
            ((Scope[Depth].Op == Q->Op)))
        {
          // Closing the question scope.
          if ((Q->Op == EFI_IFR_ORDERED_LIST_OP)) {
            UINT8  T = (Q->OptionCount > 0) ? Q->Options[0].Value.Type : EFI_IFR_TYPE_NUM_SIZE_8;
            Q->ValueType = T;
            Q->Width     = (UINT16)(Q->MaxContainers * TypeWidth (T));
            if ((TypeWidth (T) == 0) || (Q->MaxContainers == 0)) {
              MarkUnsupported (FormSet, Q, L"Ordered list without valid options");
            }
          }

          CheckStorageRange (FormSet, Q);
          // Find the enclosing open question, if any (nested questions are not allowed).
          Q = NULL;
          for (I = Depth; I > 0; I--) {
            if ((Scope[I - 1].Question != NULL) && (Scope[I - 1].Op == Scope[I - 1].Question->Op)) {
              Q = Scope[I - 1].Question;
              break;
            }
          }
        }

        if (Scope[Depth].Op == EFI_IFR_FORM_OP || Scope[Depth].Op == EFI_IFR_FORM_MAP_OP) {
          Form = NULL;
        }

        if (Scope[Depth].Op == EFI_IFR_FORM_SET_OP) {
          P += OPLEN (P);
          goto Done;
        }

        break;

      case EFI_IFR_IMAGE_OP:
      case EFI_IFR_ANIMATION_OP:
      case EFI_IFR_LOCKED_OP:
      case EFI_IFR_REFRESH_ID_OP:
      case EFI_IFR_VARSTORE_DEVICE_OP:
        break;

      default:
        if (IsExprOp (Op)) {
          // Stray expression opcode outside a condition: malformed.
          FormSet->ParseErrors++;
        } else {
          // Unknown statement opcode: show it as unsupported if inside a form.
          if (Form != NULL) {
            St = NewStatement (FormSet, Form, P, Conds, CondCount);
            if (St != NULL) {
              MarkUnsupported (FormSet, St, L"Unknown IFR opcode");
            }
          }
        }

        break;
    }

    // Open a scope for scoped opcodes not handled above.
    if (HDR (P)->Scope && (Op != EFI_IFR_END_OP)) {
      if (Depth >= MAX_SCOPE) {
        FormSet->ParseErrors++;
        return EFI_VOLUME_CORRUPTED;
      }

      ZeroMem (&Scope[Depth], sizeof (SCOPE));
      Scope[Depth].Op = Op;
      if ((St != NULL) && St->IsQuestion) {
        Scope[Depth].Question = St;
        Q                     = St;
        QuestionCondBase      = CondCount;
      } else {
        Scope[Depth].Question = Q;
      }

      if (Op == EFI_IFR_GUID_OP) {
        Scope[Depth].BitScope = (BOOLEAN)(OPLEN (P) >= sizeof (EFI_IFR_GUID) &&
                                          CompareGuid (&((EFI_IFR_GUID *)P)->Guid, &gEdkiiIfrBitVarstoreGuid));
      }

      if (Op == EFI_IFR_DEFAULT_OP) {
        Scope[Depth].Default = TRUE;
      }

      if (Op == EFI_IFR_ONE_OF_OPTION_OP) {
        Scope[Depth].Option = TRUE;
      }

      Depth++;
    } else if ((St != NULL) && St->IsQuestion) {
      // Question without scope: finalize immediately.
      CheckStorageRange (FormSet, St);
    }

    P += OPLEN (P);
  }

Done:
  if (Depth != 0) {
    FormSet->ParseErrors++;
  }

  return EFI_SUCCESS;
}

/**
  Find the formset in a package list; copy its IFR into a private buffer.
**/
STATIC
EFI_STATUS
ExtractFormSetIfr (
  IN  EFI_HII_HANDLE  Handle,
  IN  EFI_GUID        *FormSetGuid OPTIONAL,
  OUT UINT8           **Ifr,
  OUT UINTN           *IfrSize
  )
{
  EFI_STATUS                   Status;
  EFI_HII_PACKAGE_LIST_HEADER  *List;
  UINTN                        Size;
  UINT8                        *Pkg;
  UINT8                        *PkgEnd;
  EFI_HII_PACKAGE_HEADER       Hdr;
  UINT8                        *P;
  UINT8                        *E;
  UINT8                        *Start;
  UINTN                        Depth;

  Size   = 0;
  List   = NULL;
  Status = gFbHiiDatabase->ExportPackageLists (gFbHiiDatabase, Handle, &Size, List);
  if (Status != EFI_BUFFER_TOO_SMALL) {
    return EFI_NOT_FOUND;
  }

  List = AllocatePool (Size);
  if (List == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Status = gFbHiiDatabase->ExportPackageLists (gFbHiiDatabase, Handle, &Size, List);
  if (EFI_ERROR (Status)) {
    FreePool (List);
    return Status;
  }

  Status = EFI_NOT_FOUND;
  Pkg    = (UINT8 *)(List + 1);
  PkgEnd = (UINT8 *)List + MIN (Size, List->PackageLength);
  while (Pkg + sizeof (EFI_HII_PACKAGE_HEADER) <= PkgEnd) {
    CopyMem (&Hdr, Pkg, sizeof (Hdr));
    if ((Hdr.Length < sizeof (Hdr)) || (Pkg + Hdr.Length > PkgEnd) || (Hdr.Type == EFI_HII_PACKAGE_END)) {
      break;
    }

    if (Hdr.Type == EFI_HII_PACKAGE_FORMS) {
      P = Pkg + sizeof (Hdr);
      E = Pkg + Hdr.Length;
      while (P + sizeof (EFI_IFR_OP_HEADER) <= E) {
        if ((OPLEN (P) < sizeof (EFI_IFR_OP_HEADER)) || (P + OPLEN (P) > E)) {
          break;
        }

        if ((HDR (P)->OpCode == EFI_IFR_FORM_SET_OP) && (OPLEN (P) >= sizeof (EFI_IFR_FORM_SET)) &&
            ((FormSetGuid == NULL) || CompareGuid (FormSetGuid, &((EFI_IFR_FORM_SET *)P)->Guid)))
        {
          // Copy until the matching END.
          Start = P;
          Depth = 0;
          do {
            if ((P + sizeof (EFI_IFR_OP_HEADER) > E) || (OPLEN (P) < sizeof (EFI_IFR_OP_HEADER)) || (P + OPLEN (P) > E)) {
              break;
            }

            if (HDR (P)->OpCode == EFI_IFR_END_OP) {
              Depth--;
            } else if (HDR (P)->Scope) {
              Depth++;
            }

            P += OPLEN (P);
          } while (Depth > 0);

          *IfrSize = P - Start;
          *Ifr     = AllocateCopyPool (*IfrSize, Start);
          Status   = (*Ifr != NULL) ? EFI_SUCCESS : EFI_OUT_OF_RESOURCES;
          goto Out;
        }

        P += OPLEN (P);
      }
    }

    Pkg += Hdr.Length;
  }

Out:
  FreePool (List);
  return Status;
}

BOOLEAN
FbHandleHasFormSetClass (
  IN  EFI_HII_HANDLE  Handle,
  IN  CONST EFI_GUID  *ClassGuid,
  OUT EFI_GUID        *FormSetGuid OPTIONAL
  )
{
  UINT8             *Ifr;
  UINTN             Size;
  EFI_IFR_FORM_SET  *Fs;
  UINTN             I;
  BOOLEAN           Found;

  if (EFI_ERROR (ExtractFormSetIfr (Handle, NULL, &Ifr, &Size))) {
    return FALSE;
  }

  Found = FALSE;
  Fs    = (EFI_IFR_FORM_SET *)Ifr;
  for (I = 0; I < (UINTN)(Fs->Flags & 3); I++) {
    if ((Fs->Header.Length >= sizeof (EFI_IFR_FORM_SET) + (I + 1) * sizeof (EFI_GUID)) &&
        CompareGuid ((EFI_GUID *)(Fs + 1) + I, ClassGuid))
    {
      Found = TRUE;
    }
  }

  if (Found && (FormSetGuid != NULL)) {
    CopyGuid (FormSetGuid, &Fs->Guid);
  }

  FreePool (Ifr);
  return Found;
}

EFI_STATUS
FbParseFormSet (
  IN  EFI_HII_HANDLE  Handle,
  IN  EFI_GUID        *FormSetGuid OPTIONAL,
  OUT FB_FORMSET      **Out
  )
{
  EFI_STATUS  Status;
  FB_FORMSET  *Fs;

  *Out = NULL;
  Fs   = AllocateZeroPool (sizeof (FB_FORMSET));
  if (Fs == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Fs->Signature = FB_FORMSET_SIGNATURE;
  Fs->HiiHandle = Handle;
  InitializeListHead (&Fs->Forms);
  InitializeListHead (&Fs->Storages);
  Status = ExtractFormSetIfr (Handle, FormSetGuid, &Fs->Ifr, &Fs->IfrSize);
  if (EFI_ERROR (Status)) {
    FreePool (Fs);
    return Status;
  }

  gFbHiiDatabase->GetPackageListHandle (gFbHiiDatabase, Handle, &Fs->DriverHandle);
  if (Fs->DriverHandle != NULL) {
    gBS->HandleProtocol (Fs->DriverHandle, &gEfiHiiConfigAccessProtocolGuid, (VOID **)&Fs->ConfigAccess);
    gBS->HandleProtocol (Fs->DriverHandle, &gEfiDevicePathProtocolGuid, (VOID **)&Fs->DevicePath);
  }

  Status = ParseIfr (Fs);
  if (EFI_ERROR (Status) || IsListEmpty (&Fs->Forms)) {
    DEBUG ((DEBUG_ERROR, "FormBrowser: formset %g parse failed (%r, %d errors)\n", &Fs->Guid, Status, Fs->ParseErrors));
    if (!EFI_ERROR (Status)) {
      Status = EFI_NOT_FOUND;
    }

    // Keep what was parsed but never allow saving a corrupted formset.
    Fs->HasUnsupported = TRUE;
    if (IsListEmpty (&Fs->Forms)) {
      FbFreeFormSet (Fs);
      return Status;
    }
  }

  if (Fs->ParseErrors > 0) {
    Fs->HasUnsupported = TRUE;
  }

  *Out = Fs;
  return EFI_SUCCESS;
}

VOID
FbFreeFormSet (
  IN FB_FORMSET  *Fs
  )
{
  LIST_ENTRY    *L;
  FB_FORM       *F;
  FB_STATEMENT  *St;
  FB_STORAGE    *S;
  UINTN         I;

  while (!IsListEmpty (&Fs->Forms)) {
    L = GetFirstNode (&Fs->Forms);
    F = FB_FORM_FROM_LINK (L);
    RemoveEntryList (L);
    while (!IsListEmpty (&F->Statements)) {
      St = FB_STATEMENT_FROM_LINK (GetFirstNode (&F->Statements));
      RemoveEntryList (&St->Link);
      FbFreeValue (&St->Value);
      if (St->Options != NULL) {
        FreePool (St->Options);
      }

      if (St->Defaults != NULL) {
        FreePool (St->Defaults);
      }

      if (St->Checks != NULL) {
        FreePool (St->Checks);
      }

      if (St->UnsupportedWhy != NULL) {
        FreePool (St->UnsupportedWhy);
      }

      FreePool (St);
    }

    FreePool (F);
  }

  while (!IsListEmpty (&Fs->Storages)) {
    L = GetFirstNode (&Fs->Storages);
    S = FB_STORAGE_FROM_LINK (L);
    RemoveEntryList (L);
    if (S->Edit != NULL) {
      FreePool (S->Edit);
    }

    if (S->Saved != NULL) {
      FreePool (S->Saved);
    }

    if (S->Valid != NULL) {
      FreePool (S->Valid);
    }

    for (I = 0; I < S->NvCount; I++) {
      if (S->Nv[I].Name != NULL) {
        FreePool (S->Nv[I].Name);
      }

      if (S->Nv[I].Value != NULL) {
        FreePool (S->Nv[I].Value);
      }

      if (S->Nv[I].Saved != NULL) {
        FreePool (S->Nv[I].Saved);
      }

      if (S->Nv[I].Raw != NULL) {
        FreePool (S->Nv[I].Raw);
      }

      if (S->Nv[I].RawSaved != NULL) {
        FreePool (S->Nv[I].RawSaved);
      }
    }

    if (S->Nv != NULL) {
      FreePool (S->Nv);
    }

    if (S->Name != NULL) {
      FreePool (S->Name);
    }

    if (S->ConfigHdr != NULL) {
      FreePool (S->ConfigHdr);
    }

    FreePool (S);
  }

  if (Fs->Ifr != NULL) {
    FreePool (Fs->Ifr);
  }

  FreePool (Fs);
}
