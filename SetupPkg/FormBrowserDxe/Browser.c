/** @file
  Form Browser engine: session, navigation, page building, value changes,
  callbacks, save / discard / defaults and action requests.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "FormBrowser.h"

FB_SESSION  *gFbSession;

typedef struct {
  FB_FORMSET    *FormSet;
  FB_FORM       *Form;
  FB_STATEMENT  *Focus;
} NAV;

typedef struct {
  NAV              Stack[FB_MAX_FORM_DEPTH];
  UINTN            Depth;
  UINTN            Tab;
  UINTN            TabCount;
  UINTN            TabAlloc;
  BOOLEAN          RootTabs;      ///< tabs come from the Setup front end (it has its own Save & Exit page)
  FB_FORMSET       **TabFormSet;
  EFI_FORM_ID      *TabFormId;
  CHAR16           **TabTitle;
  BOOLEAN          PendingReset;
  // page arena
  VOID             *Arena[1024];
  UINTN            ArenaCount;
  FB_STATEMENT     *PageSt[512];
  UINTN            PageCount;
} FB_VIEW;

STATIC FB_VIEW  *mView;

//
// ---------------------------------------------------------------- helpers
//
STATIC
VOID *
Keep (
  IN VOID  *P
  )
{
  if ((P != NULL) && (mView->ArenaCount < ARRAY_SIZE (mView->Arena))) {
    mView->Arena[mView->ArenaCount++] = P;
  }

  return P;
}

STATIC
VOID
ArenaFree (
  VOID
  )
{
  while (mView->ArenaCount > 0) {
    FreePool (mView->Arena[--mView->ArenaCount]);
  }
}

CHAR16 *
FbGetString (
  IN FB_FORMSET     *FormSet,
  IN EFI_STRING_ID  Id
  )
{
  CHAR16  *S;

  S = NULL;
  if ((FormSet != NULL) && (Id != 0)) {
    S = HiiGetString (FormSet->HiiHandle, Id, NULL);
  }

  if (S == NULL) {
    S = AllocateZeroPool (sizeof (CHAR16));
  }

  return S;
}

STATIC
CONST CHAR16 *
Str (
  IN FB_FORMSET     *FormSet,
  IN EFI_STRING_ID  Id
  )
{
  return Keep (FbGetString (FormSet, Id));
}

STATIC
NAV *
Cur (
  VOID
  )
{
  return &mView->Stack[mView->Depth - 1];
}

STATIC
VOID
Message (
  IN CONST CHAR16  *Title,
  IN CONST CHAR16  *Text
  )
{
  SetupUiMessage (gFbSession->Ui, Title, Text, SuiMsgOk);
}

//
// ---------------------------------------------------------------- callbacks
//
EFI_STATUS
FbCallback (
  IN  FB_FORMSET                  *FormSet,
  IN  EFI_BROWSER_ACTION          Action,
  IN  FB_STATEMENT                *St,
  IN  EFI_HII_VALUE               *Value,
  OUT EFI_BROWSER_ACTION_REQUEST  *Request
  )
{
  EFI_STATUS          Status;
  EFI_IFR_TYPE_VALUE  Tv;
  EFI_IFR_TYPE_VALUE  *Pv;
  EFI_STRING_ID       NewId;
  CHAR16              *S;

  *Request = EFI_BROWSER_ACTION_REQUEST_NONE;
  if ((FormSet->ConfigAccess == NULL) || (St == NULL)) {
    return EFI_UNSUPPORTED;
  }

  NewId = 0;
  ZeroMem (&Tv, sizeof (Tv));
  Pv = &Tv;
  if (Value->Type == EFI_IFR_TYPE_STRING) {
    NewId     = HiiSetString (FormSet->HiiHandle, 0, (Value->Buffer != NULL) ? (CHAR16 *)Value->Buffer : L"", NULL);
    Tv.string = NewId;
  } else if (Value->Type == EFI_IFR_TYPE_BUFFER) {
    Pv = (EFI_IFR_TYPE_VALUE *)Value->Buffer;
  } else {
    CopyMem (&Tv, &Value->Value, sizeof (Tv));
  }

  Status = FormSet->ConfigAccess->Callback (FormSet->ConfigAccess, Action, St->QuestionId, Value->Type, Pv, Request);
  // Drivers may draw on the console during callbacks.
  if ((gFbSession != NULL) && (gFbSession->Ui != NULL) &&
      ((Action == EFI_BROWSER_ACTION_CHANGING) || (Action == EFI_BROWSER_ACTION_CHANGED) ||
       (Action == EFI_BROWSER_ACTION_FORM_OPEN) || (Action == EFI_BROWSER_ACTION_RETRIEVE)))
  {
    SetupUiInvalidate (gFbSession->Ui);
  }
  if (!EFI_ERROR (Status)) {
    if (Value->Type == EFI_IFR_TYPE_STRING) {
      if ((Tv.string != 0) && (Tv.string != NewId || Action == EFI_BROWSER_ACTION_RETRIEVE)) {
        S = HiiGetString (FormSet->HiiHandle, Tv.string, NULL);
        if (S != NULL) {
          if ((Value->Buffer != NULL) && (Value->BufferLen >= sizeof (CHAR16))) {
            ZeroMem (Value->Buffer, Value->BufferLen);
            StrnCpyS ((CHAR16 *)Value->Buffer, Value->BufferLen / sizeof (CHAR16), S, Value->BufferLen / sizeof (CHAR16) - 1);
          }

          FreePool (S);
        }
      }
    } else if (Value->Type != EFI_IFR_TYPE_BUFFER) {
      CopyMem (&Value->Value, &Tv, sizeof (Tv));
    }
  }

  if (NewId != 0) {
    HiiSetString (FormSet->HiiHandle, NewId, L"", NULL);
  }

  return Status;
}

STATIC
VOID
FormCallbacks (
  IN FB_FORMSET          *FormSet,
  IN FB_FORM             *Form,
  IN EFI_BROWSER_ACTION  Action
  )
{
  LIST_ENTRY                  *L;
  FB_STATEMENT                *St;
  EFI_BROWSER_ACTION_REQUEST  Req;
  EFI_HII_VALUE               V;
  EFI_STATUS                  Status;

  if (FormSet->ConfigAccess == NULL) {
    return;
  }

  for (L = GetFirstNode (&Form->Statements); !IsNull (&Form->Statements, L); L = GetNextNode (&Form->Statements, L)) {
    St = FB_STATEMENT_FROM_LINK (L);
    if (!St->IsQuestion || St->Unsupported || ((St->QuestionFlags & EFI_IFR_FLAG_CALLBACK) == 0)) {
      continue;
    }

    if (!St->ValueValid) {
      FbGetQuestionValue (FormSet, St);
    }

    if (Action == EFI_BROWSER_ACTION_RETRIEVE) {
      Status = FbCallback (FormSet, Action, St, &St->Value, &Req);
      if (!EFI_ERROR (Status) && (St->Storage != NULL) && (St->Op != EFI_IFR_PASSWORD_OP)) {
        FbSetQuestionValue (FormSet, St, &St->Value);
      } else if (!EFI_ERROR (Status)) {
        St->ValueValid = TRUE;
      }
    } else {
      CopyMem (&V, &St->Value, sizeof (V));
      FbCallback (FormSet, Action, St, &V, &Req);
    }
  }
}

//
// ---------------------------------------------------------------- formsets
//
STATIC
FB_FORMSET *
SessionFindFormSet (
  IN CONST EFI_GUID  *Guid
  )
{
  LIST_ENTRY  *L;

  for (L = GetFirstNode (&gFbSession->FormSets); !IsNull (&gFbSession->FormSets, L); L = GetNextNode (&gFbSession->FormSets, L)) {
    if (CompareGuid (&FB_FORMSET_FROM_LINK (L)->Guid, Guid)) {
      return FB_FORMSET_FROM_LINK (L);
    }
  }

  return NULL;
}

/**
  Open a formset that is not part of the session yet (cross-formset goto).
**/
STATIC
FB_FORMSET *
OpenFormSet (
  IN CONST EFI_GUID            *Guid,
  IN EFI_DEVICE_PATH_PROTOCOL  *DevicePath OPTIONAL
  )
{
  EFI_HII_HANDLE  *Handles;
  FB_FORMSET      *Fs;
  UINTN           I;
  EFI_HANDLE      Driver;

  Fs = SessionFindFormSet (Guid);
  if (Fs != NULL) {
    return Fs;
  }

  Handles = HiiGetHiiHandles (NULL);
  if (Handles == NULL) {
    return NULL;
  }

  for (I = 0; Handles[I] != NULL; I++) {
    if (DevicePath != NULL) {
      EFI_DEVICE_PATH_PROTOCOL  *Dp;
      Driver = NULL;
      if (EFI_ERROR (gFbHiiDatabase->GetPackageListHandle (gFbHiiDatabase, Handles[I], &Driver)) ||
          EFI_ERROR (gBS->HandleProtocol (Driver, &gEfiDevicePathProtocolGuid, (VOID **)&Dp)) ||
          (GetDevicePathSize (Dp) != GetDevicePathSize (DevicePath)) ||
          (CompareMem (Dp, DevicePath, GetDevicePathSize (Dp)) != 0))
      {
        continue;
      }
    }

    if (!EFI_ERROR (FbParseFormSet (Handles[I], (EFI_GUID *)Guid, &Fs))) {
      InsertTailList (&gFbSession->FormSets, &Fs->Link);
      break;
    }

    Fs = NULL;
  }

  FreePool (Handles);
  return Fs;
}

