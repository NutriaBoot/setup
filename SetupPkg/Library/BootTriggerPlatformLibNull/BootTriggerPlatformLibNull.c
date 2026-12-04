/** @file
  BootTriggerPlatformLib for platforms without trigger buttons.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Library/BootTriggerPlatformLib.h>

UINT32
EFIAPI
BootTriggerGetButtons (
  VOID
  )
{
  return 0;
}
