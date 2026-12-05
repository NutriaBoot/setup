/** @file
  Hardware summary on Main (PcdSetupHwInfo): processor, memory, system,
  board and BIOS, read from SMBIOS (CPUID for the x86 processor name and MP
  services for the thread count). Rows whose source is missing are left out.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <PiDxe.h>
#include <IndustryStandard/SmBios.h>
#include <Guid/SmBios.h>
#include <Protocol/MpService.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/PrintLib.h>
#include <Library/HiiLib.h>
#include "HwInfo.h"

STATIC UINT8  *mTable;
STATIC UINTN  mTableSize;

STATIC
VOID
FindTable (
  VOID
  )
{
  SMBIOS_TABLE_3_0_ENTRY_POINT  *E3;
  SMBIOS_TABLE_ENTRY_POINT      *E2;

  if (!EFI_ERROR (EfiGetSystemConfigurationTable (&gEfiSmbios3TableGuid, (VOID **)&E3)) && (E3 != NULL)) {
    mTable     = (UINT8 *)(UINTN)E3->TableAddress;
    mTableSize = E3->TableMaximumSize;
    return;
  }

  if (!EFI_ERROR (EfiGetSystemConfigurationTable (&gEfiSmbiosTableGuid, (VOID **)&E2)) && (E2 != NULL)) {
    mTable     = (UINT8 *)(UINTN)E2->TableAddress;
    mTableSize = E2->TableLength;
  }
}

/** End of a structure (after its string set). */
STATIC
UINT8 *
NextStruct (
  IN UINT8  *P
  )
{
  UINT8  *S;

  S = P + ((SMBIOS_STRUCTURE *)P)->Length;
  while ((S + 1 < mTable + mTableSize) && !((S[0] == 0) && (S[1] == 0))) {
    S++;
  }

  return S + 2;
}

/** Index-th structure of Type (0 based), or NULL. */
STATIC
SMBIOS_STRUCTURE *
Find (
  IN UINT8  Type,
  IN UINTN  Index
  )
{
  UINT8             *P;
  SMBIOS_STRUCTURE  *H;

  if (mTable == NULL) {
    return NULL;
  }

  for (P = mTable; P + sizeof (SMBIOS_STRUCTURE) <= mTable + mTableSize; P = NextStruct (P)) {
    H = (SMBIOS_STRUCTURE *)P;
    if ((H->Type == 127) || (H->Length < sizeof (SMBIOS_STRUCTURE))) {
      break;
    }

    if ((H->Type == Type) && (Index-- == 0)) {
      return H;
    }
  }

  return NULL;
}

/** String Num (1 based) of H, trimmed; NULL when absent or blank. */
STATIC
CONST CHAR8 *
SmStr (
  IN SMBIOS_STRUCTURE  *H,
  IN UINT8             Num
  )
{
  CHAR8  *S;

  if ((H == NULL) || (Num == 0)) {
    return NULL;
  }

  S = (CHAR8 *)H + H->Length;
  while (--Num > 0) {
    S += AsciiStrLen (S) + 1;
    if (*S == 0) {
      return NULL;
    }
  }

  while (*S == ' ') {
    S++;
  }

  return (*S != 0) ? S : NULL;
}

STATIC
VOID
Add (
  IN EFI_HII_HANDLE  Hii,
  IN VOID            *Ops,
  IN EFI_STRING_ID   Prompt,
  IN CONST CHAR16    *Value
  )
{
  EFI_STRING_ID  Id;

  if ((Value == NULL) || (*Value == 0)) {
    return;
  }

  Id = HiiSetString (Hii, 0, (EFI_STRING)Value, NULL);
  if (Id != 0) {
    HiiCreateTextOpCode (Ops, Prompt, STRING_TOKEN (STR_EMPTY), Id);
  }
}

/** "A B" from two optional ASCII strings (B dropped when it repeats A). */
STATIC
VOID
Pair (
  OUT CHAR16       *Buf,
  IN  UINTN        Size,
  IN  CONST CHAR8  *A,
  IN  CONST CHAR8  *B
  )
{
  Buf[0] = 0;
  if ((A != NULL) && (B != NULL) && (AsciiStrStr (B, A) == NULL)) {
    UnicodeSPrint (Buf, Size, L"%a %a", A, B);
  } else if (B != NULL) {
    UnicodeSPrint (Buf, Size, L"%a", B);
  } else if (A != NULL) {
    UnicodeSPrint (Buf, Size, L"%a", A);
  }
}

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

/** Formatted with a localized format string of the HII package. */
STATIC
VOID
Fmt (
  IN  EFI_HII_HANDLE  Hii,
  OUT CHAR16          *Buf,
  IN  UINTN           Size,
  IN  EFI_STRING_ID   FmtId,
  IN  UINTN           A,
  IN  UINTN           B
  )
{
  EFI_STRING  F;

  Buf[0] = 0;
  F      = HiiGetString (Hii, FmtId, NULL);
  if (F != NULL) {
    UnicodeSPrint (Buf, Size, F, A, B);
    FreePool (F);
  }
}

