/** @file
  Live hardware monitor for the Setup front page (SETUP_MONITOR_PROTOCOL).

  Each sample reads:
    - CPU temperature: Intel digital thermal sensor (package or core) or AMD
      Zen SMN thermal register; only when the processor reports it.
    - CPU clock: effective frequency from APERF / MPERF when available.
    - Memory in use: firmware memory map (used / usable).
    - Uptime: real-time clock since this driver started (close to power-on).
    - Every SETUP_SENSOR_PROTOCOL reading (fans, voltages, board sensors).
  Gauges keep a short history for the display's graph.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Protocol/SetupMonitor.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/HiiLib.h>
#include <Library/PrintLib.h>
#include <Library/PcdLib.h>
#include <Library/DebugLib.h>
#if defined (MDE_CPU_X64) || defined (MDE_CPU_IA32)
  #include <PiDxe.h>
  #include <Protocol/MpService.h>
  #include <Library/PciLib.h>
#endif

#define MON_MAX_ITEMS  32
#define MON_HISTORY    60
#define MON_VALUE_LEN  40
#define MON_MAX_PKG    8      ///< processor packages (sockets) shown separately

extern UINT8  HwMonitorDxeStrings[];

typedef struct {
  SETUP_MONITOR_ITEM    Pub;
  CHAR16                Value[MON_VALUE_LEN];
  UINT16                History[MON_HISTORY];
  CONST VOID            *Key;      ///< what the slot shows (keeps its history across samples)
} MON_SLOT;

STATIC MON_SLOT                mSlot[MON_MAX_ITEMS];
STATIC SETUP_MONITOR_ITEM      mOut[MON_MAX_ITEMS];
STATIC UINTN                   mCount;
STATIC EFI_HII_HANDLE          mHii;
STATIC CHAR16                  *mLabel[4];
STATIC UINT64                  mStartSec;
STATIC SETUP_SENSOR_PROTOCOL   **mSensors;
STATIC UINTN                   mSensorCount;
STATIC BOOLEAN                 mSensorsFound;

// Keys of the built-in items (addresses only identify the slot).
STATIC CONST UINT8  mKeyTemp[MON_MAX_PKG] = { 0 };
STATIC CHAR16       mPkgLabel[MON_MAX_PKG][48];
STATIC CONST UINT8  mKeyClock = 0;
STATIC CONST UINT8  mKeyMem   = 0;
STATIC CONST UINT8  mKeyUp    = 0;

//
// ---------------------------------------------------------------- formatting
//
STATIC
VOID
Thousands (
  OUT CHAR16  *Buf,
  IN  UINTN   Size,
  IN  UINT64  N
  )
{
  CHAR16  Tmp[32];
  UINTN   Len;
  UINTN   I;
  UINTN   O;

  UnicodeSPrint (Tmp, sizeof (Tmp), L"%lu", N);
  Len = StrLen (Tmp);
  O   = 0;
  for (I = 0; I < Len && O + 2 < Size / sizeof (CHAR16); I++) {
    if ((I > 0) && (((Len - I) % 3) == 0)) {
      Buf[O++] = L',';
    }

    Buf[O++] = Tmp[I];
  }

  Buf[O] = 0;
}

/** "63 / 511 MB" or "0.4 / 31.9 GB": one unit, chosen by the total. */
STATIC
VOID
UsedOfTotal (
  OUT CHAR16  *Buf,
  IN  UINTN   Size,
  IN  UINT64  Used,
  IN  UINT64  Total
  )
{
  UINT64  U;
  UINT64  T;
  CHAR16  A[24];
  CHAR16  B[24];

  U = DivU64x32 (Used, SIZE_1MB);
  T = DivU64x32 (Total, SIZE_1MB);
  if (T < 10240) {
    Thousands (A, sizeof (A), U);
    Thousands (B, sizeof (B), T);
    UnicodeSPrint (Buf, Size, L"%s / %s MB", A, B);
  } else {
    UnicodeSPrint (
      Buf,
      Size,
      L"%lu.%lu / %lu.%lu GB",
      DivU64x32 (U, 1024),
      DivU64x32 (MultU64x32 (U % 1024, 10), 1024),
      DivU64x32 (T, 1024),
      DivU64x32 (MultU64x32 (T % 1024, 10), 1024)
      );
  }
}