/**
  Re-read the IFR of a formset after a driver callback; when it changed
  (HiiUpdateForm), rebuild the model while keeping the edit buffers.
**/
STATIC
VOID
RefreshFormSetIfChanged (
  IN FB_FORMSET  *Old
  )
{
  FB_FORMSET  *New;
  LIST_ENTRY  *L;
  LIST_ENTRY  *Lo;
  FB_STORAGE  *Sn;
  FB_STORAGE  *So;
  UINTN       I;
  UINTN       K;
  FB_FORM     *F;

  if (EFI_ERROR (FbParseFormSet (Old->HiiHandle, &Old->Guid, &New))) {
    return;
  }

  if ((New->IfrSize == Old->IfrSize) && (CompareMem (New->Ifr, Old->Ifr, Old->IfrSize) == 0)) {
    FbFreeFormSet (New);
    return;
  }

  // Move edit state of matching storages.
  for (L = GetFirstNode (&New->Storages); !IsNull (&New->Storages, L); L = GetNextNode (&New->Storages, L)) {
    Sn = FB_STORAGE_FROM_LINK (L);
    for (Lo = GetFirstNode (&Old->Storages); !IsNull (&Old->Storages, Lo); Lo = GetNextNode (&Old->Storages, Lo)) {
      So = FB_STORAGE_FROM_LINK (Lo);
      if ((So->VarStoreId != Sn->VarStoreId) || (So->Type != Sn->Type) || !CompareGuid (&So->Guid, &Sn->Guid) || !So->Loaded) {
        continue;
      }

      if (((Sn->Type == FbStorageBuffer) || (Sn->Type == FbStorageEfiBuffer)) && (So->Size == Sn->Size)) {
        CopyMem (Sn->Edit, So->Edit, Sn->Size);
        CopyMem (Sn->Saved, So->Saved, Sn->Size);
        Sn->Loaded     = TRUE;
        Sn->LoadFailed = So->LoadFailed;
      } else if (Sn->Type == FbStorageNameValue) {
        for (I = 0; I < Sn->NvCount; I++) {
          for (K = 0; K < So->NvCount; K++) {
            if ((StrCmp (Sn->Nv[I].Name, So->Nv[K].Name) == 0) && (So->Nv[K].Value != NULL)) {
              Sn->Nv[I].Value = AllocateCopyPool (StrSize (So->Nv[K].Value), So->Nv[K].Value);
              Sn->Nv[I].Saved = AllocateCopyPool (StrSize (So->Nv[K].Saved), So->Nv[K].Saved);
            }
          }

          if (Sn->Nv[I].Value == NULL) {
            Sn->Nv[I].Value = AllocateCopyPool (sizeof (L"0"), L"0");
            Sn->Nv[I].Saved = AllocateCopyPool (sizeof (L"0"), L"0");
          }
        }

        Sn->Loaded = TRUE;
      }
    }
  }

  // Keep question values that live only in the browser.
  for (L = GetFirstNode (&New->Forms); !IsNull (&New->Forms, L); L = GetNextNode (&New->Forms, L)) {
    LIST_ENTRY  *Ls;
    F = FB_FORM_FROM_LINK (L);
    for (Ls = GetFirstNode (&F->Statements); !IsNull (&F->Statements, Ls); Ls = GetNextNode (&F->Statements, Ls)) {
      FB_STATEMENT  *Sn2 = FB_STATEMENT_FROM_LINK (Ls);
      FB_STATEMENT  *So2;
      if (!Sn2->IsQuestion || (Sn2->Storage != NULL)) {
        continue;
      }

      So2 = FbFindQuestion (Old, Sn2->QuestionId);
      if ((So2 != NULL) && So2->ValueValid && (So2->Op == Sn2->Op)) {
        FbFreeValue (&Sn2->Value);
        CopyMem (&Sn2->Value, &So2->Value, sizeof (EFI_HII_VALUE));
        if (So2->Value.Buffer != NULL) {
          Sn2->Value.Buffer = AllocateCopyPool (So2->Value.BufferLen, So2->Value.Buffer);
        }

        Sn2->ValueValid = TRUE;
      }
    }
  }

  // Swap into the session and remap navigation.
  InsertTailList (&Old->Link, &New->Link);
  RemoveEntryList (&Old->Link);
  for (I = 0; I < mView->Depth; I++) {
    if (mView->Stack[I].FormSet == Old) {
      mView->Stack[I].FormSet = New;
      F                       = FbFindForm (New, mView->Stack[I].Form->FormId);
      mView->Stack[I].Form    = (F != NULL) ? F : FB_FORM_FROM_LINK (GetFirstNode (&New->Forms));
      mView->Stack[I].Focus   = (mView->Stack[I].Focus != NULL && mView->Stack[I].Focus->IsQuestion) ?
                                FbFindQuestion (New, mView->Stack[I].Focus->QuestionId) : NULL;
    }
  }

  for (I = 0; I < mView->TabCount; I++) {
    if (mView->TabFormSet[I] == Old) {
      mView->TabFormSet[I] = New;
    }
  }

  if (gFbSession->CurrentFormSet == Old) {
    gFbSession->CurrentFormSet = New;
  }

  FbFreeFormSet (Old);
}

//
// ---------------------------------------------------------------- conditions
//
typedef struct {
  BOOLEAN    Hidden;
  BOOLEAN    ReadOnly;
  BOOLEAN    Error;
} VIS;

STATIC
VIS
Visibility (
  IN FB_FORMSET    *FormSet,
  IN FB_FORM       *Form,
  IN FB_STATEMENT  *St
  )
{
  VIS      V;
  UINT32   I;
  BOOLEAN  R;
  BOOLEAN  Err;

  ZeroMem (&V, sizeof (V));
  for (I = 0; I < St->CondCount; I++) {
    R = FbEvalBool (FormSet, Form, St, &St->Cond[I].Expr, &Err);
    if (Err) {
      // Cannot decide: show it, but never allow changing it.
      V.Error    = TRUE;
      V.ReadOnly = TRUE;
      continue;
    }

    if (R && ((St->Cond[I].Kind == FbCondSuppress) || (St->Cond[I].Kind == FbCondDisable))) {
      V.Hidden = TRUE;
    } else if (R && (St->Cond[I].Kind == FbCondGrayOut)) {
      V.ReadOnly = TRUE;
    }
  }

  if ((St->QuestionFlags & EFI_IFR_FLAG_READ_ONLY) != 0) {
    V.ReadOnly = TRUE;
  }

  return V;
}

STATIC
BOOLEAN
FormHidden (
  IN FB_FORMSET  *FormSet,
  IN FB_FORM     *Form
  )
{
  UINT32   I;
  BOOLEAN  Err;

  for (I = 0; I < Form->CondCount; I++) {
    if (FbEvalBool (FormSet, Form, NULL, &Form->Cond[I].Expr, &Err) && !Err) {
      return TRUE;
    }
  }

  return FALSE;
}

STATIC
BOOLEAN
OptionVisible (
  IN FB_FORMSET    *FormSet,
  IN FB_STATEMENT  *St,
  IN FB_OPTION     *O
  )
{
  UINT32   I;
  BOOLEAN  Err;

  for (I = 0; I < O->CondCount; I++) {
    if ((O->Cond[I].Kind != FbCondGrayOut) && FbEvalBool (FormSet, St->Form, St, &O->Cond[I].Expr, &Err) && !Err) {
      return FALSE;
    }
  }

  return TRUE;
}

