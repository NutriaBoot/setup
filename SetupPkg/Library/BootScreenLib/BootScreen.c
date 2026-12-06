/** @file
  BootScreenLib - BootLogoLib for NutriaBoot: the boot screen.

  - The platform logo sits at 38.2% of the screen height (the position
    Windows uses for the firmware logo, so it does not move when Windows
    takes over); its place is reported for BGRT as by the EDK II library.
  - The boot timeout shows as a thin bar directly under the logo, as wide
    as the logo.
  - Bottom left: what will boot ("Booting Windows Boot Manager", "Booting
    from USB drive"), or that nothing can boot. Bottom right: how to open
    Setup and the boot menu (keys, or the platform's buttons and touch).
  - With nothing to boot there is no bar, and the boot menu opens when the
    timeout ends.

  BootLogoEnableLogo is derived from MdeModulePkg/Library/BootLogoLib.

  Copyright (c) 2011 - 2018, Intel Corporation. All rights reserved.<BR>
  Copyright (c) 2016, Microsoft Corporation<BR>
  Copyright (c) 2026, NutriaBoot contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/PlatformLogo.h>
#include <Protocol/BootLogo.h>
#include <Protocol/BootLogo2.h>
#include <Protocol/BlockIo.h>
#include <Protocol/DevicePath.h>
#include <Guid/GlobalVariable.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/PrintLib.h>
#include <Library/PcdLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Library/BootLogoLib.h>
#include <Library/SetupLangLib.h>
#include <Library/BootTriggerPlatformLib.h>
#include "BootScreen.h"

#define COLOR_TEXT   0x8E939B
#define COLOR_TRACK  0x2A2D32
#define COLOR_FILL   0xE6E8EB
#define BAR_TICK_MS  16

/// UefiBootManagerLib marks the boot options it creates with this GUID.
STATIC CONST EFI_GUID  mAutoCreatedGuid = {
  0x8108ac4e, 0x9f11, 0x4d59, { 0x85, 0x0e, 0xe2, 0x1a, 0x52, 0x2c, 0x59, 0xb2 }
};

STATIC BOOLEAN    mOpen;
STATIC INT32      mW;
STATIC INT32      mH;
STATIC BOOLEAN    mLogoValid;
STATIC INT32      mLogoX;
STATIC INT32      mLogoY;
STATIC INT32      mLogoW;
STATIC INT32      mLogoH;
STATIC BOOLEAN    mFooterDone;
STATIC BOOLEAN    mHasTarget;
STATIC BOOLEAN    mMenuOpened;
STATIC INT32      mBarX;
STATIC INT32      mBarY;
STATIC INT32      mBarW;
STATIC INT32      mBarH;
STATIC INT32      mBarShown;
STATIC INT32      mBarTarget;
STATIC EFI_EVENT  mBarTimer;
STATIC EFI_EVENT  mBarStopEvent;

STATIC
BOOLEAN
OpenScreen (
  VOID
  )
{
  if (!mOpen) {
    mOpen = (BOOLEAN)!EFI_ERROR (BsOpen (&mW, &mH));
  }

  return mOpen;
}

/** Space from the screen edges: 6% of the shorter side (48 px at 800). */
STATIC
INT32
Margin (
  VOID
  )
{
  return MAX (16, MIN (mW, mH) * 6 / 100);
}