STATIC
UINT16
LevelOf (
  IN INT64  Value,
  IN INT64  Min,
  IN INT64  Max
  )
{
  if (Max <= Min) {
    return 0;
  }

  if (Value <= Min) {
    return 0;
  }

  if (Value >= Max) {
    return SETUP_MONITOR_LEVEL_MAX;
  }

  return (UINT16)DivS64x64Remainder (MultS64x64 (Value - Min, SETUP_MONITOR_LEVEL_MAX), Max - Min, NULL);
}

//
// ---------------------------------------------------------------- slots
//
STATIC
MON_SLOT *
Slot (
  IN CONST VOID    *Key,
  IN CONST CHAR16  *Label
  )
{
  UINTN     I;
  MON_SLOT  *S;

  for (I = 0; I < MON_MAX_ITEMS; I++) {
    if (mSlot[I].Key == Key) {
      S = &mSlot[I];
      goto Found;
    }
  }

  for (I = 0; I < MON_MAX_ITEMS; I++) {
    if (mSlot[I].Key == NULL) {
      S      = &mSlot[I];
      S->Key = Key;
      goto Found;
    }
  }

  return NULL;

Found:
  S->Pub.Label = Label;
  S->Pub.Value = S->Value;
  return S;
}

STATIC
VOID
Emit (
  IN MON_SLOT  *S,
  IN BOOLEAN   Gauge,
  IN UINT16    Level,
  IN UINT8     State
  )
{
  if ((S == NULL) || (mCount >= MON_MAX_ITEMS)) {
    return;
  }

  S->Pub.Gauge = Gauge;
  S->Pub.State = State;
  if (Gauge) {
    S->Pub.Level = MIN (Level, SETUP_MONITOR_LEVEL_MAX);
    if (S->Pub.HistoryCount == MON_HISTORY) {
      CopyMem (&S->History[0], &S->History[1], (MON_HISTORY - 1) * sizeof (UINT16));
      S->Pub.HistoryCount--;
    }

    S->History[S->Pub.HistoryCount++] = S->Pub.Level;
    S->Pub.History                    = S->History;
  } else {
    S->Pub.HistoryCount = 0;
    S->Pub.History      = NULL;
  }

  CopyMem (&mOut[mCount++], &S->Pub, sizeof (SETUP_MONITOR_ITEM));
}

//
// ---------------------------------------------------------------- processor
//
#if defined (MDE_CPU_X64) || defined (MDE_CPU_IA32)

STATIC BOOLEAN  mCpuProbed;
STATIC BOOLEAN  mIntelDts;
STATIC BOOLEAN  mIntelPkg;
STATIC BOOLEAN  mAmdSmn;
STATIC UINT32   mTjMax;
STATIC BOOLEAN  mAperf;
STATIC UINT64   mTscHz;
STATIC UINT32   mMaxMhz;
STATIC UINT64   mLastAperf;
STATIC UINT64   mLastMperf;

// Packages: one enabled processor of each, read there (the BSP for its own).
STATIC EFI_MP_SERVICES_PROTOCOL  *mMp;
STATIC UINTN                     mBsp;
STATIC UINTN                     mPkgCount;
STATIC UINTN                     mPkgCpu[MON_MAX_PKG];
STATIC UINT32                    mPkgId[MON_MAX_PKG];
// AMD: buses of the root complexes like 0:0.0 (one or more per package).
STATIC UINT8                     mRcBus[32];
STATIC UINTN                     mRcCount;