//
// ---------------------------------------------------------------- page build
//
STATIC
UINTN
OptionWidth (
  IN FB_STATEMENT  *St
  )
{
  return (St->MaxContainers > 0) ? St->Width / St->MaxContainers : 1;
}

STATIC
VOID
BuildItem (
  IN  FB_FORMSET    *FormSet,
  IN  FB_STATEMENT  *St,
  IN  VIS           *Vis,
  OUT SUI_ITEM      *It
  )
{
  UINTN         I;
  UINTN         N;
  UINTN         W;
  UINT64        X;
  CONST CHAR16  **Opts;
  UINTN         *Order;

  ZeroMem (It, sizeof (*It));
  It->Prompt   = Str (FormSet, St->Prompt);
  It->Help     = Str (FormSet, St->Help);
  It->ReadOnly = Vis->ReadOnly;
  It->Error    = Vis->Error;
  if (It->Error) {
    // Say why the item is marked and locked (its own help would not).
    It->Help = SetupStr (SetupStrCondError);
  }

  if (St->Monitor) {
    It->Kind = SuiItemMonitor;
    return;
  }

  if (St->Unsupported) {
    It->Kind  = SuiItemUnsupported;
    It->Value = Keep (AllocateCopyPool (StrSize (L"[?]"), L"[?]"));
    return;
  }

  if (St->IsQuestion && !St->ValueValid) {
    FbGetQuestionValue (FormSet, St);
  }

  if (St->IsQuestion && !St->ValueValid && (St->Op != EFI_IFR_ACTION_OP) && (St->Op != EFI_IFR_REF_OP)) {
    It->ReadOnly = TRUE;
    It->Help     = SetupStr (SetupStrLoadFailed);
  }

  switch (St->Op) {
    case EFI_IFR_SUBTITLE_OP:
      It->Kind = SuiItemSubtitle;
      break;
    case EFI_IFR_TEXT_OP:
      It->Kind = SuiItemText;
      if (St->TextTwo != 0) {
        It->Value = Str (FormSet, St->TextTwo);
      }

      break;
    case EFI_IFR_RESET_BUTTON_OP:
    case EFI_IFR_ACTION_OP:
      It->Kind = SuiItemAction;
      break;
    case EFI_IFR_REF_OP:
      It->Kind = SuiItemGoto;
      break;
    case EFI_IFR_CHECKBOX_OP:
      It->Kind = SuiItemToggle;
      It->Bool = (BOOLEAN)(FbValueToU64 (&St->Value) != 0);
      break;
    case EFI_IFR_ONE_OF_OP:
      It->Kind = SuiItemChoice;
      Opts     = Keep (AllocateZeroPool ((St->OptionCount + 1) * sizeof (CHAR16 *)));
      It->Opts = Opts;
      if (Opts == NULL) {
        break;
      }

      N            = 0;
      It->OptIndex = MAX_UINTN;
      X            = FbValueToU64 (&St->Value);
      for (I = 0; I < St->OptionCount; I++) {
        if (!OptionVisible (FormSet, St, &St->Options[I])) {
          continue;
        }

        if (FbValueToU64 (&St->Options[I].Value) == X) {
          It->OptIndex = N;
        }

        Opts[N++] = Str (FormSet, St->Options[I].Text);
      }

      It->OptCount = N;
      if (It->OptIndex == MAX_UINTN) {
        It->OptIndex = N;   // current value matches no visible option
        It->Value    = Keep (AllocateCopyPool (StrSize (L"[???]"), L"[???]"));
      }

      break;
    case EFI_IFR_NUMERIC_OP:
      It->Kind = SuiItemNumeric;
      X        = FbValueToU64 (&St->Value);
      It->Num  = (INT64)X;
      It->Min  = (INT64)St->Min;
      It->Max  = (INT64)St->Max;
      It->Step = (St->Step != 0) ? (INT64)St->Step : 1;
      It->Hex  = St->BitField ? ((St->NumFlags & EDKII_IFR_DISPLAY_BIT) == EDKII_IFR_DISPLAY_UINT_HEX_BIT) :
                 ((St->NumFlags & EFI_IFR_DISPLAY) == EFI_IFR_DISPLAY_UINT_HEX);
      if ((St->Min == 0) && (St->Max == 0)) {
        It->Max = (St->Width >= 8) ? MAX_INT64 : (INT64)(LShiftU64 (1, St->BitField ? St->Width : St->Width * 8) - 1);
      }

      break;
    case EFI_IFR_STRING_OP:
    case EFI_IFR_PASSWORD_OP:
      It->Kind   = (St->Op == EFI_IFR_STRING_OP) ? SuiItemString : SuiItemPassword;
      It->Str    = (St->Value.Buffer != NULL) ? (CONST CHAR16 *)St->Value.Buffer : L"";
      It->MinLen = St->MinSize;
      It->MaxLen = St->MaxSize;
      break;
    case EFI_IFR_ORDERED_LIST_OP:
      It->Kind = SuiItemOrdered;
      Opts     = Keep (AllocateZeroPool ((St->OptionCount + 1) * sizeof (CHAR16 *)));
      Order    = Keep (AllocateZeroPool ((St->MaxContainers + 1) * sizeof (UINTN)));
      if ((Opts == NULL) || (Order == NULL) || (St->Value.Buffer == NULL)) {
        It->Kind = SuiItemUnsupported;
        break;
      }

      for (I = 0; I < St->OptionCount; I++) {
        Opts[I] = Str (FormSet, St->Options[I].Text);
      }

      W = OptionWidth (St);
      N = 0;
      for (I = 0; I < St->MaxContainers; I++) {
        UINT64  Val = 0;
        UINTN   K;
        CopyMem (&Val, St->Value.Buffer + I * W, MIN (W, sizeof (Val)));
        if (Val == 0) {
          break;
        }

        for (K = 0; K < St->OptionCount; K++) {
          if (FbValueToU64 (&St->Options[K].Value) == Val) {
            break;
          }
        }

        if (K == St->OptionCount) {
          It->Kind = SuiItemUnsupported;    // value not among options
          break;
        }

        Order[N++] = K;
      }

      It->Opts     = Opts;
      It->OptCount = N;
      It->Order    = Order;
      break;
    case EFI_IFR_DATE_OP:
      It->Kind    = SuiItemDate;
      It->Date[0] = St->Value.Value.date.Year;
      It->Date[1] = St->Value.Value.date.Month;
      It->Date[2] = St->Value.Value.date.Day;
      break;
    case EFI_IFR_TIME_OP:
      It->Kind    = SuiItemTime;
      It->Date[0] = St->Value.Value.time.Hour;
      It->Date[1] = St->Value.Value.time.Minute;
      It->Date[2] = St->Value.Value.time.Second;
      break;
    default:
      It->Kind = SuiItemUnsupported;
      break;
  }
}

STATIC
BOOLEAN
AnyDirty (
  VOID
  )
{
  LIST_ENTRY  *L;

  for (L = GetFirstNode (&gFbSession->FormSets); !IsNull (&gFbSession->FormSets, L); L = GetNextNode (&gFbSession->FormSets, L)) {
    if (FbFormSetDirty (FB_FORMSET_FROM_LINK (L))) {
      return TRUE;
    }
  }

  return FALSE;
}

