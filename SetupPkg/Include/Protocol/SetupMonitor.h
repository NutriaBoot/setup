/** @file
  Live hardware monitor shown on the Setup front page (optional, build time).

  SETUP_MONITOR_PROTOCOL (one instance, SetupPkg/HwMonitorDxe) samples the
  system and returns display-ready items: CPU temperature, firmware memory in
  use, uptime and every platform sensor. The Form Browser shows it where a
  form holds the SETUP_IFR_MONITOR_GUID opcode (GUID opcode, no data).

  SETUP_SENSOR_PROTOCOL is the plug-in point for board sensors that only the
  platform knows how to read (Super I/O or EC fan speeds, voltages, board
  temperatures). Any number of instances may be installed.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef SETUP_MONITOR_H_
#define SETUP_MONITOR_H_

#include <Uefi.h>

#define SETUP_MONITOR_PROTOCOL_GUID \
  { 0x5b0d7e41, 0x8c26, 0x4a93, { 0xb1, 0x7f, 0x2e, 0x64, 0xd9, 0x0a, 0xc3, 0x58 } }

#define SETUP_SENSOR_PROTOCOL_GUID \
  { 0x9e3a51c8, 0x47b2, 0x4d0e, { 0xa6, 0x95, 0x13, 0xf8, 0x2c, 0x7d, 0x40, 0xb1 } }

/// EFI_IFR_GUID opcode (no payload) that places the monitor in a form.
#define SETUP_IFR_MONITOR_GUID \
  { 0x0c7f2a95, 0x6e13, 0x4b48, { 0x9d, 0x21, 0x84, 0x5a, 0xe0, 0x3b, 0x76, 0xcf } }

typedef enum {
  SetupMonitorOk = 0,
  SetupMonitorWarn,          ///< outside the normal range
  SetupMonitorCritical
} SETUP_MONITOR_STATE;

#define SETUP_MONITOR_LEVEL_MAX  1000

typedef struct {
  CONST CHAR16    *Label;          ///< "CPU temperature"
  CONST CHAR16    *Value;          ///< "54 °C" (display ready)
  BOOLEAN         Gauge;           ///< Level and History are valid
  UINT16          Level;           ///< 0 .. SETUP_MONITOR_LEVEL_MAX
  UINT8           State;           ///< SETUP_MONITOR_STATE
  UINTN           HistoryCount;
  CONST UINT16    *History;        ///< past levels, oldest first (last = Level)
} SETUP_MONITOR_ITEM;

typedef struct _SETUP_MONITOR_PROTOCOL SETUP_MONITOR_PROTOCOL;

/**
  Take a new sample. The returned items stay valid until the next call.
**/
typedef
EFI_STATUS
(EFIAPI *SETUP_MONITOR_SAMPLE)(
  IN  SETUP_MONITOR_PROTOCOL    *This,
  OUT UINTN                     *Count,
  OUT CONST SETUP_MONITOR_ITEM  **Items
  );

struct _SETUP_MONITOR_PROTOCOL {
  UINT32                  Revision;
  UINT32                  IntervalMs;     ///< sampling interval the display should use
  SETUP_MONITOR_SAMPLE    Sample;
};

//
// Platform sensors
//
typedef enum {
  SetupSensorTemperature = 0,   ///< milli-degrees Celsius
  SetupSensorFan,               ///< RPM
  SetupSensorVoltage,           ///< millivolts
  SetupSensorPower,             ///< milliwatts
  SetupSensorPercent            ///< tenths of a percent (0 .. 1000)
} SETUP_SENSOR_KIND;

typedef struct {
  UINT32          Kind;           ///< SETUP_SENSOR_KIND
  CONST CHAR16    *Name;          ///< "CPU fan", "+12V"
  INT32           Value;
  INT32           Min;            ///< gauge range, same unit as Value
  INT32           Max;
  INT32           Low;            ///< below: warning (Low <= Min: none)
  INT32           High;           ///< above: warning (High >= Max: none)
  BOOLEAN         Valid;          ///< FALSE: not readable now
} SETUP_SENSOR_READING;

typedef struct _SETUP_SENSOR_PROTOCOL SETUP_SENSOR_PROTOCOL;

/**
  Read every sensor of this instance. The array stays valid until the next call.
**/
typedef
EFI_STATUS
(EFIAPI *SETUP_SENSOR_READ)(
  IN  SETUP_SENSOR_PROTOCOL       *This,
  OUT UINTN                       *Count,
  OUT CONST SETUP_SENSOR_READING  **Readings
  );

struct _SETUP_SENSOR_PROTOCOL {
  UINT32               Revision;
  SETUP_SENSOR_READ    Read;
};

extern EFI_GUID  gSetupMonitorProtocolGuid;
extern EFI_GUID  gSetupSensorProtocolGuid;
extern EFI_GUID  gSetupIfrMonitorGuid;

#endif