typedef struct {
  UINT32    Msr;
  UINT64    Value;
} MSR_READ;

/** Runs on an application processor: no boot services here. */
STATIC
VOID
EFIAPI
ReadMsrOnAp (
  IN OUT VOID  *Arg
  )
{
  ((MSR_READ *)Arg)->Value = AsmReadMsr64 (((MSR_READ *)Arg)->Msr);
}

STATIC
VOID
ProbePackages (
  VOID
  )
{
  UINTN                      All;
  UINTN                      Enabled;
  UINTN                      I;
  UINTN                      P;
  UINTN                      J;
  EFI_PROCESSOR_INFORMATION  Info;
  UINT32                     Tmp;
  UINTN                      TmpCpu;

  mPkgCount  = 1;
  mPkgCpu[0] = 0;
  mPkgId[0]  = 0;
  if (EFI_ERROR (gBS->LocateProtocol (&gEfiMpServiceProtocolGuid, NULL, (VOID **)&mMp)) ||
      EFI_ERROR (mMp->WhoAmI (mMp, &mBsp)) ||
      EFI_ERROR (mMp->GetNumberOfProcessors (mMp, &All, &Enabled)))
  {
    mMp = NULL;
    return;
  }

  mPkgCount = 0;
  for (I = 0; I < All; I++) {
    if (EFI_ERROR (mMp->GetProcessorInfo (mMp, I, &Info)) || ((Info.StatusFlag & PROCESSOR_ENABLED_BIT) == 0)) {
      continue;
    }

    for (P = 0; P < mPkgCount && mPkgId[P] != Info.Location.Package; P++) {
    }

    if (P == mPkgCount) {
      if (mPkgCount == MON_MAX_PKG) {
        continue;
      }

      mPkgCount++;
      mPkgId[P]  = Info.Location.Package;
      mPkgCpu[P] = I;
    } else if (I == mBsp) {
      mPkgCpu[P] = I;                       // the BSP reads its own package directly
    }
  }

  if (mPkgCount == 0) {
    mPkgCount  = 1;
    mPkgCpu[0] = mBsp;
  }

  // In package order (socket 0 first).
  for (I = 0; I < mPkgCount; I++) {
    for (J = I + 1; J < mPkgCount; J++) {
      if (mPkgId[J] < mPkgId[I]) {
        Tmp        = mPkgId[I];
        mPkgId[I]  = mPkgId[J];
        mPkgId[J]  = Tmp;
        TmpCpu     = mPkgCpu[I];
        mPkgCpu[I] = mPkgCpu[J];
        mPkgCpu[J] = TmpCpu;
      }
    }
  }

  DEBUG ((DEBUG_INFO, "HWMON packages=%u processors=%u\n", (UINT32)mPkgCount, (UINT32)Enabled));
}

