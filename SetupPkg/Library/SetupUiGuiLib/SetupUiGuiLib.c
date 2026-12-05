/** @file
  SetupUiLib for tablet builds: Surface-like touch UI on GuiPkg.

  Layout: navigation sidebar (top-level categories + Defaults / Save & Exit /
  Exit), content area with a header (Back, title), large setting rows and a
  help line. Everything works with touch only; an external keyboard works
  too. Text entry uses the on-screen input panel when one is installed.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/SetupUiLib.h>
#include <Library/UefiLib.h>
#include <Guid/SetupPkgGuids.h>
#include <Library/SetupLangLib.h>
#include <Library/GuiLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/PcdLib.h>

#define TAG_TAB       0x10000
#define TAG_BACK      0x20001
#define TAG_DEFAULTS  0x20002
#define TAG_SAVEEXIT  0x20003
#define TAG_EXIT      0x20004
#define TAG_ITEM      0x30000

#define MON_TILE_MIN_W  212
#define MON_TILE_H      128
#define MON_GAP         12
#define MON_PAD         20
#define MON_HISTORY     60
#define MON_MAX_TILES   32

///
/// One monitor reading: label, value and a graph of recent levels.
/// The label is Base.Text (also what the layout log lists).
///
typedef struct {
  GUI_WIDGET    Base;
  CHAR16        Value[40];
  BOOLEAN       Gauge;
  UINT16        Level;
  UINT8         State;
  UINTN         HistoryCount;
  UINT16        History[MON_HISTORY];
} MON_TILE;

struct _SUI_CONTEXT {
  GUI_SCREEN    Screen;
  SUI_PAGE      *Page;
  SUI_ACTION    *Act;
  GUI_ROW       **Rows;
  GUI_WIDGET    *Help;
  CHAR16        *StrValue;
  UINTN         *Order;
  BOOLEAN       Done;
  BOOLEAN       Building;     ///< page being built: its initial focus shows no help
  CHAR16        *AppTitle;    ///< sidebar title, kept when a tab's own formset title would repeat the tab
  GUI_WIDGET    *LastRoot;
  // Live monitor of the page (SuiItemMonitor)
  MON_TILE      *Tiles[MON_MAX_TILES];
  UINTN         TileCount;
  UINTN         EngineRefreshMs;   ///< engine refresh interval (0 = none)
  UINTN         SinceRefresh;      ///< monitor ticks counted towards it
};

//
// ---------------------------------------------------------------- monitor
//
STATIC
GUI_COLOR
Blend (
  IN GUI_COLOR  Fg,
  IN GUI_COLOR  Bg,
  IN UINT32     Alpha     ///< 0..255 of Fg
  )
{
  UINT32  R;
  UINT32  G;
  UINT32  B;

  R = (((Fg >> 16) & 0xFF) * Alpha + ((Bg >> 16) & 0xFF) * (255 - Alpha)) / 255;
  G = (((Fg >> 8) & 0xFF) * Alpha + ((Bg >> 8) & 0xFF) * (255 - Alpha)) / 255;
  B = ((Fg & 0xFF) * Alpha + (Bg & 0xFF) * (255 - Alpha)) / 255;
  return GUI_RGB (R, G, B);
}

STATIC
GUI_COLOR
StateColor (
  IN GUI_SCREEN  *S,
  IN UINT8       State
  )
{
  switch (State) {
    case SetupMonitorCritical:
      return S->Theme.Color[GuiColError];
    case SetupMonitorWarn:
      return GUI_RGB (0xB4, 0x5F, 0x06);      // amber, readable on the row colour
    default:
      return S->Theme.Color[GuiColAccent];
  }
}

STATIC
VOID
TilePaint (
  IN GUI_WIDGET  *W,
  IN GUI_SCREEN  *S
  )
{
  MON_TILE   *T;
  GUI_RECT   R;
  GUI_RECT   G;
  GUI_COLOR  Row;
  GUI_COLOR  Line;
  GUI_COLOR  Fill;
  INT32      X;
  INT32      Y;
  INT32      H;
  INT32      Prev;
  UINTN      N;
  UINTN      I;
  UINT32     L;

  T   = (MON_TILE *)W;
  R   = W->Rect;
  Row = S->Theme.Color[GuiColRow];
  GuiFillRoundRect (S, R, S->Theme.Radius, Row);
  GuiDrawText (S, R.X + 16, R.Y + 12, R.W - 32, GuiFontSmall, (W->Text != NULL) ? W->Text : L"", S->Theme.Color[GuiColTextDim]);
  GuiDrawText (
    S,
    R.X + 16,
    R.Y + 14 + GuiTextHeight (GuiFontSmall),
    R.W - 32,
    GuiFontLarge,
    T->Value,
    (T->State == SetupMonitorOk) ? S->Theme.Color[GuiColText] : StateColor (S, T->State)
    );
  if (!T->Gauge || (T->HistoryCount == 0)) {
    return;
  }

  // Graph of the recent levels: newest at the right edge, one sample per
  // 4 px, filled below a 2 px line (like a task manager's resource view).
  G.X  = R.X + 16;
  G.W  = R.W - 32;
  G.H  = 36;
  G.Y  = R.Y + R.H - G.H - 14;
  Line = StateColor (S, T->State);
  Fill = Blend (Line, Row, 48);
  GuiFillRect (S, (GUI_RECT) { G.X, G.Y + G.H, G.W, 1 }, S->Theme.Color[GuiColDivider]);
  N    = MIN (T->HistoryCount, (UINTN)(G.W / 4) + 1);
  Prev = -1;
  for (I = 0; I < N; I++) {
    L = T->History[T->HistoryCount - 1 - I];
    H = (INT32)((L * (UINT32)G.H + SETUP_MONITOR_LEVEL_MAX / 2) / SETUP_MONITOR_LEVEL_MAX);
    H = MAX (H, 1);
    X = G.X + G.W - (INT32)I * 4 - 4;
    if (X < G.X) {
      break;
    }

    Y = G.Y + G.H - H;
    GuiFillRect (S, (GUI_RECT) { X, Y, 4, H }, Fill);
    GuiFillRect (S, (GUI_RECT) { X, Y - 1, 4, 2 }, Line);
    if ((Prev >= 0) && (Prev != Y)) {
      // join the steps so the line reads as one trace
      GuiFillRect (S, (GUI_RECT) { X + 3, MIN (Prev, Y) - 1, 2, ABS (Prev - Y) + 2 }, Line);
    }

    Prev = Y;
  }
}

STATIC CONST GUI_WIDGET_CLASS  mTileClass = {
  "MonTile", sizeof (MON_TILE), NULL, NULL, TilePaint, NULL, NULL
};

/** Columns for a grid of Count tiles in Width pixels. */
STATIC
INT32
GridColumns (
  IN INT32  Width,
  IN UINTN  Count
  )
{
  INT32  Cols;

  Cols = (Width - 2 * MON_PAD + MON_GAP) / (MON_TILE_MIN_W + MON_GAP);
  Cols = MAX (Cols, 1);
  return MIN (Cols, (INT32)MAX (Count, 1));
}

