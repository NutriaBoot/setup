/** @file
  SetupLangLib: localized UI strings from the linked language files.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/SetupLangLib.h>
#include <Library/HiiLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiBootServicesTableLib.h>

STATIC CONST EFI_STRING_ID  mIds[SetupStrMax] = {
  STRING_TOKEN (STR_OK),
  STRING_TOKEN (STR_CANCEL),
  STRING_TOKEN (STR_YES),
  STRING_TOKEN (STR_NO),
  STRING_TOKEN (STR_RANGE_FMT),
  STRING_TOKEN (STR_TOO_SHORT),
  STRING_TOKEN (STR_TOO_LONG),
  STRING_TOKEN (STR_OUT_OF_RANGE),
  STRING_TOKEN (STR_CONFIRM),
  STRING_TOKEN (STR_MISMATCH),
  STRING_TOKEN (STR_KEY_HELP_TUI),
  STRING_TOKEN (STR_KEY_HELP_GUI),
  STRING_TOKEN (STR_SAVE_EXIT_TITLE),
  STRING_TOKEN (STR_SAVE_EXIT_ASK),
  STRING_TOKEN (STR_DISCARD_EXIT_ASK),
  STRING_TOKEN (STR_EXIT_UNSAVED_ASK),
  STRING_TOKEN (STR_DEFAULTS_TITLE),
  STRING_TOKEN (STR_DEFAULTS_ASK),
  STRING_TOKEN (STR_SAVED),
  STRING_TOKEN (STR_SAVE_FAILED_FMT),
  STRING_TOKEN (STR_UNSUPPORTED_TITLE),
  STRING_TOKEN (STR_UNSUPPORTED_FMT),
  STRING_TOKEN (STR_PWD_CURRENT),
  STRING_TOKEN (STR_PWD_NEW),
  STRING_TOKEN (STR_PWD_CONFIRM),
  STRING_TOKEN (STR_PWD_MISMATCH),
  STRING_TOKEN (STR_PWD_INVALID),
  STRING_TOKEN (STR_PWD_UNSUPPORTED),
  STRING_TOKEN (STR_REJECTED),
  STRING_TOKEN (STR_RESET_REQUIRED),
  STRING_TOKEN (STR_NO_FORMS),
  STRING_TOKEN (STR_BOOT_MENU_TITLE),
  STRING_TOKEN (STR_BOOT_MENU_HELP),
  STRING_TOKEN (STR_ENTER_SETUP),
  STRING_TOKEN (STR_BOOT_FAILED_FMT),
  STRING_TOKEN (STR_NO_BOOT_OPTIONS),
  STRING_TOKEN (STR_HELP_TITLE),
  STRING_TOKEN (STR_GENERAL_HELP),
  STRING_TOKEN (STR_SAVE),
  STRING_TOKEN (STR_DISCARD),
  STRING_TOKEN (STR_DEFAULTS),
  STRING_TOKEN (STR_BACK),
  STRING_TOKEN (STR_EXIT),
  STRING_TOKEN (STR_MODIFIED_MARK),
  STRING_TOKEN (STR_NO_SUBMIT_TITLE),
  STRING_TOKEN (STR_WARNING_TITLE),
  STRING_TOKEN (STR_INCONSISTENT_TITLE),
  STRING_TOKEN (STR_INFO_TITLE),
  STRING_TOKEN (STR_LOAD_FAILED),
  STRING_TOKEN (STR_BOOT_MENU_KEYS),
  STRING_TOKEN (STR_COND_ERROR),
  STRING_TOKEN (STR_BTN_SAVE_EXIT),
  STRING_TOKEN (STR_BTN_EXIT_NOSAVE),
  STRING_TOKEN (STR_BTN_DISCARD_EXIT),
  STRING_TOKEN (STR_BTN_LOAD_DEFAULTS),
  STRING_TOKEN (STR_BOOT_CONTINUE)
};

STATIC EFI_HII_HANDLE  mHandle;
STATIC CHAR16          *mCache[SetupStrMax];

CONST CHAR16 *
EFIAPI
SetupStr (
  IN SETUP_STR_ID  Id
  )
{
  if ((UINTN)Id >= SetupStrMax) {
    return L"";
  }

  if (mCache[Id] != NULL) {
    return mCache[Id];
  }

  if (mHandle == NULL) {
    // One package list per module (gEfiCallerIdGuid is the module's FILE_GUID).
    mHandle = HiiAddPackages (&gEfiCallerIdGuid, gImageHandle, SetupLangLibStrings, NULL);
    if (mHandle == NULL) {
      return L"";
    }
  }

  mCache[Id] = HiiGetString (mHandle, mIds[Id], NULL);
  if (mCache[Id] == NULL) {
    mCache[Id] = HiiGetString (mHandle, mIds[Id], "en-US");
  }

  return (mCache[Id] != NULL) ? mCache[Id] : L"";
}

EFI_STATUS
EFIAPI
SetupLangLibDestructor (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  UINTN  I;

  for (I = 0; I < SetupStrMax; I++) {
    if (mCache[I] != NULL) {
      FreePool (mCache[I]);
      mCache[I] = NULL;
    }
  }

  if (mHandle != NULL) {
    HiiRemovePackages (mHandle);
    mHandle = NULL;
  }

  return EFI_SUCCESS;
}