STATIC
VOID
ProbeCpu (
  VOID
  )
{
  UINT32   MaxLeaf;
  UINT32   Ebx;
  UINT32   Ecx;
  UINT32   Edx;
  UINT32   Eax;
  UINT32   Family;
  UINT32   Model;
  UINT32   Id;
  UINTN    Bus;
  UINT64   T0;
  BOOLEAN  Intel;
  BOOLEAN  Amd;

  mCpuProbed = TRUE;
  ProbePackages ();
  AsmCpuid (0, &MaxLeaf, &Ebx, &Ecx, &Edx);
  // "GenuineIntel" / "AuthenticAMD" (EBX, EDX, ECX)
  Intel = (BOOLEAN)((Ebx == 0x756E6547) && (Edx == 0x49656E69) && (Ecx == 0x6C65746E));
  Amd   = (BOOLEAN)((Ebx == 0x68747541) && (Edx == 0x69746E65) && (Ecx == 0x444D4163));
  AsmCpuid (1, &Eax, NULL, NULL, NULL);
  Family = (Eax >> 8) & 0xF;
  Model  = ((Eax >> 4) & 0xF) | (((Eax >> 16) & 0xF) << 4);
  if (Family == 0xF) {
    Family += (Eax >> 20) & 0xFF;
  }

  if (Intel && (MaxLeaf >= 6)) {
    AsmCpuid (6, &Eax, NULL, &Ecx, NULL);
    mIntelDts = (BOOLEAN)((Eax & BIT0) != 0);
    mIntelPkg = (BOOLEAN)((Eax & BIT6) != 0);
    mAperf    = (BOOLEAN)((Ecx & BIT0) != 0);
    if (mIntelDts && (Family == 6) && (Model >= 0x1A)) {
      // MSR_TEMPERATURE_TARGET exists from Nehalem on; older parts: 100 °C.
      mTjMax = (UINT32)((AsmReadMsr64 (0x1A2) >> 16) & 0xFF);
    }

    if ((mTjMax < 50) || (mTjMax > 130)) {
      mTjMax = 100;
    }

    if (MaxLeaf >= 0x16) {
      AsmCpuid (0x16, NULL, &Ebx, NULL, NULL);
      mMaxMhz = Ebx & 0xFFFF;
    }
  }

  // Zen (family 17h+) with the AMD root complex at 0:0.0 (SMN index/data at
  // 0x60/0x64; another host bridge, e.g. a VM's, has other registers there).
  // Every die / socket has such a root complex on a bus of its own.
  if (Amd && (Family >= 0x17) && (PciRead16 (PCI_LIB_ADDRESS (0, 0, 0, 0)) == 0x1022)) {
    mAmdSmn = TRUE;
    mTjMax  = 95;
    Id      = PciRead32 (PCI_LIB_ADDRESS (0, 0, 0, 0));
    for (Bus = 0; Bus < 256 && mRcCount < ARRAY_SIZE (mRcBus); Bus++) {
      if (PciRead32 (PCI_LIB_ADDRESS (Bus, 0, 0, 0)) == Id) {
        mRcBus[mRcCount++] = (UINT8)Bus;
      }
    }

    AsmCpuid (0x80000000, &Eax, NULL, NULL, NULL);
    if (Eax >= 0x80000007) {
      AsmCpuid (6, NULL, NULL, &Ecx, NULL);
      mAperf = (BOOLEAN)((Ecx & BIT0) != 0);
    }
  }

  if (mAperf) {
    // TSC rate over 20 ms (the reference of MPERF).
    T0 = AsmReadTsc ();
    gBS->Stall (20000);
    mTscHz     = MultU64x32 (AsmReadTsc () - T0, 50);
    mLastAperf = AsmReadMsr64 (0xE8);
    mLastMperf = AsmReadMsr64 (0xE7);
    if (mMaxMhz == 0) {
      mMaxMhz = (UINT32)DivU64x32 (mTscHz, 1000000);
    }
  }
}

/** Intel: temperature of package Pkg (milli-degrees), or FALSE. */
STATIC
BOOLEAN
IntelTemperature (
  IN  UINTN  Pkg,
  OUT INT32  *MilliC
  )
{
  MSR_READ  R;

  R.Msr   = mIntelPkg ? 0x1B1 : 0x19C;        // IA32_PACKAGE_THERM_STATUS / IA32_THERM_STATUS
  R.Value = 0;
  if ((mMp == NULL) || (mPkgCpu[Pkg] == mBsp)) {
    ReadMsrOnAp (&R);
  } else if (EFI_ERROR (mMp->StartupThisAP (mMp, ReadMsrOnAp, mPkgCpu[Pkg], NULL, 50000, &R, NULL))) {
    return FALSE;
  }

  if (!mIntelPkg && ((R.Value & BIT31) == 0)) {
    return FALSE;                               // reading not valid
  }

  *MilliC = ((INT32)mTjMax - (INT32)(RShiftU64 (R.Value, 16) & 0x7F)) * 1000;
  return TRUE;
}