//
// ------------------------------------------------------------------ logo
//
EFI_STATUS
EFIAPI
BootLogoEnableLogo (
  VOID
  )
{
  EFI_STATUS                             Status;
  EDKII_PLATFORM_LOGO_PROTOCOL           *PlatformLogo;
  EDKII_PLATFORM_LOGO_DISPLAY_ATTRIBUTE  Attribute;
  INTN                                   OffsetX;
  INTN                                   OffsetY;
  INTN                                   DestX;
  INTN                                   DestY;
  UINT32                                 Instance;
  EFI_IMAGE_INPUT                        Image;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL          *Blt;
  EFI_GRAPHICS_OUTPUT_PROTOCOL           *Gop;
  EFI_BOOT_LOGO_PROTOCOL                 *BootLogo;
  EDKII_BOOT_LOGO2_PROTOCOL              *BootLogo2;
  UINTN                                  Count;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL          *LogoBlt;
  INTN                                   X0;
  INTN                                   Y0;
  INTN                                   X1;
  INTN                                   Y1;

  if (EFI_ERROR (gBS->LocateProtocol (&gEdkiiPlatformLogoProtocolGuid, NULL, (VOID **)&PlatformLogo)) ||
      !OpenScreen ())
  {
    return EFI_UNSUPPORTED;
  }

  if (EFI_ERROR (gBS->LocateProtocol (&gEfiBootLogoProtocolGuid, NULL, (VOID **)&BootLogo))) {
    BootLogo = NULL;
  }

  if (EFI_ERROR (gBS->LocateProtocol (&gEdkiiBootLogo2ProtocolGuid, NULL, (VOID **)&BootLogo2))) {
    BootLogo2 = NULL;
  }

  gST->ConOut->EnableCursor (gST->ConOut, FALSE);

  Blt      = NULL;
  Count    = 0;
  Instance = 0;
  X0       = 0;
  Y0       = 0;
  X1       = 0;
  Y1       = 0;
  Status   = EFI_SUCCESS;
  while (TRUE) {
    Status = PlatformLogo->GetImage (PlatformLogo, &Instance, &Image, &Attribute, &OffsetX, &OffsetY);
    if (EFI_ERROR (Status)) {
      break;
    }

    if (Blt != NULL) {
      FreePool (Blt);
    }

    Blt = Image.Bitmap;
    switch (Attribute) {
      case EdkiiPlatformLogoDisplayAttributeLeftTop:      DestX = 0; DestY = 0; break;
      case EdkiiPlatformLogoDisplayAttributeCenterTop:    DestX = (mW - Image.Width) / 2; DestY = 0; break;
      case EdkiiPlatformLogoDisplayAttributeRightTop:     DestX = mW - Image.Width; DestY = 0; break;
      case EdkiiPlatformLogoDisplayAttributeCenterLeft:   DestX = 0; DestY = (mH - Image.Height) / 2; break;
      case EdkiiPlatformLogoDisplayAttributeCenterRight:  DestX = mW - Image.Width; DestY = (mH - Image.Height) / 2; break;
      case EdkiiPlatformLogoDisplayAttributeLeftBottom:   DestX = 0; DestY = mH - Image.Height; break;
      case EdkiiPlatformLogoDisplayAttributeCenterBottom: DestX = (mW - Image.Width) / 2; DestY = mH - Image.Height; break;
      case EdkiiPlatformLogoDisplayAttributeRightBottom:  DestX = mW - Image.Width; DestY = mH - Image.Height; break;
      case EdkiiPlatformLogoDisplayAttributeCenter:
        // 38.2% of the height, as Windows places the firmware logo.
        DestX = (mW - Image.Width) / 2;
        DestY = (INTN)mH * 382 / 1000 - Image.Height / 2;
        break;
      default:
        continue;
    }

    DestX += OffsetX;
    DestY += OffsetY;
    if ((DestX < 0) || (DestY < 0)) {
      continue;
    }

    BsDrawImage (Blt, Image.Width, Image.Height, (INT32)DestX, (INT32)DestY);
    if (Count++ == 0) {
      X0 = DestX;
      Y0 = DestY;
      X1 = DestX + Image.Width;
      Y1 = DestY + Image.Height;
    } else {
      X0 = MIN (X0, DestX);
      Y0 = MIN (Y0, DestY);
      X1 = MAX (X1, DestX + (INTN)Image.Width);
      Y1 = MAX (Y1, DestY + (INTN)Image.Height);
    }
  }

  if (Count > 0) {
    mLogoValid = TRUE;
    mLogoX     = (INT32)X0;
    mLogoY     = (INT32)Y0;
    mLogoW     = (INT32)(X1 - X0);
    mLogoH     = (INT32)(Y1 - Y0);
  }

  //
  // Report the logo for BGRT, as MdeModulePkg BootLogoLib does. A rotated
  // screen is not reported: the OS would draw the logo turned.
  //
  if ((Count == 0) || ((BootLogo == NULL) && (BootLogo2 == NULL)) || BsRotated () ||
      EFI_ERROR (gBS->HandleProtocol (gST->ConsoleOutHandle, &gEfiGraphicsOutputProtocolGuid, (VOID **)&Gop)))
  {
    if (Blt != NULL) {
      FreePool (Blt);
    }

    return (Count > 0) ? EFI_SUCCESS : EFI_UNSUPPORTED;
  }

  if (Count == 1) {
    LogoBlt = Blt;
    Status  = EFI_SUCCESS;
  } else {
    if (Blt != NULL) {
      FreePool (Blt);
    }

    LogoBlt = AllocatePool ((UINTN)mLogoW * mLogoH * sizeof (EFI_GRAPHICS_OUTPUT_BLT_PIXEL));
    if (LogoBlt == NULL) {
      return EFI_OUT_OF_RESOURCES;
    }

    Status = Gop->Blt (Gop, LogoBlt, EfiBltVideoToBltBuffer, mLogoX, mLogoY, 0, 0, mLogoW, mLogoH, mLogoW * sizeof (EFI_GRAPHICS_OUTPUT_BLT_PIXEL));
  }

  if (!EFI_ERROR (Status)) {
    Status = EFI_UNSUPPORTED;
    if (BootLogo2 != NULL) {
      Status = BootLogo2->SetBootLogo (BootLogo2, LogoBlt, mLogoX, mLogoY, mLogoW, mLogoH);
    }

    if (EFI_ERROR (Status) && (BootLogo != NULL)) {
      BootLogo->SetBootLogo (BootLogo, LogoBlt, mLogoX, mLogoY, mLogoW, mLogoH);
    }
  }

  FreePool (LogoBlt);
  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
BootLogoDisableLogo (
  VOID
  )
{
  if (mBarTimer != NULL) {
    gBS->CloseEvent (mBarTimer);
    mBarTimer = NULL;
  }

  gST->ConOut->EnableCursor (gST->ConOut, TRUE);
  return EFI_SUCCESS;
}

//
// ----------------------------------------------------------- boot target
//
STATIC
VOID
Format (
  OUT CHAR16        *Buf,
  IN  UINTN         Size,
  IN  SETUP_STR_ID  FmtId,
  IN  CONST CHAR16  *Arg
  )
{
  UnicodeSPrint (Buf, Size, SetupStr (FmtId), Arg);
}

/** Kind of device an automatically created boot option points to. */
STATIC
SETUP_STR_ID
DeviceKind (
  IN EFI_DEVICE_PATH_PROTOCOL  *FilePath
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *Node;
  EFI_DEVICE_PATH_PROTOCOL  *Rest;
  EFI_HANDLE                Handle;
  EFI_BLOCK_IO_PROTOCOL     *BlockIo;

  for (Node = FilePath; !IsDevicePathEnd (Node); Node = NextDevicePathNode (Node)) {
    if (DevicePathType (Node) == MESSAGING_DEVICE_PATH) {
      switch (DevicePathSubType (Node)) {
        case MSG_USB_DP:
        case MSG_USB_CLASS_DP:
        case MSG_USB_WWID_DP:
          return SetupStrDevUsb;
        case MSG_MAC_ADDR_DP:
        case MSG_IPv4_DP:
        case MSG_IPv6_DP:
        case MSG_URI_DP:
          return SetupStrDevNetwork;
        default:
          break;
      }
    }

    if ((DevicePathType (Node) == MEDIA_DEVICE_PATH) && (DevicePathSubType (Node) == MEDIA_CDROM_DP)) {
      return SetupStrDevCd;
    }
  }

  Rest = FilePath;
  if (!EFI_ERROR (gBS->LocateDevicePath (&gEfiBlockIoProtocolGuid, &Rest, &Handle)) &&
      !EFI_ERROR (gBS->HandleProtocol (Handle, &gEfiBlockIoProtocolGuid, (VOID **)&BlockIo)) &&
      BlockIo->Media->RemovableMedia && BlockIo->Media->ReadOnly)
  {
    return SetupStrDevCd;
  }

  return SetupStrDevInternal;
}

STATIC
SETUP_STR_ID
LegacyKind (
  IN UINT16  DeviceType
  )
{
  switch (DeviceType) {
    case BBS_TYPE_FLOPPY:           return SetupStrDevFloppy;
    case BBS_TYPE_CDROM:            return SetupStrDevCd;
    case BBS_TYPE_USB:              return SetupStrDevUsb;
    case BBS_TYPE_EMBEDDED_NETWORK: return SetupStrDevNetwork;
    default:                        return SetupStrDevInternal;
  }
}

/** Line for the option BDS boots next, or FALSE when there is none. */
STATIC
BOOLEAN
BootTargetText (
  OUT CHAR16  *Buf,
  IN  UINTN   Size
  )
{
  EFI_BOOT_MANAGER_LOAD_OPTION  *Options;
  EFI_BOOT_MANAGER_LOAD_OPTION  *Pick;
  UINTN                         Count;
  UINTN                         Index;
  UINT16                        *BootNext;
  CHAR16                        Kind[64];
  EFI_DEVICE_PATH_PROTOCOL      *Path;

  Options = EfiBootManagerGetLoadOptions (&Count, LoadOptionTypeBoot);
  if (Options == NULL) {
    return FALSE;
  }

  Pick = NULL;
  GetEfiGlobalVariable2 (L"BootNext", (VOID **)&BootNext, NULL);
  for (Index = 0; Index < Count && BootNext != NULL; Index++) {
    if (Options[Index].OptionNumber == *BootNext) {
      Pick = &Options[Index];
    }
  }

  if (BootNext != NULL) {
    FreePool (BootNext);
  }

  // Options come in BootOrder order; BDS skips inactive and application ones.
  for (Index = 0; Index < Count && Pick == NULL; Index++) {
    if (((Options[Index].Attributes & LOAD_OPTION_ACTIVE) != 0) &&
        ((Options[Index].Attributes & LOAD_OPTION_CATEGORY) == LOAD_OPTION_CATEGORY_BOOT))
    {
      Pick = &Options[Index];
    }
  }

  if (Pick != NULL) {
    Path = Pick->FilePath;
    if ((DevicePathType (Path) == BBS_DEVICE_PATH) && (DevicePathSubType (Path) == BBS_BBS_DP)) {
      Format (Kind, sizeof (Kind), SetupStrDevLegacyFmt, SetupStr (LegacyKind (((BBS_BBS_DEVICE_PATH *)Path)->DeviceType)));
      Format (Buf, Size, SetupStrBootingFromFmt, Kind);
    } else if ((Pick->OptionalDataSize == sizeof (EFI_GUID)) && CompareGuid ((EFI_GUID *)Pick->OptionalData, &mAutoCreatedGuid) &&
               !((DevicePathType (Path) == MEDIA_DEVICE_PATH) && (DevicePathSubType (Path) == MEDIA_PIWG_FW_VOL_DP)))
    {
      // Found by the firmware: name the kind of device, not its model.
      Format (Buf, Size, SetupStrBootingFromFmt, SetupStr (DeviceKind (Path)));
    } else {
      // Registered by an OS or a user: its own name says what it is.
      Format (Buf, Size, SetupStrBootingFmt, Pick->Description);
    }
  }

  EfiBootManagerFreeLoadOptions (Options, Count);
  return (BOOLEAN)(Pick != NULL);
}

//
// ----------------------------------------------------------------- hints
//
STATIC
CONST CHAR16 *
KeyName (
  IN UINT16  Scan
  )
{
  STATIC CONST CHAR16  *Fn[] = { L"F1", L"F2", L"F3", L"F4", L"F5", L"F6", L"F7", L"F8", L"F9", L"F10" };

  if ((Scan >= SCAN_F1) && (Scan <= SCAN_F10)) {
    return Fn[Scan - SCAN_F1];
  }

  switch (Scan) {
    case SCAN_F11:    return L"F11";
    case SCAN_F12:    return L"F12";
    case SCAN_ESC:    return L"Esc";
    case SCAN_DELETE: return L"Del";
    default:          return NULL;
  }
}

/**
  Whether a Key#### variable binds Scan without modifiers, so that the key
  works in this boot. A platform setting may delete the Key#### variable of
  a key it turns off (for example the boot menu key) before the boot
  manager starts its hot key service. With PcdBootTriggerRegisterKeys FALSE
  the platform binds the keys in its own way: TRUE.

  @param[in] Scan  The scan code.

  @retval TRUE   The key is bound, or the keys are not registered here.
  @retval FALSE  No Key#### variable binds the key.
**/
STATIC
BOOLEAN
KeyBound (
  IN UINT16  Scan
  )
{
  CHAR16          *Name;
  CHAR16          *Larger;
  UINTN           NameSize;
  EFI_GUID        Guid;
  UINTN           Size;
  EFI_STATUS      Status;
  EFI_KEY_OPTION  *Opt;
  EFI_INPUT_KEY   *Keys;
  BOOLEAN         Found;

  if (!PcdGetBool (PcdBootTriggerRegisterKeys)) {
    return TRUE;
  }

  NameSize = 128 * sizeof (CHAR16);
  Name     = AllocateZeroPool (NameSize);
  if (Name == NULL) {
    return TRUE;
  }

  Found = FALSE;
  ZeroMem (&Guid, sizeof (Guid));
  while (!Found) {
    Size   = NameSize;
    Status = gRT->GetNextVariableName (&Size, Name, &Guid);
    if (Status == EFI_BUFFER_TOO_SMALL) {
      Larger = ReallocatePool (NameSize, Size, Name);
      if (Larger == NULL) {
        break;
      }

      Name     = Larger;
      NameSize = Size;
      Status   = gRT->GetNextVariableName (&Size, Name, &Guid);
    }

    if (EFI_ERROR (Status)) {
      break;
    }

    if (!CompareGuid (&Guid, &gEfiGlobalVariableGuid) || (StrLen (Name) != 7) || (StrnCmp (Name, L"Key", 3) != 0)) {
      continue;
    }

    GetEfiGlobalVariable2 (Name, (VOID **)&Opt, &Size);
    if (Opt == NULL) {
      continue;
    }

    Keys = (EFI_INPUT_KEY *)(Opt + 1);
    if ((Size >= sizeof (EFI_KEY_OPTION) + sizeof (EFI_INPUT_KEY)) && (Opt->KeyData.PackedValue == (1u << 30)) &&
        (Keys[0].ScanCode == Scan) && (Keys[0].UnicodeChar == CHAR_NULL))
    {
      Found = TRUE;
    }

    FreePool (Opt);
  }

  FreePool (Name);
  return Found;
}

/** Name of platform button Bit (PcdBootTriggerButtonNames, ';' separated). */
STATIC
VOID
ButtonName (
  IN  UINTN   Bit,
  OUT CHAR16  *Buf,
  IN  UINTN   Size
  )
{
  CONST CHAR16  *P;
  UINTN         I;
  UINTN         O;

  P = (CONST CHAR16 *)PcdGetPtr (PcdBootTriggerButtonNames);
  for (I = 0; P != NULL && *P != 0 && I < Bit; P++) {
    I += (*P == L';') ? 1 : 0;
  }

  O = 0;
  while (P != NULL && *P != 0 && *P != L';' && O + 1 < Size / sizeof (CHAR16)) {
    Buf[O++] = *P++;
  }

  Buf[O] = 0;
  if (O == 0) {
    UnicodeSPrint (Buf, Size, SetupStr (SetupStrButtonFmt), (UINT32)(Bit + 1));
  }
}

/**
  "F2 Setup", "F12 Boot menu"; or, when the platform names its buttons,
  "Vol + Setup", "Vol - or tap Boot menu".
**/
STATIC
VOID
HintTexts (
  OUT CHAR16  *Setup,
  OUT CHAR16  *Menu,
  IN  UINTN   Size
  )
{
  CONST BOOT_TRIGGER_ENTRY  *Map;
  UINTN                     Count;
  UINTN                     I;
  UINTN                     SetupBit;
  UINTN                     MenuBit;
  BOOLEAN                   Touch;
  CHAR16                    Name[32];
  CONST CHAR16              *Key;
  CONST CHAR16              *Names;

  Setup[0] = 0;
  Menu[0]  = 0;
  SetupBit = MAX_UINTN;
  MenuBit  = MAX_UINTN;
  Touch    = FALSE;
  Map      = (CONST BOOT_TRIGGER_ENTRY *)PcdGetPtr (PcdBootTriggerMap);
  Count    = PcdGetSize (PcdBootTriggerMap) / sizeof (BOOT_TRIGGER_ENTRY);
  Names    = (CONST CHAR16 *)PcdGetPtr (PcdBootTriggerButtonNames);
  for (I = 0; Map != NULL && I < Count; I++) {
    if ((Map[I].Source & BOOT_TRIGGER_SOURCE_TOUCH) != 0) {
      Touch = Touch || (Map[I].Action == BootTriggerOpenBootMenu);
    } else if ((Map[I].Source & 0xFFFF) != 0) {
      if ((Map[I].Action == BootTriggerOpenSetup) && (SetupBit == MAX_UINTN)) {
        SetupBit = (UINTN)LowBitSet32 (Map[I].Source);
      } else if ((Map[I].Action == BootTriggerOpenBootMenu) && (MenuBit == MAX_UINTN)) {
        MenuBit = (UINTN)LowBitSet32 (Map[I].Source);
      }
    }
  }

  // Buttons only on a platform that names them (it has real ones).
  if ((Names != NULL) && (*Names != 0) && ((SetupBit != MAX_UINTN) || (MenuBit != MAX_UINTN))) {
    if (SetupBit != MAX_UINTN) {
      ButtonName (SetupBit, Name, sizeof (Name));
      UnicodeSPrint (Setup, Size, L"%s %s", Name, SetupStr (SetupStrHintSetup));
    }

    if (MenuBit != MAX_UINTN) {
      ButtonName (MenuBit, Name, sizeof (Name));
      if (Touch) {
        UnicodeSPrint (Menu, Size, L"%s %s %s", Name, SetupStr (SetupStrHintOrTap), SetupStr (SetupStrHintBootMenu));
      } else {
        UnicodeSPrint (Menu, Size, L"%s %s", Name, SetupStr (SetupStrHintBootMenu));
      }
    }

    return;
  }

  Key = KeyName (PcdGet16 (PcdBootTriggerSetupScanCode));
  if ((Key != NULL) && KeyBound (PcdGet16 (PcdBootTriggerSetupScanCode))) {
    UnicodeSPrint (Setup, Size, L"%s %s", Key, SetupStr (SetupStrHintSetup));
  }

  Key = KeyName (PcdGet16 (PcdBootTriggerBootMenuScanCode));
  if ((Key != NULL) && KeyBound (PcdGet16 (PcdBootTriggerBootMenuScanCode))) {
    UnicodeSPrint (Menu, Size, L"%s %s", Key, SetupStr (SetupStrHintBootMenu));
  }
}

//
// --------------------------------------------------------------- footer
//
STATIC
VOID
DrawFooter (
  VOID
  )
{
  CHAR16  Target[128];
  CHAR16  Setup[64];
  CHAR16  Menu[64];
  INT32   M;
  INT32   Th;
  INT32   Y;
  INT32   Gap;
  INT32   Rw;
  INT32   X;

  mHasTarget = BootTargetText (Target, sizeof (Target));
  if (!mHasTarget) {
    StrCpyS (Target, ARRAY_SIZE (Target), SetupStr (SetupStrNoBootDevice));
  }

  HintTexts (Setup, Menu, sizeof (Setup));
  DEBUG ((DEBUG_INFO, "BOOTSCREEN target=\"%s\" setup=\"%s\" menu=\"%s\"\n", Target, Setup, Menu));
  M   = Margin ();
  Th  = BsTextHeight ();
  Gap = Th * 2;
  Y   = mH - M - Th;
  Rw  = BsTextWidth (Setup) + ((Setup[0] != 0 && Menu[0] != 0) ? Gap : 0) + BsTextWidth (Menu);

  // One row: target left, hints right. When they cannot share it, the
  // target moves to the row above.
  BsText (M, (BsTextWidth (Target) + Gap + Rw <= mW - 2 * M) ? Y : Y - Th * 3 / 2, Target, COLOR_TEXT);
  X = mW - M - Rw;
  if (Setup[0] != 0) {
    BsText (X, Y, Setup, COLOR_TEXT);
    X += BsTextWidth (Setup) + Gap;
  }

  if (Menu[0] != 0) {
    BsText (X, Y, Menu, COLOR_TEXT);
  }
}

//
// ------------------------------------------------------------------ bar
//
STATIC
VOID
EFIAPI
BarTick (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  INT32  Next;

  if (mBarShown >= mBarTarget) {
    return;
  }

  // Ease out towards the target: a sixth of the way each tick.
  Next = mBarShown + MAX (1, (mBarTarget - mBarShown) / 6);
  BsFill (mBarX + mBarShown, mBarY, Next - mBarShown, mBarH, COLOR_FILL);
  mBarShown = Next;
}

/** ReadyToBoot: stop the bar timer. */
STATIC
VOID
EFIAPI
StopBar (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  gBS->CloseEvent (Event);
  mBarStopEvent = NULL;
  if (mBarTimer != NULL) {
    gBS->CloseEvent (mBarTimer);
    mBarTimer = NULL;
  }
}

STATIC
VOID
SetupBar (
  VOID
  )
{
  INT32  Scale;

  Scale = MAX (1, MIN (mW, mH) / 800);
  mBarH = 2 * Scale;
  if (mLogoValid) {
    mBarX = mLogoX;
    mBarW = mLogoW;
    mBarY = mLogoY + mLogoH + 24 * Scale;
  } else {
    mBarW = MIN (240 * Scale, mW / 3);
    mBarX = (mW - mBarW) / 2;
    mBarY = mH * 382 / 1000;
  }

  BsFill (mBarX, mBarY, mBarW, mBarH, COLOR_TRACK);
  mBarShown = 0;
  if (mBarTimer == NULL) {
    gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK, BarTick, NULL, &mBarTimer);
    if (mBarTimer != NULL) {
      gBS->SetTimer (mBarTimer, TimerPeriodic, BAR_TICK_MS * 10000);
      // BDS does not call BootLogoDisableLogo: stop the animation when a
      // boot option starts, so the timer never draws over an OS loader.
      if (mBarStopEvent == NULL) {
        EfiCreateEventReadyToBootEx (TPL_CALLBACK, StopBar, NULL, &mBarStopEvent);
      }
    }
  }
}