STATIC
CONST CHAR16 *
MemoryTypeName (
  IN UINT8  T
  )
{
  switch (T) {
    case MemoryTypeDdr3:   return L"DDR3";
    case MemoryTypeDdr4:   return L"DDR4";
    case MemoryTypeLpddr3: return L"LPDDR3";
    case MemoryTypeLpddr4: return L"LPDDR4";
    case 0x22:             return L"DDR5";
    case 0x23:             return L"LPDDR5";
    case MemoryTypeDdr2:   return L"DDR2";
    case MemoryTypeLpddr:  return L"LPDDR";
    case MemoryTypeLpddr2: return L"LPDDR2";
    default:               return NULL;
  }
}

/** Device size in MB (0 = empty slot). */
STATIC
UINT64
DeviceMb (
  IN SMBIOS_TABLE_TYPE17  *D
  )
{
  if ((D->Size == 0) || (D->Size == 0xFFFF)) {
    return 0;
  }

  if ((D->Size == 0x7FFF) && (D->Hdr.Length >= OFFSET_OF (SMBIOS_TABLE_TYPE17, ExtendedSize) + sizeof (UINT32))) {
    return D->ExtendedSize & 0x7FFFFFFF;
  }

  return ((D->Size & BIT15) != 0) ? ((D->Size & 0x7FFF) / 1024) : D->Size;   // KB granularity: rounded down
}

STATIC
VOID
ProcessorName (
  OUT CHAR16  *Buf,
  IN  UINTN   Size
  )
{
  Buf[0] = 0;
 #if defined (MDE_CPU_X64) || defined (MDE_CPU_IA32)
  {
    UINT32  Max;
    UINT32  R[12];
    CHAR8   *S;
    UINTN   I;

    AsmCpuid (0x80000000, &Max, NULL, NULL, NULL);
    if (Max >= 0x80000004) {
      for (I = 0; I < 3; I++) {
        AsmCpuid ((UINT32)(0x80000002 + I), &R[I * 4], &R[I * 4 + 1], &R[I * 4 + 2], &R[I * 4 + 3]);
      }

      S = (CHAR8 *)R;
      S[sizeof (R) - 1] = 0;
      while (*S == ' ') {
        S++;
      }

      if (*S != 0) {
        UnicodeSPrint (Buf, Size, L"%a", S);
        return;
      }
    }
  }
 #endif
  {
    SMBIOS_STRUCTURE  *H;
    CONST CHAR8       *V;

    H = Find (SMBIOS_TYPE_PROCESSOR_INFORMATION, 0);
    V = SmStr (H, (H != NULL) ? ((SMBIOS_TABLE_TYPE4 *)H)->ProcessorVersion : 0);
    if (V != NULL) {
      UnicodeSPrint (Buf, Size, L"%a", V);
    }
  }
}

