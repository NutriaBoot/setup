/** @file
  Hardware summary rows of Main (HwInfo.c).

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef SETUP_APP_HW_INFO_H_
#define SETUP_APP_HW_INFO_H_

#include <Uefi.h>

/** Append text opcodes (processor, memory, system, board, BIOS) to Ops. */
VOID
SetupAppAddHwInfo (
  IN EFI_HII_HANDLE  Hii,
  IN VOID            *Ops
  );

#endif