/** AMD: hottest die of package Pkg (root complexes split evenly), or FALSE. */
STATIC
BOOLEAN
AmdTemperature (
  IN  UINTN  Pkg,
  OUT INT32  *MilliC
  )
{
  UINTN   Per;
  UINTN   I;
  UINT32  S;
  INT32   T;
  BOOLEAN Any;

  if ((mPkgCount > 1) && ((mRcCount % mPkgCount) == 0)) {
    Per = mRcCount / mPkgCount;
  } else if (Pkg == 0) {
    Per = mRcCount;                             // cannot tell them apart: one reading
  } else {
    return FALSE;
  }

  Any = FALSE;
  for (I = Pkg * Per; I < (Pkg + 1) * Per; I++) {
    PciWrite32 (PCI_LIB_ADDRESS (mRcBus[I], 0, 0, 0x60), 0x00059800);    // THM_TCON_CUR_TMP
    S = PciRead32 (PCI_LIB_ADDRESS (mRcBus[I], 0, 0, 0x64));
    T = (INT32)(S >> 21) * 125;
    if ((S & BIT19) != 0) {
      T -= 49000;                                                        // -49 °C range select
    }

    if (!Any || (T > *MilliC)) {
      *MilliC = T;
    }

    Any = TRUE;
  }

  return Any;
}

/** Temperatures per package (milli-degrees); returns how many were read. */
STATIC
UINTN
CpuTemperatures (
  OUT INT32    *MilliC,
  OUT BOOLEAN  *Valid
  )
{
  UINTN  P;
  UINTN  N;

  N = 0;
  for (P = 0; P < mPkgCount; P++) {
    Valid[P] = FALSE;
    if (mIntelDts) {
      Valid[P] = IntelTemperature (P, &MilliC[P]);
    } else if (mAmdSmn) {
      Valid[P] = AmdTemperature (P, &MilliC[P]);
    }

    N += Valid[P] ? 1 : 0;
  }

  return N;
}

/** Effective MHz since the previous call, or 0. */
STATIC
UINT32
CpuClock (
  VOID
  )
{
  UINT64  A;
  UINT64  M;
  UINT64  Da;
  UINT64  Dm;

  if (!mAperf || (mTscHz == 0)) {
    return 0;
  }

  A          = AsmReadMsr64 (0xE8);
  M          = AsmReadMsr64 (0xE7);
  Da         = A - mLastAperf;
  Dm         = M - mLastMperf;
  mLastAperf = A;
  mLastMperf = M;
  if (Dm == 0) {
    return 0;
  }

  return (UINT32)DivU64x64Remainder (MultU64x64 (DivU64x32 (mTscHz, 1000), Da), MultU64x32 (Dm, 1000), NULL);
}

STATIC
INT32
TjMaxMilli (
  VOID
  )
{
  return (INT32)mTjMax * 1000;
}

STATIC
UINT32
MaxMhz (
  IN UINT32  Now
  )
{
  return MAX (mMaxMhz, Now);
}

#else

STATIC UINTN  mPkgCount = 1;

STATIC
INT32
TjMaxMilli (
  VOID
  )
{
  return 100000;
}

STATIC
UINT32
MaxMhz (
  IN UINT32  Now
  )
{
  return Now;
}

STATIC
UINTN
CpuTemperatures (
  OUT INT32    *MilliC,
  OUT BOOLEAN  *Valid
  )
{
  Valid[0] = FALSE;
  return 0;
}

STATIC
UINT32
CpuClock (
  VOID
  )
{
  return 0;
}

#endif