STATIC
VOID
BuildPage (
  OUT SUI_PAGE  *Page,
  OUT UINTN     *RefreshMs
  )
{
  NAV           *N;
  LIST_ENTRY    *L;
  FB_STATEMENT  *St;
  SUI_ITEM      *Items;
  VIS           Vis;
  UINTN         Count;
  EFI_HII_VALUE V;

  ArenaFree ();
  ZeroMem (Page, sizeof (*Page));
  *RefreshMs = 0;
  N          = Cur ();
  gFbSession->CurrentFormSet = N->FormSet;
  gFbSession->CurrentForm    = N->Form;

  Items = Keep (AllocateZeroPool (ARRAY_SIZE (mView->PageSt) * sizeof (SUI_ITEM)));
  Count = 0;
  if (Items != NULL) {
    for (L = GetFirstNode (&N->Form->Statements); !IsNull (&N->Form->Statements, L) && Count < ARRAY_SIZE (mView->PageSt); L = GetNextNode (&N->Form->Statements, L)) {
      St = FB_STATEMENT_FROM_LINK (L);
      // Value expressions recompute the question value on display.
      if (St->IsQuestion && (St->ValueExpr.Start != NULL) && !St->Unsupported) {
        if (!EFI_ERROR (FbEvaluate (N->FormSet, N->Form, St, &St->ValueExpr, &V))) {
          if (St->Op == EFI_IFR_CHECKBOX_OP || St->Op == EFI_IFR_NUMERIC_OP || St->Op == EFI_IFR_ONE_OF_OP) {
            FbSetU64 (&V, (St->Op == EFI_IFR_CHECKBOX_OP) ? EFI_IFR_TYPE_BOOLEAN : St->ValueType, FbValueToU64 (&V));
          }

          FbSetQuestionValue (N->FormSet, St, &V);
          FbFreeValue (&V);
        }
      }

      Vis = Visibility (N->FormSet, N->Form, St);
      if (Vis.Hidden) {
        continue;
      }

      if ((St->Op == EFI_IFR_SUBTITLE_OP) && (St->Prompt == 0)) {
        continue;
      }

      if (St->Monitor) {
        // Shown only when a monitor is installed (build option), once.
        if ((Page->Monitor != NULL) ||
            EFI_ERROR (gBS->LocateProtocol (&gSetupMonitorProtocolGuid, NULL, (VOID **)&Page->Monitor)))
        {
          continue;
        }
      }

      BuildItem (N->FormSet, St, &Vis, &Items[Count]);
      Items[Count].Id       = Count;
      mView->PageSt[Count]  = St;
      if (St == N->Focus) {
        Page->FocusId = Count;
      }

      if (St->RefreshInterval > 0) {
        *RefreshMs = (*RefreshMs == 0) ? St->RefreshInterval * 1000 : MIN (*RefreshMs, St->RefreshInterval * 1000u);
      }

      Count++;
    }
  }

  if (N->Focus == NULL) {
    Page->FocusId = MAX_UINTN;
  }

  mView->PageCount = Count;
  Page->Items      = Items;
  Page->ItemCount  = Count;
  Page->Title      = Str (N->FormSet, N->FormSet->Title);
  Page->FormTitle  = Str (N->FormSet, N->Form->Title);
  Page->TabCount   = mView->TabCount;
  Page->Tabs       = (CONST CHAR16 **)mView->TabTitle;
  Page->ActiveTab  = mView->Tab;
  Page->CanGoBack  = (BOOLEAN)(mView->Depth > 1);
  Page->ExitInTabs = (BOOLEAN)(mView->RootTabs && (mView->TabCount > 0));
  Page->Modified   = AnyDirty ();
  Page->Status     = gFbSession->Notice;
}

//
// ---------------------------------------------------------------- requests
//
STATIC
EFI_STATUS
SaveAll (
  IN BOOLEAN  Quiet
  );

STATIC
VOID
DiscardAll (
  VOID
  )
{
  LIST_ENTRY  *L;

  for (L = GetFirstNode (&gFbSession->FormSets); !IsNull (&gFbSession->FormSets, L); L = GetNextNode (&gFbSession->FormSets, L)) {
    FbDiscardFormSet (FB_FORMSET_FROM_LINK (L));
  }

  mView->PendingReset = FALSE;
}

STATIC
VOID
PopForm (
  VOID
  )
{
  NAV  *N;

  if (mView->Depth <= 1) {
    return;
  }

  N = Cur ();
  FormCallbacks (N->FormSet, N->Form, EFI_BROWSER_ACTION_FORM_CLOSE);
  mView->Depth--;
}

STATIC
VOID
HandleRequest (
  IN EFI_BROWSER_ACTION_REQUEST  Req
  )
{
  switch (Req) {
    case EFI_BROWSER_ACTION_REQUEST_RESET:
      gFbSession->ResetRequired = TRUE;
      gFbSession->Exit          = TRUE;
      break;
    case EFI_BROWSER_ACTION_REQUEST_SUBMIT:
    case EFI_BROWSER_ACTION_REQUEST_FORM_APPLY:
    case EFI_BROWSER_ACTION_REQUEST_QUESTION_APPLY:
      SaveAll (TRUE);
      break;
    case EFI_BROWSER_ACTION_REQUEST_EXIT:
      DiscardAll ();
      gFbSession->Exit = TRUE;
      break;
    case EFI_BROWSER_ACTION_REQUEST_FORM_SUBMIT_EXIT:
      if (!EFI_ERROR (SaveAll (TRUE))) {
        if (mView->Depth > 1) {
          PopForm ();
        } else {
          gFbSession->Exit = TRUE;
        }
      }

      break;
    case EFI_BROWSER_ACTION_REQUEST_FORM_DISCARD_EXIT:
      DiscardAll ();
      if (mView->Depth > 1) {
        PopForm ();
      } else {
        gFbSession->Exit = TRUE;
      }

      break;
    case EFI_BROWSER_ACTION_REQUEST_FORM_DISCARD:
      DiscardAll ();
      break;
    case EFI_BROWSER_ACTION_REQUEST_RECONNECT:
      gFbSession->ReconnectRequired = TRUE;
      break;
    default:
      break;
  }

  gFbSession->ActionRequest = Req;
}

STATIC
EFI_STATUS
SaveAll (
  IN BOOLEAN  Quiet
  )
{
  LIST_ENTRY    *L;
  LIST_ENTRY    *Lf;
  LIST_ENTRY    *Ls;
  FB_FORMSET    *Fs;
  FB_STATEMENT  *St;
  UINTN         I;
  BOOLEAN       Err;
  EFI_STATUS    Status;
  EFI_STATUS    Result;
  CHAR16        *Failed;
  CHAR16        *All;
  CHAR16        *Msg;
  UINTN         Len;
  EFI_BROWSER_ACTION_REQUEST  Req;

  // 1. Refuse to save formsets the browser could not fully understand.
  // 2. nosubmitif checks on every visible question.
  for (L = GetFirstNode (&gFbSession->FormSets); !IsNull (&gFbSession->FormSets, L); L = GetNextNode (&gFbSession->FormSets, L)) {
    Fs = FB_FORMSET_FROM_LINK (L);
    if (!FbFormSetDirty (Fs)) {
      continue;
    }

    for (Lf = GetFirstNode (&Fs->Forms); !IsNull (&Fs->Forms, Lf); Lf = GetNextNode (&Fs->Forms, Lf)) {
      FB_FORM  *F = FB_FORM_FROM_LINK (Lf);
      for (Ls = GetFirstNode (&F->Statements); !IsNull (&F->Statements, Ls); Ls = GetNextNode (&F->Statements, Ls)) {
        St = FB_STATEMENT_FROM_LINK (Ls);
        for (I = 0; I < St->CheckCount; I++) {
          if (St->Checks[I].Kind != FbCheckNoSubmit) {
            continue;
          }

          if (FbEvalBool (Fs, F, St, &St->Checks[I].Expr, &Err) || Err) {
            Msg = FbGetString (Fs, St->Checks[I].Error);
            Message (SetupStr (SetupStrNoSubmitTitle), (Msg != NULL && *Msg != 0) ? Msg : SetupStr (SetupStrRejected));
            if (Msg != NULL) {
              FreePool (Msg);
            }

            return EFI_ABORTED;
          }
        }
      }
    }
  }

  Result = EFI_SUCCESS;
  All    = NULL;
  for (L = GetFirstNode (&gFbSession->FormSets); !IsNull (&gFbSession->FormSets, L); L = GetNextNode (&gFbSession->FormSets, L)) {
    Fs = FB_FORMSET_FROM_LINK (L);
    if (!FbFormSetDirty (Fs)) {
      continue;
    }

    Failed = NULL;
    Status = FbSubmitFormSet (Fs, &Failed);
    if (EFI_ERROR (Status)) {
      Result = Status;
      if (Failed != NULL) {
        Len = ((All != NULL) ? StrLen (All) + 2 : 0) + StrLen (Failed) + 1;
        Msg = AllocateZeroPool (Len * sizeof (CHAR16));
        if (Msg != NULL) {
          if (All != NULL) {
            StrCpyS (Msg, Len, All);
            StrCatS (Msg, Len, L", ");
            FreePool (All);
          }

          StrCatS (Msg, Len, Failed);
          All = Msg;
        }

        FreePool (Failed);
      }
    }

    // SUBMITTED callbacks for this formset.
    for (Lf = GetFirstNode (&Fs->Forms); !IsNull (&Fs->Forms, Lf); Lf = GetNextNode (&Fs->Forms, Lf)) {
      FB_FORM  *F = FB_FORM_FROM_LINK (Lf);
      for (Ls = GetFirstNode (&F->Statements); !IsNull (&F->Statements, Ls); Ls = GetNextNode (&F->Statements, Ls)) {
        St = FB_STATEMENT_FROM_LINK (Ls);
        if (St->IsQuestion && ((St->QuestionFlags & EFI_IFR_FLAG_CALLBACK) != 0) && !St->Unsupported && !EFI_ERROR (Status)) {
          EFI_HII_VALUE  V;
          CopyMem (&V, &St->Value, sizeof (V));
          FbCallback (Fs, EFI_BROWSER_ACTION_SUBMITTED, St, &V, &Req);
        }
      }
    }
  }

  if (EFI_ERROR (Result)) {
    Len = StrLen (SetupStr (SetupStrSaveFailedFmt)) + ((All != NULL) ? StrLen (All) : 8) + 8;
    Msg = AllocateZeroPool (Len * sizeof (CHAR16));
    if (Msg != NULL) {
      UnicodeSPrint (Msg, Len * sizeof (CHAR16), SetupStr (SetupStrSaveFailedFmt), (All != NULL) ? All : L"?");
      Message (SetupStr (SetupStrNoSubmitTitle), Msg);
      FreePool (Msg);
    }
  } else {
    if (mView->PendingReset) {
      gFbSession->ResetRequired = TRUE;
    }

    if (!Quiet) {
      if (gFbSession->Notice != NULL) {
        FreePool (gFbSession->Notice);
      }

      gFbSession->Notice = AllocateCopyPool (StrSize (SetupStr (SetupStrSaved)), SetupStr (SetupStrSaved));
    }
  }

  if (All != NULL) {
    FreePool (All);
  }

  return Result;
}