EFI_STATUS
EFIAPI
BootLogoUpdateProgress (
  IN EFI_GRAPHICS_OUTPUT_BLT_PIXEL  TitleForeground,
  IN EFI_GRAPHICS_OUTPUT_BLT_PIXEL  TitleBackground,
  IN CHAR16                         *Title,
  IN EFI_GRAPHICS_OUTPUT_BLT_PIXEL  ProgressColor,
  IN UINTN                          Progress,
  IN UINTN                          PreviousValue
  )
{
  EFI_BOOT_MANAGER_LOAD_OPTION  Menu;

  if (Progress > 100) {
    return EFI_INVALID_PARAMETER;
  }

  if (!OpenScreen ()) {
    return EFI_UNSUPPORTED;
  }

  // The title and colours of the caller are not used: the layout is fixed.
  if (!mFooterDone) {
    mFooterDone = TRUE;
    DrawFooter ();
    if (mHasTarget) {
      SetupBar ();
    }
  }

  if (!mHasTarget) {
    // Nothing to wait for: open the boot menu when the timeout ends.
    if ((Progress >= 100) && !mMenuOpened && !EFI_ERROR (EfiBootManagerGetBootManagerMenu (&Menu))) {
      mMenuOpened = TRUE;
      EfiBootManagerBoot (&Menu);
      EfiBootManagerFreeLoadOption (&Menu);
    }

    return EFI_SUCCESS;
  }

  mBarTarget = (INT32)(mBarW * (INT32)Progress / 100);
  if (mBarTimer == NULL) {
    BarTick (NULL, NULL);           // no timer: jump
    BsFill (mBarX, mBarY, mBarTarget, mBarH, COLOR_FILL);
    mBarShown = mBarTarget;
  }

  return EFI_SUCCESS;
}
