/** @file
  Registers the Japanese glyphs for text consoles (once per boot), so the
  TUI can show the ja-JP strings. Only in SetupLangLibEnJa.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/HiiLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>

extern UINT8  SetupJaFontPackage[];

STATIC EFI_GUID  mJaFontGuid = {
  0x6a3f0e91, 0x2b7c, 0x4d58, { 0x9e, 0x14, 0xc0, 0x8d, 0x37, 0x5b, 0xa2, 0x61 }
};

EFI_STATUS
EFIAPI
SetupLangJaFontConstructor (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_HII_HANDLE  *Existing;

  Existing = HiiGetHiiHandles (&mJaFontGuid);
  if (Existing != NULL) {
    FreePool (Existing);
    return EFI_SUCCESS;
  }

  HiiAddPackages (&mJaFontGuid, NULL, SetupJaFontPackage, NULL);
  return EFI_SUCCESS;
}