//
// ---------------------------------------------------------------- changes
//
STATIC
BOOLEAN
RunChecks (
  IN FB_FORMSET     *Fs,
  IN FB_STATEMENT   *St,
  IN FB_CHECK_KIND  Kind
  )
{
  UINTN    I;
  BOOLEAN  Err;
  CHAR16   *Msg;

  for (I = 0; I < St->CheckCount; I++) {
    if (St->Checks[I].Kind != Kind) {
      continue;
    }

    if (FbEvalBool (Fs, St->Form, St, &St->Checks[I].Expr, &Err) || (Err && (Kind == FbCheckInconsistent))) {
      Msg = FbGetString (Fs, St->Checks[I].Error);
      Message (
        SetupStr ((Kind == FbCheckWarning) ? SetupStrWarningTitle : SetupStrInconsistentTitle),
        (Msg != NULL && *Msg != 0) ? Msg : SetupStr (SetupStrRejected)
        );
      if (Msg != NULL) {
        FreePool (Msg);
      }

      return TRUE;
    }
  }

  return FALSE;
}

/**
  Apply a new value to a question with full validation. Returns TRUE when
  the value was accepted.
**/
STATIC
BOOLEAN
ApplyValue (
  IN FB_FORMSET     *Fs,
  IN FB_STATEMENT   *St,
  IN EFI_HII_VALUE  *New
  )
{
  EFI_HII_VALUE               Old;
  EFI_STATUS                  Status;
  EFI_BROWSER_ACTION_REQUEST  Req;
  BOOLEAN                     Callback;

  Callback = (BOOLEAN)(((St->QuestionFlags & EFI_IFR_FLAG_CALLBACK) != 0) && (Fs->ConfigAccess != NULL));
  if (Callback) {
    Status = FbCallback (Fs, EFI_BROWSER_ACTION_CHANGING, St, New, &Req);
    if (EFI_ERROR (Status) && (Status != EFI_UNSUPPORTED)) {
      if (Status != EFI_ACCESS_DENIED) {
        Message (SetupStr (SetupStrInconsistentTitle), SetupStr (SetupStrRejected));
      }

      return FALSE;
    }

    HandleRequest (Req);
  }

  CopyMem (&Old, &St->Value, sizeof (Old));
  if (St->Value.Buffer != NULL) {
    Old.Buffer = AllocateCopyPool (St->Value.BufferLen, St->Value.Buffer);
  }

  Status = FbSetQuestionValue (Fs, St, New);
  if (EFI_ERROR (Status)) {
    FbFreeValue (&Old);
    Message (SetupStr (SetupStrInconsistentTitle), SetupStr (SetupStrRejected));
    return FALSE;
  }

  if (RunChecks (Fs, St, FbCheckInconsistent)) {
    FbSetQuestionValue (Fs, St, &Old);
    FbFreeValue (&Old);
    return FALSE;
  }

  FbFreeValue (&Old);
  RunChecks (Fs, St, FbCheckWarning);

  if ((St->QuestionFlags & EFI_IFR_FLAG_RESET_REQUIRED) != 0) {
    mView->PendingReset = TRUE;
  }

  if ((St->QuestionFlags & EFI_IFR_FLAG_RECONNECT_REQUIRED) != 0) {
    gFbSession->ReconnectRequired = TRUE;
  }

  if (Callback) {
    EFI_HII_VALUE  Cv;
    CopyMem (&Cv, &St->Value, sizeof (Cv));
    FbCallback (Fs, EFI_BROWSER_ACTION_CHANGED, St, &Cv, &Req);
    if ((St->Storage == NULL) && (Cv.Type != EFI_IFR_TYPE_BUFFER) && (Cv.Type != EFI_IFR_TYPE_STRING)) {
      CopyMem (&St->Value.Value, &Cv.Value, sizeof (Cv.Value));
    }

    HandleRequest (Req);
    RefreshFormSetIfChanged (Fs);
  }

  return TRUE;
}

STATIC
VOID
PasswordFlow (
  IN FB_FORMSET    *Fs,
  IN FB_STATEMENT  *St
  )
{
  EFI_STATUS     Status;
  EFI_HII_VALUE  V;
  CHAR16         *Pw;
  CHAR16         *Pw2;
  UINTN          Size;

  if (((St->QuestionFlags & EFI_IFR_FLAG_CALLBACK) == 0) || (Fs->ConfigAccess == NULL)) {
    Message (SetupStr (SetupStrUnsupportedTitle), SetupStr (SetupStrPwdUnsupported));
    return;
  }

  Size = (St->MaxSize + 1) * sizeof (CHAR16);
  ZeroMem (&V, sizeof (V));
  V.Type      = EFI_IFR_TYPE_STRING;
  V.BufferLen = (UINT16)Size;
  V.Buffer    = AllocateZeroPool (Size);
  if (V.Buffer == NULL) {
    return;
  }

  // Empty password: asks the driver whether an old password exists.
  {
    EFI_BROWSER_ACTION_REQUEST  Req;
    Status = FbCallback (Fs, EFI_BROWSER_ACTION_CHANGING, St, &V, &Req);
  }

  if ((Status == EFI_NOT_AVAILABLE_YET) || (Status == EFI_UNSUPPORTED)) {
    if (Status == EFI_UNSUPPORTED) {
      Message (SetupStr (SetupStrUnsupportedTitle), SetupStr (SetupStrPwdUnsupported));
    }

    goto Done;
  }

  if (EFI_ERROR (Status)) {
    if (!SetupUiPassword (gFbSession->Ui, SetupStr (SetupStrPwdCurrent), 0, St->MaxSize, &Pw)) {
      goto Done;
    }

    StrnCpyS ((CHAR16 *)V.Buffer, Size / sizeof (CHAR16), Pw, St->MaxSize);
    ZeroMem (Pw, StrSize (Pw));
    FreePool (Pw);
    {
      EFI_BROWSER_ACTION_REQUEST  Req;
      Status = FbCallback (Fs, EFI_BROWSER_ACTION_CHANGING, St, &V, &Req);
    }

    ZeroMem (V.Buffer, Size);
    if (EFI_ERROR (Status)) {
      if (Status == EFI_NOT_READY) {
        Message (SetupStr (SetupStrUnsupportedTitle), SetupStr (SetupStrPwdInvalid));
      }

      goto Done;
    }
  }

  if (!SetupUiPassword (gFbSession->Ui, SetupStr (SetupStrPwdNew), St->MinSize, St->MaxSize, &Pw)) {
    goto Reset;
  }

  if (!SetupUiPassword (gFbSession->Ui, SetupStr (SetupStrPwdConfirm), St->MinSize, St->MaxSize, &Pw2)) {
    ZeroMem (Pw, StrSize (Pw));
    FreePool (Pw);
    goto Reset;
  }

  if (StrCmp (Pw, Pw2) != 0) {
    Message (SetupStr (SetupStrUnsupportedTitle), SetupStr (SetupStrPwdMismatch));
    ZeroMem (Pw, StrSize (Pw));
    ZeroMem (Pw2, StrSize (Pw2));
    FreePool (Pw);
    FreePool (Pw2);
    goto Reset;
  }

  StrnCpyS ((CHAR16 *)V.Buffer, Size / sizeof (CHAR16), Pw, St->MaxSize);
  ZeroMem (Pw, StrSize (Pw));
  ZeroMem (Pw2, StrSize (Pw2));
  FreePool (Pw);
  FreePool (Pw2);
  ApplyValue (Fs, St, &V);
  goto Done;

Reset:
  {
    EFI_HII_VALUE               Z;
    EFI_BROWSER_ACTION_REQUEST  Req;
    ZeroMem (&Z, sizeof (Z));
    Z.Type = EFI_IFR_TYPE_STRING;
    // string id 0 resets the driver's password state machine
    if (Fs->ConfigAccess != NULL) {
      EFI_IFR_TYPE_VALUE  Tv;
      ZeroMem (&Tv, sizeof (Tv));
      Fs->ConfigAccess->Callback (Fs->ConfigAccess, EFI_BROWSER_ACTION_CHANGING, St->QuestionId, EFI_IFR_TYPE_STRING, &Tv, &Req);
    }
  }

Done:
  ZeroMem (V.Buffer, Size);
  FreePool (V.Buffer);
}

