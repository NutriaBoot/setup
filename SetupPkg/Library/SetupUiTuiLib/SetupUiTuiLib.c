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
#include <Library/PrintLib.h>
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

/** Text Count spaces wide (Width = display columns of Text), centred. */
STATIC
CHAR16 *
Centered (
  IN CONST CHAR16  *Text,
  IN INT32         Width
  )
{
  INT32   Pad;
  UINTN   Size;
  CHAR16  *Buf;
  INT32   I;

  Pad  = MAX (0, (Width - TuiStrWidth (Text)) / 2);
  Size = (StrLen (Text) + (UINTN)Pad + 1) * sizeof (CHAR16);
  Buf  = AllocateZeroPool (Size);
  if (Buf != NULL) {
    for (I = 0; I < Pad; I++) {
      Buf[I] = L' ';
    }

    StrCatS (Buf, Size / sizeof (CHAR16), Text);
  }

  return Buf;
}

/** A framed column box of Width x Height. */
STATIC
TUI_WIDGET *
Box (
  IN INT32  Width,
  IN INT32  Height
  )
{
  TUI_WIDGET  *B;

  B         = TuiContainerNew (TuiDirColumn, 0);
  B->Flags |= TUI_WF_FRAME;
  B->PrefW  = Width;
  B->PrefH  = Height;
  return B;
}

/** Black space around the boot menu box. */
STATIC
TUI_WIDGET *
Space (
  IN BOOLEAN  Wide
  )
{
  TUI_WIDGET  *W;

  W = TuiLabelNew (L"", TuiRolePanel);
  if (Wide) {
    W->PrefW = TUI_SIZE_FILL;
  } else {
    W->PrefH = TUI_SIZE_FILL;
  }

  return W;
}

/**
  Boot menu: one box in the middle of a black screen, as PC firmware does:
  the prompt, the devices (Enter Setup last, in angle brackets) and three
  lines on how to use it.
**/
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
  return SetupUiMenuEx (C, Title, Count, Items, NULL, Help, Footer, Index);
}