//
// ---------------------------------------------------------------- memory
//
STATIC
BOOLEAN
MemoryUse (
  OUT UINT64  *Used,
  OUT UINT64  *Total
  )
{
  EFI_MEMORY_DESCRIPTOR  *Map;
  EFI_MEMORY_DESCRIPTOR  *D;
  UINTN                  Size;
  UINTN                  Key;
  UINTN                  DescSize;
  UINT32                 Ver;
  EFI_STATUS             Status;
  UINT64                 Free;
  UINT64                 All;
  UINT8                  *P;

  Size   = 0;
  Map    = NULL;
  Status = gBS->GetMemoryMap (&Size, NULL, &Key, &DescSize, &Ver);
  if (Status != EFI_BUFFER_TOO_SMALL) {
    return FALSE;
  }

  Size += 8 * DescSize;
  Map   = AllocatePool (Size);
  if (Map == NULL) {
    return FALSE;
  }

  Status = gBS->GetMemoryMap (&Size, Map, &Key, &DescSize, &Ver);
  if (EFI_ERROR (Status)) {
    FreePool (Map);
    return FALSE;
  }

  Free = 0;
  All  = 0;
  for (P = (UINT8 *)Map; P < (UINT8 *)Map + Size; P += DescSize) {
    D = (EFI_MEMORY_DESCRIPTOR *)P;
    switch (D->Type) {
      case EfiConventionalMemory:
        Free += D->NumberOfPages;
        All  += D->NumberOfPages;
        break;
      case EfiLoaderCode:
      case EfiLoaderData:
      case EfiBootServicesCode:
      case EfiBootServicesData:
      case EfiRuntimeServicesCode:
      case EfiRuntimeServicesData:
      case EfiACPIReclaimMemory:
      case EfiACPIMemoryNVS:
        All += D->NumberOfPages;
        break;
      default:
        break;
    }
  }

  FreePool (Map);
  *Used  = EFI_PAGES_TO_SIZE ((UINTN)(All - Free));
  *Total = EFI_PAGES_TO_SIZE ((UINTN)All);
  return (BOOLEAN)(All > 0);
}

//
// ---------------------------------------------------------------- uptime
//
STATIC
UINT64
EpochSeconds (
  IN EFI_TIME  *T
  )
{
  INT64  Y;
  INT64  M;
  INT64  Era;
  INT64  Yoe;
  INT64  Doy;
  INT64  Doe;
  INT64  Days;

  // days_from_civil (proleptic Gregorian)
  Y    = (INT64)T->Year - ((T->Month <= 2) ? 1 : 0);
  M    = T->Month;
  Era  = Y / 400;
  Yoe  = Y - Era * 400;
  Doy  = (153 * (M + ((M > 2) ? -3 : 9)) + 2) / 5 + T->Day - 1;
  Doe  = Yoe * 365 + Yoe / 4 - Yoe / 100 + Doy;
  Days = Era * 146097 + Doe - 719468;
  return (UINT64)(Days * 86400 + T->Hour * 3600 + T->Minute * 60 + T->Second);
}

STATIC
BOOLEAN
NowSeconds (
  OUT UINT64  *Sec
  )
{
  EFI_TIME  T;

  if (EFI_ERROR (gRT->GetTime (&T, NULL))) {
    return FALSE;
  }

  *Sec = EpochSeconds (&T);
  return TRUE;
}

//
// ---------------------------------------------------------------- sensors
//
STATIC
VOID
FindSensors (
  VOID
  )
{
  EFI_HANDLE  *Handles;
  UINTN       N;
  UINTN       I;

  mSensorsFound = TRUE;
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gSetupSensorProtocolGuid, NULL, &N, &Handles))) {
    return;
  }

  mSensors = AllocateZeroPool (N * sizeof (SETUP_SENSOR_PROTOCOL *));
  if (mSensors != NULL) {
    for (I = 0; I < N; I++) {
      if (!EFI_ERROR (gBS->HandleProtocol (Handles[I], &gSetupSensorProtocolGuid, (VOID **)&mSensors[mSensorCount]))) {
        mSensorCount++;
      }
    }
  }

  FreePool (Handles);
}

