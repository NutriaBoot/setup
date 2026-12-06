/** @file
  Shared between SetupApp.c and the VFR.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef SETUP_APP_DATA_H_
#define SETUP_APP_DATA_H_

#include <Guid/SetupPkgGuids.h>

#define SETUP_APP_MAX_BOOT  32

#pragma pack(1)
typedef struct {
  UINT16    Timeout;
  UINT8     Language;                        ///< index + 1 into PlatformLangCodes
  UINT8     Reserved;
  UINT32    BootOrder[SETUP_APP_MAX_BOOT];   ///< Boot#### number + 1, 0 terminated
  UINT32    DriverOrder[SETUP_APP_MAX_BOOT]; ///< Driver#### number + 1, 0 terminated
} SETUP_APP_CONFIG;

#define LABEL_MAIN_START  0x1004
#define LABEL_MAIN_END    0x1005
#define KEY_LANGUAGE      0x2011
#pragma pack()

#define FORM_ROOT      1
#define FORM_MAIN      2
#define FORM_ADVANCED  3
#define FORM_BOOT      4
#define FORM_EXIT      5

#define LABEL_ADV_START   0x1000
#define LABEL_ADV_END     0x1001
#define LABEL_BOOT_START  0x1002
#define LABEL_BOOT_END    0x1003
#define LABEL_MON_START   0x1006     ///< live hardware monitor (GUID opcode)
#define LABEL_MON_END     0x1007
#define LABEL_HW_START    0x1008     ///< hardware summary rows (PcdSetupHwInfo)
#define LABEL_HW_END      0x1009

#define VARSTORE_ID_CONFIG  0x0001

#define KEY_SAVE_EXIT     0x2001
#define KEY_DISCARD_EXIT  0x2002
#define KEY_SAVE          0x2003
#define KEY_DISCARD       0x2004
#define KEY_DEFAULTS      0x2005
#define KEY_BOOT_ORDER    0x2010
#define KEY_DRIVER_ORDER  0x2012
#define KEY_BOOT_ONCE     0x2100     ///< + index
#define KEY_ADV_GOTO      0x2300     ///< + index

#endif
