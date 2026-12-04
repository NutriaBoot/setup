/** @file
  BootTriggerPlatformLib - platform hook that reports pressed buttons
  (volume keys, custom buttons, GPIO/PMIC inputs, state handed over by a
  previous-stage loader).

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef BOOT_TRIGGER_PLATFORM_LIB_H_
#define BOOT_TRIGGER_PLATFORM_LIB_H_

#include <Uefi.h>

#define BOOT_TRIGGER_SOURCE_TOUCH  BIT31

typedef enum {
  BootTriggerNone        = 0,
  BootTriggerOpenSetup   = 1,
  BootTriggerOpenBootMenu = 2,
  BootTriggerContinueBoot = 3
} BOOT_TRIGGER_ACTION;

#pragma pack(1)
typedef struct {
  UINT32    Source;     ///< BIT0..BIT15 buttons, BOOT_TRIGGER_SOURCE_TOUCH
  UINT32    Action;     ///< BOOT_TRIGGER_ACTION
} BOOT_TRIGGER_ENTRY;
#pragma pack()

/**
  Return the bit mask of buttons currently pressed (BIT0..BIT15).
**/
UINT32
EFIAPI
BootTriggerGetButtons (
  VOID
  );

#endif