STATIC
VOID
SensorText (
  IN  CONST SETUP_SENSOR_READING  *R,
  OUT CHAR16                      *Buf,
  IN  UINTN                       Size
  )
{
  CHAR16  N[24];
  INT32   V;
  CHAR16  *Sign;

  V    = R->Value;
  Sign = L"";
  if ((V < 0) && (R->Kind != SetupSensorFan)) {
    Sign = L"-";
    V    = -V;
  }

  switch (R->Kind) {
    case SetupSensorTemperature:
      UnicodeSPrint (Buf, Size, L"%s%d \x00B0" L"C", Sign, (V + 500) / 1000);
      break;
    case SetupSensorFan:
      Thousands (N, sizeof (N), (UINT64)MAX (V, 0));
      UnicodeSPrint (Buf, Size, L"%s RPM", N);
      break;
    case SetupSensorVoltage:
      UnicodeSPrint (Buf, Size, L"%s%d.%02d V", Sign, V / 1000, ((V % 1000) + 5) / 10 % 100);
      break;
    case SetupSensorPower:
      UnicodeSPrint (Buf, Size, L"%s%d.%d W", Sign, V / 1000, (V % 1000) / 100);
      break;
    default:
      UnicodeSPrint (Buf, Size, L"%s%d.%d %%", Sign, V / 10, V % 10);
      break;
  }
}

//
// ---------------------------------------------------------------- protocol
//
STATIC
CONST CHAR16 *
Label (
  IN UINTN          Index,
  IN EFI_STRING_ID  Id
  )
{
  if (mLabel[Index] != NULL) {
    FreePool (mLabel[Index]);
  }

  // Current language at every sample (it can change in Setup).
  mLabel[Index] = HiiGetString (mHii, Id, NULL);
  return (mLabel[Index] != NULL) ? mLabel[Index] : L"";
}

