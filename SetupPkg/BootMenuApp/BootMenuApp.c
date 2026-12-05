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
#include <Protocol/BlockIo.h>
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

/**
  Kind of device a boot option boots from, for the text menu ("HDD: ...").
  NULL for firmware applications (Shell, Setup) and anything unknown.
**/
STATIC
CONST CHAR16 *
DeviceTag (
  IN EFI_DEVICE_PATH_PROTOCOL  *FilePath
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *Node;
  EFI_DEVICE_PATH_PROTOCOL  *Rest;
  EFI_HANDLE                Handle;
  EFI_BLOCK_IO_PROTOCOL     *BlockIo;
  BOOLEAN                   Storage;

  if ((DevicePathType (FilePath) == BBS_DEVICE_PATH) && (DevicePathSubType (FilePath) == BBS_BBS_DP)) {
    switch (((BBS_BBS_DEVICE_PATH *)FilePath)->DeviceType) {
      case BBS_TYPE_FLOPPY:           return SetupStr (SetupStrTagFloppy);
      case BBS_TYPE_HARDDRIVE:        return SetupStr (SetupStrTagHdd);
      case BBS_TYPE_CDROM:            return SetupStr (SetupStrTagCd);
      case BBS_TYPE_USB:              return SetupStr (SetupStrTagUsb);
      case BBS_TYPE_EMBEDDED_NETWORK:
      case BBS_TYPE_BEV:              return SetupStr (SetupStrTagNetwork);
      default:                        return NULL;
    }
  }

  Storage = FALSE;
  for (Node = FilePath; !IsDevicePathEnd (Node); Node = NextDevicePathNode (Node)) {
    if (DevicePathType (Node) == MESSAGING_DEVICE_PATH) {
      switch (DevicePathSubType (Node)) {
        case MSG_USB_DP:
        case MSG_USB_CLASS_DP:
        case MSG_USB_WWID_DP:
          return SetupStr (SetupStrTagUsb);
        case MSG_MAC_ADDR_DP:
        case MSG_IPv4_DP:
        case MSG_IPv6_DP:
        case MSG_URI_DP:
          return SetupStr (SetupStrTagNetwork);
        default:
          break;
      }
    }

    if (DevicePathType (Node) == MEDIA_DEVICE_PATH) {
      switch (DevicePathSubType (Node)) {
        case MEDIA_CDROM_DP:
          return SetupStr (SetupStrTagCd);
        case MEDIA_HARDDRIVE_DP:
          Storage = TRUE;
          break;
        case MEDIA_PIWG_FW_FILE_DP:
        case MEDIA_PIWG_FW_VOL_DP:
          return NULL;          // built into the firmware
        default:
          break;
      }
    }
  }

  Rest = FilePath;
  if (!EFI_ERROR (gBS->LocateDevicePath (&gEfiBlockIoProtocolGuid, &Rest, &Handle)) &&
      !EFI_ERROR (gBS->HandleProtocol (Handle, &gEfiBlockIoProtocolGuid, (VOID **)&BlockIo)))
  {
    return (BlockIo->Media->RemovableMedia && BlockIo->Media->ReadOnly) ? SetupStr (SetupStrTagCd) : SetupStr (SetupStrTagHdd);
  }

  return Storage ? SetupStr (SetupStrTagHdd) : NULL;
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
  CONST CHAR16                  **Tags;
  UINTN                         Count;
  UINTN                         I;
  UINTN                         Sel;
  INTN                          Setup;
  SUI_CONTEXT                   *Ui;
  CHAR16                        Msg[256];
  BOOLEAN                       Chosen;

  Tags = NULL;
  Opt  = EfiBootManagerGetLoadOptions (&OptCount, LoadOptionTypeBoot);
  Map   = AllocateZeroPool ((OptCount + 2) * sizeof (UINTN));
  Items = AllocateZeroPool ((OptCount + 2) * sizeof (CHAR16 *));
  Tags  = AllocateZeroPool ((OptCount + 2) * sizeof (CHAR16 *));
  if ((Map == NULL) || (Items == NULL) || (Tags == NULL)) {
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
    Tags[Count]  = DeviceTag (Opt[I].FilePath);
    Count++;
  }

  if (Setup >= 0) {
    Map[Count]   = MAX_UINTN;
    Items[Count] = SetupStr (SetupStrEnterSetup);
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

    Chosen = SetupUiMenuEx (Ui, SetupStr (SetupStrBootMenuTitle), Count, Items, Tags, NULL, SetupStr (SetupStrBootMenuKeys), &Sel);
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

  if (Tags != NULL) {
    FreePool ((VOID *)Tags);
  }

  return Status;
}
