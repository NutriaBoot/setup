/** @file
  BootTriggerPlatformLib for QEMU test platforms: the pressed-button mask is
  read once from fw_cfg file "opt/org.edk2-ui/buttons" (decimal or 0x hex),
  e.g.  -fw_cfg name=opt/org.edk2-ui/buttons,string=1
  This models a button held while the machine powers on.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/QemuFwCfgLib.h>
#include <Library/BootTriggerPlatformLib.h>

STATIC BOOLEAN  mRead;
STATIC UINT32   mButtons;

UINT32
EFIAPI
BootTriggerGetButtons (
  VOID
  )
{
  FIRMWARE_CONFIG_ITEM  Item;
  UINTN                 Size;
  CHAR8                 Buf[16];

  if (!mRead) {
    mRead = TRUE;
    if (!RETURN_ERROR (QemuFwCfgFindFile ("opt/org.edk2-ui/buttons", &Item, &Size)) && (Size > 0) && (Size < sizeof (Buf))) {
      QemuFwCfgSelectItem (Item);
      QemuFwCfgReadBytes (Size, Buf);
      Buf[Size] = 0;
      mButtons  = (UINT32)(((Buf[0] == '0') && ((Buf[1] == 'x') || (Buf[1] == 'X'))) ? AsciiStrHexToUintn (Buf) : AsciiStrDecimalToUintn (Buf));
    }
  }

  return mButtons;
}