STATIC
EFI_STATUS
EFIAPI
MonitorSample (
  IN  SETUP_MONITOR_PROTOCOL    *This,
  OUT UINTN                     *Count,
  OUT CONST SETUP_MONITOR_ITEM  **Items
  )
{
  MON_SLOT                    *S;
  INT32                       MilliC[MON_MAX_PKG];
  BOOLEAN                     Valid[MON_MAX_PKG];
  UINTN                       P;
  CHAR16                      *Fmt;
  UINT32                      Mhz;
  UINT64                      Used;
  UINT64                      Total;
  UINT64                      Now;
  UINT64                      Up;
  UINTN                       I;
  UINTN                       J;
  UINTN                       N;
  CONST SETUP_SENSOR_READING  *R;
  UINT8                       State;
  INT32                       TjMax;
  CHAR16                      A[24];

  if ((Count == NULL) || (Items == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  mCount = 0;
 #if defined (MDE_CPU_X64) || defined (MDE_CPU_IA32)
  if (!mCpuProbed) {
    ProbeCpu ();
  }

 #endif

  if (CpuTemperatures (MilliC, Valid) > 0) {
    TjMax = TjMaxMilli ();
    for (P = 0; P < mPkgCount; P++) {
      if (!Valid[P]) {
        continue;
      }

      if (mPkgCount == 1) {
        S = Slot (&mKeyTemp[0], Label (0, STRING_TOKEN (STR_MON_CPU_TEMP)));
      } else {
        // "CPU 1 temperature", "CPU 2 temperature": one per socket
        Fmt = HiiGetString (mHii, STRING_TOKEN (STR_MON_CPU_N_TEMP), NULL);
        UnicodeSPrint (mPkgLabel[P], sizeof (mPkgLabel[P]), (Fmt != NULL) ? Fmt : L"CPU %u", (UINT32)(P + 1));
        if (Fmt != NULL) {
          FreePool (Fmt);
        }

        S = Slot (&mKeyTemp[P], mPkgLabel[P]);
      }

      if (S != NULL) {
        UnicodeSPrint (S->Value, sizeof (S->Value), L"%d \x00B0" L"C", (MilliC[P] + 500) / 1000);
        State = (MilliC[P] >= TjMax - 5000) ? SetupMonitorCritical : (MilliC[P] >= TjMax - 15000) ? SetupMonitorWarn : SetupMonitorOk;
        Emit (S, TRUE, LevelOf (MilliC[P], 0, TjMax), State);
      }
    }
  }

  Mhz = CpuClock ();
  if (Mhz > 0) {
    S = Slot (&mKeyClock, Label (1, STRING_TOKEN (STR_MON_CPU_CLOCK)));
    if (S != NULL) {
      Thousands (A, sizeof (A), Mhz);
      UnicodeSPrint (S->Value, sizeof (S->Value), L"%s MHz", A);
      Emit (S, TRUE, LevelOf (Mhz, 0, MaxMhz (Mhz)), SetupMonitorOk);
    }
  }

  if (MemoryUse (&Used, &Total)) {
    S = Slot (&mKeyMem, Label (2, STRING_TOKEN (STR_MON_MEMORY)));
    if (S != NULL) {
      UsedOfTotal (S->Value, sizeof (S->Value), Used, Total);
      Emit (S, TRUE, LevelOf ((INT64)DivU64x32 (Used, SIZE_1KB), 0, (INT64)DivU64x32 (Total, SIZE_1KB)), SetupMonitorOk);
    }
  }

  if (!mSensorsFound) {
    FindSensors ();
  }

  for (I = 0; I < mSensorCount; I++) {
    N = 0;
    R = NULL;
    if (EFI_ERROR (mSensors[I]->Read (mSensors[I], &N, &R)) || (R == NULL)) {
      continue;
    }

    for (J = 0; J < N; J++) {
      if (!R[J].Valid || (R[J].Name == NULL)) {
        continue;
      }

      // The slot follows the sensor (protocol instance + index).
      S = Slot ((UINT8 *)mSensors[I] + J + 1, R[J].Name);
      if (S == NULL) {
        break;
      }

      SensorText (&R[J], S->Value, sizeof (S->Value));
      State = (((R[J].Low > R[J].Min) && (R[J].Value < R[J].Low)) ||
               ((R[J].High < R[J].Max) && (R[J].Value > R[J].High))) ? SetupMonitorWarn : SetupMonitorOk;
      Emit (S, TRUE, LevelOf (R[J].Value, R[J].Min, R[J].Max), State);
    }
  }

  if (NowSeconds (&Now)) {
    S = Slot (&mKeyUp, Label (3, STRING_TOKEN (STR_MON_UPTIME)));
    if (S != NULL) {
      Up = (Now >= mStartSec) ? Now - mStartSec : 0;
      UnicodeSPrint (
        S->Value,
        sizeof (S->Value),
        L"%lu:%02lu:%02lu",
        DivU64x32 (Up, 3600),
        DivU64x32 (Up, 60) % 60,
        Up % 60
        );
      Emit (S, FALSE, 0, SetupMonitorOk);
    }
  }

  *Count = mCount;
  *Items = mOut;
  return EFI_SUCCESS;
}

STATIC SETUP_MONITOR_PROTOCOL  mMonitor = {
  1,
  1000,
  MonitorSample
};

EFI_STATUS
EFIAPI
HwMonitorDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_HANDLE  Handle;

  mHii = HiiAddPackages (&gEfiCallerIdGuid, ImageHandle, HwMonitorDxeStrings, NULL);
  if (mHii == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  if (!NowSeconds (&mStartSec)) {
    mStartSec = 0;
  }

  mMonitor.IntervalMs = MAX (PcdGet32 (PcdSetupMonitorIntervalMs), 250);
  Handle              = NULL;
  return gBS->InstallMultipleProtocolInterfaces (&Handle, &gSetupMonitorProtocolGuid, &mMonitor, NULL);
}
