/** @file
  SetupUiLib for PC builds: Aptio-like text UI on TuiPkg.

  Layout: title, top-level tabs, settings list (prompt | value), help panel
  on the right, key hints at the bottom. Everything is keyboard operable.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/SetupUiLib.h>
#include <Library/UefiLib.h>
#include <Guid/SetupPkgGuids.h>
#include <Library/SetupLangLib.h>
#include <Library/TuiLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>

struct _SUI_CONTEXT {
  TUI_SCREEN    Screen;
  SUI_PAGE      *Page;
  SUI_ACTION    *Act;
  TUI_FIELD     **Fields;
  TUI_WIDGET    *Help;
  CHAR16        *StrValue;     ///< string returned in an action
  UINTN         *Order;        ///< order returned in an action
  BOOLEAN       Done;
  TUI_WIDGET    *LastRoot;     ///< previous page, kept as dialog background
  // Live monitor of the page (SuiItemMonitor): one read-only line per reading
  TUI_FIELD     *Mon[32];
  UINTN         MonCount;
  UINTN         EngineRefreshMs;
  UINTN         SinceRefresh;
};

#define MON_BAR  10

/** "[||||||    ] 54 °C": a meter of the level, then the value (ASCII, so
    it reads the same on every console and serial terminal). */
STATIC
VOID
MonitorUpdate (
  IN SUI_CONTEXT               *C,
  IN UINTN                     Count,
  IN CONST SETUP_MONITOR_ITEM  *Items
  )
{
  CHAR16  Buf[64];
  UINTN   I;
  UINTN   J;
  UINTN   Full;
  UINTN   O;

  for (I = 0; I < MIN (Count, C->MonCount); I++) {
    O = 0;
    if (Items[I].Gauge) {
      Full     = (Items[I].Level * MON_BAR + SETUP_MONITOR_LEVEL_MAX / 2) / SETUP_MONITOR_LEVEL_MAX;
      Buf[O++] = L'[';
      for (J = 0; J < MON_BAR; J++) {
        Buf[O++] = (J < Full) ? L'|' : L' ';
      }

      Buf[O++] = L']';
      Buf[O++] = L' ';
    }

    Buf[O] = 0;
    StrCatS (Buf, ARRAY_SIZE (Buf), (Items[I].Value != NULL) ? Items[I].Value : L"");
    TuiFieldSetValueText (C->Mon[I], Buf);
    if (Items[I].State != SetupMonitorOk) {
      C->Mon[I]->Base.Flags |= TUI_WF_ERROR;
    } else {
      C->Mon[I]->Base.Flags &= ~TUI_WF_ERROR;
    }
  }
}

/** One line per monitor reading, appended to List. */
STATIC
VOID
MonitorAdd (
  IN SUI_CONTEXT  *C,
  IN TUI_WIDGET   *List
  )
{
  UINTN                     Count;
  CONST SETUP_MONITOR_ITEM  *Items;
  UINTN                     I;
  TUI_FIELD                 *F;

  C->MonCount = 0;
  if ((C->Page->Monitor == NULL) || EFI_ERROR (C->Page->Monitor->Sample (C->Page->Monitor, &Count, &Items))) {
    return;
  }

  for (I = 0; I < MIN (Count, ARRAY_SIZE (C->Mon)); I++) {
    F = TuiButtonNew ((Items[I].Label != NULL) ? Items[I].Label : L"", FALSE);
    if (F == NULL) {
      break;
    }

    F->Base.Flags          &= ~TUI_WF_FOCUSABLE;
    F->Base.Tag             = MAX_UINTN;        // not an item of the page
    C->Mon[C->MonCount++]   = F;
    TuiAppend (List, &F->Base);
  }

  F = (C->MonCount > 0) ? TuiFieldNew (TuiFieldLabel, L"") : NULL;
  if (F != NULL) {
    F->Base.Tag = MAX_UINTN;
    TuiAppend (List, &F->Base);        // space before what follows
  }

  MonitorUpdate (C, Count, Items);
}

STATIC
VOID
DropLastPage (
  IN SUI_CONTEXT  *C
  )
{
  if (C->LastRoot != NULL) {
    C->Screen.Root  = NULL;
    C->Screen.Focus = NULL;
    TuiWidgetFree (C->LastRoot);
    C->LastRoot = NULL;
  }
}