STATIC
VOID
GridMeasure (
  IN  GUI_WIDGET  *W,
  IN  GUI_SCREEN  *S,
  OUT INT32       *PrefW,
  OUT INT32       *PrefH
  )
{
  GUI_WIDGET  *C;
  UINTN       N;
  INT32       Width;
  INT32       Rows;
  INT32       Cols;

  N = 0;
  for (C = W->Child; C != NULL; C = C->Next) {
    N++;
  }

  // Width of the last layout; before the first one, the content area.
  Width  = (W->Rect.W > 0) ? W->Rect.W : S->W - S->Theme.SidebarWidth;
  Cols   = GridColumns (Width, N);
  Rows   = ((INT32)N + Cols - 1) / Cols;
  *PrefW = Width;
  *PrefH = (N == 0) ? 0 : 12 + Rows * MON_TILE_H + (Rows - 1) * MON_GAP + 16;
}

STATIC
VOID
GridLayout (
  IN GUI_WIDGET  *W,
  IN GUI_SCREEN  *S
  )
{
  GUI_WIDGET  *C;
  UINTN       N;
  UINTN       I;
  INT32       Cols;
  INT32       Tw;

  N = 0;
  for (C = W->Child; C != NULL; C = C->Next) {
    N++;
  }

  Cols = GridColumns (W->Rect.W, N);
  Tw   = (W->Rect.W - 2 * MON_PAD - (Cols - 1) * MON_GAP) / Cols;
  I    = 0;
  for (C = W->Child; C != NULL; C = C->Next, I++) {
    GuiLayoutTree (
      C,
      S,
      (GUI_RECT) {
      W->Rect.X + MON_PAD + (INT32)(I % Cols) * (Tw + MON_GAP),
      W->Rect.Y + 12 + (INT32)(I / Cols) * (MON_TILE_H + MON_GAP),
      Tw,
      MON_TILE_H
    }
      );
  }
}