STATIC
VOID
GotoFormSet (
  IN FB_FORMSET       *Fs,
  IN EFI_FORM_ID      FormId,
  IN EFI_QUESTION_ID  QuestionId
  )
{
  FB_FORM  *F;
  NAV      *N;

  if (Fs == NULL) {
    Message (SetupStr (SetupStrUnsupportedTitle), SetupStr (SetupStrNoForms));
    return;
  }

  if (EFI_ERROR (FbLoadAllStorages (Fs))) {
    DEBUG ((DEBUG_WARN, "FormBrowser: some storages of %g could not be loaded\n", &Fs->Guid));
  }

  F = (FormId != 0) ? FbFindForm (Fs, FormId) : FB_FORM_FROM_LINK (GetFirstNode (&Fs->Forms));
  if ((F == NULL) || (mView->Depth >= FB_MAX_FORM_DEPTH)) {
    Message (SetupStr (SetupStrUnsupportedTitle), SetupStr (SetupStrNoForms));
    return;
  }

  N          = &mView->Stack[mView->Depth++];
  N->FormSet = Fs;
  N->Form    = F;
  N->Focus   = (QuestionId != 0) ? FbFindQuestion (Fs, QuestionId) : NULL;
  if ((N->Focus != NULL) && (N->Focus->Form != F)) {
    N->Focus = NULL;
  }

  FormCallbacks (Fs, F, EFI_BROWSER_ACTION_FORM_OPEN);
  FormCallbacks (Fs, F, EFI_BROWSER_ACTION_RETRIEVE);
  RefreshFormSetIfChanged (Fs);
}

STATIC
VOID
Activate (
  IN FB_FORMSET    *Fs,
  IN FB_STATEMENT  *St
  )
{
  EFI_BROWSER_ACTION_REQUEST  Req;
  EFI_HII_VALUE               V;
  EFI_STATUS                  Status;
  CHAR16                      *Msg;
  CHAR16                      *Dp;
  EFI_DEVICE_PATH_PROTOCOL    *DevPath;
  EFI_HII_REF                 Ref;

  if (St->Unsupported) {
    Msg = AllocateZeroPool (512);
    if (Msg != NULL) {
      UnicodeSPrint (Msg, 512, SetupStr (SetupStrUnsupportedFmt), (St->UnsupportedWhy != NULL) ? St->UnsupportedWhy : L"");
      Message (SetupStr (SetupStrUnsupportedTitle), Msg);
      FreePool (Msg);
    }

    return;
  }

  switch (St->Op) {
    case EFI_IFR_PASSWORD_OP:
      PasswordFlow (Fs, St);
      return;

    case EFI_IFR_RESET_BUTTON_OP:
      FbLoadDefaults (Fs, (UINT16)St->RefQuestionId);
      return;

    case EFI_IFR_ACTION_OP:
      if (((St->QuestionFlags & EFI_IFR_FLAG_CALLBACK) != 0) && (Fs->ConfigAccess != NULL)) {
        ZeroMem (&V, sizeof (V));
        V.Type = EFI_IFR_TYPE_ACTION;
        Status = FbCallback (Fs, EFI_BROWSER_ACTION_CHANGING, St, &V, &Req);
        if (!EFI_ERROR (Status) || (Status == EFI_UNSUPPORTED)) {
          HandleRequest (Req);
          FbCallback (Fs, EFI_BROWSER_ACTION_CHANGED, St, &V, &Req);
          HandleRequest (Req);
        }

        RefreshFormSetIfChanged (Fs);
      }

      return;

    case EFI_IFR_REF_OP:
      if (((St->QuestionFlags & EFI_IFR_FLAG_CALLBACK) != 0) && (Fs->ConfigAccess != NULL)) {
        CopyMem (&V, &St->Value, sizeof (V));
        V.Type   = EFI_IFR_TYPE_REF;
        V.Buffer = NULL;
        Status   = FbCallback (Fs, EFI_BROWSER_ACTION_CHANGING, St, &V, &Req);
        if (EFI_ERROR (Status) && (Status != EFI_UNSUPPORTED)) {
          return;
        }

        HandleRequest (Req);
        FbCallback (Fs, EFI_BROWSER_ACTION_CHANGED, St, &V, &Req);
        HandleRequest (Req);
        RefreshFormSetIfChanged (Fs);
        Fs = Cur ()->FormSet;
        St = (St->IsQuestion) ? FbFindQuestion (Fs, St->QuestionId) : NULL;
        if ((St == NULL) || gFbSession->Exit) {
          return;
        }
      }

      ZeroMem (&Ref, sizeof (Ref));
      if (St->RefFromValue) {
        if (!St->ValueValid || (St->Storage == NULL)) {
          return;
        }

        CopyMem (&Ref, &St->Value.Value.ref, sizeof (Ref));
      } else {
        Ref.QuestionId  = St->RefQuestionId;
        Ref.FormId      = St->RefFormId;
        CopyGuid (&Ref.FormSetGuid, &St->RefFormSetId);
        Ref.DevicePath  = St->RefDevicePath;
      }

      if (Ref.DevicePath != 0) {
        Dp      = FbGetString (Fs, Ref.DevicePath);
        DevPath = (Dp != NULL && *Dp != 0) ? ConvertTextToDevicePath (Dp) : NULL;
        if (Dp != NULL) {
          FreePool (Dp);
        }

        GotoFormSet (OpenFormSet (&Ref.FormSetGuid, DevPath), Ref.FormId, Ref.QuestionId);
        if (DevPath != NULL) {
          FreePool (DevPath);
        }
      } else if (!IsZeroGuid (&Ref.FormSetGuid) && !CompareGuid (&Ref.FormSetGuid, &Fs->Guid)) {
        GotoFormSet (OpenFormSet (&Ref.FormSetGuid, NULL), Ref.FormId, Ref.QuestionId);
      } else if (Ref.FormId != 0) {
        if (Ref.FormId == Cur ()->Form->FormId) {
          Cur ()->Focus = (Ref.QuestionId != 0) ? FbFindQuestion (Fs, Ref.QuestionId) : Cur ()->Focus;
        } else {
          GotoFormSet (Fs, Ref.FormId, Ref.QuestionId);
        }
      }

      return;

    default:
      return;
  }
}