STATIC
VOID
SetStrings (
  IN SUI_CONTEXT  *C
  )
{
  C->Screen.Str.Ok         = SetupStr (SetupStrOk);
  C->Screen.Str.Cancel     = SetupStr (SetupStrCancel);
  C->Screen.Str.Yes        = SetupStr (SetupStrYes);
  C->Screen.Str.No         = SetupStr (SetupStrNo);
  C->Screen.Str.RangeFmt   = SetupStr (SetupStrRangeFmt);
  C->Screen.Str.TooShort   = SetupStr (SetupStrTooShort);
  C->Screen.Str.TooLong    = SetupStr (SetupStrTooLong);
  C->Screen.Str.OutOfRange = SetupStr (SetupStrOutOfRange);
  C->Screen.Str.Confirm    = SetupStr (SetupStrConfirm);
  C->Screen.Str.Mismatch   = SetupStr (SetupStrMismatch);
}

EFI_STATUS
EFIAPI
SetupUiOpen (
  OUT SUI_CONTEXT  **Ctx
  )
{
  SUI_CONTEXT  *C;
  EFI_STATUS   Status;

  C = AllocateZeroPool (sizeof (SUI_CONTEXT));
  if (C == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Status = TuiScreenInit (&C->Screen, 0, 0);
  if (EFI_ERROR (Status)) {
    FreePool (C);
    return Status;
  }

  SetStrings (C);
  *Ctx = C;
  // Boot-time touch triggers stop reading the pointer: this UI owns it now.
  EfiEventGroupSignal (&gSetupUiOpenedEventGuid);
  return EFI_SUCCESS;
}

VOID
EFIAPI
SetupUiClose (
  IN SUI_CONTEXT  *Ctx
  )
{
  if (Ctx == NULL) {
    return;
  }

  DropLastPage (Ctx);
  TuiScreenFini (&Ctx->Screen);
  if (Ctx->StrValue != NULL) {
    ZeroMem (Ctx->StrValue, StrSize (Ctx->StrValue));
    FreePool (Ctx->StrValue);
  }

  if (Ctx->Order != NULL) {
    FreePool (Ctx->Order);
  }

  FreePool (Ctx);
}

STATIC
SUI_ITEM *
ItemOf (
  IN SUI_CONTEXT  *C,
  IN TUI_WIDGET   *W
  )
{
  if ((W == NULL) || (W->Class == NULL) || (W->Tag >= C->Page->ItemCount) || (C->Fields == NULL) ||
      (&C->Fields[W->Tag]->Base != W))
  {
    return NULL;
  }

  return &C->Page->Items[W->Tag];
}

STATIC
VOID
Finish (
  IN SUI_CONTEXT      *C,
  IN SUI_ACTION_TYPE  Type,
  IN UINTN            ItemId
  )
{
  C->Act->Type   = Type;
  C->Act->ItemId = ItemId;
  C->Screen.Quit = TRUE;
  C->Done        = TRUE;
}

STATIC
BOOLEAN
EFIAPI
OnEvent (
  IN TUI_WIDGET  *W,
  IN TUI_EVENT   *E,
  IN VOID        *Ctx
  )
{
  SUI_CONTEXT  *C;
  SUI_ITEM     *It;
  TUI_FIELD    *F;
  UINTN        I;

  C = (SUI_CONTEXT *)Ctx;
  switch (E->Type) {
    case TuiEvtFocus:
      It = ItemOf (C, E->Source);
      if (C->Help != NULL) {
        TuiSetText (C->Help, (It != NULL && It->Help != NULL) ? It->Help : L"");
      }

      return TRUE;

    case TuiEvtActivate:
      It = ItemOf (C, E->Source);
      if (It == NULL) {
        return FALSE;
      }

      if (It->ReadOnly && (It->Kind != SuiItemGoto) && (It->Kind != SuiItemUnsupported)) {
        return TRUE;      // swallow: cannot change
      }

      if ((It->Kind == SuiItemGoto) || (It->Kind == SuiItemAction) || (It->Kind == SuiItemPassword) ||
          (It->Kind == SuiItemUnsupported))
      {
        Finish (C, SuiActActivate, It->Id);
        return TRUE;
      }

      return FALSE;       // default editing (dialogs) in TuiLib

    case TuiEvtChange:
      It = ItemOf (C, E->Source);
      if (It == NULL) {
        return FALSE;
      }

      F            = (TUI_FIELD *)E->Source;
      C->Act->Bool = F->Bool;
      C->Act->OptIndex = F->ChoiceIndex;
      C->Act->Num  = F->Num;
      CopyMem (C->Act->Date, F->Date, sizeof (C->Act->Date));
      if ((It->Kind == SuiItemString) && (F->Str != NULL)) {
        if (C->StrValue != NULL) {
          ZeroMem (C->StrValue, StrSize (C->StrValue));
          FreePool (C->StrValue);
        }

        C->StrValue  = AllocateCopyPool (StrSize (F->Str), F->Str);
        C->Act->Str  = C->StrValue;
      }

      if ((It->Kind == SuiItemOrdered) && (F->Order != NULL) && (It->Order != NULL)) {
        if (C->Order != NULL) {
          FreePool (C->Order);
        }

        C->Order = AllocateZeroPool ((It->OptCount + 1) * sizeof (UINTN));
        if (C->Order != NULL) {
          for (I = 0; I < It->OptCount; I++) {
            C->Order[I] = It->Order[F->Order[I]];
          }
        }

        C->Act->Order = C->Order;
      }

      Finish (C, SuiActChange, It->Id);
      return TRUE;

    case TuiEvtTimer:
      if (C->MonCount > 0) {
        UINTN                     Count;
        CONST SETUP_MONITOR_ITEM  *Items;

        if (!EFI_ERROR (C->Page->Monitor->Sample (C->Page->Monitor, &Count, &Items))) {
          MonitorUpdate (C, Count, Items);
        }

        C->SinceRefresh += C->Page->Monitor->IntervalMs;
        if ((C->EngineRefreshMs == 0) || (C->SinceRefresh < C->EngineRefreshMs)) {
          return TRUE;
        }
      }

      Finish (C, SuiActRefresh, 0);
      return TRUE;

    case TuiEvtCancel:
      Finish (C, SuiActBack, 0);
      return TRUE;

    case TuiEvtKey:
      if ((C->Page->TabCount > 0) && (TuiKeyIs (&E->Key, SCAN_LEFT, 0) || TuiKeyIs (&E->Key, SCAN_RIGHT, 0))) {
        C->Act->Tab = (E->Key.Key.ScanCode == SCAN_LEFT) ?
                      (C->Page->ActiveTab + C->Page->TabCount - 1) % C->Page->TabCount :
                      (C->Page->ActiveTab + 1) % C->Page->TabCount;
        Finish (C, SuiActTab, 0);
        return TRUE;
      }

      if (TuiKeyIs (&E->Key, SCAN_F1, 0)) {
        TuiMessageBox (&C->Screen, SetupStr (SetupStrHelpTitle), SetupStr (SetupStrGeneralHelp), TuiMsgOk);
        return TRUE;
      }

      if (TuiKeyIs (&E->Key, SCAN_F9, 0)) {
        Finish (C, SuiActDefault, 0);
        return TRUE;
      }

      if (TuiKeyIs (&E->Key, SCAN_F10, 0)) {
        Finish (C, SuiActSaveExit, 0);
        return TRUE;
      }

      return FALSE;

    default:
      return FALSE;
  }
}

STATIC
TUI_FIELD *
MakeField (
  IN SUI_ITEM  *It
  )
{
  TUI_FIELD     *F;
  CONST CHAR16  **Items;
  UINTN         I;

  F = NULL;
  switch (It->Kind) {
    case SuiItemSubtitle:
      F = TuiFieldNew (TuiFieldSubtitle, It->Prompt);
      break;
    case SuiItemText:
      if ((It->Value != NULL) && (*It->Value != 0)) {
        F = TuiButtonNew (It->Prompt, FALSE);
        if (F != NULL) {
          TuiFieldSetValueText (F, It->Value);
          F->Base.Flags &= ~TUI_WF_FOCUSABLE;
        }
      } else {
        F = TuiFieldNew (TuiFieldLabel, It->Prompt);
      }

      break;
    case SuiItemToggle:
      F = TuiToggleNew (It->Prompt, It->Bool);
      break;
    case SuiItemChoice:
      F = TuiChoiceNew (It->Prompt, It->OptCount, It->Opts, It->OptIndex);
      if ((F != NULL) && (It->OptIndex >= It->OptCount) && (It->Value != NULL)) {
        TuiFieldSetValueText (F, It->Value);
      }

      break;
    case SuiItemNumeric:
      F = TuiNumericNew (It->Prompt, It->Num, It->Min, It->Max, It->Step, It->Hex);
      break;
    case SuiItemString:
      F = TuiTextNew (It->Prompt, It->Str, It->MinLen, It->MaxLen, FALSE);
      break;
    case SuiItemPassword:
      F = TuiTextNew (It->Prompt, L"", It->MinLen, It->MaxLen, TRUE);
      break;
    case SuiItemOrdered:
      Items = AllocateZeroPool ((It->OptCount + 1) * sizeof (CHAR16 *));
      if (Items != NULL) {
        for (I = 0; I < It->OptCount; I++) {
          Items[I] = It->Opts[It->Order[I]];
        }

        F = TuiOrderedNew (It->Prompt, It->OptCount, Items);
        FreePool (Items);
      }

      break;
    case SuiItemDate:
      F = TuiDateTimeNew (It->Prompt, FALSE, It->Date[0], It->Date[1], It->Date[2]);
      break;
    case SuiItemTime:
      F = TuiDateTimeNew (It->Prompt, TRUE, It->Date[0], It->Date[1], It->Date[2]);
      break;
    case SuiItemGoto:
      F = TuiButtonNew (It->Prompt, TRUE);
      break;
    case SuiItemAction:
      F = TuiButtonNew (It->Prompt, FALSE);
      break;
    default:
      F = TuiButtonNew (It->Prompt, FALSE);
      if (F != NULL) {
        TuiFieldSetValueText (F, (It->Value != NULL) ? It->Value : L"[?]");
      }

      break;
  }

  if (F == NULL) {
    return NULL;
  }

  if (It->ReadOnly) {
    F->Base.Flags |= TUI_WF_DISABLED;
  }

  if (It->Error) {
    F->Base.Flags |= TUI_WF_ERROR;
  }

  TuiSetHelp (&F->Base, It->Help);
  F->Base.Tag = It->Id;
  return F;
}

EFI_STATUS
EFIAPI
SetupUiShowPage (
  IN  SUI_CONTEXT  *C,
  IN  SUI_PAGE     *Page,
  IN  UINTN        RefreshMs,
  OUT SUI_ACTION   *Action
  )
{
  TUI_WIDGET  *Root;
  TUI_WIDGET  *Body;
  TUI_WIDGET  *List;
  TUI_WIDGET  *W;
  TUI_FIELD   *Focus;
  UINTN       I;
  CHAR16      *Title;
  UINTN       Len;

  ZeroMem (Action, sizeof (*Action));
  DropLastPage (C);
  C->Page = Page;
  C->Act  = Action;
  C->Done = FALSE;
  C->Fields = AllocateZeroPool ((Page->ItemCount + 1) * sizeof (TUI_FIELD *));
  if (C->Fields == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Root = TuiContainerNew (TuiDirColumn, 0);
  TuiSetHandler (Root, OnEvent, C);

  // Title line: "<formset title>" or "<formset title> - <form title>"
  Len   = StrLen (Page->Title != NULL ? Page->Title : L"") + StrLen (Page->FormTitle != NULL ? Page->FormTitle : L"") + 8;
  Title = AllocateZeroPool (Len * sizeof (CHAR16));
  if (Title != NULL) {
    StrCpyS (Title, Len, (Page->Title != NULL) ? Page->Title : L"");
    if ((Page->FormTitle != NULL) && (*Page->FormTitle != 0) && ((Page->Title == NULL) || (StrCmp (Page->Title, Page->FormTitle) != 0)) &&
        (Page->CanGoBack || (Page->TabCount == 0)))
    {
      StrCatS (Title, Len, L" - ");
      StrCatS (Title, Len, Page->FormTitle);
    }
  }

  TuiAppend (Root, TuiLabelNew ((Title != NULL) ? Title : L"", TuiRoleTitle));
  if (Title != NULL) {
    FreePool (Title);
  }

  if (Page->TabCount > 0) {
    W = TuiTabBarNew (Page->TabCount, Page->Tabs);
    TuiTabBarSetActive (W, Page->ActiveTab);
    TuiAppend (Root, W);
  }

  Body        = TuiContainerNew (TuiDirRow, 0);
  Body->PrefH = TUI_SIZE_FILL;
  TuiAppend (Root, Body);

  List         = TuiListNew ();
  List->PrefW  = TUI_SIZE_FILL;
  List->Weight = 2;
  List->Flags |= TUI_WF_FRAME;
  TuiAppend (Body, List);

  C->Help         = TuiTextViewNew (TuiRolePanel);
  C->Help->PrefW  = TUI_SIZE_FILL;
  C->Help->Flags |= TUI_WF_FRAME;
  TuiAppend (Body, C->Help);

  if ((Page->Status != NULL) && (*Page->Status != 0)) {
    TuiAppend (Root, TuiLabelNew (Page->Status, TuiRoleStatus));
  }

  TuiAppend (Root, TuiLabelNew (SetupStr (SetupStrKeyHelpTui), TuiRoleStatus));

  Focus       = NULL;
  C->MonCount = 0;
  for (I = 0; I < Page->ItemCount; I++) {
    if (Page->Items[I].Kind == SuiItemMonitor) {
      if (C->MonCount == 0) {
        MonitorAdd (C, List);
      }

      continue;
    }

    C->Fields[I] = MakeField (&Page->Items[I]);
    if (C->Fields[I] == NULL) {
      continue;
    }

    TuiAppend (List, &C->Fields[I]->Base);
    if ((Page->Items[I].Id == Page->FocusId) && TuiIsFocusable (&C->Fields[I]->Base)) {
      Focus = C->Fields[I];
    }
  }

  C->Screen.Root  = Root;
  C->Screen.Focus = NULL;
  TuiListSelect (&C->Screen, List, (Focus != NULL) ? &Focus->Base : NULL);
  if (C->Screen.Focus == NULL) {
    TuiSetText (C->Help, L"");
  }

  C->EngineRefreshMs = RefreshMs;
  C->SinceRefresh    = 0;
  TuiRun (&C->Screen, (C->MonCount > 0) ? C->Page->Monitor->IntervalMs : RefreshMs);
  C->MonCount = 0;             // the lines go with the page

  // Keep the page on screen (behind dialogs the engine may show while it
  // processes the action); it is released by the next page or on close.
  TuiSetHandler (Root, NULL, NULL);
  C->LastRoot = Root;
  C->Help     = NULL;
  FreePool (C->Fields);
  C->Fields = NULL;
  if (!C->Done) {
    Action->Type = SuiActExit;
  }

  return EFI_SUCCESS;
}

VOID
EFIAPI
SetupUiInvalidate (
  IN SUI_CONTEXT  *C
  )
{
  if (C != NULL) {
    TuiInvalidate (&C->Screen);
  }
}

UINTN
EFIAPI
SetupUiMessage (
  IN SUI_CONTEXT   *C,
  IN CONST CHAR16  *Title,
  IN CONST CHAR16  *Text,
  IN SUI_MSG_KIND  Kind
  )
{
  return TuiMessageBox (&C->Screen, Title, Text, (Kind == SuiMsgOk) ? TuiMsgOk : (Kind == SuiMsgYesNo) ? TuiMsgYesNo : TuiMsgYesNoCancel);
}

UINTN
EFIAPI
SetupUiMessageEx (
  IN SUI_CONTEXT   *C,
  IN CONST CHAR16  *Title,
  IN CONST CHAR16  *Text,
  IN SUI_MSG_KIND  Kind,
  IN CONST CHAR16  *YesLabel OPTIONAL,
  IN CONST CHAR16  *NoLabel OPTIONAL
  )
{
  CONST CHAR16  *Yes;
  CONST CHAR16  *No;
  UINTN         R;

  Yes = C->Screen.Str.Yes;
  No  = C->Screen.Str.No;
  if (YesLabel != NULL) {
    C->Screen.Str.Yes = YesLabel;
  }

  if (NoLabel != NULL) {
    C->Screen.Str.No = NoLabel;
  }

  R                 = SetupUiMessage (C, Title, Text, Kind);
  C->Screen.Str.Yes = Yes;
  C->Screen.Str.No  = No;
  return R;
}

BOOLEAN
EFIAPI
SetupUiPassword (
  IN  SUI_CONTEXT   *C,
  IN  CONST CHAR16  *Title,
  IN  UINTN         MinLen,
  IN  UINTN         MaxLen,
  OUT CHAR16        **Out
  )
{
  return TuiInputDialog (&C->Screen, Title, L"", MinLen, MaxLen, TRUE, Out);
}

typedef struct {
  SUI_CONTEXT     *C;
  CONST CHAR16    **Help;
  TUI_WIDGET      *HelpView;
  UINTN           Chosen;
  BOOLEAN         Ok;
} MENU_CTX;

STATIC
BOOLEAN
EFIAPI
OnMenu (
  IN TUI_WIDGET  *W,
  IN TUI_EVENT   *E,
  IN VOID        *Ctx
  )
{
  MENU_CTX  *M;

  M = (MENU_CTX *)Ctx;
  switch (E->Type) {
    case TuiEvtSelect:
      if ((M->Help != NULL) && (M->HelpView != NULL)) {
        TuiSetText (M->HelpView, (M->Help[E->Index] != NULL) ? M->Help[E->Index] : L"");
      }

      return TRUE;
    case TuiEvtActivate:
      M->Chosen       = (UINTN)E->Index;
      M->Ok           = TRUE;
      M->C->Screen.Quit = TRUE;
      return TRUE;
    case TuiEvtCancel:
      M->Ok             = FALSE;
      M->C->Screen.Quit = TRUE;
      return TRUE;
    default:
      return FALSE;
  }
}

BOOLEAN
EFIAPI
SetupUiMenu (
  IN     SUI_CONTEXT   *C,
  IN     CONST CHAR16  *Title,
  IN     UINTN         Count,
  IN     CONST CHAR16  **Items,
  IN     CONST CHAR16  **Help OPTIONAL,
  IN     CONST CHAR16  *Footer OPTIONAL,
  IN OUT UINTN         *Index
  )
{
  TUI_WIDGET  *Root;
  TUI_WIDGET  *Mid;
  TUI_WIDGET  *Menu;
  MENU_CTX    M;
  TUI_WIDGET  *Pad;

  DropLastPage (C);
  ZeroMem (&M, sizeof (M));
  M.C    = C;
  M.Help = Help;
  Root   = TuiContainerNew (TuiDirColumn, 0);
  TuiSetHandler (Root, OnMenu, &M);
  TuiAppend (Root, TuiLabelNew (Title, TuiRoleTitle));
  Pad        = TuiLabelNew (L"", TuiRoleNormal);
  Pad->PrefH = TUI_SIZE_FILL;
  TuiAppend (Root, Pad);
  Mid        = TuiContainerNew (TuiDirRow, 0);
  Mid->PrefH = (INT32)MIN (Count + 2, (UINTN)MAX (C->Screen.Rows - 8, 3));
  TuiAppend (Root, Mid);
  Pad        = TuiLabelNew (L"", TuiRoleNormal);
  Pad->PrefW = TUI_SIZE_FILL;
  TuiAppend (Mid, Pad);
  Menu         = TuiMenuNew (Count, Items, *Index);
  Menu->Flags |= TUI_WF_FRAME;
  Menu->PrefW  = TUI_SIZE_FILL;
  Menu->Weight = 3;
  TuiSetTitle (Menu, Title);
  TuiAppend (Mid, Menu);
  Pad        = TuiLabelNew (L"", TuiRoleNormal);
  Pad->PrefW = TUI_SIZE_FILL;
  TuiAppend (Mid, Pad);
  Pad        = TuiLabelNew (L"", TuiRoleNormal);
  Pad->PrefH = TUI_SIZE_FILL;
  TuiAppend (Root, Pad);
  if (Help != NULL) {
    // Only when there is something to say about the entries.
    M.HelpView        = TuiTextViewNew (TuiRolePanel);
    M.HelpView->PrefH = 3;
    TuiAppend (Root, M.HelpView);
  }

  TuiAppend (Root, TuiLabelNew ((Footer != NULL) ? Footer : L"\x2191\x2193:Select  Enter:Boot  ESC:Exit", TuiRoleStatus));
  if ((M.HelpView != NULL) && (*Index < Count) && (Help[*Index] != NULL)) {
    TuiSetText (M.HelpView, Help[*Index]);
  }

  C->Screen.Root  = Root;
  C->Screen.Focus = NULL;
  TuiSetFocus (&C->Screen, Menu);
  TuiRun (&C->Screen, 0);
  C->Screen.Root  = NULL;
  C->Screen.Focus = NULL;
  if (M.Ok) {
    *Index = M.Chosen;
  }

  TuiWidgetFree (Root);
  return M.Ok;
}
