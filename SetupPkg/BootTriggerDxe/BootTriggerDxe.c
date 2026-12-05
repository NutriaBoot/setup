/** @file
  BootTriggerDxe - platform-configurable entry into Setup / Boot Menu.

  1. Registers Key#### options so that a key (default F2) opens Setup and
     another (default F12) opens the Boot Menu, through the standard BDS
     hot key service. Conflicting Key#### options for the same keys are
     replaced.
  2. For devices without such keys (tablets), installs a small input device
     that turns platform buttons (BootTriggerPlatformLib) or a touch on the
     boot screen into those key strokes. BDS sees them like any keyboard
     hot key, so no BDS change is needed. The device stops at ReadyToBoot so
     buttons never leak into applications.

  Copyright (c) 2026, edk2-setup contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Guid/SetupPkgGuids.h>
#include <Guid/EventGroup.h>
#include <Guid/GlobalVariable.h>
#include <Guid/ConsoleInDevice.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/SimpleTextIn.h>
#include <Protocol/SimpleTextInEx.h>
#include <Protocol/AbsolutePointer.h>
#include <Protocol/FirmwareVolume2.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/DevicePath.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/DevicePathLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Library/PcdLib.h>
#include <Library/DebugLib.h>
#include <Library/BootTriggerPlatformLib.h>

#define POLL_MS   20
#define QUEUE_MAX 8
#define MAX_NOTIFY 16

typedef struct {
  EFI_KEY_DATA               Key;
  EFI_KEY_NOTIFY_FUNCTION    Fn;
  BOOLEAN                    Used;
} NOTIFY_ENTRY;

#pragma pack(1)
typedef struct {
  VENDOR_DEVICE_PATH          Vendor;
  EFI_DEVICE_PATH_PROTOCOL    End;
} TRIGGER_DEVICE_PATH;
#pragma pack()

STATIC TRIGGER_DEVICE_PATH  mDevicePath = {
  {
    { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, { (UINT8)sizeof (VENDOR_DEVICE_PATH), 0 } },
    { 0x61d0f8a2, 0x4c3b, 0x4e57, { 0x8b, 0x1a, 0xd9, 0x2e, 0x60, 0x7c, 0xf3, 0x15 } }
  },
  { END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE, { END_DEVICE_PATH_LENGTH, 0 } }
};

STATIC EFI_HANDLE          mHandle;
STATIC EFI_EVENT           mPollEvent;
STATIC EFI_EVENT           mReplayEvent;
STATIC EFI_KEY_DATA        mQueue[QUEUE_MAX];
STATIC UINTN               mQueueCount;
STATIC NOTIFY_ENTRY        mNotify[MAX_NOTIFY];
STATIC UINT32              mFired;          ///< map entries already fired (bit per entry)
STATIC UINT32              mHeldKeys;       ///< actions whose source is held (bit per action)
STATIC BOOLEAN             mActive = TRUE;
STATIC BOOLEAN             mJoined;
STATIC UINT64              mTouchStart;     ///< ms since first absolute pointer seen
STATIC BOOLEAN             mTouchDone;      ///< touch window over: never read pointers again
STATIC UINT64              mNow;            ///< ms since start

//
// ------------------------------------------------------------ key options
//
STATIC
UINT16
ActionScanCode (
  IN UINT32  Action
  )
{
  switch (Action) {
    case BootTriggerOpenSetup:    return PcdGet16 (PcdBootTriggerSetupScanCode);
    case BootTriggerOpenBootMenu: return PcdGet16 (PcdBootTriggerBootMenuScanCode);
    default:                      return SCAN_NULL;
  }
}

STATIC
EFI_DEVICE_PATH_PROTOCOL *
FvFilePath (
  IN CONST EFI_GUID  *File
  )
{
  EFI_STATUS                         Status;
  EFI_LOADED_IMAGE_PROTOCOL          *Li;
  EFI_FIRMWARE_VOLUME2_PROTOCOL      *Fv;
  EFI_HANDLE                         *Handles;
  UINTN                              Count;
  UINTN                              I;
  UINTN                              Size;
  EFI_FV_FILETYPE                    Type;
  EFI_FV_FILE_ATTRIBUTES             Attr;
  UINT32                             Auth;
  MEDIA_FW_VOL_FILEPATH_DEVICE_PATH  Node;
  EFI_HANDLE                         FvHandle;

  // Prefer the FV this driver was loaded from (same FV as the BDS apps).
  FvHandle = NULL;
  if (!EFI_ERROR (gBS->HandleProtocol (gImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&Li)) &&
      !EFI_ERROR (gBS->HandleProtocol (Li->DeviceHandle, &gEfiFirmwareVolume2ProtocolGuid, (VOID **)&Fv)) &&
      !EFI_ERROR (Fv->ReadFile (Fv, File, NULL, &Size, &Type, &Attr, &Auth)))
  {
    FvHandle = Li->DeviceHandle;
  }

  if (FvHandle == NULL) {
    Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiFirmwareVolume2ProtocolGuid, NULL, &Count, &Handles);
    if (EFI_ERROR (Status)) {
      return NULL;
    }

    for (I = 0; I < Count; I++) {
      gBS->HandleProtocol (Handles[I], &gEfiFirmwareVolume2ProtocolGuid, (VOID **)&Fv);
      if (!EFI_ERROR (Fv->ReadFile (Fv, File, NULL, &Size, &Type, &Attr, &Auth))) {
        FvHandle = Handles[I];
        break;
      }
    }

    FreePool (Handles);
  }

  if (FvHandle == NULL) {
    return NULL;
  }

  EfiInitializeFwVolDevicepathNode (&Node, File);
  return AppendDevicePathNode (DevicePathFromHandle (FvHandle), (EFI_DEVICE_PATH_PROTOCOL *)&Node);
}

STATIC
EFI_STATUS
SetupOptionNumber (
  OUT UINT16  *Number
  )
{
  EFI_STATUS                    Status;
  EFI_DEVICE_PATH_PROTOCOL      *Dp;
  EFI_BOOT_MANAGER_LOAD_OPTION  New;
  EFI_BOOT_MANAGER_LOAD_OPTION  *Opts;
  UINTN                         Count;
  INTN                          Idx;

  Dp = FvFilePath (&gSetupAppFileGuid);
  if (Dp == NULL) {
    return EFI_NOT_FOUND;
  }

  Status = EfiBootManagerInitializeLoadOption (
             &New,
             LoadOptionNumberUnassigned,
             LoadOptionTypeBoot,
             LOAD_OPTION_ACTIVE | LOAD_OPTION_CATEGORY_APP,
             (CHAR16 *)PcdGetPtr (PcdSetupAppBootDescription),
             Dp,
             NULL,
             0
             );
  FreePool (Dp);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Opts = EfiBootManagerGetLoadOptions (&Count, LoadOptionTypeBoot);
  Idx  = EfiBootManagerFindLoadOption (&New, Opts, Count);
  if (Idx >= 0) {
    *Number = (UINT16)Opts[Idx].OptionNumber;
  } else {
    Status = EfiBootManagerAddLoadOptionVariable (&New, MAX_UINTN);
    if (!EFI_ERROR (Status)) {
      *Number = (UINT16)New.OptionNumber;
    }
  }

  EfiBootManagerFreeLoadOptions (Opts, Count);
  EfiBootManagerFreeLoadOption (&New);
  return Status;
}

/**
  Look for a Key#### option bound to exactly ScanCode (no modifiers).
  Returns TRUE and the target Boot#### number when found.
**/
STATIC
BOOLEAN
FindKeyOption (
  IN  UINT16  ScanCode,
  OUT UINT16  *Target
  )
{
  CHAR16          Name[64];
  EFI_GUID        Guid;
  UINTN           Size;
  EFI_STATUS      Status;
  EFI_KEY_OPTION  *Opt;
  EFI_INPUT_KEY   *Keys;
  BOOLEAN         Found;

  Found   = FALSE;
  Name[0] = 0;
  for ( ; ;) {
    Size   = sizeof (Name);
    Status = gRT->GetNextVariableName (&Size, Name, &Guid);
    if (EFI_ERROR (Status)) {
      break;
    }

    if (!CompareGuid (&Guid, &gEfiGlobalVariableGuid) || (StrLen (Name) != 7) || (StrnCmp (Name, L"Key", 3) != 0)) {
      continue;
    }

    GetEfiGlobalVariable2 (Name, (VOID **)&Opt, &Size);
    if (Opt == NULL) {
      continue;
    }

    Keys = (EFI_INPUT_KEY *)(Opt + 1);
    if ((Size >= sizeof (EFI_KEY_OPTION) + sizeof (EFI_INPUT_KEY)) && (Opt->KeyData.PackedValue == (1u << 30)) &&
        (Keys[0].ScanCode == ScanCode) && (Keys[0].UnicodeChar == CHAR_NULL))
    {
      *Target = Opt->BootOption;
      Found   = TRUE;
    }

    FreePool (Opt);
    if (Found) {
      break;
    }
  }

  return Found;
}