STATIC
VOID
ApplyAction (
  IN SUI_ACTION  *A
  )
{
  FB_STATEMENT   *St;
  FB_FORMSET     *Fs;
  EFI_HII_VALUE  V;
  UINTN          I;
  UINTN          N;
  UINTN          W;

  Fs = Cur ()->FormSet;
  St = (A->ItemId < mView->PageCount) ? mView->PageSt[A->ItemId] : NULL;
  if (St == NULL) {
    return;
  }

  Cur ()->Focus = St;
  if (A->Type == SuiActActivate) {
    Activate (Fs, St);
    return;
  }

  if (St->Unsupported || !St->IsQuestion) {
    return;
  }

  ZeroMem (&V, sizeof (V));
  switch (St->Op) {
    case EFI_IFR_CHECKBOX_OP:
      FbSetU64 (&V, EFI_IFR_TYPE_BOOLEAN, A->Bool ? 1 : 0);
      break;
    case EFI_IFR_ONE_OF_OP:
      for (I = 0, N = 0; I < St->OptionCount; I++) {
        if (!OptionVisible (Fs, St, &St->Options[I])) {
          continue;
        }

        if (N == A->OptIndex) {
          FbSetU64 (&V, St->ValueType, FbValueToU64 (&St->Options[I].Value));
          break;
        }

        N++;
      }

      if (I == St->OptionCount) {
        return;
      }

      break;
    case EFI_IFR_NUMERIC_OP:
      if (((UINT64)A->Num < St->Min) || (((St->Min != 0) || (St->Max != 0)) && ((UINT64)A->Num > St->Max))) {
        Message (SetupStr (SetupStrInconsistentTitle), SetupStr (SetupStrOutOfRange));
        return;
      }

      FbSetU64 (&V, St->BitField ? EFI_IFR_TYPE_NUM_SIZE_32 : St->ValueType, (UINT64)A->Num);
      break;
    case EFI_IFR_STRING_OP:
      if ((A->Str == NULL) || (StrLen (A->Str) < St->MinSize) || (StrLen (A->Str) > St->MaxSize)) {
        Message (SetupStr (SetupStrInconsistentTitle), SetupStr ((A->Str != NULL && StrLen (A->Str) > St->MaxSize) ? SetupStrTooLong : SetupStrTooShort));
        return;
      }

      V.Type      = EFI_IFR_TYPE_STRING;
      V.BufferLen = (UINT16)((St->MaxSize + 1) * sizeof (CHAR16));
      V.Buffer    = AllocateZeroPool (V.BufferLen);
      if (V.Buffer == NULL) {
        return;
      }

      StrCpyS ((CHAR16 *)V.Buffer, St->MaxSize + 1, A->Str);
      break;
    case EFI_IFR_ORDERED_LIST_OP:
      if ((A->Order == NULL) || (St->Value.Buffer == NULL)) {
        return;
      }

      W           = OptionWidth (St);
      V.Type      = EFI_IFR_TYPE_BUFFER;
      V.BufferLen = St->Width;
      V.Buffer    = AllocateCopyPool (St->Width, St->Value.Buffer);
      if (V.Buffer == NULL) {
        return;
      }

      // Rewrite the populated prefix in the new order.
      for (N = 0; N < St->MaxContainers; N++) {
        UINT64  Val = 0;
        CopyMem (&Val, St->Value.Buffer + N * W, MIN (W, sizeof (Val)));
        if (Val == 0) {
          break;
        }
      }

      for (I = 0; I < N; I++) {
        if (A->Order[I] >= St->OptionCount) {
          FbFreeValue (&V);
          return;
        }

        CopyMem (V.Buffer + I * W, &St->Options[A->Order[I]].Value.Value, W);
      }

      break;
    case EFI_IFR_DATE_OP:
      CopyMem (&V, &St->Value, sizeof (V));
      V.Buffer               = NULL;
      V.Value.date.Year      = A->Date[0];
      V.Value.date.Month     = (UINT8)A->Date[1];
      V.Value.date.Day       = (UINT8)A->Date[2];
      break;
    case EFI_IFR_TIME_OP:
      CopyMem (&V, &St->Value, sizeof (V));
      V.Buffer               = NULL;
      V.Value.time.Hour      = (UINT8)A->Date[0];
      V.Value.time.Minute    = (UINT8)A->Date[1];
      V.Value.time.Second    = (UINT8)A->Date[2];
      break;
    default:
      return;
  }

  ApplyValue (Fs, St, &V);
  FbFreeValue (&V);
}

STATIC
VOID
SwitchTab (
  IN UINTN  Tab
  )
{
  if (Tab >= mView->TabCount) {
    return;
  }

  while (mView->Depth > 0) {
    if (mView->Depth == 1) {
      FormCallbacks (Cur ()->FormSet, Cur ()->Form, EFI_BROWSER_ACTION_FORM_CLOSE);
      mView->Depth = 0;
    } else {
      PopForm ();
    }
  }

  mView->Tab = Tab;
  GotoFormSet (mView->TabFormSet[Tab], mView->TabFormId[Tab], 0);
}

STATIC
VOID
AddTab (
  IN FB_FORMSET   *Fs,
  IN EFI_FORM_ID  FormId,
  IN CHAR16       *Title
  )
{
  if (mView->TabCount >= mView->TabAlloc) {
    if (Title != NULL) {
      FreePool (Title);
    }

    return;
  }

  mView->TabFormSet[mView->TabCount] = Fs;
  mView->TabFormId[mView->TabCount]  = FormId;
  mView->TabTitle[mView->TabCount]   = Title;
  mView->TabCount++;
}

/**
  A root formset (class SETUP_ROOT_FORMSET_CLASS_GUID) contributes one tab
  per goto in its first form.
**/
STATIC
BOOLEAN
AddRootTabs (
  IN FB_FORMSET  *Fs
  )
{
  UINTN         I;
  BOOLEAN       Root;
  FB_FORM       *First;
  LIST_ENTRY    *L;
  FB_STATEMENT  *St;
  VIS           Vis;

  Root = FALSE;
  for (I = 0; I < Fs->ClassGuidCount; I++) {
    if (CompareGuid (&Fs->ClassGuid[I], &gSetupRootFormSetClassGuid)) {
      Root = TRUE;
    }
  }

  if (!Root || IsListEmpty (&Fs->Forms)) {
    return FALSE;
  }

  First = FB_FORM_FROM_LINK (GetFirstNode (&Fs->Forms));
  for (L = GetFirstNode (&First->Statements); !IsNull (&First->Statements, L); L = GetNextNode (&First->Statements, L)) {
    St = FB_STATEMENT_FROM_LINK (L);
    if ((St->Op != EFI_IFR_REF_OP) || St->RefFromValue || (St->RefFormId == 0) || !IsZeroGuid (&St->RefFormSetId)) {
      continue;
    }

    Vis = Visibility (Fs, First, St);
    if (!Vis.Hidden) {
      AddTab (Fs, St->RefFormId, FbGetString (Fs, St->Prompt));
    }
  }

  return TRUE;
}

STATIC
BOOLEAN
ConfirmExit (
  VOID
  )
{
  UINTN  R;

  if (!AnyDirty ()) {
    return TRUE;
  }

  R = SetupUiMessageEx (
        gFbSession->Ui,
        SetupStr (SetupStrExit),
        SetupStr (SetupStrExitUnsavedAsk),
        SuiMsgYesNoCancel,
        SetupStr (SetupStrBtnSaveExit),
        SetupStr (SetupStrBtnExitNoSave)
        );
  if (R == 0) {
    return (BOOLEAN) !EFI_ERROR (SaveAll (TRUE));
  }

  if (R == 1) {
    DiscardAll ();
    return TRUE;
  }

  return FALSE;
}

/**
  Free conventional memory in pages (for the M10 RAM measurement log).
**/
STATIC
UINT64
FbFreeMemoryPages (
  VOID
  )
{
  EFI_MEMORY_DESCRIPTOR  *Map;
  EFI_MEMORY_DESCRIPTOR  *D;
  UINTN                  Size;
  UINTN                  Key;
  UINTN                  DescSize;
  UINT32                 DescVer;
  UINT64                 Free;

  Size = 0;
  Map  = NULL;
  if (gBS->GetMemoryMap (&Size, Map, &Key, &DescSize, &DescVer) != EFI_BUFFER_TOO_SMALL) {
    return 0;
  }

  Size += 8 * DescSize;
  Map   = AllocatePool (Size);
  if ((Map == NULL) || EFI_ERROR (gBS->GetMemoryMap (&Size, Map, &Key, &DescSize, &DescVer))) {
    if (Map != NULL) {
      FreePool (Map);
    }

    return 0;
  }

  Free = 0;
  for (D = Map; (UINT8 *)D < (UINT8 *)Map + Size; D = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)D + DescSize)) {
    if (D->Type == EfiConventionalMemory) {
      Free += D->NumberOfPages;
    }
  }

  FreePool (Map);
  return Free;
}