VOID
SetupAppAddHwInfo (
  IN EFI_HII_HANDLE  Hii,
  IN VOID            *Ops
  )
{
  CHAR16                    Buf[128];
  CHAR16                    N[24];
  SMBIOS_STRUCTURE          *H;
  SMBIOS_TABLE_TYPE4        *P;
  SMBIOS_TABLE_TYPE17       *D;
  UINTN                     I;
  UINTN                     Cores;
  UINTN                     Sockets;
  CHAR16                    N2[96];
  UINTN                     Threads;
  UINTN                     Mhz;
  UINTN                     Slots;
  UINTN                     Used;
  UINT64                    Mb;
  UINT8                     MemType;
  UINT16                    MemSpeed;
  CONST CHAR16              *TypeName;
  EFI_MP_SERVICES_PROTOCOL  *Mp;
  UINTN                     All;
  UINTN                     Enabled;

  FindTable ();

  // Processor ("2 × name" with more than one populated socket)
  Sockets = 0;
  Cores   = 0;
  Threads = 0;
  Mhz     = 0;
  for (I = 0; (H = Find (SMBIOS_TYPE_PROCESSOR_INFORMATION, I)) != NULL; I++) {
    P = (SMBIOS_TABLE_TYPE4 *)H;
    if ((P->Status & BIT6) == 0) {
      continue;                         // socket not populated
    }

    Sockets++;

    if (H->Length > OFFSET_OF (SMBIOS_TABLE_TYPE4, CoreCount)) {
      Cores   += P->CoreCount;
      Threads += P->ThreadCount;
    }

    if (Mhz == 0) {
      Mhz = (P->CurrentSpeed != 0) ? P->CurrentSpeed : P->MaxSpeed;
    }
  }

  ProcessorName (N2, sizeof (N2));
  if ((Sockets > 1) && (N2[0] != 0)) {
    UnicodeSPrint (Buf, sizeof (Buf), L"%u \x00D7 %s", (UINT32)Sockets, N2);
  } else {
    StrCpyS (Buf, ARRAY_SIZE (Buf), N2);
  }

  Add (Hii, Ops, STRING_TOKEN (STR_HW_CPU), Buf);

  if (!EFI_ERROR (gBS->LocateProtocol (&gEfiMpServiceProtocolGuid, NULL, (VOID **)&Mp)) &&
      !EFI_ERROR (Mp->GetNumberOfProcessors (Mp, &All, &Enabled)))
  {
    Threads = Enabled;                 // what is running, not what the socket could run
  }

  if ((Cores > 0) && (Threads > 0)) {
    Fmt (Hii, Buf, sizeof (Buf), STRING_TOKEN (STR_HW_CORES_FMT), Cores, Threads);
    Add (Hii, Ops, STRING_TOKEN (STR_HW_CORES), Buf);
  } else if (Threads > 0) {
    UnicodeSPrint (Buf, sizeof (Buf), L"%u", Threads);
    Add (Hii, Ops, STRING_TOKEN (STR_HW_THREADS), Buf);
  }

  if (Mhz > 0) {
    Thousands (N, sizeof (N), Mhz);
    UnicodeSPrint (Buf, sizeof (Buf), L"%s MHz", N);
    Add (Hii, Ops, STRING_TOKEN (STR_HW_CPU_SPEED), Buf);
  }

  // Memory
  Slots    = 0;
  Used     = 0;
  Mb       = 0;
  MemType  = 0;
  MemSpeed = 0;
  for (I = 0; (H = Find (SMBIOS_TYPE_MEMORY_DEVICE, I)) != NULL; I++) {
    D = (SMBIOS_TABLE_TYPE17 *)H;
    Slots++;
    if (DeviceMb (D) == 0) {
      continue;
    }

    Used++;
    Mb += DeviceMb (D);
    if (MemType == 0) {
      MemType = D->MemoryType;
      if (H->Length > OFFSET_OF (SMBIOS_TABLE_TYPE17, ConfiguredMemoryClockSpeed)) {
        MemSpeed = (D->ConfiguredMemoryClockSpeed != 0) ? D->ConfiguredMemoryClockSpeed : D->Speed;
      } else if (H->Length > OFFSET_OF (SMBIOS_TABLE_TYPE17, Speed)) {
        MemSpeed = D->Speed;
      }
    }
  }

  if (Mb > 0) {
    TypeName = MemoryTypeName (MemType);
    if ((Mb % 1024) == 0) {
      UnicodeSPrint (Buf, sizeof (Buf), L"%lu GB", DivU64x32 (Mb, 1024));
    } else {
      Thousands (N, sizeof (N), Mb);
      UnicodeSPrint (Buf, sizeof (Buf), L"%s MB", N);
    }

    if (TypeName != NULL) {
      StrCatS (Buf, ARRAY_SIZE (Buf), L" ");
      StrCatS (Buf, ARRAY_SIZE (Buf), TypeName);
    }

    if ((MemSpeed != 0) && (MemSpeed != 0xFFFF)) {
      Thousands (N, sizeof (N), MemSpeed);
      StrCatS (Buf, ARRAY_SIZE (Buf), L" ");
      StrCatS (Buf, ARRAY_SIZE (Buf), N);
      StrCatS (Buf, ARRAY_SIZE (Buf), L" MT/s");
    }

    Add (Hii, Ops, STRING_TOKEN (STR_HW_MEMORY), Buf);
    if (Slots > 1) {
      Fmt (Hii, Buf, sizeof (Buf), STRING_TOKEN (STR_HW_SLOTS_FMT), Used, Slots);
      Add (Hii, Ops, STRING_TOKEN (STR_HW_SLOTS), Buf);
    }
  }

  // System, board, BIOS
  H = Find (SMBIOS_TYPE_SYSTEM_INFORMATION, 0);
  if (H != NULL) {
    Pair (Buf, sizeof (Buf), SmStr (H, ((SMBIOS_TABLE_TYPE1 *)H)->Manufacturer), SmStr (H, ((SMBIOS_TABLE_TYPE1 *)H)->ProductName));
    Add (Hii, Ops, STRING_TOKEN (STR_HW_SYSTEM), Buf);
  }

  H = Find (SMBIOS_TYPE_BASEBOARD_INFORMATION, 0);
  if (H != NULL) {
    Pair (Buf, sizeof (Buf), SmStr (H, ((SMBIOS_TABLE_TYPE2 *)H)->Manufacturer), SmStr (H, ((SMBIOS_TABLE_TYPE2 *)H)->ProductName));
    Add (Hii, Ops, STRING_TOKEN (STR_HW_BOARD), Buf);
  }

  H = Find (SMBIOS_TYPE_BIOS_INFORMATION, 0);
  if (H != NULL) {
    CONST CHAR8  *Ver  = SmStr (H, ((SMBIOS_TABLE_TYPE0 *)H)->BiosVersion);
    CONST CHAR8  *Date = SmStr (H, ((SMBIOS_TABLE_TYPE0 *)H)->BiosReleaseDate);

    Buf[0] = 0;
    if ((Ver != NULL) && (Date != NULL)) {
      UnicodeSPrint (Buf, sizeof (Buf), L"%a (%a)", Ver, Date);
    } else if (Ver != NULL) {
      UnicodeSPrint (Buf, sizeof (Buf), L"%a", Ver);
    }

    Add (Hii, Ops, STRING_TOKEN (STR_HW_BIOS), Buf);
  }
}
