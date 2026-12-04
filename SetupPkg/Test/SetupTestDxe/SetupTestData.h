/** @file
  SetupTestDxe data shared with the VFR.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef SETUP_TEST_DATA_H_
#define SETUP_TEST_DATA_H_

#define SETUP_TEST_FORMSET_GUID \
  { 0x3c1f9e27, 0x8d45, 0x4b06, { 0xa9, 0x72, 0x5e, 0x0d, 0xc3, 0x18, 0x6f, 0xb4 } }

#pragma pack(1)
typedef struct {
  UINT8           Check;
  UINT8           Choice;
  UINT16          Num;
  UINT16          Str[16];
  UINT8           Order[4];
  UINT8           Dep;
  UINT8           Locked;
  EFI_HII_DATE    Date;
  EFI_HII_TIME    Time;
  UINT8           Reject;
  UINT16          Pw[16];
  UINT8           SetTarget;       ///< written by EFI_IFR_SET in the expression form
} SETUP_TEST_DATA;

typedef struct {
  UINT16    BufVal;
} SETUP_TEST_BUF;
#pragma pack()

#define FORM_BASIC     1
#define FORM_CALLBACK  2
#define FORM_EXPR      3

/// EFI_REGEX_SYNTAX_TYPE_POSIX_EXTENDED_GUID (literal: the VFR cannot include the protocol header)
#define SETUP_TEST_REGEX_POSIX_GUID   { 0x5F05B20F, 0x4A56, 0xC231, { 0xFA, 0x0B, 0xA7, 0xB1, 0xF1, 0x10, 0x04, 0x1D } }

/// Pre-UEFI 2.3.1 EFI variable storage (added at run time: VfrCompile cannot emit it)
#define VARSTORE_LEGACY  0x4
#define QID_LEGACY       0x1006
#define LABEL_LEGACY_START  0x200
#define LABEL_LEGACY_END    0x201

#define VARSTORE_DATA  0x1
#define VARSTORE_BUF   0x2
#define VARSTORE_NV    0x3

#define LABEL_DYN_START  0x100
#define LABEL_DYN_END    0x101

#define QID_UPDATE    0x1001
#define QID_PASSWORD  0x1002
#define QID_REJECT    0x1003
#define QID_NVA       0x1004
#define QID_BUFVAL    0x1005

#endif
