/** @file
  SetupLangLib - UI strings of the Setup front end (not of HII forms).

  Strings are defined per language in SetupPkg/Library/SetupLangLib/Lang/<lang>.uni.
  The set of languages linked in is chosen at build time by selecting the
  library instance (e.g. SetupLangLibEn.inf, SetupLangLibEnJa.inf). At run
  time PlatformLang selects among the linked languages; English is the
  fallback.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef SETUP_LANG_LIB_H_
#define SETUP_LANG_LIB_H_

#include <Uefi.h>

typedef enum {
  SetupStrOk = 0,
  SetupStrCancel,
  SetupStrYes,
  SetupStrNo,
  SetupStrRangeFmt,
  SetupStrTooShort,
  SetupStrTooLong,
  SetupStrOutOfRange,
  SetupStrConfirm,
  SetupStrMismatch,
  SetupStrKeyHelpTui,         ///< key hint line of the TUI
  SetupStrKeyHelpGui,         ///< hint line of the GUI
  SetupStrSaveExitTitle,
  SetupStrSaveExitAsk,
  SetupStrDiscardExitAsk,
  SetupStrExitUnsavedAsk,
  SetupStrDefaultsTitle,
  SetupStrDefaultsAsk,
  SetupStrSaved,
  SetupStrSaveFailedFmt,      ///< %s = storage names
  SetupStrUnsupportedTitle,
  SetupStrUnsupportedFmt,     ///< %s = reason
  SetupStrPwdCurrent,
  SetupStrPwdNew,
  SetupStrPwdConfirm,
  SetupStrPwdMismatch,
  SetupStrPwdInvalid,
  SetupStrPwdUnsupported,
  SetupStrRejected,
  SetupStrResetRequired,
  SetupStrNoForms,
  SetupStrBootMenuTitle,
  SetupStrBootMenuHelp,
  SetupStrEnterSetup,
  SetupStrBootFailedFmt,      ///< %s = option, %r status
  SetupStrNoBootOptions,
  SetupStrHelpTitle,
  SetupStrGeneralHelp,
  SetupStrSave,
  SetupStrDiscard,
  SetupStrDefaults,
  SetupStrBack,
  SetupStrExit,
  SetupStrModifiedMark,
  SetupStrNoSubmitTitle,
  SetupStrWarningTitle,
  SetupStrInconsistentTitle,
  SetupStrInfoTitle,
  SetupStrLoadFailed,
  SetupStrBootMenuKeys,
  SetupStrCondError,
  SetupStrBtnSaveExit,
  SetupStrBtnExitNoSave,
  SetupStrBtnDiscardExit,
  SetupStrBtnLoadDefaults,
  SetupStrBootContinue,
  SetupStrBootingFmt,
  SetupStrBootingFromFmt,
  SetupStrNoBootDevice,
  SetupStrDevInternal,
  SetupStrDevUsb,
  SetupStrDevCd,
  SetupStrDevNetwork,
  SetupStrDevFloppy,
  SetupStrDevLegacyFmt,
  SetupStrHintSetup,
  SetupStrHintBootMenu,
  SetupStrHintOrTap,
  SetupStrButtonFmt,
  SetupStrBootMenuPrompt,
  SetupStrBootMenuHelpMove,
  SetupStrBootMenuHelpEnter,
  SetupStrBootMenuHelpEsc,
  SetupStrTagHdd,
  SetupStrTagUsb,
  SetupStrTagCd,
  SetupStrTagNetwork,
  SetupStrTagFloppy,
  SetupStrMax
} SETUP_STR_ID;

/** Localized string; never NULL (falls back to English, then to ""). */
CONST CHAR16 *
EFIAPI
SetupStr (
  IN SETUP_STR_ID  Id
  );

#endif