STATIC
VOID
GridPaint (
  IN GUI_WIDGET  *W,
  IN GUI_SCREEN  *S
  )
{
  GUI_WIDGET  *C;

  for (C = W->Child; C != NULL; C = C->Next) {
    GuiPaintTree (C, S);
  }
}

STATIC CONST GUI_WIDGET_CLASS  mGridClass = {
  "MonGrid", sizeof (GUI_WIDGET), GridMeasure, GridLayout, GridPaint, NULL, NULL
};

/** Copy a sample into the tiles (same order as when they were made). */
STATIC
VOID
MonitorUpdate (
  IN SUI_CONTEXT               *C,
  IN UINTN                     Count,
  IN CONST SETUP_MONITOR_ITEM  *Items
  )
{
  UINTN     I;
  MON_TILE  *T;
  UINTN     H;

  for (I = 0; I < MIN (Count, C->TileCount); I++) {
    T = C->Tiles[I];
    StrnCpyS (T->Value, ARRAY_SIZE (T->Value), (Items[I].Value != NULL) ? Items[I].Value : L"", ARRAY_SIZE (T->Value) - 1);
    if ((T->Base.Text == NULL) || ((Items[I].Label != NULL) && (StrCmp (T->Base.Text, Items[I].Label) != 0))) {
      GuiSetText (&T->Base, (Items[I].Label != NULL) ? Items[I].Label : L"");
    }

    T->Gauge = Items[I].Gauge;
    T->Level = Items[I].Level;
    T->State = Items[I].State;
    H        = (Items[I].History != NULL) ? MIN (Items[I].HistoryCount, MON_HISTORY) : 0;
    if (H > 0) {
      CopyMem (T->History, &Items[I].History[Items[I].HistoryCount - H], H * sizeof (UINT16));
    }

    T->HistoryCount = H;
  }
}

/** Grid of tiles for the page's monitor (NULL when it reports nothing). */
STATIC
GUI_WIDGET *
MonitorNew (
  IN SUI_CONTEXT  *C
  )
{
  GUI_WIDGET                *Grid;
  MON_TILE                  *T;
  UINTN                     Count;
  CONST SETUP_MONITOR_ITEM  *Items;
  UINTN                     I;

  C->TileCount = 0;
  if ((C->Page->Monitor == NULL) ||
      EFI_ERROR (C->Page->Monitor->Sample (C->Page->Monitor, &Count, &Items)) || (Count == 0))
  {
    return NULL;
  }

  Grid = GuiWidgetNew (&mGridClass);
  if (Grid == NULL) {
    return NULL;
  }

  for (I = 0; I < MIN (Count, MON_MAX_TILES); I++) {
    T = (MON_TILE *)GuiWidgetNew (&mTileClass);
    if (T == NULL) {
      break;
    }

    T->Base.Flags        |= GUI_WF_LOG;
    C->Tiles[C->TileCount++] = T;
    GuiAppend (Grid, &T->Base);
  }

  MonitorUpdate (C, Count, Items);
  return Grid;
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
  C->Screen.Str.Up         = L"\x25B2";
  C->Screen.Str.Down       = L"\x25BC";
}

STATIC
VOID
DropLastPage (
  IN SUI_CONTEXT  *C
  )
{
  if (C->LastRoot != NULL) {
    C->Screen.Root    = NULL;
    C->Screen.Focus   = NULL;
    C->Screen.Pressed = NULL;
    GuiWidgetFree (C->LastRoot);
    C->LastRoot = NULL;
  }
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

  Status = GuiScreenInit (&C->Screen, PcdGet32 (PcdGuiRotation));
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
  GuiScreenFini (&Ctx->Screen);
  if (Ctx->StrValue != NULL) {
    ZeroMem (Ctx->StrValue, StrSize (Ctx->StrValue));
    FreePool (Ctx->StrValue);
  }

  if (Ctx->Order != NULL) {
    FreePool (Ctx->Order);
  }

  if (Ctx->AppTitle != NULL) {
    FreePool (Ctx->AppTitle);
  }

  FreePool (Ctx);
}