STATIC
VOID
BindKey (
  IN UINT16  ScanCode,
  IN UINT16  OptionNumber
  )
{
  EFI_INPUT_KEY  Key;
  EFI_STATUS     Status;
  UINT16         Current;

  if (ScanCode == SCAN_NULL) {
    return;
  }

  Key.ScanCode    = ScanCode;
  Key.UnicodeChar = CHAR_NULL;
  if (FindKeyOption (ScanCode, &Current)) {
    if (Current == OptionNumber) {
      return;   // already bound
    }

    EfiBootManagerDeleteKeyOptionVariable (NULL, 0, &Key, NULL);
  }

  Status = EfiBootManagerAddKeyOptionVariable (NULL, OptionNumber, 0, &Key, NULL);
  DEBUG ((DEBUG_INFO, "BootTrigger: scan %x -> Boot%04x: %r\n", ScanCode, OptionNumber, Status));
}

STATIC
VOID
RegisterKeys (
  VOID
  )
{
  UINT16                        SetupNo;
  EFI_BOOT_MANAGER_LOAD_OPTION  Menu;

  if (!PcdGetBool (PcdBootTriggerRegisterKeys)) {
    return;
  }

  if (!EFI_ERROR (SetupOptionNumber (&SetupNo))) {
    BindKey (PcdGet16 (PcdBootTriggerSetupScanCode), SetupNo);
  }

  if (!EFI_ERROR (EfiBootManagerGetBootManagerMenu (&Menu))) {
    BindKey (PcdGet16 (PcdBootTriggerBootMenuScanCode), (UINT16)Menu.OptionNumber);
    EfiBootManagerFreeLoadOption (&Menu);
  }
}

