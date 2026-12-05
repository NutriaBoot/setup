/** @file
  Test sensors for the hardware monitor (QEMU has no fan / voltage sensors):
  a SETUP_SENSOR_PROTOCOL whose readings move with every read, the way a
  platform driver for a Super I/O or EC would report them.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Protocol/SetupMonitor.h>
#include <Library/UefiBootServicesTableLib.h>

STATIC SETUP_SENSOR_READING  mRead[] = {
  // Kind                    Name                 Value  Min  Max     Low   High    Valid
  { SetupSensorFan,         L"CPU fan",           1200, 0,    3000,   300,  3000,   TRUE },
  { SetupSensorFan,         L"System fan",        850,  0,    2000,   300,  2000,   TRUE },
  { SetupSensorTemperature, L"Board temperature", 38000, 0,   100000, 0,    70000,  TRUE },
  { SetupSensorVoltage,     L"Vcore",             1150, 0,    1600,   0,    1500,   TRUE },
  { SetupSensorVoltage,     L"+12V",              12096, 0,   14000,  11400, 12600, TRUE },
};

STATIC UINT32  mTick;

/** Triangle wave 0 .. Span .. 0 with period 2 * Span. */
STATIC
INT32
Wave (
  IN UINT32  T,
  IN INT32   Span
  )
{
  INT32  P;

  P = (INT32)(T % (UINT32)(2 * Span));
  return (P < Span) ? P : 2 * Span - P;
}

STATIC
EFI_STATUS
EFIAPI
SensorRead (
  IN  SETUP_SENSOR_PROTOCOL       *This,
  OUT UINTN                       *Count,
  OUT CONST SETUP_SENSOR_READING  **Readings
  )
{
  mTick++;
  mRead[0].Value = 1100 + Wave (mTick * 37, 400);
  mRead[1].Value = 820 + Wave (mTick * 11, 90);
  mRead[2].Value = 37000 + Wave (mTick * 300, 4000);
  mRead[3].Value = 1050 + Wave (mTick * 23, 150);
  mRead[4].Value = 12040 + Wave (mTick * 7, 60);
  *Count         = sizeof (mRead) / sizeof (mRead[0]);
  *Readings      = mRead;
  return EFI_SUCCESS;
}

STATIC SETUP_SENSOR_PROTOCOL  mSensor = { 1, SensorRead };

EFI_STATUS
EFIAPI
SensorTestDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_HANDLE  Handle;

  Handle = NULL;
  return gBS->InstallMultipleProtocolInterfaces (&Handle, &gSetupSensorProtocolGuid, &mSensor, NULL);
}