VOID
EFIAPI
SetupUiInvalidate (
  IN SUI_CONTEXT  *C
  )
{
  if (C != NULL) {
    GuiInvalidate (&C->Screen);
  }
}

STATIC
SUI_ITEM *
ItemOf (
  IN SUI_CONTEXT  *C,
  IN GUI_WIDGET   *W
  )
{
  UINTN  I;

  if ((W == NULL) || (W->Tag < TAG_ITEM) || (C->Rows == NULL)) {
    return NULL;
  }

  I = W->Tag - TAG_ITEM;
  if ((I >= C->Page->ItemCount) || (&C->Rows[I]->Base != W)) {
    return NULL;
  }

  return &C->Page->Items[I];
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
  IN GUI_WIDGET  *W,
  IN GUI_EVENT   *E,
  IN VOID        *Ctx
  )
{
  SUI_CONTEXT  *C;
  SUI_ITEM     *It;
  GUI_ROW      *R;
  UINTN        I;

  C = (SUI_CONTEXT *)Ctx;
  switch (E->Type) {
    case GuiEvtFocus:
      It = ItemOf (C, E->Source);
      if (C->Help != NULL) {
        // Help belongs to the item the user went to, not to the one a page
        // happens to start on. A row with a note already shows its reason.
        GuiSetText (C->Help, (!C->Building && It != NULL && It->Help != NULL && !It->Error) ? It->Help : L"");
      }

      return TRUE;

    case GuiEvtActivate:
      switch (E->Source->Tag) {
        case TAG_BACK:
          Finish (C, SuiActBack, 0);
          return TRUE;
        case TAG_DEFAULTS:
          Finish (C, SuiActDefault, 0);
          return TRUE;
        case TAG_SAVEEXIT:
          Finish (C, SuiActSaveExit, 0);
          return TRUE;
        case TAG_EXIT:
          Finish (C, SuiActExit, 0);
          return TRUE;
        default:
          break;
      }

      if ((E->Source->Tag >= TAG_TAB) && (E->Source->Tag < TAG_TAB + 0x1000)) {
        C->Act->Tab = E->Source->Tag - TAG_TAB;
        Finish (C, SuiActTab, 0);
        return TRUE;
      }

      It = ItemOf (C, E->Source);
      if (It == NULL) {
        return FALSE;
      }

      if (It->ReadOnly && (It->Kind != SuiItemGoto) && (It->Kind != SuiItemUnsupported)) {
        return TRUE;
      }

      if ((It->Kind == SuiItemGoto) || (It->Kind == SuiItemAction) || (It->Kind == SuiItemPassword) ||
          (It->Kind == SuiItemUnsupported))
      {
        Finish (C, SuiActActivate, It->Id);
        return TRUE;
      }

      return FALSE;     // the row edits itself (dialogs), then reports a change

    case GuiEvtChange:
      It = ItemOf (C, E->Source);
      if (It == NULL) {
        return FALSE;
      }

      R                = (GUI_ROW *)E->Source;
      C->Act->Bool     = R->Bool;
      C->Act->OptIndex = R->ChoiceIndex;
      C->Act->Num      = R->Num;
      CopyMem (C->Act->Date, R->Date, sizeof (C->Act->Date));
      if ((It->Kind == SuiItemString) && (R->Str != NULL)) {
        if (C->StrValue != NULL) {
          ZeroMem (C->StrValue, StrSize (C->StrValue));
          FreePool (C->StrValue);
        }

        C->StrValue = AllocateCopyPool (StrSize (R->Str), R->Str);
        C->Act->Str = C->StrValue;
      }

      if ((It->Kind == SuiItemOrdered) && (R->Order != NULL) && (It->Order != NULL)) {
        if (C->Order != NULL) {
          FreePool (C->Order);
        }

        C->Order = AllocateZeroPool ((It->OptCount + 1) * sizeof (UINTN));
        for (I = 0; C->Order != NULL && I < It->OptCount; I++) {
          C->Order[I] = It->Order[R->Order[I]];
        }

        C->Act->Order = C->Order;
      }

      Finish (C, SuiActChange, It->Id);
      return TRUE;

    case GuiEvtTimer:
      if (C->TileCount > 0) {
        // Monitor tick: new readings in place; the engine's own refresh
        // (questions with a refresh interval) when its time has come.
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

    case GuiEvtCancel:
      Finish (C, SuiActBack, 0);
      return TRUE;

    case GuiEvtKey:
      if ((C->Page->TabCount > 0) && (GuiKeyIs (&E->Key, SCAN_LEFT, 0) || GuiKeyIs (&E->Key, SCAN_RIGHT, 0))) {
        C->Act->Tab = (E->Key.Key.ScanCode == SCAN_LEFT) ?
                      (C->Page->ActiveTab + C->Page->TabCount - 1) % C->Page->TabCount :
                      (C->Page->ActiveTab + 1) % C->Page->TabCount;
        Finish (C, SuiActTab, 0);
        return TRUE;
      }

      if (GuiKeyIs (&E->Key, SCAN_F9, 0)) {
        Finish (C, SuiActDefault, 0);
        return TRUE;
      }

      if (GuiKeyIs (&E->Key, SCAN_F10, 0)) {
        Finish (C, SuiActSaveExit, 0);
        return TRUE;
      }

      return FALSE;

    default:
      return FALSE;
  }
}

STATIC
GUI_ROW *
MakeRow (
  IN SUI_ITEM  *It
  )
{
  GUI_ROW       *R;
  CONST CHAR16  **Items;
  UINTN         I;

  R = NULL;
  switch (It->Kind) {
    case SuiItemSubtitle:
      R = GuiRowNew (GuiRowHeading, It->Prompt);
      break;
    case SuiItemText:
      R = GuiRowNew (GuiRowLabel, It->Prompt);
      if (R != NULL) {
        GuiRowSetValueText (R, It->Value);
        R->Base.Flags &= ~GUI_WF_FOCUSABLE;
      }

      break;
    case SuiItemToggle:
      R = GuiRowNew (GuiRowToggle, It->Prompt);
      if (R != NULL) {
        R->Bool = It->Bool;
      }

      break;
    case SuiItemChoice:
      R = GuiRowNew (GuiRowChoice, It->Prompt);
      if (R != NULL) {
        GuiRowSetChoices (R, It->OptCount, It->Opts);
        R->ChoiceIndex = It->OptIndex;
        if ((It->OptIndex >= It->OptCount) && (It->Value != NULL)) {
          GuiRowSetValueText (R, It->Value);
        }
      }

      break;
    case SuiItemNumeric:
      R = GuiRowNew (GuiRowNumeric, It->Prompt);
      if (R != NULL) {
        R->Num  = It->Num;
        R->Min  = It->Min;
        R->Max  = It->Max;
        R->Step = It->Step;
        R->Hex  = It->Hex;
      }

      break;
    case SuiItemString:
      R = GuiRowNew (GuiRowText, It->Prompt);
      if (R != NULL) {
        GuiRowSetStr (R, It->Str);
        R->MinLen = It->MinLen;
        R->MaxLen = It->MaxLen;
      }

      break;
    case SuiItemPassword:
      R = GuiRowNew (GuiRowPassword, It->Prompt);
      break;
    case SuiItemOrdered:
      R = GuiRowNew (GuiRowOrdered, It->Prompt);
      Items = AllocateZeroPool ((It->OptCount + 1) * sizeof (CHAR16 *));
      if ((R != NULL) && (Items != NULL)) {
        for (I = 0; I < It->OptCount; I++) {
          Items[I] = It->Opts[It->Order[I]];
        }

        GuiRowSetChoices (R, It->OptCount, Items);
      }

      if (Items != NULL) {
        FreePool ((VOID *)Items);
      }

      break;
    case SuiItemDate:
    case SuiItemTime:
      R = GuiRowNew ((It->Kind == SuiItemDate) ? GuiRowDate : GuiRowTime, It->Prompt);
      if (R != NULL) {
        CopyMem (R->Date, It->Date, sizeof (R->Date));
      }

      break;
    case SuiItemGoto:
      R = GuiRowNew (GuiRowLink, It->Prompt);
      break;
    case SuiItemAction:
      R = GuiRowNew (GuiRowAction, It->Prompt);
      break;
    default:
      R = GuiRowNew (GuiRowLabel, It->Prompt);
      if (R != NULL) {
        GuiRowSetValueText (R, (It->Value != NULL) ? It->Value : L"?");
      }

      break;
  }

  if (R == NULL) {
    return NULL;
  }

  if (It->ReadOnly) {
    R->Base.Flags |= GUI_WF_DISABLED;
  }

  if (It->Error) {
    R->Note = It->Help;              // the engine's reason, shown on the row itself
  }

  R->Base.Tag = TAG_ITEM + It->Id;
  return R;
}

STATIC
GUI_WIDGET *
SideButton (
  IN GUI_WIDGET    *Side,
  IN CONST CHAR16  *Text,
  IN UINTN         Tag,
  IN BOOLEAN       Selected
  )
{
  GUI_WIDGET  *B;

  B        = GuiButtonNew (Text, GuiButtonSidebar);
  B->PrefH = 60;
  B->Tag   = Tag;
  if (Selected) {
    B->Flags |= GUI_WF_SELECTED;
  }

  GuiAppend (Side, B);
  return B;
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
  GUI_SCREEN  *S;
  GUI_WIDGET  *Root;
  GUI_WIDGET  *Side;
  GUI_WIDGET  *Content;
  GUI_WIDGET  *Header;
  GUI_WIDGET  *List;
  GUI_WIDGET  *W;
  GUI_ROW     *Focus;
  UINTN       I;
  CONST CHAR16 *Title;

  ZeroMem (Action, sizeof (*Action));
  DropLastPage (C);
  S       = &C->Screen;
  C->Page = Page;
  C->Act  = Action;
  C->Done = FALSE;
  C->Rows = AllocateZeroPool ((Page->ItemCount + 1) * sizeof (GUI_ROW *));
  if (C->Rows == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Root = GuiContainerNew (GuiDirRow, 0, 0, 0);
  GuiSetHandler (Root, OnEvent, C);

  // Sidebar
  Side        = GuiContainerNew (GuiDirColumn, 0, 0, S->Theme.Color[GuiColSidebar]);
  Side->PrefW = S->Theme.SidebarWidth;
  GuiAppend (Root, Side);
  // Product title. A tab that is a formset of its own carries that formset's
  // title, which only repeats the tab: keep the title seen before instead.
  if ((Page->Title != NULL) && (*Page->Title != 0) &&
      !((Page->TabCount > 0) && (Page->ActiveTab < Page->TabCount) && (Page->Tabs[Page->ActiveTab] != NULL) &&
        (StrCmp (Page->Title, Page->Tabs[Page->ActiveTab]) == 0)))
  {
    if ((C->AppTitle == NULL) || (StrCmp (C->AppTitle, Page->Title) != 0)) {
      if (C->AppTitle != NULL) {
        FreePool (C->AppTitle);
      }

      C->AppTitle = AllocateCopyPool (StrSize (Page->Title), Page->Title);
    }
  }

  W           = GuiLabelNew ((C->AppTitle != NULL) ? C->AppTitle : L"", GuiLabelNormal);
  W->PrefH    = 96;
  W->UserData = (VOID *)(UINTN)S->Theme.Color[GuiColSidebarText];
  {
    GUI_WIDGET  *Pad = GuiContainerNew (GuiDirRow, 0, 0, 0);
    Pad->PrefH = 96;
    GuiAppend (Pad, GuiSpacerNew (28, 0));
    W->PrefW = GUI_SIZE_FILL;
    GuiAppend (Pad, W);
    GuiAppend (Side, Pad);
  }

  for (I = 0; I < Page->TabCount; I++) {
    SideButton (Side, Page->Tabs[I], TAG_TAB + I, (BOOLEAN)(I == Page->ActiveTab));
  }

  W        = GuiSpacerNew (0, GUI_SIZE_FILL);
  GuiAppend (Side, W);
  if (!Page->ExitInTabs) {
    // Only when no tab (the front end's Save & Exit page) already offers them.
    SideButton (Side, SetupStr (SetupStrDefaults), TAG_DEFAULTS, FALSE);
    SideButton (Side, SetupStr (SetupStrExit), TAG_EXIT, FALSE);   // asks to save when modified
  }

  GuiAppend (Side, GuiSpacerNew (0, 16));

  // Content
  Content        = GuiContainerNew (GuiDirColumn, 0, 0, 0);
  Content->PrefW = GUI_SIZE_FILL;
  GuiAppend (Root, Content);
  Header        = GuiContainerNew (GuiDirRow, 8, 0, 0);
  Header->PrefH = 96;
  GuiAppend (Header, GuiSpacerNew (12, 0));
  if (Page->CanGoBack) {
    W        = GuiButtonNew (L"\x2190", GuiButtonBack);    // drawn arrow, aligned with the item text
    W->PrefW = 48;
    W->PrefH = 64;
    W->Tag   = TAG_BACK;
    GuiAppend (Header, W);
  } else {
    GuiAppend (Header, GuiSpacerNew (8, 0));
  }

  Title = ((Page->FormTitle != NULL) && (*Page->FormTitle != 0)) ? Page->FormTitle :
          ((Page->TabCount > 0) ? Page->Tabs[Page->ActiveTab] : Page->Title);
  W        = GuiLabelNew ((Title != NULL) ? Title : L"", GuiLabelTitle);
  W->PrefW = GUI_SIZE_FILL;
  GuiAppend (Header, W);
  if ((Page->Status != NULL) && (*Page->Status != 0)) {
    W        = GuiLabelNew (Page->Status, GuiLabelDim);
    W->PrefW = GuiTextWidth (GuiFontNormal, Page->Status) + 24;
    GuiAppend (Header, W);
  } else if (Page->Modified) {
    W        = GuiLabelNew (SetupStr (SetupStrModifiedMark), GuiLabelDim);
    W->PrefW = GuiTextWidth (GuiFontNormal, SetupStr (SetupStrModifiedMark)) + 24;
    GuiAppend (Header, W);
  }

  GuiAppend (Content, Header);
  List        = GuiListNew ();
  List->PrefH = GUI_SIZE_FILL;
  GuiAppend (Content, List);
  C->Help        = GuiLabelNew (L"", GuiLabelSmall);
  C->Help->PrefH = 56;
  {
    GUI_WIDGET  *Pad = GuiContainerNew (GuiDirRow, 0, 0, 0);
    Pad->PrefH = 56;
    GuiAppend (Pad, GuiSpacerNew (20, 0));
    C->Help->PrefW = GUI_SIZE_FILL;
    GuiAppend (Pad, C->Help);
    GuiAppend (Pad, GuiSpacerNew (20, 0));
    GuiAppend (Content, Pad);
  }

  Focus        = NULL;
  C->TileCount = 0;
  for (I = 0; I < Page->ItemCount; I++) {
    if (Page->Items[I].Kind == SuiItemMonitor) {
      if (C->TileCount == 0) {
        W = MonitorNew (C);
        if (W != NULL) {
          GuiAppend (List, W);
        }
      }

      continue;
    }

    C->Rows[I] = MakeRow (&Page->Items[I]);
    if (C->Rows[I] == NULL) {
      continue;
    }

    GuiAppend (List, &C->Rows[I]->Base);
    if ((Page->Items[I].Id == Page->FocusId) && GuiIsFocusable (&C->Rows[I]->Base)) {
      Focus = C->Rows[I];
    }
  }

  S->Root  = Root;
  S->Focus = NULL;
  // Keyboard focus starts in the content (first item when the engine names
  // none); a page without items starts on the sidebar.
  C->Building = TRUE;
  GuiListSelect (S, List, (Focus != NULL) ? &Focus->Base : NULL);
  C->Building = FALSE;
  if (Focus == NULL) {
    // A fresh page starts at its top (headings, monitor), not scrolled to
    // the first item; the first key brings the selection into view.
    ((GUI_LIST *)List)->Reveal = FALSE;
    ((GUI_LIST *)List)->Scroll = 0;
  }

  C->EngineRefreshMs = RefreshMs;
  C->SinceRefresh    = 0;
  GuiRun (S, (C->TileCount > 0) ? C->Page->Monitor->IntervalMs : RefreshMs);
  C->TileCount = 0;            // the tiles go with the page

  // Keep the page as background for engine dialogs.
  GuiSetHandler (Root, NULL, NULL);
  C->LastRoot = Root;
  C->Help     = NULL;
  FreePool (C->Rows);
  C->Rows = NULL;
  if (!C->Done) {
    Action->Type = SuiActExit;
  }

  return EFI_SUCCESS;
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
  return GuiMessageBox (&C->Screen, Title, Text, (Kind == SuiMsgOk) ? GuiMsgOk : (Kind == SuiMsgYesNo) ? GuiMsgYesNo : GuiMsgYesNoCancel);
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
  return GuiInputDialog (&C->Screen, Title, L"", MinLen, MaxLen, TRUE, Out);
}

typedef struct {
  SUI_CONTEXT    *C;
  UINTN          Chosen;
  BOOLEAN        Ok;
} MENU_CTX;

STATIC
BOOLEAN
EFIAPI
OnMenu (
  IN GUI_WIDGET  *W,
  IN GUI_EVENT   *E,
  IN VOID        *Ctx
  )
{
  MENU_CTX  *M;

  M = (MENU_CTX *)Ctx;
  if (E->Type == GuiEvtActivate) {
    if (E->Source->Tag == TAG_EXIT) {
      M->Ok = FALSE;
    } else {
      M->Chosen = E->Source->Tag - TAG_ITEM;
      M->Ok     = TRUE;
    }

    M->C->Screen.Quit = TRUE;
    return TRUE;
  }

  if (E->Type == GuiEvtCancel) {
    M->Ok             = FALSE;
    M->C->Screen.Quit = TRUE;
    return TRUE;
  }

  return FALSE;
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
  return SetupUiMenuEx (C, Title, Count, Items, NULL, Help, Footer, Index);
}

/** The GUI shows each option by its own name; device tags are not shown. */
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
  GUI_SCREEN  *S;
  GUI_WIDGET  *Root;
  GUI_WIDGET  *Col;
  GUI_WIDGET  *List;
  GUI_WIDGET  *W;
  GUI_ROW     *R;
  GUI_ROW     *Sel;
  MENU_CTX    M;
  UINTN       I;

  DropLastPage (C);
  S = &C->Screen;
  ZeroMem (&M, sizeof (M));
  M.C  = C;
  Root = GuiContainerNew (GuiDirRow, 0, 0, 0);
  GuiSetHandler (Root, OnMenu, &M);
  GuiAppend (Root, GuiSpacerNew (GUI_SIZE_FILL, 0));
  Col        = GuiContainerNew (GuiDirColumn, 16, 0, 0);
  Col->PrefW = MIN (720, S->W - 48);
  GuiAppend (Root, Col);
  GuiAppend (Root, GuiSpacerNew (GUI_SIZE_FILL, 0));
  GuiAppend (Col, GuiSpacerNew (0, 48));
  GuiAppend (Col, GuiLabelNew (Title, GuiLabelTitle));
  if ((Help != NULL) && (Count > 0) && (Help[0] != NULL)) {
    W        = GuiLabelNew (Help[0], GuiLabelDim);
    W->PrefW = Col->PrefW;
    GuiAppend (Col, W);
  }

  List        = GuiListNew ();
  List->PrefH = GUI_SIZE_FILL;
  GuiAppend (Col, List);
  Sel = NULL;
  for (I = 0; I < Count; I++) {
    R           = GuiRowNew (GuiRowLink, Items[I]);
    R->Base.Tag = TAG_ITEM + I;
    GuiAppend (List, &R->Base);
    if (I == *Index) {
      Sel = R;
    }
  }

  W        = GuiButtonNew (SetupStr (SetupStrBootContinue), GuiButtonSecondary);   // leaves the menu and boots normally
  W->Tag   = TAG_EXIT;
  W->PrefW = 240;
  GuiAppend (Col, W);
  GuiAppend (Col, GuiSpacerNew (0, 32));
  S->Root  = Root;
  S->Focus = NULL;
  if (Sel != NULL) {
    GuiListSelect (S, List, &Sel->Base);
  }

  GuiRun (S, 0);
  S->Root  = NULL;
  S->Focus = NULL;
  GuiWidgetFree (Root);
  if (M.Ok) {
    *Index = M.Chosen;
  }

  return M.Ok;
}