//
// ------------------------------------------------------------ input device
//
STATIC
BOOLEAN
KeyMatches (
  IN EFI_KEY_DATA  *Registered,
  IN EFI_KEY_DATA  *Key
  )
{
  return (BOOLEAN)((Registered->Key.ScanCode == Key->Key.ScanCode) && (Registered->Key.UnicodeChar == Key->Key.UnicodeChar));
}

STATIC
VOID
Deliver (
  IN UINT16  Scan,
  IN CHAR16  Ch
  )
{
  EFI_KEY_DATA  K;
  UINTN         I;

  ZeroMem (&K, sizeof (K));
  K.Key.ScanCode    = Scan;
  K.Key.UnicodeChar = Ch;
  if (mQueueCount < QUEUE_MAX) {
    mQueue[mQueueCount++] = K;
  }

  for (I = 0; I < MAX_NOTIFY; I++) {
    if (mNotify[I].Used && KeyMatches (&mNotify[I].Key, &K)) {
      mNotify[I].Fn (&K);
    }
  }
}

STATIC
VOID
DeliverAction (
  IN UINT32  Action
  )
{
  DEBUG ((DEBUG_INFO, "BootTrigger: action %d\n", Action));
  if (Action == BootTriggerContinueBoot) {
    Deliver (SCAN_NULL, CHAR_CARRIAGE_RETURN);
  } else {
    Deliver (ActionScanCode (Action), CHAR_NULL);
  }
}