//
// ---------------------------------------------------------------- session
//
EFI_STATUS
FbRunSession (
  IN  EFI_HII_HANDLE              *Handles,
  IN  UINTN                       Count,
  IN  EFI_GUID                    *FormSetGuid OPTIONAL,
  IN  EFI_FORM_ID                 FormId,
  OUT EFI_BROWSER_ACTION_REQUEST  *ActionRequest OPTIONAL
  )
{
  EFI_STATUS   Status;
  FB_SESSION   *Saved;
  FB_VIEW      *SavedView;
  FB_SESSION   Session;
  FB_FORMSET   *Fs;
  SUI_PAGE     Page;
  SUI_ACTION   Act;
  UINTN        I;
  UINTN        RefreshMs;
  UINTN        Start;
  LIST_ENTRY   *L;
  BOOLEAN      OwnUi;
  UINT64       FreeAtStart;
  BOOLEAN      MemLogged;

  // Nested SendForm (from a callback) gets its own session on the same UI.
  FreeAtStart = FbFreeMemoryPages ();
  MemLogged   = FALSE;
  Saved       = gFbSession;
  SavedView = mView;
  ZeroMem (&Session, sizeof (Session));
  InitializeListHead (&Session.FormSets);
  gFbSession = &Session;
  mView      = AllocateZeroPool (sizeof (FB_VIEW));
  if (mView == NULL) {
    gFbSession = Saved;
    mView      = SavedView;
    return EFI_OUT_OF_RESOURCES;
  }

  mView->TabAlloc   = Count + 32;
  mView->TabFormSet = AllocateZeroPool (mView->TabAlloc * sizeof (FB_FORMSET *));
  mView->TabFormId  = AllocateZeroPool (mView->TabAlloc * sizeof (EFI_FORM_ID));
  mView->TabTitle   = AllocateZeroPool (mView->TabAlloc * sizeof (CHAR16 *));
  if ((mView->TabFormSet == NULL) || (mView->TabFormId == NULL) || (mView->TabTitle == NULL)) {
    mView->TabAlloc = 0;
  }

  Start = 0;
  for (I = 0; I < Count; I++) {
    Status = FbParseFormSet (Handles[I], (Count == 1) ? FormSetGuid : NULL, &Fs);
    if (EFI_ERROR (Status)) {
      continue;
    }

    InsertTailList (&Session.FormSets, &Fs->Link);
    if ((FormSetGuid != NULL) && CompareGuid (FormSetGuid, &Fs->Guid)) {
      Start = mView->TabCount;
    }

    if ((I == 0) && AddRootTabs (Fs)) {
      mView->RootTabs = TRUE;
      continue;
    }

    AddTab (Fs, ((Count == 1) || (FormSetGuid != NULL && CompareGuid (FormSetGuid, &Fs->Guid))) ? FormId : 0, FbGetString (Fs, Fs->Title));
  }

  Status = EFI_SUCCESS;
  OwnUi  = FALSE;
  if ((Saved != NULL) && (Saved->Ui != NULL)) {
    Session.Ui = Saved->Ui;
  } else {
    Status = SetupUiOpen (&Session.Ui);
    OwnUi  = TRUE;
  }

  if (EFI_ERROR (Status)) {
    goto Cleanup;
  }

  if (mView->TabCount == 0) {
    Message (SetupStr (SetupStrInfoTitle), SetupStr (SetupStrNoForms));
    Status = EFI_NOT_FOUND;
    goto CloseUi;
  }

  mView->Tab = Start;
  GotoFormSet (mView->TabFormSet[Start], mView->TabFormId[Start], 0);
  if (mView->Depth == 0) {
    Status = EFI_NOT_FOUND;
    goto CloseUi;
  }

  // Tabs are shown only when several formsets are browsed together.
  if (mView->TabCount == 1) {
    mView->TabCount = 0;
  }

  while (!Session.Exit) {
    if (mView->Depth == 0) {
      break;
    }

    // Skip forms that became suppressed.
    if (FormHidden (Cur ()->FormSet, Cur ()->Form) && (mView->Depth > 1)) {
      PopForm ();
      continue;
    }

    BuildPage (&Page, &RefreshMs);
    if (!MemLogged) {
      // RAM used by the browser session (model + UI) once the first page is built.
      MemLogged = TRUE;
      DEBUG ((DEBUG_ERROR, "FBMEM session pages=%ld\n", (INT64)FreeAtStart - (INT64)FbFreeMemoryPages ()));
      (VOID)FreeAtStart;
    }

    Status = SetupUiShowPage (Session.Ui, &Page, RefreshMs, &Act);
    if (Session.Notice != NULL) {
      FreePool (Session.Notice);
      Session.Notice = NULL;
    }

    if (EFI_ERROR (Status)) {
      break;
    }

    switch (Act.Type) {
      case SuiActChange:
      case SuiActActivate:
        ApplyAction (&Act);
        break;
      case SuiActBack:
        if (mView->Depth > 1) {
          PopForm ();
        } else if (ConfirmExit ()) {
          Session.Exit = TRUE;
        }

        break;
      case SuiActTab:
        if (mView->TabCount > 0) {
          SwitchTab (Act.Tab);
        }

        break;
      case SuiActSave:
        SaveAll (FALSE);
        break;
      case SuiActDiscard:
        DiscardAll ();
        break;
      case SuiActDefault:
        if (SetupUiMessageEx (Session.Ui, SetupStr (SetupStrDefaultsTitle), SetupStr (SetupStrDefaultsAsk), SuiMsgYesNo, SetupStr (SetupStrBtnLoadDefaults), SetupStr (SetupStrCancel)) == 0) {
          for (L = GetFirstNode (&Session.FormSets); !IsNull (&Session.FormSets, L); L = GetNextNode (&Session.FormSets, L)) {
            FbLoadDefaults (FB_FORMSET_FROM_LINK (L), EFI_HII_DEFAULT_CLASS_STANDARD);
          }
        }

        break;
      case SuiActSaveExit:
        if (SetupUiMessageEx (Session.Ui, SetupStr (SetupStrSaveExitTitle), SetupStr (SetupStrSaveExitAsk), SuiMsgYesNo, SetupStr (SetupStrBtnSaveExit), SetupStr (SetupStrCancel)) == 0) {
          if (!EFI_ERROR (SaveAll (TRUE))) {
            Session.Exit = TRUE;
          }
        }

        break;
      case SuiActDiscardExit:
        if (SetupUiMessageEx (Session.Ui, SetupStr (SetupStrExit), SetupStr (SetupStrDiscardExitAsk), SuiMsgYesNo, SetupStr (SetupStrBtnDiscardExit), SetupStr (SetupStrCancel)) == 0) {
          DiscardAll ();
          Session.Exit = TRUE;
        }

        break;
      case SuiActExit:
        if (ConfirmExit ()) {
          Session.Exit = TRUE;
        }

        break;
      case SuiActRefresh:
        FormCallbacks (Cur ()->FormSet, Cur ()->Form, EFI_BROWSER_ACTION_RETRIEVE);
        break;
      default:
        break;
    }
  }

  while (mView->Depth > 0) {
    FormCallbacks (Cur ()->FormSet, Cur ()->Form, EFI_BROWSER_ACTION_FORM_CLOSE);
    mView->Depth--;
  }

  if (Session.ResetRequired) {
    Message (SetupStr (SetupStrInfoTitle), SetupStr (SetupStrResetRequired));
  }

  Status = EFI_SUCCESS;

CloseUi:
  if (OwnUi) {
    SetupUiClose (Session.Ui);
  }

Cleanup:
  ArenaFree ();
  while (!IsListEmpty (&Session.FormSets)) {
    L = GetFirstNode (&Session.FormSets);
    RemoveEntryList (L);
    FbFreeFormSet (FB_FORMSET_FROM_LINK (L));
  }

  if (ActionRequest != NULL) {
    *ActionRequest = Session.ResetRequired ? EFI_BROWSER_ACTION_REQUEST_RESET :
                     (Session.ActionRequest == EFI_BROWSER_ACTION_REQUEST_RESET ? EFI_BROWSER_ACTION_REQUEST_RESET : EFI_BROWSER_ACTION_REQUEST_NONE);
  }

  if (mView->TabTitle != NULL) {
    for (I = 0; I < mView->TabAlloc; I++) {
      if (mView->TabTitle[I] != NULL) {
        FreePool (mView->TabTitle[I]);
      }
    }

    FreePool (mView->TabTitle);
  }

  if (mView->TabFormSet != NULL) {
    FreePool (mView->TabFormSet);
  }

  if (mView->TabFormId != NULL) {
    FreePool (mView->TabFormId);
  }

  if (Session.Notice != NULL) {
    FreePool (Session.Notice);
  }

  if (Session.ResetRequired && (ActionRequest == NULL)) {
    gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
  }

  FreePool (mView);
  mView      = SavedView;
  gFbSession = Saved;
  return Status;
}
