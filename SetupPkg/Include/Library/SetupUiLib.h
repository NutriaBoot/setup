/** @file
  SetupUiLib - the boundary between the Form Browser engine (HII semantics)
  and a concrete UI (TUI or GUI). The engine builds a SUI_PAGE that describes
  what to show; the UI renders it, lets the user interact and returns one
  SUI_ACTION that needs engine processing. The UI never touches storage.

  Exactly one instance is linked per build:
    SetupUiTuiLib (TuiPkg)  or  SetupUiGuiLib (GuiPkg).

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef SETUP_UI_LIB_H_
#define SETUP_UI_LIB_H_

#include <Uefi.h>
#include <Protocol/SetupMonitor.h>

typedef enum {
  SuiItemSubtitle = 0,   ///< section heading
  SuiItemText,           ///< static text; Value = optional second column
  SuiItemToggle,         ///< checkbox
  SuiItemChoice,         ///< oneof
  SuiItemNumeric,        ///< numeric
  SuiItemString,         ///< string
  SuiItemPassword,       ///< password (value never shown)
  SuiItemOrdered,        ///< orderedlist
  SuiItemDate,           ///< date
  SuiItemTime,           ///< time
  SuiItemGoto,           ///< ref to another form / formset
  SuiItemAction,         ///< action, resetbutton, interactive text
  SuiItemUnsupported,    ///< statement the engine cannot handle safely
  SuiItemMonitor         ///< live hardware monitor (SUI_PAGE.Monitor), not focusable
} SUI_ITEM_KIND;

typedef struct {
  SUI_ITEM_KIND    Kind;
  UINTN            Id;           ///< engine identifier, returned in actions
  CONST CHAR16     *Prompt;
  CONST CHAR16     *Help;
  CONST CHAR16     *Value;       ///< Text: second column; others: optional display override
  BOOLEAN          ReadOnly;     ///< grayoutif / read-only flag: show, cannot change
  BOOLEAN          Error;        ///< a condition could not be evaluated: marked, locked
  // Values
  BOOLEAN          Bool;
  UINTN            OptCount;
  CONST CHAR16     **Opts;       ///< Choice / Ordered option texts
  UINTN            OptIndex;     ///< Choice: selected option (OptCount if none matches)
  UINTN            *Order;       ///< Ordered: OptCount indexes into Opts (engine owned)
  INT64            Num;
  INT64            Min;
  INT64            Max;
  INT64            Step;
  BOOLEAN          Hex;
  CONST CHAR16     *Str;         ///< String value
  UINTN            MinLen;
  UINTN            MaxLen;
  UINT16           Date[3];      ///< Y M D or H M S
} SUI_ITEM;

typedef struct {
  CONST CHAR16    *Title;        ///< screen title (formset title)
  CONST CHAR16    *FormTitle;    ///< current form title (shown when not a top-level tab)
  UINTN           TabCount;      ///< 0 = no tabs
  CONST CHAR16    **Tabs;
  UINTN           ActiveTab;
  UINTN           ItemCount;
  SUI_ITEM        *Items;
  UINTN           FocusId;       ///< item to focus (Id), or MAX_UINTN for the first
  BOOLEAN         CanGoBack;     ///< Esc goes back to the parent form
  BOOLEAN         Modified;      ///< there are unsaved changes
  BOOLEAN         ExitInTabs;    ///< a tab offers save / discard / defaults / exit (no extra exit controls needed)
  CONST CHAR16    *Status;       ///< optional status/notice line
  /// Source of the SuiItemMonitor item: the UI samples it every IntervalMs
  /// by itself (no engine round trip, focus and scrolling stay).
  SETUP_MONITOR_PROTOCOL    *Monitor;
} SUI_PAGE;

typedef enum {
  SuiActNone = 0,
  SuiActChange,        ///< value of ItemId changed (new value in the action)
  SuiActActivate,      ///< ItemId pressed (goto, action, password, unsupported)
  SuiActBack,          ///< leave the current form (Esc)
  SuiActTab,           ///< switch to tab Tab
  SuiActSave,          ///< save, stay
  SuiActDiscard,       ///< discard changes, stay
  SuiActDefault,       ///< load defaults
  SuiActSaveExit,
  SuiActDiscardExit,
  SuiActExit,          ///< leave the browser (engine asks about unsaved changes)
  SuiActRefresh        ///< periodic refresh request (no user action)
} SUI_ACTION_TYPE;

typedef struct {
  SUI_ACTION_TYPE    Type;
  UINTN              ItemId;
  UINTN              Tab;
  BOOLEAN            Bool;
  UINTN              OptIndex;
  UINTN              *Order;      ///< UI owned, valid until the next SetupUiShowPage
  INT64              Num;
  CHAR16             *Str;        ///< UI owned, valid until the next SetupUiShowPage
  UINT16             Date[3];
} SUI_ACTION;

typedef enum {
  SuiMsgOk = 0,
  SuiMsgYesNo,
  SuiMsgYesNoCancel
} SUI_MSG_KIND;

typedef struct _SUI_CONTEXT SUI_CONTEXT;

/** Prepare the screen. */
EFI_STATUS EFIAPI SetupUiOpen (OUT SUI_CONTEXT **Ctx);
/** Restore the screen. */
VOID EFIAPI SetupUiClose (IN SUI_CONTEXT *Ctx);
/**
  Show Page and wait for one action. RefreshMs > 0 returns SuiActRefresh
  after that many milliseconds without input.
**/
EFI_STATUS EFIAPI SetupUiShowPage (IN SUI_CONTEXT *Ctx, IN SUI_PAGE *Page, IN UINTN RefreshMs, OUT SUI_ACTION *Action);
/**
  The screen may have been changed behind the UI's back (a driver callback
  printed directly to the console): repaint everything at the next show.
**/
VOID EFIAPI SetupUiInvalidate (IN SUI_CONTEXT *Ctx);
/** Message box. Returns 0 = OK/Yes, 1 = No, 2 = Cancel. */
UINTN EFIAPI SetupUiMessage (IN SUI_CONTEXT *Ctx, IN CONST CHAR16 *Title, IN CONST CHAR16 *Text, IN SUI_MSG_KIND Kind);
/**
  Message box whose Yes / No buttons name their action ("Save and exit").
  NULL keeps the default label. Returns as SetupUiMessage.
**/
UINTN EFIAPI SetupUiMessageEx (IN SUI_CONTEXT *Ctx, IN CONST CHAR16 *Title, IN CONST CHAR16 *Text, IN SUI_MSG_KIND Kind, IN CONST CHAR16 *YesLabel OPTIONAL, IN CONST CHAR16 *NoLabel OPTIONAL);
/** Ask for a password (masked). Returns FALSE on cancel. *Out is caller-freed and must be zeroed. */
BOOLEAN EFIAPI SetupUiPassword (IN SUI_CONTEXT *Ctx, IN CONST CHAR16 *Title, IN UINTN MinLen, IN UINTN MaxLen, OUT CHAR16 **Out);
/**
  Simple selection menu (Boot Menu). Returns TRUE and *Index on selection,
  FALSE on Esc. Help may be NULL; Footer is shown at the bottom.
**/
BOOLEAN EFIAPI SetupUiMenu (IN SUI_CONTEXT *Ctx, IN CONST CHAR16 *Title, IN UINTN Count, IN CONST CHAR16 **Items, IN CONST CHAR16 **Help OPTIONAL, IN CONST CHAR16 *Footer OPTIONAL, IN OUT UINTN *Index);
/**
  SetupUiMenu with a device tag per item ("HDD", "USB"; NULL for none). A UI
  that lists items as plain text (TUI) shows "HDD: <item>"; others may
  ignore the tags. Tags may be NULL.
**/
BOOLEAN EFIAPI SetupUiMenuEx (IN SUI_CONTEXT *Ctx, IN CONST CHAR16 *Title, IN UINTN Count, IN CONST CHAR16 **Items, IN CONST CHAR16 **Tags OPTIONAL, IN CONST CHAR16 **Help OPTIONAL, IN CONST CHAR16 *Footer OPTIONAL, IN OUT UINTN *Index);

#endif
