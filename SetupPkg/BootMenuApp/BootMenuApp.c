/** @file
  BootMenuApp - one-time boot device selection (replaces BootManagerMenuApp).

  Independent of the Form Browser. Lists active, visible boot options and
  boots the chosen one once through UefiBootManagerLib; BootOrder is never
  modified. "Enter Setup" launches the Setup front end. Secure Boot and the
  platform boot policy apply as usual because booting goes through
  EfiBootManagerBoot.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Guid/SetupPkgGuids.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/PrintLib.h>
#include <Library/DevicePathLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Library/SetupUiLib.h>
#include <Library/SetupLangLib.h>
#include <Library/DebugLib.h>

STATIC
BOOLEAN
IsFvFile (
  IN EFI_DEVICE_PATH_PROTOCOL  *Dp,
  IN CONST EFI_GUID            *File
  )
{
  CONST EFI_GUID  *G;

  for ( ; !IsDevicePathEnd (Dp); Dp = NextDevicePathNode (Dp)) {
    G = EfiGetNameGuidFromFwVolDevicePathNode ((MEDIA_FW_VOL_FILEPATH_DEVICE_PATH *)Dp);
    if ((G != NULL) && CompareGuid (G, File)) {
      return TRUE;
    }
  }

  return FALSE;
}

EFI_STATUS
EFIAPI
BootMenuAppMain (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS                    Status;
  EFI_BOOT_MANAGER_LOAD_OPTION  *Opt;
  UINTN                         OptCount;
  UINTN                         *Map;       ///< menu index -> option index (MAX_UINTN = setup)
  CONST CHAR16                  **Items;
  CONST CHAR16                  **Help;
  UINTN                         Count;
  UINTN                         I;
  UINTN                         Sel;
  INTN                          Setup;
  SUI_CONTEXT                   *Ui;
  CHAR16                        Msg[256];
  BOOLEAN                       Chosen;

  Opt = EfiBootManagerGetLoadOptions (&OptCount, LoadOptionTypeBoot);
  Map   = AllocateZeroPool ((OptCount + 2) * sizeof (UINTN));
  Items = AllocateZeroPool ((OptCount + 2) * sizeof (CHAR16 *));
  Help  = AllocateZeroPool ((OptCount + 2) * sizeof (CHAR16 *));
  if ((Map == NULL) || (Items == NULL) || (Help == NULL)) {
    Status = EFI_OUT_OF_RESOURCES;
    goto Done;
  }

  Count = 0;
  Setup = -1;
  for (I = 0; I < OptCount; I++) {
    if (IsFvFile (Opt[I].FilePath, &gSetupAppFileGuid)) {
      Setup = (INTN)I;
      continue;
    }

    if (((Opt[I].Attributes & LOAD_OPTION_ACTIVE) == 0) || ((Opt[I].Attributes & LOAD_OPTION_HIDDEN) != 0) ||
        IsFvFile (Opt[I].FilePath, &gEfiCallerIdGuid))
    {
      continue;
    }

    Map[Count]   = I;
    Items[Count] = Opt[I].Description;
    Help[Count]  = SetupStr (SetupStrBootMenuHelp);
    Count++;
  }

  if (Setup >= 0) {
    Map[Count]   = MAX_UINTN;
    Items[Count] = SetupStr (SetupStrEnterSetup);
    Help[Count]  = L"";
    Count++;
  }

  Sel = 0;
  for ( ; ;) {
    Status = SetupUiOpen (&Ui);
    if (EFI_ERROR (Status)) {
      break;
    }

    if (Count == 0) {
      SetupUiMessage (Ui, SetupStr (SetupStrBootMenuTitle), SetupStr (SetupStrNoBootOptions), SuiMsgOk);
      SetupUiClose (Ui);
      break;
    }

    Chosen = SetupUiMenu (Ui, SetupStr (SetupStrBootMenuTitle), Count, Items, Help, SetupStr (SetupStrBootMenuKeys), &Sel);
    SetupUiClose (Ui);
    if (!Chosen) {
      break;      // Esc: continue the normal boot
    }

    I = (Map[Sel] == MAX_UINTN) ? (UINTN)Setup : Map[Sel];
    gST->ConOut->ClearScreen (gST->ConOut);
    EfiBootManagerBoot (&Opt[I]);
    if (Map[Sel] == MAX_UINTN) {
      continue;   // back from Setup: show the menu again
    }

    if (EFI_ERROR (Opt[I].Status)) {
      UnicodeSPrint (Msg, sizeof (Msg), SetupStr (SetupStrBootFailedFmt), Opt[I].Description, Opt[I].Status);
      if (!EFI_ERROR (SetupUiOpen (&Ui))) {
        SetupUiMessage (Ui, SetupStr (SetupStrBootMenuTitle), Msg, SuiMsgOk);
        SetupUiClose (Ui);
      }
    }
  }

  Status = EFI_SUCCESS;

Done:
  if (Opt != NULL) {
    EfiBootManagerFreeLoadOptions (Opt, OptCount);
  }

  if (Map != NULL) {
    FreePool (Map);
  }

  if (Items != NULL) {
    FreePool ((VOID *)Items);
  }

  if (Help != NULL) {
    FreePool ((VOID *)Help);
  }

  return Status;
}