STATIC
UINT32
TouchState (
  VOID
  )
{
  STATIC EFI_HANDLE  *Handles;
  STATIC UINTN       Count;
  STATIC UINT64      LastScan;
  STATIC BOOLEAN     Down;
  EFI_ABSOLUTE_POINTER_PROTOCOL  *Ap;
  EFI_ABSOLUTE_POINTER_STATE     St;
  UINTN                          I;

  UINTN                          N;
  VOID                           *Dp;

  // Pointer states are consumed by GetState, so stop reading for good once
  // the window is over or a trigger fired: the Boot Menu / Setup that opens
  // next must see every touch event itself.
  if ((PcdGet32 (PcdBootTriggerTouchWindowMs) == 0) || mTouchDone) {
    return 0;
  }

  if ((Handles == NULL) || (mNow - LastScan >= 500)) {
    if (Handles != NULL) {
      FreePool (Handles);
      Handles = NULL;
    }

    LastScan = mNow;
    if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiAbsolutePointerProtocolGuid, NULL, &Count, &Handles))) {
      Handles = NULL;
      Count   = 0;
    }

    // Only physical devices (with a device path): the console splitter's
    // virtual pointer exists before any touch device is connected and
    // would start the window too early (and double-read the device).
    for (I = 0, N = 0; I < Count; I++) {
      if (!EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiDevicePathProtocolGuid, &Dp))) {
        Handles[N++] = Handles[I];
      }
    }

    Count = N;
  }

  if (Count == 0) {
    return 0;
  }

  if (mTouchStart == 0) {
    mTouchStart = MAX (mNow, 1);
    DEBUG ((DEBUG_INFO, "BootTrigger: touch window opens (%d device(s))\n", Count));
  }

  if (mNow - mTouchStart > PcdGet32 (PcdBootTriggerTouchWindowMs)) {
    DEBUG ((DEBUG_INFO, "BootTrigger: touch window closed\n"));
    mTouchDone = TRUE;
    return 0;
  }

  for (I = 0; I < Count; I++) {
    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiAbsolutePointerProtocolGuid, (VOID **)&Ap))) {
      continue;
    }

    if (!EFI_ERROR (Ap->GetState (Ap, &St))) {
      Down = (BOOLEAN)((St.ActiveButtons & EFI_ABSP_TouchActive) != 0);
      DEBUG ((DEBUG_VERBOSE, "BootTrigger: touch %d\n", Down));
    }
  }

  return Down ? BOOT_TRIGGER_SOURCE_TOUCH : 0;
}

STATIC
VOID
EFIAPI
Poll (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  BOOT_TRIGGER_ENTRY  *Map;
  UINTN               Count;
  UINTN               I;
  UINT32              Src;
  UINT32              Held;

  if (!mActive) {
    return;
  }

  // Join the console input once the console splitter is running, so key
  // notifications registered on ConIn (BDS hot keys) reach this device.
  if (!mJoined && (gST->ConsoleInHandle != NULL)) {
    mJoined = (BOOLEAN) !EFI_ERROR (gBS->ConnectController (mHandle, NULL, NULL, FALSE));
  }

  mNow += POLL_MS;
  Map   = (BOOT_TRIGGER_ENTRY *)PcdGetPtr (PcdBootTriggerMap);
  Count = PcdGetSize (PcdBootTriggerMap) / sizeof (BOOT_TRIGGER_ENTRY);
  Src   = BootTriggerGetButtons () | TouchState ();
  Held  = 0;
  for (I = 0; I < Count && I < 32; I++) {
    if ((Map[I].Source != 0) && ((Src & Map[I].Source) == Map[I].Source)) {
      Held |= 1u << Map[I].Action;
      if ((mFired & (1u << I)) == 0) {
        mFired    |= 1u << I;
        mTouchDone = TRUE;       // a boot UI is about to take the pointer
        DeliverAction (Map[I].Action);
      }
    } else {
      mFired &= ~(1u << I);    // re-arm on release
    }
  }

  mHeldKeys = Held;
}

/**
  A listener registered after the trigger fired (e.g. BDS hot key service
  starting late) still receives the key while the source is held.
**/
STATIC
VOID
EFIAPI
Replay (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  UINT32  A;

  for (A = BootTriggerOpenSetup; A <= BootTriggerContinueBoot; A++) {
    if ((mHeldKeys & (1u << A)) != 0) {
      DeliverAction (A);
    }
  }
}

STATIC
VOID
EFIAPI
OnReadyToBoot (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  mActive = FALSE;
  if (mPollEvent != NULL) {
    gBS->SetTimer (mPollEvent, TimerCancel, 0);
  }
}

/**
  A Setup UI took the screen: it reads the pointer itself from now on
  (BDS signals no ReadyToBoot when it starts the boot manager menu).
**/
STATIC
VOID
EFIAPI
OnUiOpened (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  if (!mTouchDone) {
    DEBUG ((DEBUG_INFO, "BootTrigger: touch window closed (UI opened)\n"));
  }

  mTouchDone = TRUE;
}