BOOLEAN
EFIAPI
SetupUiMenuEx (
  IN     SUI_CONTEXT   *C,
  IN     CONST CHAR16  *Title,
  IN     UINTN         Count,
  IN     CONST CHAR16  **Items,
  IN     CONST CHAR16  **Tags OPTIONAL,
  IN     CONST CHAR16  **Help OPTIONAL,
  IN     CONST CHAR16  *Footer OPTIONAL,
  IN OUT UINTN         *Index
  )
{
  TUI_WIDGET    *Root;
  TUI_WIDGET    *Mid;
  TUI_WIDGET    *Col;
  TUI_WIDGET    *B;
  TUI_WIDGET    *Menu;
  MENU_CTX      M;
  CONST CHAR16  *Lines[3];
  CHAR16        **Shown;
  CHAR16        *Text;
  CONST CHAR16  *Name;
  CONST CHAR16  *Tag;
  UINT8         Saved[TuiRoleMax];
  INT32         Inner;
  INT32         ListH;
  UINTN         I;
  UINTN         Size;

  DropLastPage (C);
  ZeroMem (&M, sizeof (M));
  M.C      = C;
  M.Help   = Help;
  Lines[0] = SetupStr (SetupStrBootMenuHelpMove);
  Lines[1] = SetupStr (SetupStrBootMenuHelpEnter);
  Lines[2] = SetupStr (SetupStrBootMenuHelpEsc);

  // Entries indented by one column; Enter Setup as <Enter Setup>.
  Shown = AllocateZeroPool ((Count + 1) * sizeof (CHAR16 *));
  if (Shown == NULL) {
    return FALSE;
  }

  Inner = TuiStrWidth (SetupStr (SetupStrBootMenuPrompt));
  for (I = 0; I < Count; I++) {
    Name = Items[I];
    Tag  = ((Tags != NULL) && (Tags[I] != NULL) && (*Tags[I] != 0)) ? Tags[I] : NULL;
    if ((Tag != NULL) && (StrnCmp (Name, L"UEFI ", 5) == 0)) {
      Name += 5;        // "HDD: QEMU HARDDISK", not "HDD: UEFI QEMU HARDDISK"
    }

    Size     = (StrLen (Name) + ((Tag != NULL) ? StrLen (Tag) : 0) + 6) * sizeof (CHAR16);
    Shown[I] = AllocateZeroPool (Size);
    if (Shown[I] != NULL) {
      if (Tag != NULL) {
        UnicodeSPrint (Shown[I], Size, L" %s: %s", Tag, Name);
      } else {
        UnicodeSPrint (Shown[I], Size, (StrCmp (Name, SetupStr (SetupStrEnterSetup)) == 0) ? L" <%s>" : L" %s", Name);
      }

      Inner = MAX (Inner, TuiStrWidth (Shown[I]) + 1);
    }
  }

  for (I = 0; I < ARRAY_SIZE (Lines); I++) {
    Inner = MAX (Inner, TuiStrWidth (Lines[I]));
  }

  Inner = MIN (MAX (Inner + 2, 40), C->Screen.Cols - 6);
  ListH = (INT32)MIN (Count, (UINTN)MAX (C->Screen.Rows - 14, 3));

  // This screen's colours: white on blue in the box, black around it.
  CopyMem (Saved, C->Screen.Theme.Attr, sizeof (Saved));
  C->Screen.Theme.Attr[TuiRoleNormal] = EFI_TEXT_ATTR (EFI_WHITE, EFI_BLUE);
  C->Screen.Theme.Attr[TuiRoleFocus]  = EFI_TEXT_ATTR (EFI_BLUE, EFI_LIGHTGRAY);
  C->Screen.Theme.Attr[TuiRoleBorder] = EFI_TEXT_ATTR (EFI_WHITE, EFI_BLUE);
  C->Screen.Theme.Attr[TuiRolePanel]  = EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK);

  Root = TuiContainerNew (TuiDirColumn, 0);
  TuiSetHandler (Root, OnMenu, &M);
  TuiAppend (Root, Space (FALSE));
  Mid        = TuiContainerNew (TuiDirRow, 0);
  Mid->PrefH = 3 + (ListH + 2) + 5;
  TuiAppend (Root, Mid);
  TuiAppend (Root, Space (FALSE));
  TuiAppend (Mid, Space (TRUE));
  Col        = TuiContainerNew (TuiDirColumn, 0);
  Col->PrefW = Inner + 2;
  TuiAppend (Mid, Col);
  TuiAppend (Mid, Space (TRUE));

  B    = Box (Inner + 2, 3);
  Text = Centered (SetupStr (SetupStrBootMenuPrompt), Inner);
  TuiAppend (B, TuiLabelNew ((Text != NULL) ? Text : L"", TuiRoleNormal));
  TuiAppend (Col, B);
  if (Text != NULL) {
    FreePool (Text);
  }

  Menu         = TuiMenuNew (Count, (CONST CHAR16 **)Shown, *Index);
  Menu->Flags |= TUI_WF_FRAME;
  Menu->PrefW  = Inner + 2;
  Menu->PrefH  = ListH + 2;
  TuiAppend (Col, Menu);

  B = Box (Inner + 2, 5);
  for (I = 0; I < ARRAY_SIZE (Lines); I++) {
    Text = Centered (Lines[I], Inner);
    TuiAppend (B, TuiLabelNew ((Text != NULL) ? Text : L"", TuiRoleNormal));
    if (Text != NULL) {
      FreePool (Text);
    }
  }

  TuiAppend (Col, B);

  C->Screen.Root  = Root;
  C->Screen.Focus = NULL;
  TuiSetFocus (&C->Screen, Menu);
  TuiInvalidate (&C->Screen);
  TuiRun (&C->Screen, 0);
  C->Screen.Root  = NULL;
  C->Screen.Focus = NULL;
  if (M.Ok) {
    *Index = M.Chosen;
  }

  TuiWidgetFree (Root);
  CopyMem (C->Screen.Theme.Attr, Saved, sizeof (Saved));
  TuiInvalidate (&C->Screen);
  for (I = 0; I < Count; I++) {
    if (Shown[I] != NULL) {
      FreePool (Shown[I]);
    }
  }

  FreePool (Shown);
  return M.Ok;
}