STATIC
EFI_STATUS
EFIAPI
ResetEx (
  IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  IN BOOLEAN                            Ext
  )
{
  mQueueCount = 0;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
Pop (
  OUT EFI_KEY_DATA  *Key
  )
{
  if (mQueueCount == 0) {
    return EFI_NOT_READY;
  }

  *Key = mQueue[0];
  CopyMem (&mQueue[0], &mQueue[1], (--mQueueCount) * sizeof (EFI_KEY_DATA));
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
ReadEx (
  IN  EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  OUT EFI_KEY_DATA                       *Key
  )
{
  if (Key == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  return Pop (Key);
}

STATIC
EFI_STATUS
EFIAPI
SetState (
  IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  IN EFI_KEY_TOGGLE_STATE               *State
  )
{
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
RegisterNotify (
  IN  EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  IN  EFI_KEY_DATA                       *KeyData,
  IN  EFI_KEY_NOTIFY_FUNCTION            Fn,
  OUT VOID                               **Handle
  )
{
  UINTN  I;

  if ((KeyData == NULL) || (Fn == NULL) || (Handle == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  for (I = 0; I < MAX_NOTIFY; I++) {
    if (!mNotify[I].Used) {
      mNotify[I].Used = TRUE;
      mNotify[I].Key  = *KeyData;
      mNotify[I].Fn   = Fn;
      *Handle         = &mNotify[I];
      if (mHeldKeys != 0) {
        gBS->SetTimer (mReplayEvent, TimerRelative, 10 * 1000 * 10);
      }

      return EFI_SUCCESS;
    }
  }

  return EFI_OUT_OF_RESOURCES;
}

STATIC
EFI_STATUS
EFIAPI
UnregisterNotify (
  IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  IN VOID                               *Handle
  )
{
  NOTIFY_ENTRY  *N;

  N = (NOTIFY_ENTRY *)Handle;
  if ((N < &mNotify[0]) || (N >= &mNotify[MAX_NOTIFY]) || !N->Used) {
    return EFI_INVALID_PARAMETER;
  }

  N->Used = FALSE;
  return EFI_SUCCESS;
}

STATIC
VOID
EFIAPI
WaitForKey (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  if (mQueueCount > 0) {
    gBS->SignalEvent (Event);
  }
}

STATIC
EFI_STATUS
EFIAPI
Reset (
  IN EFI_SIMPLE_TEXT_INPUT_PROTOCOL  *This,
  IN BOOLEAN                         Ext
  )
{
  mQueueCount = 0;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
Read (
  IN  EFI_SIMPLE_TEXT_INPUT_PROTOCOL  *This,
  OUT EFI_INPUT_KEY                   *Key
  )
{
  EFI_KEY_DATA  K;
  EFI_STATUS    Status;

  Status = Pop (&K);
  if (!EFI_ERROR (Status)) {
    *Key = K.Key;
  }

  return Status;
}

STATIC EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  mInEx = { ResetEx, ReadEx, NULL, SetState, RegisterNotify, UnregisterNotify };
STATIC EFI_SIMPLE_TEXT_INPUT_PROTOCOL     mIn   = { Reset, Read, NULL };

EFI_STATUS
EFIAPI
BootTriggerDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  EFI_EVENT   ReadyToBoot;
  EFI_EVENT   UiOpened;

  RegisterKeys ();

  if (PcdGetSize (PcdBootTriggerMap) < sizeof (BOOT_TRIGGER_ENTRY)) {
    return EFI_SUCCESS;     // keys only, no trigger sources
  }

  Status = gBS->CreateEvent (EVT_NOTIFY_WAIT, TPL_NOTIFY, WaitForKey, NULL, &mInEx.WaitForKeyEx);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = gBS->CreateEvent (EVT_NOTIFY_WAIT, TPL_NOTIFY, WaitForKey, NULL, &mIn.WaitForKey);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK, Replay, NULL, &mReplayEvent);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK, Poll, NULL, &mPollEvent);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  gBS->SetTimer (mPollEvent, TimerPeriodic, POLL_MS * 10000);
  EfiCreateEventReadyToBootEx (TPL_CALLBACK, OnReadyToBoot, NULL, &ReadyToBoot);
  gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnUiOpened, NULL, &gSetupUiOpenedEventGuid, &UiOpened);

  mHandle = NULL;
  return gBS->InstallMultipleProtocolInterfaces (
                &mHandle,
                &gEfiDevicePathProtocolGuid,
                &mDevicePath,
                &gEfiSimpleTextInputExProtocolGuid,
                &mInEx,
                &gEfiSimpleTextInProtocolGuid,
                &mIn,
                &gEfiConsoleInDeviceGuid,
                NULL,
                NULL
                );
}
